#include "display_session.hpp"
#include "background_capture_runtime.hpp"
#include "display_output_retarget.hpp"
#include "performance_window.hpp"

#include "bafx/windows/runtime_diagnostics.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <limits>
#include <stdexcept>
#include <utility>

namespace bafx::desktop
{
struct PendingSecondaryOutputRenegotiation final
{
    bafx::windows::CompositionOutputPolicy policy{};
    std::string reason{};
    std::optional<DisplayTarget> target{};
    OutputRenegotiationBudget budget{};
    bafx::core::MonotonicTime retryNotBefore{};
    bool retryDeadlineNeedsAnchor{false};
};

struct DisplaySessionBackgroundCaptureState final
{
    bafx::windows::BackgroundCaptureTransition transition{};
    BackgroundCaptureExecutionResult execution{};
    bafx::windows::BackgroundCaptureRequest request{};
    std::uint64_t controlGeneration{0U};
    std::filesystem::path logPath{};
    std::string pendingSensorFailure{};
    CaptureExclusionHealthPoller exclusionHealthPoller{};
    DisplayCaptureSizeTracker captureSizeTracker{};
    std::optional<DisplayTarget> pendingTarget{};
    std::optional<bafx::windows::CompositionOutputPolicy>
        pendingTargetOutputPolicy{};
    std::optional<bafx::windows::DisplayColorCapabilities>
        pendingTargetColorCapabilities{};
    std::optional<PendingSecondaryOutputRenegotiation>
        pendingOutputRenegotiation{};
    HWND pendingWakeWindow{nullptr};
    bool outcomePending{false};
    bool sensorWasActiveBeforeTransaction{false};
    bool rendererRecoveryPending{false};
    bool rendererRecoveryAdapterChanged{false};
    bool rendererRecoveryBackgroundWasActive{false};
    bool powerUnavailable{false};
    bool powerRecoveryEligible{false};
    bool powerRecoveryPending{false};
};

struct DisplaySessionRoiTelemetryEntry final
{
    bafx::core::MonotonicTime observedAt{};
    std::uint64_t frameId{0U};
    FramePerformanceSample sample{};
};

struct DisplaySessionRoiTelemetry final
{
    void add(
        const FramePerformanceSample& sample,
        std::uint64_t frameId,
        bafx::core::MonotonicTime observedAt) noexcept;
    [[nodiscard]] bafx::windows::ActiveFxRoiRuntimeSummary summarize(
        bool enabled,
        bafx::core::MonotonicTime observedAt) const;

    std::deque<DisplaySessionRoiTelemetryEntry> entries{};
};

namespace
{

constexpr std::uint32_t maximumColorRefreshRetries = 3U;
constexpr auto outputRenegotiationRetryDelay = std::chrono::seconds(1);
constexpr auto activeFxRoiSampleWindow = std::chrono::seconds(5);
constexpr std::uint32_t activeFxRoiSampleWindowMilliseconds = 5'000U;

[[nodiscard]] std::optional<bafx::windows::DisplayColorCapabilities>
completeColorSnapshot(
    const std::optional<bafx::windows::DisplayColorCapabilities>& observation)
{
    if (!observation.has_value()
        || !bafx::windows::displayColorStateComplete(*observation))
    {
        return std::nullopt;
    }
    return observation;
}

[[nodiscard]] bool sameLuid(const LUID left, const LUID right) noexcept
{
    return left.HighPart == right.HighPart
        && left.LowPart == right.LowPart;
}

[[nodiscard]] bool referenceWhiteCurrent(
    const bafx::windows::DisplayColorCapabilities& capabilities) noexcept
{
    // A DXGI-only runtime has no DisplayConfig white-level contract to retry.
    return !capabilities.displayPathResolved
        || (capabilities.sdrWhiteLevelQueryResult == ERROR_SUCCESS
            && capabilities.sdrWhiteLevelConsistent
            && capabilities.sdrWhiteLevelValid);
}

[[nodiscard]] bool sameColorPhysicalTarget(
    const bafx::windows::DisplayColorCapabilities& left,
    const bafx::windows::DisplayColorCapabilities& right) noexcept
{
    if (!left.displayPathResolved
        || !right.displayPathResolved
        || left.physicalTargetCount == 0U
        || left.physicalTargetCount != right.physicalTargetCount
        || !left.physicalTargetAdaptersConsistent
        || !right.physicalTargetAdaptersConsistent
        || !sameLuid(left.adapterLuid, right.adapterLuid))
    {
        return false;
    }
    return left.physicalTargetCount != 1U
        || left.targetId == right.targetId;
}

[[nodiscard]] bool retainReferenceWhite(
    bafx::windows::DisplayColorCapabilities& destination,
    const std::optional<bafx::windows::DisplayColorCapabilities>& source)
    noexcept
{
    if (referenceWhiteCurrent(destination)
        || !source.has_value()
        || !source->sdrWhiteLevelValid
        || (!source->sdrWhiteLevelConsistent
            && !source->sdrWhiteLevelRetained)
        || !sameColorPhysicalTarget(destination, *source))
    {
        return false;
    }

    // Preserve only the last known value. Keep the current query HRESULT and
    // consistency bit so diagnostics still show why the retry remains open.
    destination.sdrWhiteLevelNits = source->sdrWhiteLevelNits;
    destination.sdrWhiteLevelValid = true;
    destination.sdrWhiteLevelRetained = true;
    return true;
}

void requireStartedRequest(
    const bafx::windows::BackgroundCaptureRequestResult result)
{
    if (result != bafx::windows::BackgroundCaptureRequestResult::Started)
    {
        throw std::logic_error(
            "Secondary background capture request did not start");
    }
}

void appendSecondaryBackgroundOutcome(
    DisplaySessionBackgroundCaptureState& state,
    const bafx::windows::CompositionRenderer& renderer)
{
    if (!state.outcomePending)
    {
        return;
    }
    appendBackgroundCaptureOutcome(
        state.logPath,
        state.request,
        state.transition,
        state.execution,
        renderer);
    state.outcomePending = false;
}

void saturatingAdd(
    std::uint64_t& destination,
    const std::uint64_t value) noexcept
{
    destination = value > (std::numeric_limits<std::uint64_t>::max)()
            - destination
        ? (std::numeric_limits<std::uint64_t>::max)()
        : destination + value;
}

[[nodiscard]] bafx::windows::ActiveFxRoiRuntimePath runtimePath(
    const ActiveFxRoiActualPath path) noexcept
{
    switch (path)
    {
    case ActiveFxRoiActualPath::Disabled:
        return bafx::windows::ActiveFxRoiRuntimePath::Disabled;
    case ActiveFxRoiActualPath::Idle:
        return bafx::windows::ActiveFxRoiRuntimePath::Idle;
    case ActiveFxRoiActualPath::FullScreen:
        return bafx::windows::ActiveFxRoiRuntimePath::FullScreen;
    case ActiveFxRoiActualPath::RoiWarmup:
        return bafx::windows::ActiveFxRoiRuntimePath::RoiWarmup;
    case ActiveFxRoiActualPath::RoiPrefilter:
        return bafx::windows::ActiveFxRoiRuntimePath::RoiPrefilter;
    case ActiveFxRoiActualPath::RoiPyramid:
        return bafx::windows::ActiveFxRoiRuntimePath::RoiPyramid;
    case ActiveFxRoiActualPath::Unavailable:
        return bafx::windows::ActiveFxRoiRuntimePath::Unavailable;
    }
    return bafx::windows::ActiveFxRoiRuntimePath::Unavailable;
}

[[nodiscard]] bafx::windows::ActiveFxRoiRuntimeReason runtimeReason(
    const ActiveFxRoiDecisionReason reason) noexcept
{
    switch (reason)
    {
    case ActiveFxRoiDecisionReason::Disabled:
        return bafx::windows::ActiveFxRoiRuntimeReason::Disabled;
    case ActiveFxRoiDecisionReason::NoContent:
        return bafx::windows::ActiveFxRoiRuntimeReason::NoContent;
    case ActiveFxRoiDecisionReason::BackgroundDifferentialBloom:
        return bafx::windows::ActiveFxRoiRuntimeReason::
            BackgroundDifferentialBloom;
    case ActiveFxRoiDecisionReason::Context1Unavailable:
        return bafx::windows::ActiveFxRoiRuntimeReason::Context1Unavailable;
    case ActiveFxRoiDecisionReason::SharedTargetFullWrite:
        return bafx::windows::ActiveFxRoiRuntimeReason::SharedTargetFullWrite;
    case ActiveFxRoiDecisionReason::AreaTooLarge:
        return bafx::windows::ActiveFxRoiRuntimeReason::AreaTooLarge;
    case ActiveFxRoiDecisionReason::BenefitTooSmall:
        return bafx::windows::ActiveFxRoiRuntimeReason::BenefitTooSmall;
    case ActiveFxRoiDecisionReason::Applied:
        return bafx::windows::ActiveFxRoiRuntimeReason::Applied;
    case ActiveFxRoiDecisionReason::RendererFallback:
        return bafx::windows::ActiveFxRoiRuntimeReason::RendererFallback;
    }
    return bafx::windows::ActiveFxRoiRuntimeReason::Unavailable;
}

[[nodiscard]] bafx::windows::ActiveFxRoiRuntimeReason runtimeReason(
    const bafx::core::ActiveFxRoiStatus status) noexcept
{
    switch (status)
    {
    case bafx::core::ActiveFxRoiStatus::Disabled:
        return bafx::windows::ActiveFxRoiRuntimeReason::Disabled;
    case bafx::core::ActiveFxRoiStatus::AppliedPrefilter:
    case bafx::core::ActiveFxRoiStatus::AppliedPyramid:
        return bafx::windows::ActiveFxRoiRuntimeReason::Applied;
    case bafx::core::ActiveFxRoiStatus::NoVisualPlan:
        return bafx::windows::ActiveFxRoiRuntimeReason::NoContent;
    case bafx::core::ActiveFxRoiStatus::BloomDisabled:
        return bafx::windows::ActiveFxRoiRuntimeReason::BloomDisabled;
    case bafx::core::ActiveFxRoiStatus::CoreMode:
        return bafx::windows::ActiveFxRoiRuntimeReason::CoreMode;
    case bafx::core::ActiveFxRoiStatus::BackgroundDifferentialBloom:
        return bafx::windows::ActiveFxRoiRuntimeReason::
            BackgroundDifferentialBloom;
    case bafx::core::ActiveFxRoiStatus::TouchesBoundary:
        return bafx::windows::ActiveFxRoiRuntimeReason::TouchesBoundary;
    case bafx::core::ActiveFxRoiStatus::AreaTooLarge:
        return bafx::windows::ActiveFxRoiRuntimeReason::AreaTooLarge;
    case bafx::core::ActiveFxRoiStatus::BenefitTooSmall:
        return bafx::windows::ActiveFxRoiRuntimeReason::BenefitTooSmall;
    case bafx::core::ActiveFxRoiStatus::Context1Unavailable:
        return bafx::windows::ActiveFxRoiRuntimeReason::Context1Unavailable;
    case bafx::core::ActiveFxRoiStatus::SharedTargetFullWrite:
        return bafx::windows::ActiveFxRoiRuntimeReason::SharedTargetFullWrite;
    case bafx::core::ActiveFxRoiStatus::RendererFallback:
        return bafx::windows::ActiveFxRoiRuntimeReason::RendererFallback;
    }
    return bafx::windows::ActiveFxRoiRuntimeReason::Unavailable;
}

[[nodiscard]] bool normalizedRequested(
    const FramePerformanceSample& sample,
    const ActiveFxRoiPassDiagnostics& pass,
    const bool primary) noexcept
{
    return pass.requested
        || (sample.roiRequested && (primary || pass.executed));
}

[[nodiscard]] bafx::windows::ActiveFxRoiRuntimeReason normalizedReason(
    const FramePerformanceSample& sample,
    const ActiveFxRoiPassDiagnostics& pass,
    const bool primary) noexcept
{
    const bool relevant = primary || pass.requested || pass.executed;
    if (relevant
        && sample.roiRequested
        && pass.decisionReason == ActiveFxRoiDecisionReason::Disabled)
    {
        // Bloom/Core/boundary gates execute before the GPU path exists. Use
        // the composition decision so a full-screen fallback is not mislabeled
        // as a disabled user request.
        return runtimeReason(sample.roiActiveStatus);
    }
    return runtimeReason(pass.decisionReason);
}

[[nodiscard]] bafx::windows::ActiveFxRoiRuntimePath normalizedPath(
    const FramePerformanceSample& sample,
    const ActiveFxRoiPassDiagnostics& pass,
    const bool primary) noexcept
{
    if (!primary
        || !sample.roiRequested
        || pass.actualPath != ActiveFxRoiActualPath::Disabled)
    {
        return runtimePath(pass.actualPath);
    }
    switch (sample.roiActiveStatus)
    {
    case bafx::core::ActiveFxRoiStatus::NoVisualPlan:
        return bafx::windows::ActiveFxRoiRuntimePath::Idle;
    case bafx::core::ActiveFxRoiStatus::Context1Unavailable:
        return bafx::windows::ActiveFxRoiRuntimePath::Unavailable;
    case bafx::core::ActiveFxRoiStatus::BloomDisabled:
    case bafx::core::ActiveFxRoiStatus::CoreMode:
    case bafx::core::ActiveFxRoiStatus::BackgroundDifferentialBloom:
    case bafx::core::ActiveFxRoiStatus::TouchesBoundary:
    case bafx::core::ActiveFxRoiStatus::AreaTooLarge:
    case bafx::core::ActiveFxRoiStatus::BenefitTooSmall:
    case bafx::core::ActiveFxRoiStatus::RendererFallback:
        return bafx::windows::ActiveFxRoiRuntimePath::FullScreen;
    case bafx::core::ActiveFxRoiStatus::Disabled:
        return bafx::windows::ActiveFxRoiRuntimePath::Disabled;
    case bafx::core::ActiveFxRoiStatus::AppliedPrefilter:
    case bafx::core::ActiveFxRoiStatus::AppliedPyramid:
    case bafx::core::ActiveFxRoiStatus::SharedTargetFullWrite:
        return runtimePath(pass.actualPath);
    }
    return bafx::windows::ActiveFxRoiRuntimePath::Unavailable;
}

[[nodiscard]] RECT runtimeRect(const bafx::core::RectI rect) noexcept
{
    return RECT{rect.left, rect.top, rect.right, rect.bottom};
}

void accumulateStage(
    bafx::windows::ActiveFxRoiStageRuntimeSummary& destination,
    bafx::windows::ActiveFxRoiPathRuntimeSummary& path,
    const ActiveFxRoiStagePixelDiagnostics& source) noexcept
{
    saturatingAdd(destination.fullPixels, source.fullPixels);
    saturatingAdd(destination.candidatePixels, source.candidatePixels);
    saturatingAdd(destination.drawnPixels, source.drawnPixels);
    saturatingAdd(destination.clearedPixels, source.clearedPixels);
    saturatingAdd(path.fullPixels, source.fullPixels);
    saturatingAdd(path.candidatePixels, source.candidatePixels);
    saturatingAdd(path.drawnPixels, source.drawnPixels);
    saturatingAdd(path.clearedPixels, source.clearedPixels);
}

void populateLatestPath(
    bafx::windows::ActiveFxRoiPathRuntimeSummary& destination,
    const FramePerformanceSample& sample,
    const ActiveFxRoiPassDiagnostics& pass,
    const bool primary) noexcept
{
    destination.requested = normalizedRequested(sample, pass, primary);
    destination.executed = pass.executed;
    destination.eligible = pass.eligible;
    destination.warmup = pass.warmup;
    destination.actualPath = normalizedPath(sample, pass, primary);
    destination.decisionReason = normalizedReason(sample, pass, primary);
    destination.guardX = sample.roiPlanAvailable ? sample.roiGuardX : 0U;
    destination.guardY = sample.roiPlanAvailable ? sample.roiGuardY : 0U;
    destination.phase = sample.roiPlanAvailable ? sample.roiPhasePeriod : 0U;
    if (sample.roiDirtyRectAvailable)
    {
        destination.dirtyRect = runtimeRect(sample.roiDirtyRect);
    }
    if (sample.roiPlanAvailable)
    {
        destination.alignedRect = runtimeRect(sample.roiAlignedWork);
    }
}

void accumulatePath(
    bafx::windows::ActiveFxRoiPathRuntimeSummary& destination,
    const FramePerformanceSample& sample,
    const ActiveFxRoiPassDiagnostics& pass,
    const bool primary) noexcept
{
    saturatingAdd(destination.observedFrames, 1U);
    saturatingAdd(
        destination.requestedFrames,
        normalizedRequested(sample, pass, primary) ? 1U : 0U);
    saturatingAdd(destination.eligibleFrames, pass.eligible ? 1U : 0U);
    const bafx::windows::ActiveFxRoiRuntimePath actualPath =
        normalizedPath(sample, pass, primary);
    const bool applied = pass.executed
        && (actualPath == bafx::windows::ActiveFxRoiRuntimePath::RoiWarmup
            || actualPath
                == bafx::windows::ActiveFxRoiRuntimePath::RoiPrefilter
            || actualPath
                == bafx::windows::ActiveFxRoiRuntimePath::RoiPyramid);
    saturatingAdd(destination.appliedFrames, applied ? 1U : 0U);
    saturatingAdd(destination.warmupFrames, pass.warmup ? 1U : 0U);
    const bool fallback = normalizedRequested(sample, pass, primary)
        && (actualPath == bafx::windows::ActiveFxRoiRuntimePath::FullScreen
            || actualPath
                == bafx::windows::ActiveFxRoiRuntimePath::Unavailable);
    saturatingAdd(destination.fallbackFrames, fallback ? 1U : 0U);
    const ActiveFxRoiStagesDiagnostics stages = pass.effectiveStages();
    accumulateStage(destination.stages.prefilter, destination, stages.prefilter);
    accumulateStage(
        destination.stages.downsample,
        destination,
        stages.downsample);
    accumulateStage(destination.stages.upsample, destination, stages.upsample);
    accumulateStage(destination.stages.resolve, destination, stages.resolve);
    const bafx::windows::ActiveFxRoiRuntimeReason reason =
        normalizedReason(sample, pass, primary);
    const std::size_t reasonIndex = static_cast<std::size_t>(reason);
    if (reasonIndex < destination.reasonCounts.size())
    {
        saturatingAdd(destination.reasonCounts[reasonIndex], 1U);
    }
}

struct ActiveFxRoiGpuMetrics final
{
    explicit ActiveFxRoiGpuMetrics(const std::size_t capacity)
        : prefilter(capacity),
          pyramid(capacity),
          finalComposite(capacity)
    {
    }

