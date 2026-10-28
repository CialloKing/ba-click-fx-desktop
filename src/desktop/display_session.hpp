#pragma once

#include "display_capture_size_tracker.hpp"
#include "display_target.hpp"
#include "host_recovery_state.hpp"
#include "performance_window.hpp"

#include "bafx/config/config.hpp"
#include "bafx/core/background_freshness.hpp"
#include "bafx/fx/simulation_runtime.hpp"
#include "bafx/fx/simulation_timeline.hpp"
#include "bafx/windows/background_capture_transition.hpp"
#include "bafx/windows/borderless_capture_access.hpp"
#include "bafx/windows/composition_renderer.hpp"
#include "bafx/windows/display_capabilities.hpp"
#include "bafx/windows/display_color_monitor.hpp"
#include "bafx/windows/overlay_window.hpp"

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace bafx::desktop
{

struct FramePerformanceSample;
struct DisplaySessionRoiTelemetry;

}

namespace bafx::windows
{

struct ActiveFxRoiRuntimeSummary;

}

namespace bafx::desktop
{

struct DisplaySessionRuntimePolicy final
{
    bool effectsEnabled{true};
    bafx::windows::CompositionOutputPreference outputPreference{
        bafx::windows::CompositionOutputPreference::ConservativeSdr};
    bafx::config::FramePacing framePacing{
        bafx::config::FramePacing::MatchDisplay};
    bafx::core::MonotonicTime minimumFramePeriod{};
    bafx::fx::SimulationEffectsMode effectsMode{
        bafx::fx::SimulationEffectsMode::Full};
    bool activeFxRoiEnabled{false};
    bool automaticSuppressed{false};
};

struct DisplaySessionPolicyChange final
{
    bool effectsEnabledChanged{false};
    bool outputPreferenceChanged{false};
    bool framePacingChanged{false};
    bool effectsModeChanged{false};
    bool activeFxRoiChanged{false};

    [[nodiscard]] bool changed() const noexcept
    {
        return effectsEnabledChanged
            || outputPreferenceChanged
            || framePacingChanged
            || effectsModeChanged
            || activeFxRoiChanged;
    }
};

struct DisplaySessionOptions final
{
    HINSTANCE instance{nullptr};
    HWND wakeWindow{nullptr};
    bafx::windows::BorderlessCaptureAccessAuthority*
        borderlessAccessAuthority{nullptr};
    DisplayTarget target{};
    std::wstring_view title{};
    bafx::windows::FxBloomSettings bloomSettings{};
    std::string_view themeColor{"#4ca7ff"};
    bafx::windows::WgcBackgroundStopObserver backgroundStopObserver{};
    DisplaySessionRuntimePolicy runtimePolicy{};
    std::uint64_t simulationSeed{0U};
};

struct DisplaySessionRetargetResult final
{
    bafx::windows::OutputAdapterRetargetStatus adapter{
        bafx::windows::OutputAdapterRetargetStatus::Unchanged};
    bafx::windows::OutputResizeStatus output{
        bafx::windows::OutputResizeStatus::Unchanged};
    bool pending{false};
};

enum class DisplaySessionBackgroundRecoveryStatus : std::uint8_t
{
    NotRequired,
    Queued,
    Blocked
};

enum class DisplaySessionColorRefreshStatus : std::uint8_t
{
    Refreshed,
    RetainedTransactionSnapshot,
    RetainedLastKnownSnapshot,
    Unavailable
};

[[nodiscard]] constexpr std::string_view
displaySessionColorRefreshStatusName(
    const DisplaySessionColorRefreshStatus status) noexcept
{
    switch (status)
    {
    case DisplaySessionColorRefreshStatus::Refreshed:
        return "fresh";
    case DisplaySessionColorRefreshStatus::RetainedTransactionSnapshot:
        return "retained-transaction";
    case DisplaySessionColorRefreshStatus::RetainedLastKnownSnapshot:
        return "retained-last-known";
    case DisplaySessionColorRefreshStatus::Unavailable:
        return "unavailable";
    }
    return "unavailable";
}

enum class DisplaySessionColorRefreshRequest : std::uint8_t
{
    Observation,
    Retry
};

struct DisplaySessionDeviceRecoveryResult final
{
    bool recovered{false};
    bool adapterChanged{false};
    bool backgroundWasActive{false};
    DisplaySessionBackgroundRecoveryStatus background{
        DisplaySessionBackgroundRecoveryStatus::NotRequired};
};

struct DisplaySessionBackgroundCaptureServiceResult final
{
    bool renderInvalidated{false};
    bool deviceRecovered{false};
    bool active{false};
    bool outputRenegotiationDiscarded{false};
    std::optional<bafx::windows::OutputRenegotiationResult>
        outputRenegotiation{};
    std::optional<DisplayTarget> outputRenegotiationTarget{};
    bafx::windows::CompositionOutputPolicy outputRenegotiationPolicy{};
    std::string outputRenegotiationReason{};
    std::string outputRenegotiationFailure{};
    bool outputRenegotiationRetryPending{false};
    std::uint32_t outputRenegotiationRetriesRemaining{0U};
    bool outputRenegotiationExhausted{false};
    bool outputRenegotiationFailedClosed{false};
};

struct DisplaySessionBackgroundCaptureState;

// Owns the window, graphics device and authored state for one display. Host
// input, tray and process lifetime stay outside so additional sessions cannot
// duplicate process-global registrations.
class DisplaySession final
{
public:
    void setAutomaticSuppressed(bool suppressed) noexcept;
    [[nodiscard]] bool automaticClearPending() const noexcept;
    [[nodiscard]] bool automaticSuppressed() const noexcept;
    explicit DisplaySession(DisplaySessionOptions options);
    ~DisplaySession();

