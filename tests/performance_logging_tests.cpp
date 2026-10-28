#include "test_support.hpp"

#include "bafx/config/config.hpp"
#include "performance_logging.hpp"
#include "input_health_diagnostics.hpp"
#include "window_visibility_diagnostics.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <future>
#include <thread>
#include <vector>
#include <regex>
#include <string>

namespace
{

class TemporaryPerformanceLog final
{
public:
    TemporaryPerformanceLog()
    {
        directory_ = std::filesystem::temp_directory_path()
            / ("bafx-performance-log-"
                + std::to_string(GetCurrentProcessId())
                + "-"
                + std::to_string(GetTickCount64()));
        std::filesystem::create_directories(directory_);
        path_ = directory_ / "support.log";
    }

    ~TemporaryPerformanceLog()
    {
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
    }

    TemporaryPerformanceLog(const TemporaryPerformanceLog&) = delete;
    TemporaryPerformanceLog& operator=(const TemporaryPerformanceLog&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept
    {
        return path_;
    }

    [[nodiscard]] std::string read() const
    {
        std::ifstream input(path_, std::ios::binary);
        return std::string(
            std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>());
    }

private:
    std::filesystem::path directory_{};
    std::filesystem::path path_{};
};

}

BAFX_TEST(performance_log_samples_resources_even_without_rendered_frames)
{
    const TemporaryPerformanceLog log;
    const bafx::desktop::RuntimePerformanceWindow window;
    static_cast<void>(bafx::desktop::appendPerformanceWindow(log.path(), window,
        bafx::config::defaultConfig(), {}, std::chrono::seconds(10), false));
    const auto text = log.read();
    BAFX_CHECK(text.find("Window.FrameCount=0\n") != std::string::npos);
    BAFX_CHECK(text.find("WorstFrame.Available=false\n") != std::string::npos);
    BAFX_CHECK(text.find("Process.Memory.Available=true\n") != std::string::npos);
    BAFX_CHECK(text.find("Process.Handles.Available=true\n") != std::string::npos);
    for (const auto* key : {"WorkingSetBytes", "PrivateCommitBytes", "PeakWorkingSetBytes"})
    {
        BAFX_CHECK(std::regex_search(text,
            std::regex(std::string("Process\\.Memory\\.") + key + "=[1-9][0-9]*\\n")));
    }
    BAFX_CHECK(std::regex_search(text, std::regex("Process\\.Handles\\.Count=[1-9][0-9]*\\n")));
    BAFX_CHECK(text.size() < 64U * 1024U);
}

BAFX_TEST(input_health_rate_limit_retains_failures_and_flushes_the_final_interval)
{
    const TemporaryPerformanceLog log;
    bafx::desktop::InputHealthDiagnostics diagnostics;
    bafx::windows::PointerHealthSnapshot snapshot{};
    diagnostics.service(log.path(), snapshot, 100U);
    const auto initial = log.read();
    snapshot.receivedMessages = 3U;
    snapshot.dataReadFailures = 3U;
    snapshot.lastDataReadError = ERROR_INVALID_HANDLE;
    snapshot.lastReceivedTickMs = 200U;
    diagnostics.service(log.path(), snapshot, 200U);
    BAFX_CHECK(log.read() == initial);
    diagnostics.service(log.path(), snapshot, 1'100U);
    const auto failed = log.read();
    BAFX_CHECK(failed.find("Input.DataReadFailures.Delta=3\n") != std::string::npos);
    BAFX_CHECK(failed.find("Input.Accepted.Total=0\n") != std::string::npos);
    BAFX_CHECK(failed.find("Input.LastAccepted.AgeMs=") == std::string::npos);
    diagnostics.service(log.path(), snapshot, 2'100U);
    BAFX_CHECK(log.read() == failed);
    diagnostics.service(log.path(), snapshot, 2'101U, true);
    BAFX_CHECK(log.read().find("Observation.Final=true\n") != std::string::npos);
}

BAFX_TEST(surface_diagnostics_correlates_state_and_removal_with_bounded_sampling)
{
    const TemporaryPerformanceLog log;
    bafx::windows::OverlayWindow window(GetModuleHandleW(nullptr), RECT{0, 0, 64, 64},
        L"ba-click-fx-surface-log-test", bafx::windows::RawMouseRegistration::Disabled);
    bafx::desktop::WindowVisibilityDiagnostics diagnostics;
    bafx::desktop::SurfaceDiagnosticState state{};
    state.instanceId = 1U;
    bafx::fx::SimulationInputDiagnostics simulation{};
    simulation.moveCalls = 50U;
    BAFX_CHECK(diagnostics.begin(log.path(), 100U));
    diagnostics.observe(log.path(), window.handle(), state, 1U, 0U, 0U, simulation);
    diagnostics.end(log.path());
    const auto initial = log.read();
    BAFX_CHECK(initial.find("Window.Visible=false\n") != std::string::npos);
    BAFX_CHECK(initial.find("Surface.LastPresent.Available=false\n") != std::string::npos);
    BAFX_CHECK(initial.find("Surface.LastPresentedFrameStart.AgeMs=") == std::string::npos);
    BAFX_CHECK(!diagnostics.begin(log.path(), 200U));
    BAFX_CHECK(diagnostics.begin(log.path(), 350U));
    state.paused = true;
    simulation.moveCalls = 53U;
    diagnostics.observe(log.path(), window.handle(), state, 2U, 5U, 30U, simulation);
    diagnostics.end(log.path());
    const auto changed = log.read();
    BAFX_CHECK(changed.find("Surface.Paused=true\n") != std::string::npos);
    BAFX_CHECK(changed.find("Surface.PresentedFrames.Total=5\n") != std::string::npos);
    BAFX_CHECK(changed.find("Simulation.MoveCalls.Delta=3\n") != std::string::npos);
    BAFX_CHECK(changed.find("Observation.IntervalMs=250\n") != std::string::npos);
    BAFX_CHECK(diagnostics.begin(log.path(), 600U));
    // Model a replacement session reusing the HWND before the next sample.
    state.instanceId = 2U;
    simulation.moveCalls = 1U;
    diagnostics.observe(log.path(), window.handle(), state, 2U, 0U, 0U, simulation);
    diagnostics.end(log.path());
    const auto replacement = log.read().substr(changed.size());
    BAFX_CHECK(replacement.find("Surface.InstanceId=2\n") != std::string::npos);
    BAFX_CHECK(replacement.find("Simulation.MoveCalls.Delta=1\n") != std::string::npos);
    BAFX_CHECK(replacement.find("Observation.CounterBaselineReset=true\n") != std::string::npos);
    BAFX_CHECK(replacement.find("Observation.IntervalMs=0\n") != std::string::npos);
    BAFX_CHECK(diagnostics.begin(log.path(), 850U));
    diagnostics.end(log.path());
    BAFX_CHECK(log.read().find("Event.Name=Desktop.SurfaceRemoved\n") != std::string::npos);
}

BAFX_TEST(routing_diagnostics_preserves_suppression_and_coordinate_fallback_evidence)
{
    const TemporaryPerformanceLog log;
    bafx::desktop::PointerRoutingDiagnostics diagnostics;
    bafx::desktop::PointerRouteHealth health{};
    health.events = 3U;
    health.cursorFailures = 1U;
    health.cursorFallbacks = 1U;
    health.lastCursorError = ERROR_ACCESS_DENIED;
    health.outcomes[static_cast<std::size_t>(bafx::desktop::PointerRouteOutcome::EdgeFrame)] = 1U;
    diagnostics.service(log.path(), health, 100U);
    const auto text = log.read();
    BAFX_CHECK(text.find("Routing.EdgeFrame.Frames=1\n") != std::string::npos);
    BAFX_CHECK(text.find("Routing.CursorFallbacks.Delta=1\n") != std::string::npos);
    diagnostics.service(log.path(), health, 200U);
    BAFX_CHECK(log.read() == text);
}

BAFX_TEST(performance_log_preserves_metric_and_semantic_fields)
{
    const TemporaryPerformanceLog log;
    bafx::desktop::RuntimePerformanceWindow window;
    window.addFrame(bafx::desktop::FramePerformanceSample{
        .frameTotalCpuMicroseconds = 20'000U,
        .fxTotalSubmitCpuMicroseconds = 4'000U,
        .fxMaterialsSubmitCpuMicroseconds = 1'000U,
        .bloomAndCompositeSubmitCpuMicroseconds = 3'000U,
        .prePresentCpuMicroseconds = 1'500U,
        .presentCallCpuMicroseconds = 2'000U,
        .wgcActive = true,
        .wgcDrainAttempted = true,
        .roiVisualBoundsStatus = bafx::fx::FrameBoundsStatus::Ok,
        .roiPlanStatus = bafx::core::RoiStatus::Ok,
        .roiDirtyRectAvailable = true,
        .roiPlanAvailable = true,
        .roiPresentDirtyRectApplied = true,
        .roiFullScreenPixels = 1920U * 1080U,
        .roiBloomOutputPixels = 40'000U,
        .roiAlignedWorkPixels = 50'000U,
        .roiPresentDirtyPixels = 40'000U,
        .roiGuardX = 378U,
        .roiGuardY = 378U,
        .roiPhasePeriod = 64U,
        .roiDirtyRect = bafx::core::RectI{10, 20, 30, 40},
        .roiBloomOutput = bafx::core::RectI{0, 0, 100, 100},
        .roiAlignedWork = bafx::core::RectI{0, 0, 128, 128},
        .roiRequested = true,
        .roiApplied = true,
        .roiPrefilterPixels = 12'500U,
        .roiActiveStatus =
            bafx::core::ActiveFxRoiStatus::AppliedPrefilter,
        .roiPrimary = bafx::desktop::ActiveFxRoiPathPerformanceSample{
            true,
            bafx::desktop::ActiveFxRoiPassDiagnostics{
                true,
                true,
                true,
                false,
                bafx::desktop::ActiveFxRoiActualPath::RoiPrefilter,
                bafx::desktop::ActiveFxRoiDecisionReason::Applied,
                100U,
                40U,
                40U,
                20U}},
        .gpuFxMaterialsMicroseconds = 900U,
        .gpuBloomAndFinalCompositeMicroseconds = 2'500U,
        .gpuTotalFxMicroseconds = 3'400U,
        .gpuRenderCommandSpanMicroseconds = 3'500U,
        .gpuTimestampInitializationResult = 0U,
        .gpuTimestampPendingFrames = 1U,
        .gpuTimestampProfilerObserved = true,
        .gpuTimestampProfilerAvailable = true,
        .gpuFrameStarted = true,
        .gpuFrameSubmitted = true,
        .gpuAutoSkippedStages = false,
        .gpuSampleCompleted = true,
        .gpuFxTimingValid = true,
        .gpuPrimary = bafx::desktop::GpuFxPathPerformanceSample{
            500U,
            1'000U,
            700U,
            true,
            true,
            true}});
    window.addDispatchToPresentReturn(25'000U);
    window.addFramePacingWake(
        bafx::desktop::FramePacingWake::FrameReady,
        99U);
    window.addFramePacingWake(
        bafx::desktop::FramePacingWake::DeviceRemoved,
        100U);
    window.addFramePacingWake(
        bafx::desktop::FramePacingWake::MessagesPending,
        1'000U);
    window.addFramePacingWake(
        bafx::desktop::FramePacingWake::TimedOut,
        4'000U);
    window.addFramePacingWake(
        bafx::desktop::FramePacingWake::CadenceReady,
        8'000U);
    window.addCaptureExclusionHealthCheck(true);
    bafx::config::Config config = bafx::config::defaultConfig();
    config.performance.activeFxRoiEnabled = true;

    const auto timing = bafx::desktop::appendPerformanceWindow(
        log.path(),
        window,
        config,
        bafx::desktop::PerformanceLogContext{
            bafx::windows::WindowSize{1920U, 1080U},
            bafx::windows::BackgroundCompositeStatus::Inactive,
            false,
            bafx::desktop::PerformanceLogTiming{
                .summary = std::chrono::microseconds(30),
                .logWrite = std::chrono::microseconds(123),
                .total = std::chrono::microseconds(160)}},
        std::chrono::seconds(1),
        true);
    BAFX_CHECK(timing.total >= timing.summary + timing.logWrite);
    BAFX_CHECK(timing.logWrite >= timing.fields + timing.lockAndPrepare + timing.format + timing.fileOperations);

    const std::string text = log.read();
    BAFX_CHECK(text.find("Event.Name=Performance.Interval\n") != std::string::npos);
    BAFX_CHECK(text.find("Window.Final=true\n") != std::string::npos);
    BAFX_CHECK(text.find("WorstFrame.Available=true\n") != std::string::npos);
    BAFX_CHECK(text.find("WorstFrame.RenderCallUs=20000\n") != std::string::npos);
    BAFX_CHECK(text.find("WorstFrame.PresentCallUs=2000\n") != std::string::npos);
    BAFX_CHECK(text.find("WorstFrame.WgcActive=true\n") != std::string::npos);
    BAFX_CHECK(text.find("WorstFrame.BackgroundAgeUs=") == std::string::npos);
    BAFX_CHECK(text.find("Window.PresentedFps=1.000\n") != std::string::npos);
    BAFX_CHECK(text.find("Effects.BloomQuality=high\n") != std::string::npos);
    BAFX_CHECK(text.find(
        "Timing.PresentSemantic=Present-call-return-not-dwm-composition-or-scanout\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "Timing.PrePresentSemantic=fx-render-return-to-Present-call-entry-including-roi-diagnostics-spout-gpu-query-end-and-readback\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "Timing.FramePacingWaitSemantic=owner-thread-qpc-around-waitForAnyFrameOpportunity-including-handle-prepoll-and-message-wait-excluding-wait-set-build-and-post-wake-work\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "Timing.PresentMode=interval-0-frame-latency-gated\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "ROI.ProductionPath=active-fx-pyramid-with-full-screen-fallback\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "ROI.FinalCompositePath=dirty-present-verified-resolve-scissor-with-full-screen-fallback\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.WgcCopyPath=full-screen\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.RequestedFrames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.AppliedPrefilterFrames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Present.DirtyFrames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Present.DirtyPixels.Total=40000\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Active.LastStatus=prefilter-roi\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "ROI.Active.Reason.prefilter-roi.Frames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "ROI.Active.Reason.pyramid-roi.Frames=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.PrefilterPixels.Max=12500\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.VisualBounds.OkFrames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Plan.LastStatus=ok\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.CaptureExclusion.HealthChecks=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.CaptureExclusion.HealthFailures=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "WGC.CaptureExclusion.HealthPolicy=one-hz-query-stop-then-fx-only\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.AlignedWorkPixels.Max=50000\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.LastDirtyRect.Left=10\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.LastAlignedWork.Right=128\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Primary.ObservedFrames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Primary.AppliedFrames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Primary.FallbackFrames=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Primary.CandidatePixels.Total=40\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Primary.DrawnPixels.Total=40\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "ROI.Primary.Stage.Prefilter.FullPixels.Total=100\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "ROI.Primary.Stage.Prefilter.CandidatePixels.Total=40\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "ROI.Primary.Stage.Prefilter.DrawnPixels.Total=40\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "ROI.Primary.Stage.Prefilter.ClearedPixels.Total=20\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "ROI.Primary.Stage.Resolve.FullPixels.Total=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Primary.DrawnToFullRatio=0.400\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "ROI.Primary.PixelCoverageSemantic=drawn-and-cleared-command-coverage-not-gpu-time-savings\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Primary.Last.ActualPath=roi-prefilter\n")
        != std::string::npos);
    BAFX_CHECK(text.find("ROI.Primary.Reason.applied.Frames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Cpu.FrameTotal.P95=20000\n") != std::string::npos);
    BAFX_CHECK(text.find(
        "WGC.DrainPolicy=visible-every-frame-idle-sensor-only-max-20hz\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.MaintenanceCycles=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.DrainAttemptedFrames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.VisibleDrainAttemptedFrames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.IdleDrainAttemptedFrames=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.IdleDrainThrottledFrames=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("GPU.TimestampProfiler.Available=true\n")
        != std::string::npos);
    BAFX_CHECK(text.find("GPU.TimestampProfiler.InitializationHresult=0x00000000\n")
        != std::string::npos);
    BAFX_CHECK(text.find("GPU.SamplesCompleted=1\n") != std::string::npos);
    BAFX_CHECK(text.find("GPU.AutoSkippedStageFrames=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("GPU.WgcDrainAndCopy.Available=false\n")
        != std::string::npos);
    BAFX_CHECK(text.find("GPU.FxTotal.P95=3400\n") != std::string::npos);
    BAFX_CHECK(text.find("GPU.Primary.Prefilter.P95=500\n")
        != std::string::npos);
    BAFX_CHECK(text.find("GPU.Primary.Pyramid.P95=1000\n")
        != std::string::npos);
    BAFX_CHECK(text.find("GPU.Primary.FinalComposite.P95=700\n")
        != std::string::npos);
    BAFX_CHECK(text.find("GPU.RecordingRebuild.Prefilter.Available=false\n")
        != std::string::npos);
    BAFX_CHECK(text.find("GPU.RenderCommandSpan.Max=3500\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Cpu.PrePresent.Max=1500\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Cpu.PrePresent.Samples=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Cpu.PrePresent.DroppedSamples=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Input.DispatchToPresentReturn.Max=25000\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.FrameReadyWakes=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.DeviceRemovedWakes=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.CadenceWakes=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.MessageWakes=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.Timeouts=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.Failures=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.Wait.Samples=5\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.Wait.RecordedSamples=5\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.Wait.DroppedSamples=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.Wait.Lt100Us=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.Wait.100To999Us=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.Wait.1000To3999Us=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.Wait.4000To7999Us=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.Wait.Ge8000Us=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Diagnostics.PreviousLogWriteCpuUs=123\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Diagnostics.PreviousSummaryElapsedUs=30\n") != std::string::npos);
    BAFX_CHECK(text.find("Diagnostics.PreviousReportElapsedUs=160\n") != std::string::npos);
}

BAFX_TEST(performance_log_distinguishes_idle_wgc_attempts_from_throttling)
{
    const TemporaryPerformanceLog log;
    bafx::desktop::RuntimePerformanceWindow window;
    window.addBackgroundMaintenance(bafx::desktop::FramePerformanceSample{
        .wgcActive = true,
        .wgcDrainAttempted = true,
        .wgcIdleDrainAttempted = true});
    window.addBackgroundMaintenance(bafx::desktop::FramePerformanceSample{
        .wgcActive = true,
        .wgcIdleDrainSkipped = true});

    static_cast<void>(bafx::desktop::appendPerformanceInterval(
        log.path(),
        window.summarize(),
        bafx::config::defaultConfig(),
        bafx::desktop::PerformanceLogContext{
            bafx::windows::WindowSize{1920U, 1080U},
            bafx::windows::BackgroundCompositeStatus::WaitingForFrame,
            false},
        std::chrono::seconds(1),
        std::chrono::microseconds(0),
        false));

    const std::string text = log.read();
    BAFX_CHECK(text.find("WGC.ActiveFrames=0\n") != std::string::npos);
    BAFX_CHECK(text.find("WGC.MaintenanceCycles=2\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.DrainAttemptedFrames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.VisibleDrainAttemptedFrames=0\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.IdleDrainAttemptedFrames=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.IdleDrainThrottledFrames=1\n")
        != std::string::npos);
}

BAFX_TEST(performance_log_warns_when_device_removed_wake_is_observed)
{
    const TemporaryPerformanceLog log;
    bafx::desktop::RuntimePerformanceWindow window;
    window.addFramePacingWake(
        bafx::desktop::FramePacingWake::DeviceRemoved,
        250U);

    static_cast<void>(bafx::desktop::appendPerformanceInterval(
        log.path(),
        window.summarize(),
        bafx::config::defaultConfig(),
        bafx::desktop::PerformanceLogContext{
            bafx::windows::WindowSize{1920U, 1080U},
            bafx::windows::BackgroundCompositeStatus::Inactive,
            false},
        std::chrono::seconds(1),
        std::chrono::microseconds(0),
        false));

    const std::string text = log.read();
    BAFX_CHECK(text.find("Event.Name=Performance.Interval\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Event.Level=Warning\n") != std::string::npos);
    BAFX_CHECK(text.find("FramePacing.DeviceRemovedWakes=1\n")
        != std::string::npos);
}

BAFX_TEST(performance_log_warns_when_capture_exclusion_health_fails)
{
    const TemporaryPerformanceLog log;
    bafx::desktop::RuntimePerformanceWindow window;
    window.addCaptureExclusionHealthCheck(false);

    static_cast<void>(bafx::desktop::appendPerformanceInterval(
        log.path(),
        window.summarize(),
        bafx::config::defaultConfig(),
        bafx::desktop::PerformanceLogContext{
            bafx::windows::WindowSize{1920U, 1080U},
            bafx::windows::BackgroundCompositeStatus::Inactive,
            false},
        std::chrono::seconds(1),
        std::chrono::microseconds(0),
        false));

    const std::string text = log.read();
    BAFX_CHECK(text.find("Event.Name=Performance.Interval\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Event.Level=Warning\n") != std::string::npos);
    BAFX_CHECK(text.find("WGC.CaptureExclusion.HealthChecks=1\n")
        != std::string::npos);
    BAFX_CHECK(text.find("WGC.CaptureExclusion.HealthFailures=1\n")
        != std::string::npos);
}

BAFX_TEST(performance_log_warns_when_gpu_stage_tail_is_auto_skipped)
{
    const TemporaryPerformanceLog log;
    bafx::desktop::RuntimePerformanceWindow window;
    window.addFrame(bafx::desktop::FramePerformanceSample{
        .gpuAutoSkippedStages = true});

    static_cast<void>(bafx::desktop::appendPerformanceInterval(
        log.path(),
        window.summarize(),
        bafx::config::defaultConfig(),
        bafx::desktop::PerformanceLogContext{
            bafx::windows::WindowSize{1920U, 1080U},
            bafx::windows::BackgroundCompositeStatus::Inactive,
            false},
        std::chrono::seconds(1),
        std::chrono::microseconds(0),
        false));

    const std::string text = log.read();
    BAFX_CHECK(text.find("Event.Level=Warning\n") != std::string::npos);
    BAFX_CHECK(text.find("GPU.AutoSkippedStageFrames=1\n")
        != std::string::npos);
}

BAFX_TEST(configuration_log_records_the_reason_and_reproduction_context)
{
    const TemporaryPerformanceLog log;
    bafx::config::Config config = bafx::config::defaultConfig();
    config.input.samplingRateHz = 240U;
    config.effects.diskLifetimeMs = 350.0F;
    config.effects.ringsCount = 4U;
    config.effects.ringsLifetimeMs = 900.0F;
    config.effects.ringsRadiusMin = 45.0F;
    config.effects.ringsRadiusMax = 95.0F;
    config.effects.ringsAngularVelocityMultiplier = 14.5F;
    config.effects.ringsRotationDirection = 0.5F;
    config.effects.bloomIntensity = 0.5F;
    config.display.hdrEnabled = true;

    bafx::desktop::appendAppliedConfiguration(
        log.path(),
        config,
        bafx::windows::WindowSize{3840U, 2160U},
        "test-change",
        7U);

    const std::string text = log.read();
    BAFX_CHECK(text.find("Event.Name=Configuration.Applied\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Configuration.Reason=test-change\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Configuration.Generation=7\n") != std::string::npos);
    BAFX_CHECK(text.find("Effects.DiskLifetimeMs=350.000\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Effects.RingsCount=4\n") != std::string::npos);
    BAFX_CHECK(text.find("Effects.RingsLifetimeMs=900.000\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Effects.RingsRadiusMin=45.000\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Effects.RingsRadiusMax=95.000\n")
        != std::string::npos);
    BAFX_CHECK(text.find(
        "Effects.RingsAngularVelocityMultiplier=14.500\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Effects.RingsRotationDirection=0.500\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Effects.BloomIntensity=0.500\n")
        != std::string::npos);
    BAFX_CHECK(text.find("Display.HdrEnabled=true\n") != std::string::npos);
    BAFX_CHECK(text.find("Input.SamplingRateHz=240\n") != std::string::npos);
    BAFX_CHECK(text.find("Output.Width=3840\n") != std::string::npos);
}

BAFX_TEST(performance_reporter_saturation_freezes_jobs_and_flushes_on_exit)
{
    using namespace bafx::desktop;
    using namespace std::chrono_literals;
    const TemporaryPerformanceLog log;
    std::promise<void> entered;
    auto started = entered.get_future();
    std::promise<void> release;
    auto resume = release.get_future();
    struct Observed
    {
        std::uint64_t sequence;
        std::uint64_t dropped;
        std::uint32_t rings;
        std::uint64_t sample;
        bool paused;
        bool final;
        std::chrono::system_clock::time_point captured;
    };
    std::vector<Observed> observed;
    PerformanceReporter reporter(log.path(), [&](const std::filesystem::path& path,
        const RuntimePerformanceWindow& window, const bafx::config::Config& config,
        const PerformanceLogContext& context, std::chrono::nanoseconds duration, bool final)
    {
        if (observed.empty())
        {
            entered.set_value();
            resume.wait();
        }
        const auto summary = window.summarize();
        observed.push_back({context.windowSequence, context.droppedReports, config.effects.ringsCount,
            summary.cpuStages[static_cast<std::size_t>(CpuStage::LoopWork)].maximum,
            context.paused, final, context.captureEndedAt});
        return appendPerformanceWindow(path, window, config, context, duration, final);
    });
    RuntimePerformanceWindow window;
    bafx::config::Config config;
    PerformanceLogContext context;
    bool accepted = false;
    // Startup contention is allowed to drop a report; the worker must never delay the caller.
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!accepted && std::chrono::steady_clock::now() < deadline)
    {
        window.addCpuStage(CpuStage::LoopWork, 100us);
        accepted = reporter.submit(window, config, context, 10s);
        std::this_thread::yield();
    }
    const auto ready = started.wait_for(5s);
    config.effects.ringsCount = 32U;
    window.addCpuStage(CpuStage::LoopWork, 200us);
    const bool queued = reporter.submit(window, config, context, 10s);
    window.addCpuStage(CpuStage::LoopWork, 300us);
    const bool saturated = !reporter.submit(window, config, context, 10s);
    config.effects.ringsCount = 4U;
    context.paused = true;
    window.addCpuStage(CpuStage::LoopWork, 400us);
    release.set_value();
    reporter.finish(window, config, context, 1s);
    BAFX_CHECK(accepted && ready == std::future_status::ready && queued && saturated);
    BAFX_CHECK(observed.size() == 3U);
    BAFX_CHECK(observed[0].rings == 2U && observed[0].sample == 100U);
    BAFX_CHECK(observed[1].rings == 32U && observed[1].sample == 200U && !observed[1].paused);
    BAFX_CHECK(observed[2].rings == 4U && observed[2].sample == 400U && observed[2].paused);
    BAFX_CHECK(observed[2].final && !observed[1].final);
    BAFX_CHECK(observed[2].sequence == observed[1].sequence + 2U);
    BAFX_CHECK(observed[2].dropped >= 1U);
    BAFX_CHECK(observed[0].captured <= observed[1].captured);
    BAFX_CHECK(window.empty());
    const auto text = log.read();
    BAFX_CHECK(text.find("Diagnostics.AsyncEnabled=true") != std::string::npos);
    BAFX_CHECK(text.find("Window.CaptureEndUnixMs=") != std::string::npos);
}