    BoundedMetric prefilter;
    BoundedMetric pyramid;
    BoundedMetric finalComposite;
};

void accumulateGpu(
    ActiveFxRoiGpuMetrics& destination,
    const GpuFxPathPerformanceSample& sample) noexcept
{
    if (sample.prefilterTimingValid)
    {
        destination.prefilter.add(sample.prefilterMicroseconds);
    }
    if (sample.pyramidTimingValid)
    {
        destination.pyramid.add(sample.pyramidMicroseconds);
    }
    if (sample.finalCompositeTimingValid)
    {
        destination.finalComposite.add(sample.finalCompositeMicroseconds);
    }
}

[[nodiscard]] bafx::windows::ActiveFxRoiGpuPercentiles gpuPercentiles(
    const BoundedMetric& metric)
{
    const MetricSummary summary = metric.summarize();
    if (summary.sampleCount == 0U)
    {
        return {};
    }
    return bafx::windows::ActiveFxRoiGpuPercentiles{
        static_cast<double>(summary.p50),
        static_cast<double>(summary.p95)};
}

void populateGpuSummary(
    bafx::windows::ActiveFxRoiGpuRuntimeSummary& destination,
    const ActiveFxRoiGpuMetrics& metrics)
{
    destination.prefilter = gpuPercentiles(metrics.prefilter);
    destination.pyramid = gpuPercentiles(metrics.pyramid);
    destination.finalComposite = gpuPercentiles(metrics.finalComposite);
}

template <typename Operation>
[[nodiscard]] auto runSecondaryDisplayMutation(
    DisplaySession& session,
    Operation&& operation)
{
    try
    {
        return std::forward<Operation>(operation)();
    }
    catch (const DisplayOutputRollbackError&)
    {
        // A failed rollback no longer owns a trustworthy HWND/D3D domain.
        // Isolate it before any caller can resume frame pacing on the surface.
        session.markRenderFaulted();
        throw;
    }
}

}

void DisplaySessionRoiTelemetry::add(
    const FramePerformanceSample& sample,
    const std::uint64_t frameId,
    const bafx::core::MonotonicTime observedAt) noexcept
{
    try
    {
        entries.push_back(DisplaySessionRoiTelemetryEntry{
            observedAt,
            frameId,
            sample});
        const bafx::core::MonotonicTime cutoff =
            observedAt - activeFxRoiSampleWindow;
        while (entries.size() > 1U && entries.front().observedAt < cutoff)
        {
            entries.pop_front();
        }
    }
    catch (...)
    {
        // Telemetry is observational. Allocation pressure must not turn an
        // otherwise valid presentation into a render or device fault.
    }
}

bafx::windows::ActiveFxRoiRuntimeSummary
DisplaySessionRoiTelemetry::summarize(
    const bool enabled,
    const bafx::core::MonotonicTime observedAt) const
{
    bafx::windows::ActiveFxRoiRuntimeSummary summary{};
    summary.enabled = enabled;
    summary.sampleWindowMs = activeFxRoiSampleWindowMilliseconds;
    if (entries.empty())
    {
        // A never-observed session must be stale immediately; zero would look
        // like a fresh measurement to the Control Center.
        summary.sampleAgeMs = (std::numeric_limits<std::uint32_t>::max)();
        return summary;
    }

    const DisplaySessionRoiTelemetryEntry& latest = entries.back();
    summary.lastFrameId = latest.frameId;
    const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(
        observedAt - latest.observedAt).count();
    summary.sampleAgeMs = age <= 0
        ? 0U
        : static_cast<std::uint32_t>((std::min)(
            static_cast<std::uint64_t>(age),
            static_cast<std::uint64_t>(
                (std::numeric_limits<std::uint32_t>::max)())));

    populateLatestPath(
        summary.primary,
        latest.sample,
        latest.sample.roiPrimary.diagnostics,
        true);
    populateLatestPath(
        summary.recordingRebuild,
        latest.sample,
        latest.sample.roiRecordingRebuild.diagnostics,
        false);

    const std::size_t metricCapacity = (std::max)(
        std::size_t{1U},
        entries.size());
    ActiveFxRoiGpuMetrics primaryGpu(metricCapacity);
    ActiveFxRoiGpuMetrics recordingGpu(metricCapacity);
    const bafx::core::MonotonicTime cutoff =
        observedAt - activeFxRoiSampleWindow;
    for (const DisplaySessionRoiTelemetryEntry& entry : entries)
    {
        if (entry.observedAt < cutoff)
        {
            continue;
        }
        accumulatePath(
            summary.primary,
            entry.sample,
            entry.sample.roiPrimary.diagnostics,
            true);
        accumulatePath(
            summary.recordingRebuild,
            entry.sample,
            entry.sample.roiRecordingRebuild.diagnostics,
            false);
        accumulateGpu(primaryGpu, entry.sample.gpuPrimary);
        accumulateGpu(recordingGpu, entry.sample.gpuRecordingRebuild);
    }
    populateGpuSummary(summary.primary.gpu, primaryGpu);
    populateGpuSummary(summary.recordingRebuild.gpu, recordingGpu);
    return summary;
}

DisplaySession::DisplaySession(DisplaySessionOptions options)
    : diagnosticInstanceId_([]
      {
          // HWND values can be reused between diagnostic samples after hotplug.
          static std::atomic<std::uint64_t> nextId{1U};
          return nextId.fetch_add(1U, std::memory_order_relaxed);
      }()),
      borderlessAccessAuthority_(options.borderlessAccessAuthority),
      target_(std::move(options.target)),
      window_(
          options.instance,
          target_.bounds,
          options.title,
          bafx::windows::OverlayWindowOptions::renderSurface()),
      effectsEnabled_(options.runtimePolicy.effectsEnabled),
      automaticSuppressed_(options.runtimePolicy.automaticSuppressed),
      requestedOutputPreference_(options.runtimePolicy.outputPreference),
      framePacing_(options.runtimePolicy.framePacing),
      colorObservation_(bafx::windows::queryDisplayColorCapabilities(
          target_.monitor)),
      colorCapabilities_(completeColorSnapshot(colorObservation_)),
      renderer_(
          window_.handle(),
          window_.size(),
          options.bloomSettings,
          options.backgroundStopObserver,
          requestedAdapter(target_),
          resolveDisplayOutputPolicy(
              requestedOutputPreference_,
              colorCapabilities_)),
      simulation_(options.simulationSeed),
      minimumFramePeriod_(options.runtimePolicy.minimumFramePeriod),
      roiTelemetry_(std::make_unique<DisplaySessionRoiTelemetry>())
{
    renderer_.setThemeColor(options.themeColor);
    renderer_.setActiveFxRoiEnabled(
        options.runtimePolicy.activeFxRoiEnabled);
    colorQueryGeneration_ = 1U;
    colorSnapshotStatus_ = colorCapabilities_.has_value()
        ? DisplaySessionColorRefreshStatus::Refreshed
        : DisplaySessionColorRefreshStatus::Unavailable;
    simulation_.setEffectsMode(
        options.runtimePolicy.effectsMode,
        bafx::fx::SimulationTime{});
    if (borderlessAccessAuthority_ == nullptr)
    {
        throw std::invalid_argument(
            "Display session requires the process access authority");
    }
    if (!colorCapabilities_.has_value()
        || !referenceWhiteCurrent(*colorCapabilities_))
    {
        // Startup can race a display-mode transition. A partial DisplayConfig
        // snapshot is diagnostic evidence, not a stable output decision.
        colorRefreshRetriesRemaining_ = maximumColorRefreshRetries;
    }
    static_cast<void>(colorMonitor_.start(target_.monitor, options.wakeWindow));
}

DisplaySession::~DisplaySession()
{
    shutdownSecondaryBackgroundCapture();
}

const DisplayTarget& DisplaySession::target() const noexcept
{
    return target_;
}

const DisplayTarget& DisplaySession::reconciliationTarget() const noexcept
{
    if (secondaryBackgroundCapture_ != nullptr)
    {
        const DisplaySessionBackgroundCaptureState& state =
            *secondaryBackgroundCapture_;
        const bool transactionOwnsTarget = state.execution.transactionActive
            || state.transition.transitioning();
        if (transactionOwnsTarget && state.pendingTarget.has_value())
        {
            return *state.pendingTarget;
        }
    }
    return target_;
}

bool DisplaySession::retargetPendingFor(
    const DisplayTarget& target) const noexcept
{
    if (secondaryBackgroundCapture_ == nullptr)
    {
        return false;
    }

    const DisplaySessionBackgroundCaptureState& state =
        *secondaryBackgroundCapture_;
    const bool transactionOwnsTarget = state.execution.transactionActive
        || state.transition.transitioning();
    if (!transactionOwnsTarget || !state.pendingTarget.has_value())
    {
        return false;
    }

    const DisplayTarget& pending = *state.pendingTarget;
    const bool sourceIdentityCompatible =
        sameDisplaySourceIdentity(pending, target)
        || (displaySourceIdentityResolutionImproved(pending, target)
            && resourceDomainReadyForTarget(target));
    return sameDisplayTarget(pending, target)
        && sourceIdentityCompatible;
}

bool DisplaySession::updatePendingTargetMetadata(
    DisplayTarget target) noexcept
{
    if (!retargetPendingFor(target))
    {
        return false;
    }

    DisplaySessionBackgroundCaptureState& state =
        *secondaryBackgroundCapture_;
    const bool colorEvidenceImproved =
        displayColorCapabilityEvidenceImproved(*state.pendingTarget, target);
    state.pendingTarget = std::move(target);
    if (colorEvidenceImproved)
    {
        // A permission transaction may outlive the partial DisplayConfig
        // snapshot that created it. Refresh only the pending monitor's sample;
        // the active output contract remains owned by target_.
        const std::optional<bafx::windows::DisplayColorCapabilities> refreshed =
            bafx::windows::queryDisplayColorCapabilities(
                state.pendingTarget->monitor);
        if (refreshed.has_value()
            && bafx::windows::displayColorStateComplete(*refreshed))
        {
            state.pendingTargetColorCapabilities = refreshed;
            state.pendingTargetOutputPolicy = resolveDisplayOutputPolicy(
                requestedOutputPreference_,
                state.pendingTargetColorCapabilities);
        }
    }
    if (state.execution.transactionActive)
    {
        // RequestBorderlessAccess is the only asynchronous action. Updating
        // this snapshot before it completes lets StartSensor consume the
        // latest DRR cadence without restarting the permission request.
        state.execution.targetIntent.target = *state.pendingTarget;
        if (colorEvidenceImproved)
        {
            state.execution.targetIntent.outputPolicy =
                state.pendingTargetOutputPolicy;
            state.execution.targetIntent.outputColorCapabilities =
                state.pendingTargetColorCapabilities;
        }
    }
    return true;
}

bafx::windows::OverlayWindow& DisplaySession::window() noexcept
{
    return window_;
}

const bafx::windows::OverlayWindow& DisplaySession::window() const noexcept
{
    return window_;
}

bafx::windows::CompositionRenderer& DisplaySession::renderer() noexcept
{
    return renderer_;
}

const bafx::windows::CompositionRenderer& DisplaySession::renderer() const noexcept
{
    return renderer_;
}

bafx::fx::SimulationRuntime& DisplaySession::simulation() noexcept
{
    return simulation_;
}

const bafx::fx::SimulationRuntime& DisplaySession::simulation() const noexcept
{
    return simulation_;
}

bafx::fx::SimulationTimeline& DisplaySession::timeline() noexcept
{
    return timeline_;
}

bafx::windows::DisplayColorMonitor& DisplaySession::colorMonitor() noexcept
{
    return colorMonitor_;
}

const std::optional<bafx::windows::DisplayColorCapabilities>&
DisplaySession::colorCapabilities() const noexcept
{
    return colorCapabilities_;
}

bafx::windows::CompositionOutputPreference
DisplaySession::requestedOutputPreference() const noexcept
{
    return requestedOutputPreference_;
}

bool DisplaySession::effectsEnabled() const noexcept
{
    return effectsEnabled_;
}

bafx::config::FramePacing DisplaySession::framePacing() const noexcept
{
    return framePacing_;
}

bafx::core::MonotonicTime DisplaySession::minimumFramePeriod() const noexcept
{
    return minimumFramePeriod_;
}

DisplaySessionPolicyChange DisplaySession::applyRuntimePolicy(
    const DisplaySessionRuntimePolicy policy) noexcept
{
    setAutomaticSuppressed(policy.automaticSuppressed);
    const DisplaySessionPolicyChange change{
        effectsEnabled_ != policy.effectsEnabled,
        requestedOutputPreference_ != policy.outputPreference,
        framePacing_ != policy.framePacing
            || minimumFramePeriod_ != policy.minimumFramePeriod,
        simulation_.effectsMode() != policy.effectsMode,
        renderer_.activeFxRoiEnabled() != policy.activeFxRoiEnabled};

    effectsEnabled_ = policy.effectsEnabled;
    framePacing_ = policy.framePacing;
    minimumFramePeriod_ = policy.minimumFramePeriod;
    if (change.effectsModeChanged)
    {
        simulation_.setEffectsMode(
            policy.effectsMode,
            bafx::fx::SimulationTime{});
        lastPresentedDrawableContent_ = false;
    }
    if (change.activeFxRoiChanged)
    {
        renderer_.setActiveFxRoiEnabled(policy.activeFxRoiEnabled);
    }
    if (change.framePacingChanged || change.effectsEnabledChanged)
    {
        // A deadline belongs to one cadence contract. Reusing it after a rate
        // change can delay the first frame or cause a catch-up presentation.
        resetFramePacing();
    }
    setRequestedOutputPreference(policy.outputPreference);

    if (!effectsEnabled_)
    {
        if (change.effectsEnabledChanged)
        {
            // Disabled sessions stay allocated for fast hot-plug and HDR
            // recovery, but authored state must never reappear on re-enable.
            simulation_.discardActiveEffects();
            lastPresentedDrawableContent_ = false;
        }
        window_.hide();
    }
    else if (change.effectsEnabledChanged || change.outputPreferenceChanged)
    {
        show();
    }
    return change;
}

void DisplaySession::setRequestedOutputPreference(
    const bafx::windows::CompositionOutputPreference preference) noexcept
{
    requestedOutputPreference_ = preference;
    if (secondaryBackgroundCapture_ == nullptr)
    {
        return;
    }

    const bafx::windows::CompositionOutputPolicy effectivePolicy =
        resolveDisplayOutputPolicy(preference, colorCapabilities_);
    if (renderer_.outputPolicy() == effectivePolicy
        && bafx::windows::compositionOutputSatisfiesPolicy(
            renderer_.outputState(),
            effectivePolicy))
    {
        // A newer user policy can already match the applied transport while
        // an older failed renegotiation is waiting for its retry deadline.
        // Withdraw that stale request before it can restore the old policy.
        secondaryBackgroundCapture_->pendingOutputRenegotiation.reset();
    }
}

const bafx::windows::DisplayColorMonitorResult&
DisplaySession::colorMonitorResult() const noexcept
{
    // The monitor can recover its WinRT subscription after construction.
    // Return its live result so support diagnostics do not retain a stale
    // startup failure after that retry succeeds.
    return colorMonitor_.result();
}

bool DisplaySession::renderFaulted() const noexcept
{
    return renderFaulted_ || outputContractFaulted_;
}

bool DisplaySession::outputContractFaulted() const noexcept
{
    return outputContractFaulted_;
}

bool DisplaySession::outputContractRecoveryActionable() const noexcept
{
    if (!outputContractFaulted_ || secondaryBackgroundCapture_ == nullptr)
    {
        return false;
    }

    const bafx::windows::CompositionOutputPolicy effectivePolicy =
        resolveDisplayOutputPolicy(
            requestedOutputPreference_,
            colorCapabilities_);
    return secondaryBackgroundCapture_->pendingOutputRenegotiation.has_value()
        || (renderer_.outputPolicy() == effectivePolicy
            && bafx::windows::compositionOutputSatisfiesPolicy(
                renderer_.outputState(),
                effectivePolicy));
}

bool DisplaySession::lastPresentedDrawableContent() const noexcept
{
    return lastPresentedDrawableContent_;
}

std::uint64_t DisplaySession::presentedFrameCount() const noexcept
{
    return presentedFrameCount_;
}

std::uint64_t DisplaySession::diagnosticInstanceId() const noexcept
{
    return diagnosticInstanceId_;
}

bafx::core::MonotonicTime DisplaySession::lastPresentedAt() const noexcept
{
    return lastPresentedAt_;
}

bool DisplaySession::resourceDomainReadyForTarget(
    const DisplayTarget& target) const noexcept
{
    const bafx::windows::GraphicsDeviceInfo& device = renderer_.deviceInfo();
    if (displayTargetResourceAdapterMatches(
            target,
            device.adapterLuid,
            device.driverType == bafx::windows::GraphicsDriverType::Hardware))
    {
        return true;
    }
    if (device.driverType != bafx::windows::GraphicsDriverType::Warp
        || !target.sourceAdapterResolved
        || !device.requestedAdapterLuid.has_value()
        || device.requestedAdapterLuid->HighPart
            != target.sourceAdapterLuid.HighPart
        || device.requestedAdapterLuid->LowPart
            != target.sourceAdapterLuid.LowPart)
    {
        return false;
    }

    // A found adapter that rejected D3D creation is terminal for this resource
    // domain. A previously absent adapter is retried only after DXGI can see it,
    // so DRR or DPI metadata churn cannot recreate WARP once per poll.
    return device.requestedAdapterFound
        || !renderer_.requestedAdapterPresent();
}

bool DisplaySession::framePacingDue(
    const bafx::core::MonotonicTime now) const noexcept
{
    return !nextFramePacingDeadline_.has_value()
        || now >= *nextFramePacingDeadline_;
}

std::optional<bafx::core::MonotonicTime>
DisplaySession::nextFramePacingDeadline() const noexcept
{
    return nextFramePacingDeadline_;
}

void DisplaySession::acceptAppliedTarget(
    DisplayTarget target,
    const HWND wakeWindow) noexcept
{
    const bool sourceIdentityResolution =
        sameDisplayTarget(target_, target)
        && displaySourceIdentityResolutionImproved(target_, target);
    const bool sourceChanged = target_.monitor != target.monitor
        || (!sameDisplaySourceIdentity(target_, target)
            && !sourceIdentityResolution);
    target_ = std::move(target);
    colorCapabilityObservationPending_ = false;
    if (sourceChanged)
    {
        // Capabilities describe one physical output. Never use a coherent
        // snapshot from the previous source as evidence for the new target.
        colorCapabilities_.reset();
        colorObservation_.reset();
        colorRefreshRetriesRemaining_ = maximumColorRefreshRetries;
        colorSnapshotStatus_ = DisplaySessionColorRefreshStatus::Unavailable;
    }
    if (secondaryBackgroundCapture_ != nullptr)
    {
        // A topology transaction creates a new output contract. A size sample
        // from the preceding target cannot decide the new WGC session's fate.
        secondaryBackgroundCapture_->captureSizeTracker.reset();
    }
    static_cast<void>(colorMonitor_.start(target_.monitor, wakeWindow));
}

bafx::windows::BackgroundCadenceRefreshResult
DisplaySession::updateTargetMetadata(DisplayTarget target) noexcept
{
    colorCapabilityObservationPending_ =
        colorCapabilityObservationPending_
        || displayColorCapabilityEvidenceImproved(target_, target);
    target_ = std::move(target);
    // DPI and refresh-rate changes preserve the physical resource domain.
    // Refresh only the sample-age policy so a mixed-refresh desktop does not
    // inherit the previous cadence or pay for a WGC session restart.
    // Consume the same stabilized snapshot that updated target_. A second
    // DisplayConfig query could transiently fail and leave producer cadence
    // inconsistent with the metadata that triggered this update.
    return renderer_.refreshBackgroundCadence(
        target_.monitor,
        target_.captureRefreshRate);
}

DisplaySessionRetargetResult DisplaySession::retargetFxOnly(
    DisplayTarget target,
    const HWND wakeWindow)
{
    try
    {
        const std::optional<bafx::windows::DisplayColorCapabilities>
            targetColorObservation =
                bafx::windows::queryDisplayColorCapabilities(target.monitor);
        std::optional<bafx::windows::DisplayColorCapabilities>
            targetColorCapabilities =
                completeColorSnapshot(targetColorObservation);
        bool retainedLastKnownColor = false;
        if (!targetColorCapabilities.has_value()
            && sameDisplaySourceIdentity(target_, target)
            && colorCapabilities_.has_value())
        {
            targetColorCapabilities = colorCapabilities_;
            retainedLastKnownColor = true;
        }
        const bafx::windows::CompositionOutputPolicy targetPolicy =
            resolveDisplayOutputPolicy(
                requestedOutputPreference_,
                targetColorCapabilities);
        const DisplayOutputRetargetResult output = retargetDisplayOutput(
            window_,
            renderer_,
            DisplayOutputRetargetIntent{
                target.bounds,
                requestedAdapter(target),
                displayTargetSize(target),
                targetPolicy});
        lastPresentedDrawableContent_ = false;
        resetFramePacing();
        acceptAppliedTarget(std::move(target), wakeWindow);
        colorObservation_ = targetColorObservation;
        ++colorQueryGeneration_;
        if (targetColorCapabilities.has_value())
        {
            const bool currentWhite = referenceWhiteCurrent(
                *targetColorCapabilities);
            std::optional<bafx::windows::DisplayColorCapabilities> accepted =
                targetColorCapabilities;
            if (!currentWhite)
            {
                static_cast<void>(retainReferenceWhite(
                    *accepted,
                    colorCapabilities_));
            }
            colorCapabilities_ = std::move(accepted);
            colorSnapshotStatus_ = retainedLastKnownColor
                ? DisplaySessionColorRefreshStatus::RetainedLastKnownSnapshot
                : DisplaySessionColorRefreshStatus::Refreshed;
            colorRefreshRetriesRemaining_ = retainedLastKnownColor
                || !currentWhite
                ? maximumColorRefreshRetries
                : 0U;
        }
        else
        {
            // A target migration may briefly expose only a partial
            // DisplayConfig path. Keep the last complete contract (or remain
            // unavailable for a new source) until the bounded retry succeeds.
            colorRefreshRetriesRemaining_ = maximumColorRefreshRetries;
            colorSnapshotStatus_ = colorCapabilities_.has_value()
                ? DisplaySessionColorRefreshStatus::RetainedLastKnownSnapshot
                : DisplaySessionColorRefreshStatus::Unavailable;
        }
        clearRenderFault();
        clearOutputContractFault();
        return DisplaySessionRetargetResult{
            output.adapter,
            output.output};
    }
    catch (const DisplayOutputRollbackError&)
    {
        // A failed rollback leaves this independent surface untrustworthy;
        // keep it out of frame pacing until topology reconciliation replaces it.
        markRenderFaulted();
        throw;
    }
}

DisplaySessionRetargetResult DisplaySession::retargetSecondary(
    DisplayTarget target,
    const HWND wakeWindow)
{
    if (secondaryBackgroundCapture_ == nullptr)
    {
        return retargetFxOnly(std::move(target), wakeWindow);
    }

    DisplaySessionBackgroundCaptureState& state =
        *secondaryBackgroundCapture_;
    if (state.execution.transactionActive)
    {
        const BackgroundCaptureExecutionStatus canceled =
            runSecondaryDisplayMutation(*this, [&]()
            {
                return cancelBackgroundCaptureTransition(
                    state.transition,
                    window_,
                    renderer_,
                    *borderlessAccessAuthority_,
                    state.execution,
                    BackgroundCaptureCancelResizePolicy::Discard,
                    "secondary-display-target",
                    state.logPath);
            });
        if (canceled != BackgroundCaptureExecutionStatus::Completed)
        {
            throw std::logic_error(
                "Secondary display retarget cancellation remained pending");
        }
        acceptPendingSecondaryTargetIfApplied(state);
        appendSecondaryBackgroundOutcome(state, renderer_);
    }

    const std::optional<bafx::windows::DisplayColorCapabilities>
        targetColorObservation =
            bafx::windows::queryDisplayColorCapabilities(target.monitor);
    const std::optional<bafx::windows::DisplayColorCapabilities>
        targetColorCapabilities =
            completeColorSnapshot(targetColorObservation);
    state.pendingTargetOutputPolicy = resolveDisplayOutputPolicy(
        requestedOutputPreference_,
        targetColorCapabilities);
    state.pendingTargetColorCapabilities = targetColorCapabilities;
    state.pendingTarget = std::move(target);
    state.captureSizeTracker.reset();
    state.pendingWakeWindow = wakeWindow;
    state.sensorWasActiveBeforeTransaction =
        renderer_.backgroundCaptureActive();
    const bafx::windows::BackgroundCaptureRequestResult requestResult =
        state.transition.beginIntent(
            state.request,
            displayTargetSize(*state.pendingTarget));
    if (requestResult ==
        bafx::windows::BackgroundCaptureRequestResult::NoChange)
    {
        acceptAppliedTarget(
            std::move(*state.pendingTarget),
            state.pendingWakeWindow);
        static_cast<void>(refreshColorCapabilities(
            state.pendingTargetColorCapabilities));
        state.pendingTarget.reset();
        state.pendingTargetOutputPolicy.reset();
        state.pendingTargetColorCapabilities.reset();
        state.pendingWakeWindow = nullptr;
        return {};
    }
    requireStartedRequest(requestResult);
    state.outcomePending = true;

    static_cast<void>(serviceSecondaryBackgroundCapture(
        bafx::core::MonotonicTime::zero()));
    return DisplaySessionRetargetResult{
        state.execution.outputAdapterRetargeted
            ? (state.execution.outputAdapterWarpFallback
                ? bafx::windows::OutputAdapterRetargetStatus::
                    RecreatedWarpFallback
                : bafx::windows::OutputAdapterRetargetStatus::
                    RecreatedHardware)
            : bafx::windows::OutputAdapterRetargetStatus::Unchanged,
        state.execution.resizedOutputSize.has_value()
            ? (state.execution.deviceRecovered
                ? bafx::windows::OutputResizeStatus::DeviceRecovered
                : bafx::windows::OutputResizeStatus::Resized)
            : bafx::windows::OutputResizeStatus::Unchanged,
        state.execution.transactionActive || state.transition.transitioning()};
}

DisplaySessionDeviceRecoveryResult DisplaySession::tryRecoverDevice() noexcept
{
    const bafx::windows::GraphicsDeviceInfo previousDeviceInfo =
        renderer_.deviceInfo();
    const bool backgroundWasActive = renderer_.backgroundCaptureActive();
    if (!renderer_.tryRecoverDevice())
    {
        return DisplaySessionDeviceRecoveryResult{
            false,
            false,
            backgroundWasActive,
            DisplaySessionBackgroundRecoveryStatus::NotRequired};
    }
    return finishDeviceRecovery(previousDeviceInfo, backgroundWasActive);
}

DisplaySessionDeviceRecoveryResult DisplaySession::setBloomSettings(
    const bafx::windows::FxBloomSettings settings)
{
    const bafx::windows::GraphicsDeviceInfo previousDeviceInfo =
        renderer_.deviceInfo();
    const bool backgroundWasActive = renderer_.backgroundCaptureActive();
    if (!renderer_.setBloomSettings(settings))
    {
        return {};
    }
    return finishDeviceRecovery(previousDeviceInfo, backgroundWasActive);
}

void DisplaySession::initializeSecondaryBackgroundCapture(
    const bafx::windows::BackgroundCaptureRequest request,
    const std::uint64_t controlGeneration,
    const std::filesystem::path& logPath,
    const bool powerUnavailable)
{
    if (secondaryBackgroundCapture_ != nullptr)
    {
        throw std::logic_error(
            "Secondary background capture is already initialized");
    }

    auto state = std::make_unique<DisplaySessionBackgroundCaptureState>();
    state->request = request;
    state->controlGeneration = controlGeneration;
    state->logPath = logPath;
    state->powerUnavailable = powerUnavailable;
    // An explicit request created while scan-out is unavailable still belongs
    // to this owner. Park it now and consume it once the display is restored.
    state->powerRecoveryEligible = powerUnavailable && request.sensorRequired;
    const bafx::windows::BackgroundCaptureRequestResult requestResult =
        powerUnavailable && request.sensorRequired
        ? state->transition.beginPowerSuspension(request)
        : state->transition.beginRequest(request);
    requireStartedRequest(requestResult);
    state->outcomePending = true;
    const bafx::windows::CompositionOutputPolicy effectivePolicy =
        resolveDisplayOutputPolicy(
            requestedOutputPreference_,
            colorCapabilities_);
    if (renderer_.outputPolicy() != effectivePolicy
        || !bafx::windows::compositionOutputSatisfiesPolicy(
            renderer_.outputState(),
            effectivePolicy))
    {
        // Startup fallback is a valid drawing surface, not proof that the
        // desired transport is permanently unavailable. Reuse the bounded
        // secondary retry owner after its capture transaction reaches idle.
        state->pendingOutputRenegotiation =
            PendingSecondaryOutputRenegotiation{
                effectivePolicy,
                "initial-output-fallback",
                target_};
    }
    secondaryBackgroundCapture_ = std::move(state);
    static_cast<void>(serviceSecondaryBackgroundCapture(
        bafx::core::MonotonicTime::zero()));
}

void DisplaySession::updateSecondaryBackgroundCaptureRequest(
    bafx::windows::BackgroundCaptureRequest request,
    const std::uint64_t controlGeneration)
{
    if (secondaryBackgroundCapture_ == nullptr)
    {
        throw std::logic_error(
            "Secondary background capture is not initialized");
    }

    DisplaySessionBackgroundCaptureState& state =
        *secondaryBackgroundCapture_;
    // Retry identity belongs to this display's recovery state machine. The
    // process-wide control snapshot only supplies the requested path/profile.
    request.retryToken = state.request.retryToken;
    if (state.request == request)
    {
        if (!state.execution.transactionActive)
        {
            state.controlGeneration = controlGeneration;
        }
        return;
    }

    if (state.execution.transactionActive)
    {
        const BackgroundCaptureExecutionStatus canceled =
            runSecondaryDisplayMutation(*this, [&]()
            {
                return cancelBackgroundCaptureTransition(
                    state.transition,
                    window_,
                    renderer_,
                    *borderlessAccessAuthority_,
                    state.execution,
                    BackgroundCaptureCancelResizePolicy::Preserve,
                    "secondary-control-generation",
                    state.logPath);
            });
        if (canceled != BackgroundCaptureExecutionStatus::Completed)
        {
            throw std::logic_error(
                "Secondary background capture cancellation remained pending");
        }
        // A preserved resize may have moved the surface before the new
        // configuration generation starts. Commit that geometry now so
        // pointer routing and monitor facts cannot remain on the old target.
        acceptPendingSecondaryTargetIfApplied(state);
        appendSecondaryBackgroundOutcome(state, renderer_);
    }

    state.request = request;
    state.controlGeneration = controlGeneration;
    state.captureSizeTracker.reset();
    if (!state.request.sensorRequired)
    {
        state.powerRecoveryEligible = false;
        state.powerRecoveryPending = false;
    }
    else if (state.powerUnavailable)
    {
        // A control-plane change is a fresh explicit request. It cannot start
        // WGC while scan-out is unavailable, so retain it for the restore edge.
        state.powerRecoveryEligible = true;
    }
    state.sensorWasActiveBeforeTransaction =
        renderer_.backgroundCaptureActive();
    const bafx::windows::BackgroundCaptureRequestResult requestResult =
        state.powerUnavailable && request.sensorRequired
        ? state.transition.beginPowerSuspension(request)
        : state.transition.beginRequest(request);
    requireStartedRequest(requestResult);
    state.outcomePending = true;
    static_cast<void>(serviceSecondaryBackgroundCapture(
        bafx::core::MonotonicTime::zero()));
}

void DisplaySession::requestSecondaryOutputRenegotiation(
    const bafx::windows::CompositionOutputPolicy policy,
    const std::string_view reason,
    std::optional<DisplayTarget> target)
{
    if (secondaryBackgroundCapture_ == nullptr)
    {
        throw std::logic_error(
            "Secondary background capture is not initialized");
    }

    const std::optional<PendingSecondaryOutputRenegotiation>& pending =
        secondaryBackgroundCapture_->pendingOutputRenegotiation;
    if (target.has_value()
        && pending.has_value()
        && !pending->target.has_value())
    {
        // A configuration request applies to whichever target commits next.
        // A monitor event from the old target must not replace that policy.
        return;
    }

    const bool sameTargetContract = pending.has_value()
        && pending->target.has_value() == target.has_value()
        && (!target.has_value()
            || (sameDisplayTarget(*pending->target, *target)
                && sameDisplaySourceIdentity(*pending->target, *target)));
    if (pending.has_value()
        && pending->policy == policy
        && sameTargetContract)
    {
        // Duplicate color notifications describe the same desired state.
        // Preserve the existing deadline and finite failure budget instead of
        // turning repeated OS events into an unbounded retry source.
        return;
    }

    // Collapse repeated target notifications to the newest contract. The
    // service owner performs the mutation after any earlier WGC transaction.
    secondaryBackgroundCapture_->pendingOutputRenegotiation =
        PendingSecondaryOutputRenegotiation{
            policy,
            std::string(reason),
            std::move(target)};
}

DisplaySessionBackgroundCaptureServiceResult
DisplaySession::serviceSecondaryBackgroundCapture(
    const bafx::core::MonotonicTime now)
{
    DisplaySessionBackgroundCaptureServiceResult result{};
    if (secondaryBackgroundCapture_ == nullptr)
    {
        return result;
    }

    DisplaySessionBackgroundCaptureState& state =
        *secondaryBackgroundCapture_;
    if (outputContractFaulted_)
    {
        const bafx::windows::CompositionOutputPolicy effectivePolicy =
            resolveDisplayOutputPolicy(
                requestedOutputPreference_,
                colorCapabilities_);
        if (renderer_.outputPolicy() == effectivePolicy
            && bafx::windows::compositionOutputSatisfiesPolicy(
                renderer_.outputState(),
                effectivePolicy))
        {
            // A newer explicit policy can accept the retained transport. Only
            // that concrete output fact may re-expose a fail-closed surface.
            clearOutputContractFault();
        }
    }
    constexpr std::size_t maximumServiceTransitions = 4U;
    for (std::size_t attempt = 0U;
         attempt < maximumServiceTransitions;
         ++attempt)
    {
        if (state.transition.transitioning())
        {
            const DisplayTargetIntent intent = state.execution.transactionActive
                ? state.execution.targetIntent
                : (state.pendingTarget.has_value()
                    ? DisplayTargetIntent{
                        *state.pendingTarget,
                        true,
                        state.pendingTargetOutputPolicy,
                        state.pendingTargetColorCapabilities}
                    : DisplayTargetIntent{target_, false});
            const std::uint64_t generation = state.execution.transactionActive
                ? state.execution.controlGeneration
                : state.controlGeneration;
            const BackgroundCaptureExecutionStatus status =
                runSecondaryDisplayMutation(*this, [&]()
                {
                    return executeBackgroundCaptureTransition(
                        state.transition,
                        window_,
                        renderer_,
                        intent,
                        generation,
                        *borderlessAccessAuthority_,
                        state.execution,
                        state.logPath);
                });
            if (status == BackgroundCaptureExecutionStatus::Pending)
            {
                result.active = renderer_.backgroundCaptureActive();
                return result;
            }

            result.renderInvalidated = true;
            acceptPendingSecondaryTargetIfApplied(state);
            if (!state.pendingSensorFailure.empty()
                && state.execution.sensorFailure.empty())
            {
                state.execution.sensorFailure = state.pendingSensorFailure;
            }
            state.pendingSensorFailure.clear();
            if (state.rendererRecoveryPending)
            {
                // Recovery can occur after an intent is queued but before its
                // first action starts. Merge that fact only after execution
                // has created its result object so it cannot be reset.
                state.execution.deviceRecovered = true;
                state.execution.deviceRecoveryAdapterChanged =
                    state.execution.deviceRecoveryAdapterChanged
                    || state.rendererRecoveryAdapterChanged;
                state.sensorWasActiveBeforeTransaction =
                    state.sensorWasActiveBeforeTransaction
                    || state.rendererRecoveryBackgroundWasActive;
                state.rendererRecoveryPending = false;
                state.rendererRecoveryAdapterChanged = false;
                state.rendererRecoveryBackgroundWasActive = false;
            }
            result.deviceRecovered = result.deviceRecovered
                || state.execution.deviceRecovered;
            if (renderer_.backgroundCaptureActive())
            {
                // Permission can remain pending while DRR metadata advances.
                // Start from the transaction snapshot, then converge once to
                // the latest committed metadata without recreating the Sensor.
                static_cast<void>(renderer_.refreshBackgroundCadence(
                    target_.monitor,
                    target_.captureRefreshRate));
            }
            appendSecondaryBackgroundOutcome(state, renderer_);
            if (state.execution.deviceRecovered)
            {
                // Resize/output actions continue through StartSensor after a
                // successful recovery. Do not replace that healthy session
                // merely because the transaction also recorded a recovery.
                const bool retryEligible =
                    !renderer_.backgroundCaptureActive()
                    && canRetryBackgroundCaptureAfterDeviceRecovery(
                        state.request.sensorRequired,
                        state.sensorWasActiveBeforeTransaction,
                        state.execution.deviceRecoveryAdapterChanged,
                        renderer_.deviceInfo().driverType,
                        renderer_.backgroundCaptureRestartAllowed());
                if (retryEligible)
                {
                    if (state.request.retryToken
                        == std::numeric_limits<std::uint64_t>::max())
                    {
                        throw std::runtime_error(
                            "Secondary WGC retry token exhausted");
                    }
                    ++state.request.retryToken;
                    state.sensorWasActiveBeforeTransaction = false;
                    requireStartedRequest(
                        state.transition.beginRequest(state.request));
                    state.outcomePending = true;
                    continue;
                }
            }
        }

        if (state.powerUnavailable)
        {
            // Pending output/color work remains queued until the display has a
            // scan-out contract again. In particular, do not interpret the
            // intentionally stopped producer as an unexpected session loss.
            result.active = renderer_.backgroundCaptureActive();
            return result;
        }

        if (state.pendingOutputRenegotiation.has_value()
            && state.pendingOutputRenegotiation->retryDeadlineNeedsAnchor
            && now > bafx::core::MonotonicTime::zero())
        {
            // Some transaction entry points use zero for immediate service.
            // Anchor the delay only after the Host supplies real QPC time.
            state.pendingOutputRenegotiation->retryNotBefore =
                now + outputRenegotiationRetryDelay;
            state.pendingOutputRenegotiation->retryDeadlineNeedsAnchor = false;
        }
        if (state.pendingOutputRenegotiation.has_value()
            && state.pendingOutputRenegotiation->retryNotBefore <= now)
        {
            PendingSecondaryOutputRenegotiation pending =
                *state.pendingOutputRenegotiation;
            state.captureSizeTracker.reset();
            result.outputRenegotiationPolicy = pending.policy;
            result.outputRenegotiationReason = pending.reason;
            const bool staleTarget = pending.target.has_value()
                && (!sameDisplayTarget(*pending.target, target_)
                    || !sameDisplaySourceIdentity(*pending.target, target_));
            if (staleTarget)
            {
                state.pendingOutputRenegotiation.reset();
                // The retarget transaction already rebuilt the output for the
                // new monitor. Never stop its fresh WGC session for an event
                // that was sampled from the previous target.
                result.outputRenegotiationDiscarded = true;
                result.outputRenegotiationTarget = pending.target;
                result.active = renderer_.backgroundCaptureActive();
                return result;
            }

            const bool backgroundCaptureWasEffective =
                bafx::windows::isActiveBackgroundCapturePath(
                    state.transition.effectivePath());
            const bool sensorWasActive = renderer_.backgroundCaptureActive();
            const bool restartRequired = state.request.sensorRequired
                && backgroundCaptureWasEffective
                && sensorWasActive;
            if (restartRequired
                && state.request.retryToken
                    == std::numeric_limits<std::uint64_t>::max())
            {
                throw std::runtime_error(
                    "Secondary WGC retry token exhausted before output renegotiation");
            }

            // Output resources and WGC textures share one device domain. Stop
            // first even when the current request is FX-only so stale callback
            // diagnostics are consumed before the swap chain is replaced.
            renderer_.disableBackgroundCapture();
            const bafx::windows::WgcBackgroundStopDiagnostics stopDiagnostics =
                appendBackgroundCaptureStopDiagnostics(
                    state.logPath,
                    renderer_,
                    "secondary-output-renegotiation");
            const bafx::windows::GraphicsDeviceInfo previousDeviceInfo =
                renderer_.deviceInfo();
            bool recoveredDuringAttempt = false;
            if (!stopDiagnostics.overallSucceeded)
            {
                result.outputRenegotiationFailure =
                    "WGC stop failed before secondary output renegotiation";
                state.pendingSensorFailure =
                    result.outputRenegotiationFailure;
            }
            else
            {
                const bool recoveryBudgetWasConsumed =
                    renderer_.deviceRecoveryBudgetConsumed();
                try
                {
                    result.outputRenegotiation =
                        renderer_.renegotiateOutput(pending.policy);
                    lastPresentedDrawableContent_ = false;
                    resetFramePacing();
                    recoveredDuringAttempt =
                        result.outputRenegotiation->deviceRecovered;
                }
                catch (const std::exception& error)
                {
                    recoveredDuringAttempt = !recoveryBudgetWasConsumed
                        && renderer_.deviceRecoveryBudgetConsumed();
                    if (recoveredDuringAttempt
                        && !renderer_.deviceRecoveryFailure().empty())
                    {
                        throw std::runtime_error(
                            "Secondary output device recovery failed: "
                            + std::string(renderer_.deviceRecoveryFailure()));
                    }
                    result.outputRenegotiationFailure = error.what();
                }
                catch (...)
                {
                    recoveredDuringAttempt = !recoveryBudgetWasConsumed
                        && renderer_.deviceRecoveryBudgetConsumed();
                    if (recoveredDuringAttempt
                        && !renderer_.deviceRecoveryFailure().empty())
                    {
                        throw std::runtime_error(
                            "Secondary output device recovery failed: "
                            + std::string(renderer_.deviceRecoveryFailure()));
                    }
                    result.outputRenegotiationFailure =
                        "unknown secondary output renegotiation failure";
                }
            }

            const bool outputPolicySatisfied =
                result.outputRenegotiation.has_value()
                && renderer_.outputPolicy() == pending.policy
                && bafx::windows::compositionOutputSatisfiesPolicy(
                    renderer_.outputState(),
                    pending.policy);
            if (outputPolicySatisfied)
            {
                state.pendingOutputRenegotiation.reset();
                clearOutputContractFault();
            }
            else if (pending.budget.retryAfterFailure())
            {
                pending.retryDeadlineNeedsAnchor =
                    now == bafx::core::MonotonicTime::zero();
                pending.retryNotBefore = pending.retryDeadlineNeedsAnchor
                    ? bafx::core::MonotonicTime::max()
                    : now + outputRenegotiationRetryDelay;
                state.pendingOutputRenegotiation = std::move(pending);
                result.outputRenegotiationRetryPending = true;
                result.outputRenegotiationRetriesRemaining =
                    state.pendingOutputRenegotiation->budget.remaining();
            }
            else
            {
                state.pendingOutputRenegotiation.reset();
                result.outputRenegotiationExhausted = true;
                const DisplayOutputExhaustionDisposition disposition =
                    resolveDisplayOutputExhaustionDisposition(
                        renderer_.outputState());
                if (disposition
                    == DisplayOutputExhaustionDisposition::FailClosed)
                {
                    // No more maintenance retries are allowed on this edge.
                    // Hide the retained DComp surface until an explicit
                    // configuration, topology or device recovery recreates it.
                    result.outputRenegotiationFailedClosed = true;
                    result.deviceRecovered = result.deviceRecovered
                        || recoveredDuringAttempt;
                    result.renderInvalidated = true;
                    markOutputContractFaulted();
                    result.active = false;
                    return result;
                }
            }

            if (recoveredDuringAttempt)
            {
                lastPresentedDrawableContent_ = false;
                resetFramePacing();
            }
            result.deviceRecovered = result.deviceRecovered
                || recoveredDuringAttempt;
            result.renderInvalidated = true;
            const bool adapterChanged =
                previousDeviceInfo.adapterLuid.LowPart
                    != renderer_.deviceInfo().adapterLuid.LowPart
                || previousDeviceInfo.adapterLuid.HighPart
                    != renderer_.deviceInfo().adapterLuid.HighPart;
            const bool restartAllowed = restartRequired
                && stopDiagnostics.overallSucceeded
                && (!recoveredDuringAttempt
                    || canRetryBackgroundCaptureAfterDeviceRecovery(
                        true,
                        sensorWasActive,
                        adapterChanged,
                        renderer_.deviceInfo().driverType,
                        renderer_.backgroundCaptureRestartAllowed()));
            if (restartAllowed)
            {
                ++state.request.retryToken;
                // This restart already rebinds the post-resume output, so a
                // queued power recovery must not immediately restart it again.
                state.powerRecoveryPending = false;
                state.sensorWasActiveBeforeTransaction = false;
                requireStartedRequest(
                    state.transition.beginRequest(state.request));
                state.outcomePending = true;
                continue;
            }
        }

        if (state.powerRecoveryPending)
        {
            const bool retryAllowed = state.request.sensorRequired
                && renderer_.deviceInfo().driverType
                    == bafx::windows::GraphicsDriverType::Hardware
                && renderer_.backgroundCaptureRestartAllowed();
            state.powerRecoveryPending = false;
            if (retryAllowed)
            {
                if (state.request.retryToken
                    == (std::numeric_limits<std::uint64_t>::max)())
                {
                    throw std::runtime_error(
                        "Secondary WGC retry token exhausted after display power recovery");
                }

                ++state.request.retryToken;
                state.sensorWasActiveBeforeTransaction =
                    renderer_.backgroundCaptureActive();
                requireStartedRequest(
                    state.transition.beginRequest(state.request));
                state.outcomePending = true;
                continue;
            }
        }

        const bool active = renderer_.backgroundCaptureActive();
        const bool expectedActive =
            bafx::windows::isActiveBackgroundCapturePath(
                state.transition.effectivePath());
        if (expectedActive && !active)
        {
            const std::string stoppedReason(
                renderer_.backgroundCaptureFailure());
            if (!state.transition.beginSessionStopped())
            {
                throw std::logic_error(
                    "Secondary stopped WGC session could not enter cleanup");
            }
            state.sensorWasActiveBeforeTransaction = false;
            state.outcomePending = true;
            if (state.pendingSensorFailure.empty())
            {
                state.pendingSensorFailure = stoppedReason;
            }
            continue;
        }

        if (active)
        {
            const std::optional<DisplayCaptureSizeMismatch> mismatch =
                state.captureSizeTracker.takeConfirmedMismatch();
            if (mismatch.has_value())
            {
                state.pendingSensorFailure =
                    formatDisplayCaptureSizeMismatch(*mismatch);
                if (!state.transition.beginCaptureSizeMismatch())
                {
                    throw std::logic_error(
                        "Secondary confirmed WGC size mismatch could not enter cleanup");
                }
                state.sensorWasActiveBeforeTransaction = true;
                state.outcomePending = true;
                continue;
            }
        }

        if (active)
        {
            if (const std::optional<bafx::windows::WindowSize> captureSize =
                    renderer_.pendingBackgroundFramePoolSize();
                captureSize.has_value())
            {
                const bafx::windows::WindowSize outputSize =
                    renderer_.outputSize();
                // WGC can publish rotation or mode dimensions before the shell
                // posts a topology message. Recreate the producer, but require
                // topology confirmation before treating a mismatch as fatal.
                static_cast<void>(state.captureSizeTracker.observeCaptureSize(
                    *captureSize,
                    outputSize));
                if (!state.transition.beginFramePoolRecreate(*captureSize))
                {
                    throw std::logic_error(
                        "Secondary WGC frame pool resize was rejected");
                }
                state.sensorWasActiveBeforeTransaction = true;
                state.outcomePending = true;
                continue;
            }

            if (state.transition.effectivePath()
                    == bafx::windows::EffectiveBackgroundCapturePath::
                        BackgroundAware
                && state.exclusionHealthPoller.shouldQuery(true, now))
            {
                const bafx::windows::CaptureExclusionQueryStatus affinity =
                    window_.queryCaptureExcluded(true);
                if (!affinity.confirmed())
                {
                    appendCaptureExclusionHealthFailure(
                        state.logPath,
                        state.controlGeneration,
                        false,
                        affinity);
                    if (!state.transition.beginCaptureExclusionLost())
                    {
                        throw std::logic_error(
                            "Secondary capture exclusion loss was rejected");
                    }
                    state.sensorWasActiveBeforeTransaction = true;
                    state.outcomePending = true;
                    continue;
                }
            }
        }

        result.active = active;
        return result;
    }

    throw std::logic_error(
        "Secondary background capture service exceeded its transition budget");
}

DisplaySessionBackgroundCaptureServiceResult
DisplaySession::handleSecondaryBorderlessAccessLost(
    const bafx::core::MonotonicTime now)
{
    DisplaySessionBackgroundCaptureServiceResult result{};
    if (secondaryBackgroundCapture_ == nullptr)
    {
        return result;
    }

    DisplaySessionBackgroundCaptureState& state =
        *secondaryBackgroundCapture_;
    if (!state.request.sensorRequired || state.request.allowSystemBorder)
    {
        result.active = renderer_.backgroundCaptureActive();
        return result;
    }

    if (state.execution.transactionActive)
    {
        const BackgroundCaptureExecutionStatus canceled =
            runSecondaryDisplayMutation(*this, [&]()
            {
                return cancelBackgroundCaptureTransition(
                    state.transition,
                    window_,
                    renderer_,
                    *borderlessAccessAuthority_,
                    state.execution,
                    BackgroundCaptureCancelResizePolicy::Preserve,
                    "secondary-borderless-access-lost",
                    state.logPath);
            });
        if (canceled != BackgroundCaptureExecutionStatus::Completed)
        {
            throw std::logic_error(
                "Secondary borderless access cancellation remained pending");
        }
        acceptPendingSecondaryTargetIfApplied(state);
        appendSecondaryBackgroundOutcome(state, renderer_);
        result.renderInvalidated = true;
    }
    else if (state.transition.transitioning())
    {
        throw std::logic_error(
            "Secondary borderless access loss found an unowned transition");
    }

    if (!bafx::windows::isActiveBackgroundCapturePath(
            state.transition.effectivePath())
        || !renderer_.backgroundCaptureActive())
    {
        result.active = renderer_.backgroundCaptureActive();
        return result;
    }

    state.sensorWasActiveBeforeTransaction = true;
    state.pendingSensorFailure =
        "Borderless capture access was revoked while WGC was active";
    if (!state.transition.beginBorderlessAccessLost())
    {
        throw std::logic_error(
            "Secondary borderless access loss could not enter cleanup");
    }
    state.outcomePending = true;
    DisplaySessionBackgroundCaptureServiceResult cleanup =
        serviceSecondaryBackgroundCapture(now);
    cleanup.renderInvalidated =
        cleanup.renderInvalidated || result.renderInvalidated;
    return cleanup;
}

bool DisplaySession::retrySecondaryBorderlessAccess(
    const std::uint64_t controlGeneration)
{
    if (secondaryBackgroundCapture_ == nullptr)
    {
        return false;
    }

    DisplaySessionBackgroundCaptureState& state =
        *secondaryBackgroundCapture_;
    if (state.powerUnavailable
        || !state.request.sensorRequired
        || state.request.allowSystemBorder
        || state.execution.transactionActive
        || state.transition.transitioning()
        || renderer_.deviceInfo().driverType
            != bafx::windows::GraphicsDriverType::Hardware
        || !renderer_.backgroundCaptureRestartAllowed())
    {
        return false;
    }
    if (bafx::windows::isActiveBackgroundCapturePath(
            state.transition.effectivePath())
        && renderer_.backgroundCaptureActive())
    {
        return false;
    }
    if (state.request.retryToken
        == (std::numeric_limits<std::uint64_t>::max)())
    {
        throw std::runtime_error(
            "Secondary borderless access retry token exhausted");
    }

    // AccessChanged is the explicit recovery boundary. Advance this display's
    // local token once so ordinary render iterations cannot reopen WGC.
    ++state.request.retryToken;
    state.controlGeneration = controlGeneration;
    state.sensorWasActiveBeforeTransaction = false;
    requireStartedRequest(state.transition.beginRequest(state.request));
    state.outcomePending = true;
    return true;
}

bool DisplaySession::requestSecondaryPowerRecovery(
    const std::uint64_t controlGeneration) noexcept
{
    if (secondaryBackgroundCapture_ == nullptr)
    {
        return false;
    }

    DisplaySessionBackgroundCaptureState& state =
        *secondaryBackgroundCapture_;
    const bool eligible = state.powerRecoveryEligible;
    // A restore edge consumes the preceding unavailable edge exactly once,
    // even when policy or hardware now blocks the actual restart.
    state.powerUnavailable = false;
    state.powerRecoveryEligible = false;
    if (!eligible
        || !state.request.sensorRequired
        || state.powerRecoveryPending)
    {
        return false;
    }

    // The display-power edge is the external state change that authorizes one
    // retry. The service owner consumes it after any older output transaction.
    state.controlGeneration = controlGeneration;
    state.powerRecoveryPending = true;
    return true;
}

DisplaySessionBackgroundCaptureServiceResult
DisplaySession::suspendSecondaryBackgroundCaptureForPower(
    const bafx::core::MonotonicTime now)
{
    DisplaySessionBackgroundCaptureServiceResult result{};
    if (secondaryBackgroundCapture_ == nullptr)
    {
        return result;
    }

    DisplaySessionBackgroundCaptureState& state =
        *secondaryBackgroundCapture_;
    state.powerUnavailable = true;
    state.captureSizeTracker.reset();
    state.powerRecoveryPending = false;
    // WGC may report its stop before the power message reaches this owner. The
    // committed effective path is the durable evidence; an older terminal
    // FX-only failure remains ineligible for an implicit restart.
    state.powerRecoveryEligible = state.powerRecoveryEligible
        || (state.request.sensorRequired
            && bafx::windows::isActiveBackgroundCapturePath(
                state.transition.effectivePath()));
    if (state.execution.transactionActive)
    {
        const BackgroundCaptureExecutionStatus canceled =
            runSecondaryDisplayMutation(*this, [&]()
            {
                return cancelBackgroundCaptureTransition(
                    state.transition,
                    window_,
                    renderer_,
                    *borderlessAccessAuthority_,
                    state.execution,
                    BackgroundCaptureCancelResizePolicy::Preserve,
                    "secondary-display-power-unavailable",
                    state.logPath);
            });
        if (canceled != BackgroundCaptureExecutionStatus::Completed)
        {
            throw std::logic_error(
                "Secondary display-power cancellation remained pending");
        }
        acceptPendingSecondaryTargetIfApplied(state);
        appendSecondaryBackgroundOutcome(state, renderer_);
        result.renderInvalidated = true;
    }
    else if (state.transition.transitioning())
    {
        throw std::logic_error(
            "Secondary display-power suspension found an unowned transition");
    }

    if (!state.request.sensorRequired)
    {
        result.active = renderer_.backgroundCaptureActive();
        return result;
    }

    const bafx::windows::BackgroundCaptureRequestResult requestResult =
        state.transition.beginPowerSuspension(state.request);
    if (requestResult
        == bafx::windows::BackgroundCaptureRequestResult::NoChange)
    {
        result.active = renderer_.backgroundCaptureActive();
        return result;
    }
    requireStartedRequest(requestResult);
    state.sensorWasActiveBeforeTransaction = false;
    state.outcomePending = true;
    DisplaySessionBackgroundCaptureServiceResult suspended =
        serviceSecondaryBackgroundCapture(now);
    suspended.renderInvalidated =
        suspended.renderInvalidated || result.renderInvalidated;
    return suspended;
}

bool DisplaySession::secondaryBackgroundCaptureInitialized() const noexcept
{
    return secondaryBackgroundCapture_ != nullptr;
}

bool DisplaySession::secondaryBackgroundCaptureActive() const noexcept
{
    return secondaryBackgroundCapture_ != nullptr
        && renderer_.backgroundCaptureActive();
}

HANDLE DisplaySession::secondaryBackgroundFrameAvailableObject() const noexcept
{
    return secondaryBackgroundCapture_ != nullptr
        ? renderer_.backgroundFrameAvailableObject()
        : nullptr;
}

bool DisplaySession::takeTopologyRefreshRequest() noexcept
{
    return secondaryBackgroundCapture_ != nullptr
        && secondaryBackgroundCapture_->captureSizeTracker
            .takeTopologyRefreshRequest();
}

void DisplaySession::observeSecondaryCaptureTopology(
    const DisplayTargetSnapshot& topology) noexcept
{
    if (secondaryBackgroundCapture_ == nullptr
        || topology.status != bafx::windows::DisplayTopologyStatus::Complete)
    {
        return;
    }

    const DisplayTarget& expected = reconciliationTarget();
    const DisplayTarget* observed = findDisplayTargetBySource(
        topology,
        expected);
    if (observed == nullptr)
    {
        observed = findDisplayTargetByLogicalSlot(topology, expected);
    }
    if (observed == nullptr)
    {
        // Reconciliation owns authoritative removal. Do not diagnose a size
        // mismatch for a display absent from the complete snapshot.
        return;
    }

    secondaryBackgroundCapture_->captureSizeTracker.confirmOutputSize(
        displayTargetSize(*observed));
}

void DisplaySession::shutdownSecondaryBackgroundCapture() noexcept
{
    if (secondaryBackgroundCapture_ == nullptr)
    {
        return;
    }

    try
    {
        renderer_.disableBackgroundCapture();
        static_cast<void>(appendBackgroundCaptureStopDiagnostics(
            secondaryBackgroundCapture_->logPath,
            renderer_,
            "secondary-shutdown"));
        static_cast<void>(window_.setCaptureExcluded(false));
    }
    catch (...)
    {
        // Renderer and HWND destructors still release their owned resources.
    }
    secondaryBackgroundCapture_.reset();
}

bool DisplaySession::colorRefreshRetryPending() const noexcept
{
    return colorRefreshRetriesRemaining_ > 0U;
}

std::uint32_t DisplaySession::colorRefreshRetriesRemaining() const noexcept
{
    return colorRefreshRetriesRemaining_;
}

DisplaySessionColorRefreshStatus DisplaySession::colorSnapshotStatus()
    const noexcept
{
    return colorSnapshotStatus_;
}

const std::optional<bafx::windows::DisplayColorCapabilities>&
DisplaySession::colorObservation() const noexcept
{
    return colorObservation_;
}

std::uint64_t DisplaySession::colorQueryGeneration() const noexcept
{
    return colorQueryGeneration_;
}

bool DisplaySession::takeColorCapabilityObservationRequest() noexcept
{
    const bool pending = colorCapabilityObservationPending_;
    colorCapabilityObservationPending_ = false;
    return pending;
}

DisplaySessionColorRefreshStatus DisplaySession::refreshColorCapabilities(
    const std::optional<bafx::windows::DisplayColorCapabilities>& fallback,
    const DisplaySessionColorRefreshRequest request)
    noexcept
{
    if (request == DisplaySessionColorRefreshRequest::Retry
        && colorRefreshRetriesRemaining_ == 0U)
    {
        return colorSnapshotStatus_;
    }

    std::optional<bafx::windows::DisplayColorCapabilities> refreshed =
        bafx::windows::queryDisplayColorCapabilities(target_.monitor);
    colorObservation_ = refreshed;
    ++colorQueryGeneration_;
    if (refreshed.has_value()
        && bafx::windows::displayColorStateComplete(*refreshed))
    {
        const bool currentWhite = referenceWhiteCurrent(*refreshed);
        if (!currentWhite
            && !retainReferenceWhite(*refreshed, fallback))
        {
            static_cast<void>(retainReferenceWhite(
                *refreshed,
                colorCapabilities_));
        }
        colorCapabilities_ = std::move(refreshed);
        colorSnapshotStatus_ = DisplaySessionColorRefreshStatus::Refreshed;
        if (currentWhite)
        {
            colorRefreshRetriesRemaining_ = 0U;
        }
        else if (request == DisplaySessionColorRefreshRequest::Retry)
        {
            --colorRefreshRetriesRemaining_;
        }
        else
        {
            // Commit the new color mode immediately, but keep a bounded retry
            // for the reference-white metadata that maps it to the panel.
            colorRefreshRetriesRemaining_ = maximumColorRefreshRetries;
        }
        return DisplaySessionColorRefreshStatus::Refreshed;
    }

    if (request == DisplaySessionColorRefreshRequest::Retry)
    {
        --colorRefreshRetriesRemaining_;
    }
    else
    {
        // A new OS notification opens one bounded retry window. This also
        // covers partial DisplayConfig snapshots, which must not replace the
        // last complete HDR contract during a mode transition.
        colorRefreshRetriesRemaining_ = maximumColorRefreshRetries;
    }
    if (fallback.has_value()
        && bafx::windows::displayColorStateComplete(*fallback))
    {
        std::optional<bafx::windows::DisplayColorCapabilities> retained =
            fallback;
        static_cast<void>(retainReferenceWhite(
            *retained,
            colorCapabilities_));
        colorCapabilities_ = std::move(retained);
        colorSnapshotStatus_ =
            DisplaySessionColorRefreshStatus::RetainedTransactionSnapshot;
        return DisplaySessionColorRefreshStatus::RetainedTransactionSnapshot;
    }
    if (colorCapabilities_.has_value()
        && bafx::windows::displayColorStateComplete(*colorCapabilities_))
    {
        colorSnapshotStatus_ =
            DisplaySessionColorRefreshStatus::RetainedLastKnownSnapshot;
        return DisplaySessionColorRefreshStatus::RetainedLastKnownSnapshot;
    }
    colorSnapshotStatus_ = DisplaySessionColorRefreshStatus::Unavailable;
    return DisplaySessionColorRefreshStatus::Unavailable;
}

bafx::fx::FrameSnapshot& DisplaySession::prepareSnapshot(
    const bafx::fx::SimulationTime time, const bool enabled)
{
    if (!enabled)
    {
        snapshotWorkspace_.reset();
        return snapshotWorkspace_.frame;
    }
    return simulation_.snapshotInto({window_.size().width, window_.size().height}, time, snapshotWorkspace_);
}

void DisplaySession::recordPresentedFrame(
    const bool drawable,
    const bafx::core::MonotonicTime startedAt) noexcept
{
    ++presentedFrameCount_;
    lastPresentedAt_ = startedAt;
    lastPresentedDrawableContent_ = drawable;
    if (automaticClearPending_ && !drawable)
    {
        automaticClearPending_ = false;
        show();
    }
    if (minimumFramePeriod_ <= bafx::core::MonotonicTime::zero())
    {
        nextFramePacingDeadline_.reset();
        return;
    }

    const bafx::core::MonotonicTime followingDeadline =
        nextFramePacingDeadline_.has_value()
        ? *nextFramePacingDeadline_ + minimumFramePeriod_
        : startedAt + minimumFramePeriod_;
    // A delayed display must not submit a burst to catch up with missed ticks.
    nextFramePacingDeadline_ = followingDeadline > startedAt
        ? followingDeadline
        : startedAt + minimumFramePeriod_;
}

void DisplaySession::recordActiveFxRoiFrame(
    const FramePerformanceSample& sample,
    const std::uint64_t frameId,
    const bafx::core::MonotonicTime observedAt) noexcept
{
    roiTelemetry_->add(sample, frameId, observedAt);
}

bafx::windows::ActiveFxRoiRuntimeSummary
DisplaySession::activeFxRoiRuntimeSummary(
    const bafx::core::MonotonicTime observedAt) const
{
    return roiTelemetry_->summarize(
        renderer_.activeFxRoiEnabled(),
        observedAt);
}

void DisplaySession::recordPresentationTiming(
    RuntimePerformanceWindow& window, const bool continuous) noexcept
{
    const auto interval = presentationIntervals_.observe(
        std::chrono::steady_clock::now().time_since_epoch(), continuous);
    if (interval.has_value())
    {
        window.addPresentationInterval(diagnosticInstanceId_, *interval);
    }
}

void DisplaySession::resetPresentationTiming() noexcept
{
    presentationIntervals_.reset();
}

void DisplaySession::resetFramePacing() noexcept
{
    resetPresentationTiming();
    nextFramePacingDeadline_.reset();
}

void DisplaySession::markRenderFaulted() noexcept
{
    window_.hide();
    resetPresentationTiming();
    renderFaulted_ = true;
}

void DisplaySession::markOutputContractFaulted() noexcept
{
    window_.hide();
    resetPresentationTiming();
    outputContractFaulted_ = true;
}

void DisplaySession::clearRenderFault()
{
    if (!renderFaulted_)
    {
        return;
    }

    renderFaulted_ = false;
    if (!outputContractFaulted_)
    {
        // Re-expose only after every independent fault latch is clear. show()
        // also reasserts the topmost non-activating state.
        show();
    }
}

void DisplaySession::clearOutputContractFault()
{
    if (!outputContractFaulted_)
    {
        return;
    }

    outputContractFaulted_ = false;
    if (!renderFaulted_)
    {
        // Output recovery is independent of Bloom or Present recovery. Do not
        // expose the surface while either contract remains untrustworthy.
        show();
    }
}

void DisplaySession::show()
{
    if (!effectsEnabled_ || renderFaulted() || automaticSuppressed_ || automaticClearPending_)
    {
        window_.hide();
        return;
    }

    const bafx::windows::CompositionOutputPolicy effectivePolicy =
        resolveDisplayOutputPolicy(
            requestedOutputPreference_,
            colorCapabilities_);
    if (renderer_.outputPolicy() != effectivePolicy
        || !bafx::windows::compositionOutputSatisfiesPolicy(
            renderer_.outputState(),
            effectivePolicy))
    {
        // Enabling a display while its HDR transport is being renegotiated
        // must not expose one frame using the previous color contract.
        window_.hide();
        return;
    }
    window_.show();
}

void DisplaySession::setAutomaticSuppressed(const bool suppressed) noexcept
{
    if (automaticSuppressed_ == suppressed)
    {
        return;
    }
    automaticSuppressed_ = suppressed;
    // Keep the HWND hidden until its retained surface has been replaced by a
    // transparent Present, including an exit that arrives before a frame slot.
    automaticClearPending_ = true;
    window_.hide();
    if (suppressed)
    {
        simulation_.discardActiveEffects();
        renderer_.clearSpout2Output();
    }
    resetFramePacing();
}

bool DisplaySession::automaticClearPending() const noexcept
{
    return automaticClearPending_;
}

bool DisplaySession::automaticSuppressed() const noexcept
{
    return automaticSuppressed_;
}

DisplaySessionDeviceRecoveryResult DisplaySession::finishDeviceRecovery(
    const bafx::windows::GraphicsDeviceInfo& previousDeviceInfo,
    const bool backgroundWasActive) noexcept
{
    // Device recreation publishes a new blank swap chain even when authored
    // simulation state still exists; only a later successful Present can set it.
    lastPresentedDrawableContent_ = false;
    resetFramePacing();
    const bool adapterChanged =
        previousDeviceInfo.adapterLuid.LowPart
            != renderer_.deviceInfo().adapterLuid.LowPart
        || previousDeviceInfo.adapterLuid.HighPart
            != renderer_.deviceInfo().adapterLuid.HighPart;
    DisplaySessionDeviceRecoveryResult result{
        true,
        adapterChanged,
        backgroundWasActive,
        DisplaySessionBackgroundRecoveryStatus::NotRequired};
    if (secondaryBackgroundCapture_ == nullptr)
    {
        return result;
    }

    DisplaySessionBackgroundCaptureState& state =
        *secondaryBackgroundCapture_;
    const bafx::windows::CompositionOutputPolicy effectivePolicy =
        resolveDisplayOutputPolicy(
            requestedOutputPreference_,
            colorCapabilities_);
    const bool outputPolicySatisfied =
        renderer_.outputPolicy() == effectivePolicy
        && bafx::windows::compositionOutputSatisfiesPolicy(
            renderer_.outputState(),
            effectivePolicy);
    const bool duplicateOutputRetry =
        state.pendingOutputRenegotiation.has_value()
        && state.pendingOutputRenegotiation->policy == effectivePolicy;
    if (!outputPolicySatisfied && !duplicateOutputRetry)
    {
        // Device recovery recreates the swap chain independently of WGC. A
        // soft SDR fallback therefore needs its own finite retry window even
        // when the background sensor was inactive.
        state.pendingOutputRenegotiation =
            PendingSecondaryOutputRenegotiation{
                effectivePolicy,
                "device-recovery-output-fallback",
                target_};
    }
    if (!backgroundWasActive)
    {
        return result;
    }

    state.captureSizeTracker.reset();
    const bafx::windows::WgcBackgroundStopDiagnostics stopDiagnostics =
        appendBackgroundCaptureStopDiagnostics(
            state.logPath,
            renderer_,
            "secondary-device-recovery");
    const bool retryEligible =
        stopDiagnostics.overallSucceeded
        && canRetryBackgroundCaptureAfterDeviceRecovery(
            state.request.sensorRequired,
            backgroundWasActive,
            adapterChanged,
            renderer_.deviceInfo().driverType,
            renderer_.backgroundCaptureRestartAllowed());
    if (!retryEligible)
    {
        result.background = DisplaySessionBackgroundRecoveryStatus::Blocked;
        return result;
    }

    if (state.execution.transactionActive)
    {
        // Let the transaction that already owns this surface finish first. Its
        // normal completion path will issue the monotonic retry token.
        state.sensorWasActiveBeforeTransaction = true;
        state.execution.deviceRecovered = true;
        state.execution.deviceRecoveryAdapterChanged = adapterChanged;
        result.background = DisplaySessionBackgroundRecoveryStatus::Queued;
        return result;
    }
    if (state.transition.transitioning())
    {
        // The intent exists but executeBackgroundCaptureTransition has not yet
        // initialized its result, which clears recovery flags. Preserve the
        // fact separately and merge it at that transaction's completion.
        state.rendererRecoveryPending = true;
        state.rendererRecoveryAdapterChanged = adapterChanged;
        state.rendererRecoveryBackgroundWasActive = backgroundWasActive;
        result.background = DisplaySessionBackgroundRecoveryStatus::Queued;
        return result;
    }

    if (state.request.retryToken
        == (std::numeric_limits<std::uint64_t>::max)())
    {
        result.background = DisplaySessionBackgroundRecoveryStatus::Blocked;
        return result;
    }

    try
    {
        ++state.request.retryToken;
        state.sensorWasActiveBeforeTransaction = false;
        requireStartedRequest(state.transition.beginRequest(state.request));
        state.outcomePending = true;
        result.background = DisplaySessionBackgroundRecoveryStatus::Queued;
    }
    catch (...)
    {
        // Device recovery succeeded, so preserve the FX surface and retire
        // only the optional capture owner when its retry cannot be represented.
        shutdownSecondaryBackgroundCapture();
        result.background = DisplaySessionBackgroundRecoveryStatus::Blocked;
    }
    return result;
}

void DisplaySession::acceptPendingSecondaryTargetIfApplied(
    DisplaySessionBackgroundCaptureState& state)
{
    if (!state.pendingTarget.has_value())
    {
        return;
    }

    if (!displayTargetBoundsApplied(state.execution))
    {
        // Once the owning transaction has ended, an unapplied intent has no
        // resource state to preserve. Retaining it would make topology
        // reconciliation mistake a failed migration for committed progress.
        state.pendingTarget.reset();
        state.pendingTargetOutputPolicy.reset();
        state.pendingTargetColorCapabilities.reset();
        state.pendingWakeWindow = nullptr;
        return;
    }

    const bafx::windows::CompositionOutputPolicy transactionPolicy =
        state.pendingTargetOutputPolicy.value_or(renderer_.outputPolicy());
    const std::optional<bafx::windows::DisplayColorCapabilities>
        transactionCapabilities = state.pendingTargetColorCapabilities;
    acceptAppliedTarget(
        std::move(*state.pendingTarget),
        state.pendingWakeWindow);
    lastPresentedDrawableContent_ = false;
    resetFramePacing();
    // The coordinator refreshes after comparing old/new modes. Secondary
    // sessions have no separate comparison owner, so refresh at commit time.
    static_cast<void>(refreshColorCapabilities(transactionCapabilities));
    const bafx::windows::CompositionOutputPolicy targetPolicy =
        resolveDisplayOutputPolicy(
            requestedOutputPreference_,
            colorCapabilities_);
    const bool outputContractChanged = displayOutputContractChanged(
        transactionPolicy.preference,
        targetPolicy.preference,
        transactionCapabilities,
        colorCapabilities_);
    if (renderer_.outputPolicy() != targetPolicy
        || !bafx::windows::compositionOutputSatisfiesPolicy(
            renderer_.outputState(),
            targetPolicy)
        || outputContractChanged)
    {
        // WGC textures share the output device. Queue the existing serialized
        // stop/recreate/restart path instead of replacing resources inline.
        state.pendingOutputRenegotiation =
            PendingSecondaryOutputRenegotiation{
                targetPolicy,
                "display-target",
                target_};
    }
    else
    {
        // The retarget already rebuilt or reaffirmed this transport on the new
        // monitor. Any older color/configuration request is now redundant.
        state.pendingOutputRenegotiation.reset();
    }
    state.pendingTarget.reset();
    state.pendingTargetOutputPolicy.reset();
    state.pendingTargetColorCapabilities.reset();
    state.pendingWakeWindow = nullptr;
}

std::optional<LUID> DisplaySession::requestedAdapter(
    const DisplayTarget& target) noexcept
{
    return target.sourceAdapterResolved
        ? std::optional<LUID>(target.sourceAdapterLuid)
        : std::nullopt;
}

}