    DisplaySession(const DisplaySession&) = delete;
    DisplaySession& operator=(const DisplaySession&) = delete;
    DisplaySession(DisplaySession&&) = delete;
    DisplaySession& operator=(DisplaySession&&) = delete;

    [[nodiscard]] const DisplayTarget& target() const noexcept;
    // A secondary WGC transaction keeps the old applied target alive until
    // commit. Topology reconciliation must compare against its pending intent
    // so a periodic poll cannot cancel and restart the same permission wait.
    [[nodiscard]] const DisplayTarget& reconciliationTarget() const noexcept;
    [[nodiscard]] bool retargetPendingFor(
        const DisplayTarget& target) const noexcept;
    // A pending permission transaction owns stable geometry and adapter
    // identity, but DPI/DRR metadata may advance while the user responds.
    // Merge that metadata without canceling the bounded transaction.
    [[nodiscard]] bool updatePendingTargetMetadata(
        DisplayTarget target) noexcept;
    [[nodiscard]] bafx::windows::OverlayWindow& window() noexcept;
    [[nodiscard]] const bafx::windows::OverlayWindow& window() const noexcept;
    [[nodiscard]] bafx::windows::CompositionRenderer& renderer() noexcept;
    [[nodiscard]] const bafx::windows::CompositionRenderer& renderer() const noexcept;
    [[nodiscard]] bafx::fx::SimulationRuntime& simulation() noexcept;
    [[nodiscard]] const bafx::fx::SimulationRuntime& simulation() const noexcept;
    [[nodiscard]] bafx::fx::SimulationTimeline& timeline() noexcept;
    [[nodiscard]] bafx::windows::DisplayColorMonitor& colorMonitor() noexcept;
    [[nodiscard]] const std::optional<bafx::windows::DisplayColorCapabilities>&
        colorCapabilities() const noexcept;
    [[nodiscard]] bafx::windows::CompositionOutputPreference
        requestedOutputPreference() const noexcept;
    [[nodiscard]] bool effectsEnabled() const noexcept;
    [[nodiscard]] bafx::config::FramePacing framePacing() const noexcept;
    [[nodiscard]] bafx::core::MonotonicTime minimumFramePeriod()
        const noexcept;
    [[nodiscard]] DisplaySessionPolicyChange applyRuntimePolicy(
        DisplaySessionRuntimePolicy policy) noexcept;
    void setRequestedOutputPreference(
        bafx::windows::CompositionOutputPreference preference) noexcept;
    [[nodiscard]] const bafx::windows::DisplayColorMonitorResult&
        colorMonitorResult() const noexcept;
    [[nodiscard]] bool renderFaulted() const noexcept;
    [[nodiscard]] bool outputContractFaulted() const noexcept;
    [[nodiscard]] bool outputContractRecoveryActionable() const noexcept;
    [[nodiscard]] bool lastPresentedDrawableContent() const noexcept;
    [[nodiscard]] std::uint64_t presentedFrameCount() const noexcept;
    [[nodiscard]] std::uint64_t diagnosticInstanceId() const noexcept;
    [[nodiscard]] bafx::core::MonotonicTime lastPresentedAt() const noexcept;
    [[nodiscard]] bool resourceDomainReadyForTarget(
        const DisplayTarget& target) const noexcept;
    [[nodiscard]] bool framePacingDue(
        bafx::core::MonotonicTime now) const noexcept;
    [[nodiscard]] std::optional<bafx::core::MonotonicTime>
        nextFramePacingDeadline() const noexcept;

    // Call only after the owner has transactionally moved the HWND and
    // renderer resource domain. Monitoring is rebound first; the owner then
    // samples color state so it can compare the old and new target modes.
    void acceptAppliedTarget(DisplayTarget target, HWND wakeWindow) noexcept;
    // Refreshes DPI, cadence and primary-role metadata when the stable source
    // and render geometry have not changed.
    [[nodiscard]] bafx::windows::BackgroundCadenceRefreshResult
        updateTargetMetadata(DisplayTarget target) noexcept;
    // Sessions without a secondary WGC owner can retarget the output directly.
    // Once initialized, retargetSecondary serializes WGC stop, output migration
    // and restart through that display's independent transaction owner.
    [[nodiscard]] DisplaySessionRetargetResult retargetFxOnly(
        DisplayTarget target,
        HWND wakeWindow);
    [[nodiscard]] DisplaySessionRetargetResult retargetSecondary(
        DisplayTarget target,
        HWND wakeWindow);
    [[nodiscard]] DisplaySessionDeviceRecoveryResult tryRecoverDevice() noexcept;
    [[nodiscard]] DisplaySessionDeviceRecoveryResult setBloomSettings(
        bafx::windows::FxBloomSettings settings);
    void initializeSecondaryBackgroundCapture(
        bafx::windows::BackgroundCaptureRequest request,
        std::uint64_t controlGeneration,
        const std::filesystem::path& logPath,
        bool powerUnavailable);
    void updateSecondaryBackgroundCaptureRequest(
        bafx::windows::BackgroundCaptureRequest request,
        std::uint64_t controlGeneration);
    void requestSecondaryOutputRenegotiation(
        bafx::windows::CompositionOutputPolicy policy,
        std::string_view reason,
        std::optional<DisplayTarget> target = std::nullopt);
    [[nodiscard]] DisplaySessionBackgroundCaptureServiceResult
        serviceSecondaryBackgroundCapture(bafx::core::MonotonicTime now);
    [[nodiscard]] DisplaySessionBackgroundCaptureServiceResult
        handleSecondaryBorderlessAccessLost(bafx::core::MonotonicTime now);
    [[nodiscard]] bool retrySecondaryBorderlessAccess(
        std::uint64_t controlGeneration);
    [[nodiscard]] DisplaySessionBackgroundCaptureServiceResult
        suspendSecondaryBackgroundCaptureForPower(
            bafx::core::MonotonicTime now);
    [[nodiscard]] bool requestSecondaryPowerRecovery(
        std::uint64_t controlGeneration) noexcept;
    [[nodiscard]] bool secondaryBackgroundCaptureInitialized() const noexcept;
    [[nodiscard]] bool secondaryBackgroundCaptureActive() const noexcept;
    [[nodiscard]] HANDLE secondaryBackgroundFrameAvailableObject() const noexcept;
    [[nodiscard]] bool takeTopologyRefreshRequest() noexcept;
    void observeSecondaryCaptureTopology(
        const DisplayTargetSnapshot& topology) noexcept;
    void shutdownSecondaryBackgroundCapture() noexcept;
    [[nodiscard]] bool colorRefreshRetryPending() const noexcept;
    [[nodiscard]] std::uint32_t colorRefreshRetriesRemaining() const noexcept;
    [[nodiscard]] DisplaySessionColorRefreshStatus colorSnapshotStatus()
        const noexcept;
    [[nodiscard]] const std::optional<
        bafx::windows::DisplayColorCapabilities>& colorObservation()
        const noexcept;
    [[nodiscard]] std::uint64_t colorQueryGeneration() const noexcept;
    [[nodiscard]] bool takeColorCapabilityObservationRequest() noexcept;
    [[nodiscard]] DisplaySessionColorRefreshStatus refreshColorCapabilities(
        const std::optional<bafx::windows::DisplayColorCapabilities>& fallback =
            std::nullopt,
        DisplaySessionColorRefreshRequest request =
            DisplaySessionColorRefreshRequest::Observation) noexcept;
    void recordPresentedFrame(
        bool drawable,
        bafx::core::MonotonicTime startedAt) noexcept;
    // Render diagnostics stay owned by this display. IPC receives only the
    // periodically materialized snapshot and never enters the frame path.
    void recordActiveFxRoiFrame(
        const FramePerformanceSample& sample,
        std::uint64_t frameId,
        bafx::core::MonotonicTime observedAt) noexcept;
    [[nodiscard]] bafx::windows::ActiveFxRoiRuntimeSummary
        activeFxRoiRuntimeSummary(
            bafx::core::MonotonicTime observedAt) const;
    void recordPresentationTiming(RuntimePerformanceWindow& window, bool continuous) noexcept;
    void resetPresentationTiming() noexcept;
    bafx::fx::FrameSnapshot& prepareSnapshot(bafx::fx::SimulationTime time, bool enabled);
    void resetFramePacing() noexcept;
    void markRenderFaulted() noexcept;
    void markOutputContractFaulted() noexcept;
    void clearRenderFault();
    void clearOutputContractFault();
    void show();

private:
    [[nodiscard]] DisplaySessionDeviceRecoveryResult finishDeviceRecovery(
        const bafx::windows::GraphicsDeviceInfo& previousDeviceInfo,
        bool backgroundWasActive) noexcept;
    void acceptPendingSecondaryTargetIfApplied(
        DisplaySessionBackgroundCaptureState& state);
    [[nodiscard]] static std::optional<LUID> requestedAdapter(
        const DisplayTarget& target) noexcept;

    const std::uint64_t diagnosticInstanceId_;
    bafx::windows::BorderlessCaptureAccessAuthority*
        borderlessAccessAuthority_{nullptr};
    DisplayTarget target_{};
    bafx::windows::OverlayWindow window_;
    bool effectsEnabled_{true};
    bool automaticSuppressed_{false};
    bool automaticClearPending_{false};
    bafx::windows::CompositionOutputPreference requestedOutputPreference_{
        bafx::windows::CompositionOutputPreference::ConservativeSdr};
    bafx::config::FramePacing framePacing_{
        bafx::config::FramePacing::MatchDisplay};
    std::optional<bafx::windows::DisplayColorCapabilities> colorObservation_{};
    std::optional<bafx::windows::DisplayColorCapabilities> colorCapabilities_{};
    bafx::windows::CompositionRenderer renderer_;
    bafx::fx::SimulationRuntime simulation_;
    bafx::fx::FrameSnapshotWorkspace snapshotWorkspace_{};
    bafx::fx::SimulationTimeline timeline_{};
    bafx::windows::DisplayColorMonitor colorMonitor_{};
    bafx::core::MonotonicTime minimumFramePeriod_{};
    std::optional<bafx::core::MonotonicTime> nextFramePacingDeadline_{};
    PresentationIntervalTracker presentationIntervals_{};
    bool lastPresentedDrawableContent_{false};
    std::uint64_t presentedFrameCount_{0U};
    bafx::core::MonotonicTime lastPresentedAt_{};
    bool renderFaulted_{false};
    bool outputContractFaulted_{false};
    std::uint32_t colorRefreshRetriesRemaining_{0U};
    std::uint64_t colorQueryGeneration_{0U};
    DisplaySessionColorRefreshStatus colorSnapshotStatus_{
        DisplaySessionColorRefreshStatus::Unavailable};
    bool colorCapabilityObservationPending_{false};
    std::unique_ptr<DisplaySessionBackgroundCaptureState>
        secondaryBackgroundCapture_{};
    std::unique_ptr<DisplaySessionRoiTelemetry> roiTelemetry_{};
};

}
