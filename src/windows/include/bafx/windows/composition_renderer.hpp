#pragma once

#include "bafx/core/background_freshness.hpp"
#include "bafx/core/roi.hpp"
#include "bafx/fx/frame_bounds.hpp"
#include "bafx/windows/background_snapshot_diagnostics.hpp"
#include "bafx/windows/background_capture_transition.hpp"
#include "bafx/windows/composition_output.hpp"
#include "bafx/windows/detail/wgc_idle_drain_policy.hpp"
#include "bafx/windows/display_topology.hpp"
#include "bafx/windows/fx_bloom_settings.hpp"
#include "bafx/windows/fx_gpu_renderer.hpp"
#include "bafx/windows/gpu_timestamp_profiler.hpp"
#include "bafx/windows/overlay_window.hpp"
#include "bafx/windows/spout2_sender.hpp"
#include "bafx/windows/unique_handle.hpp"
#include "bafx/windows/wgc_background_sensor.hpp"

#include <d3d11_4.h>
#include <dcomp.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace bafx::fx
{

struct FrameSnapshot;

}

namespace bafx::windows
{

enum class FxOverlayProfile : std::uint8_t;

struct PixelF
{
    float red{0.0F};
    float green{0.0F};
    float blue{0.0F};
    float alpha{0.0F};
};

enum class GraphicsDriverType : std::uint8_t
{
    Hardware,
    Warp
};

enum class BackgroundCompositeStatus : std::uint8_t
{
    Inactive,
    WaitingForFrame,
    SizeMismatch,
    Stale,
    FutureTimestamp,
    WrongEpoch,
    InvalidContract,
    InvalidPolicy,
    CaptureFailed,
    LatchedFxOnly,
    Participating
};

enum class OutputResizeStatus : std::uint8_t
{
    Unchanged,
    Resized,
    DeviceRecovered
};

enum class OutputAdapterRetargetStatus : std::uint8_t
{
    Unchanged,
    RecreatedHardware,
    RecreatedWarpFallback
};

enum class OutputRenegotiationStatus : std::uint8_t
{
    RecreatedSameContract,
    ChangedWithinTransfer,
    ChangedToLinearScRgb,
    ChangedToSdr
};

struct OutputRenegotiationResult final
{
    OutputRenegotiationStatus status{
        OutputRenegotiationStatus::RecreatedSameContract};
    CompositionOutputPreference previousPreference{
        CompositionOutputPreference::ConservativeSdr};
    CompositionOutputPreference currentPreference{
        CompositionOutputPreference::ConservativeSdr};
    CompositionOutputState previous{};
    CompositionOutputState current{};
    bool deviceRecovered{false};
};

enum class BackgroundFramePoolRecreateStatus : std::uint8_t
{
    Recreated,
    Failed,
    DeviceRecovered,
    DeviceRecoveryFailed
};

enum class BackgroundCadenceRefreshStatus : std::uint8_t
{
    Inactive,
    WrongMonitor,
    TargetRate,
    ConservativeFallback
};

[[nodiscard]] constexpr std::string_view backgroundCadenceRefreshStatusName(
    const BackgroundCadenceRefreshStatus status) noexcept
{
    switch (status)
    {
    case BackgroundCadenceRefreshStatus::Inactive:
        return "inactive";
    case BackgroundCadenceRefreshStatus::WrongMonitor:
        return "wrong-monitor";
    case BackgroundCadenceRefreshStatus::TargetRate:
        return "target-rate";
    case BackgroundCadenceRefreshStatus::ConservativeFallback:
        return "conservative-fallback";
    }
    return "unknown";
}

struct BackgroundCadenceRefreshResult
{
    BackgroundCadenceRefreshStatus status{
        BackgroundCadenceRefreshStatus::Inactive};
    std::optional<DisplayRefreshRate> refreshRate{};
    // Producer throttling and sample freshness intentionally use different
    // rates above 60 Hz. Present remains owned by the swap-chain waitable.
    std::optional<DisplayRefreshRate> producerPolicyRefreshRate{};
    std::optional<DisplayRefreshRate> freshnessPolicyRefreshRate{};
    std::chrono::nanoseconds appliedPeriod{};
    WgcProducerCadenceState producerCadence{};
};

struct DeviceRecoveryDiagnostics
{
    std::chrono::nanoseconds total{};
    std::chrono::nanoseconds backgroundStop{};
};

struct GraphicsDeviceInfo
{
    GraphicsDriverType driverType{GraphicsDriverType::Hardware};
    std::wstring adapterDescription{};
    LUID adapterLuid{};
    std::uint32_t vendorId{0U};
    std::uint32_t deviceId{0U};
    std::uint32_t subsystemId{0U};
    std::uint32_t revision{0U};
    std::uint64_t dedicatedVideoMemory{0U};
    std::uint64_t dedicatedSystemMemory{0U};
    std::uint64_t sharedSystemMemory{0U};
    std::optional<std::uint64_t> driverVersion{};
    std::optional<LUID> requestedAdapterLuid{};
    HRESULT hardwareCreateResult{S_OK};
    D3D_FEATURE_LEVEL featureLevel{D3D_FEATURE_LEVEL_11_0};
    bool requestedAdapterFound{false};
    bool requestedAdapterMatched{false};
    // Keep the active swap-chain contract in the existing resource-domain
    // snapshot so every device rebuild refreshes support diagnostics atomically.
    CompositionOutputState output{};
    CompositionOutputPreference outputPreference{
        CompositionOutputPreference::ConservativeSdr};
    CompositionOutputPolicy outputPolicy{};
};

struct RoiFrameDiagnostics
{
    bafx::fx::FrameBoundsStatus visualBoundsStatus{
        bafx::fx::FrameBoundsStatus::Empty};
    bafx::core::RoiStatus planStatus{bafx::core::RoiStatus::Empty};
    bafx::core::RectI currentVisualBounds{};
    bafx::core::RectI dirtyRect{};
    bafx::core::RectI bloomOutput{};
    bafx::core::RectI alignedWork{};
    bafx::core::RectI presentDirtyRect{};
    std::uint32_t guardX{0U};
    std::uint32_t guardY{0U};
    std::uint32_t phasePeriod{0U};
    std::uint64_t fullScreenPixels{0U};
    std::uint64_t bloomOutputPixels{0U};
    std::uint64_t alignedWorkPixels{0U};
    std::uint64_t presentDirtyPixels{0U};
    bool currentVisualBoundsAvailable{false};
    bool dirtyRectAvailable{false};
    bool planAvailable{false};
    bool presentDirtyRectApplied{false};
    bool requested{false};
    bool prefilterApplied{false};
    std::uint64_t prefilterPixels{0U};
    FxActiveRoiPassDiagnostics primary{};
    FxActiveRoiPassDiagnostics recordingRebuild{};
    bafx::core::ActiveFxRoiStatus activeStatus{
        bafx::core::ActiveFxRoiStatus::Disabled};
    // Legacy aggregate retained while individual pass diagnostics carry the
    // exact renderer and dirty-present decisions.
    bool productionFullScreenFallback{true};
};

struct CompositionFrameDiagnostics
{
    std::uint64_t frameId{0U};
    RoiFrameDiagnostics roi{};
    WgcBackgroundDrainDiagnostics wgc{};
    FxRenderCpuDiagnostics fx{};
    BackgroundCompositeStatus backgroundStatus{
        BackgroundCompositeStatus::Inactive};
    std::uint64_t backgroundSnapshotEpoch{0U};
    std::uint64_t backgroundSnapshotGeneration{0U};
    std::chrono::nanoseconds roiPrepareCpu{};
    std::chrono::nanoseconds frameTotalCpu{};
    std::chrono::nanoseconds wgcDrainInclusiveCpu{};
    std::chrono::nanoseconds backgroundSnapshotSubmitCpu{};
    std::chrono::nanoseconds diagnosticReadbackCpu{};
    std::chrono::nanoseconds prePresentCpu{};
    std::chrono::nanoseconds presentCallCpu{};
    std::chrono::nanoseconds backgroundSampleAge{};
    std::int64_t presentReturnedQpc{0};
    std::uint32_t presentReturnedTickMilliseconds{0U};
    bool wgcActive{false};
    bool wgcDrainAttempted{false};
    bool wgcIdleDrainAttempted{false};
    bool wgcIdleDrainSkipped{false};
    bool backgroundSampleAgeValid{false};
    bool backgroundSnapshotRefreshAttempted{false};
    bool backgroundSnapshotRefreshed{false};
    bool backgroundParticipated{false};
    GpuTimestampPollResult gpuTimestampPoll{};
    GpuTimestampBeginStatus gpuTimestampBegin{
        GpuTimestampBeginStatus::Unavailable};
    GpuTimestampEndStatus gpuTimestampEnd{
        GpuTimestampEndStatus::NoActiveFrame};
    HRESULT gpuTimestampInitializationResult{E_FAIL};
    std::size_t gpuTimestampPendingFrames{0U};
    bool gpuTimestampProfilerAvailable{false};
    bool gpuTimestampCheckpointFailure{false};
};

// Returns a dirty-present region only for a fully verified steady ROI output.
// Warmup and fallback frames must publish the complete swap-chain surface.
[[nodiscard]] std::optional<bafx::core::RectI>
selectActiveFxPresentDirtyRect(
    const std::optional<bafx::core::UnityBloomPassRoiPlan>& passPlan,
    const FxActiveRoiPassDiagnostics& diagnostics,
    WindowSize outputSize) noexcept;

struct BackgroundSensorMaintenanceDiagnostics
{
    WgcBackgroundDrainDiagnostics wgc{};
    std::chrono::nanoseconds wgcDrainInclusiveCpu{};
    bool wgcActive{false};
    bool wgcDrainAttempted{false};
    bool wgcIdleDrainAttempted{false};
    bool wgcIdleDrainSkipped{false};
};

class CompositionRenderer final
{
public:
    CompositionRenderer(
        HWND window,
        WindowSize size,
        FxBloomSettings bloomSettings = {},
        WgcBackgroundStopObserver backgroundStopObserver = {},
        std::optional<LUID> requestedAdapterLuid = std::nullopt,
        CompositionOutputPolicy outputPolicy = compositionOutputPolicyFor(
            CompositionOutputPreference::ConservativeSdr));
    // Capture probes that only exercise the transport may omit monitor color
    // metadata. Desktop production code must use the policy overload above.
    CompositionRenderer(
        HWND window,
        WindowSize size,
        FxBloomSettings bloomSettings,
        WgcBackgroundStopObserver backgroundStopObserver,
        std::optional<LUID> requestedAdapterLuid,
        CompositionOutputPreference outputPreference);
    ~CompositionRenderer();

    CompositionRenderer(const CompositionRenderer&) = delete;
    CompositionRenderer& operator=(const CompositionRenderer&) = delete;

    // Capture lifecycle is owned by BackgroundCaptureTransition. Callers must
    // stop any active sensor before replacing output-size resources.
    [[nodiscard]] OutputResizeStatus resizeOutput(WindowSize size);
    // Adapter changes replace the whole D3D/DComp resource domain. WGC must be
    // stopped by the same owner transaction before this call.
    [[nodiscard]] OutputAdapterRetargetStatus retargetOutputAdapter(
        std::optional<LUID> requestedAdapterLuid);
    // Re-evaluate format and color-space support without replacing the D3D
    // device. Candidate resources are published only after DComp accepts the
    // new swap chain, so WGC and same-device FP16 snapshots remain valid.
    [[nodiscard]] OutputRenegotiationResult renegotiateOutput(
        CompositionOutputPolicy policy);
    [[nodiscard]] OutputRenegotiationResult renegotiateOutput(
        CompositionOutputPreference preference);
    // Rebuild the D3D/DComp resource domain once after device removal. WGC is
    // stopped first so no old-device frame or snapshot can cross the boundary.
    [[nodiscard]] bool tryRecoverDevice() noexcept;
    [[nodiscard]] std::string_view deviceRecoveryFailure() const noexcept;
    [[nodiscard]] DeviceRecoveryDiagnostics
        deviceRecoveryDiagnostics() const noexcept;
    [[nodiscard]] bool deviceRecoveryBudgetConsumed() const noexcept;
    [[nodiscard]] bool setBloomSettings(FxBloomSettings settings);
    void setActiveFxRoiEnabled(bool enabled) noexcept;
    [[nodiscard]] bool activeFxRoiEnabled() const noexcept;
    void setThemeColor(std::string_view themeColor);
    void setOverlayProfile(FxOverlayProfile profile);
    void setSpout2Enabled(bool enabled);
    [[nodiscard]] bool spout2Enabled() const noexcept;
    [[nodiscard]] std::string_view spout2SenderName() const noexcept;
    [[nodiscard]] Spout2SenderStatus spout2Status() const noexcept;
    [[nodiscard]] std::string_view spout2Error() const noexcept;
    // Refreshes the independent Spout2 sender without presenting a new
    // composition frame. This keeps OBS alive while the display swap chain is
    // idle or its frame-latency waitable is temporarily unsignaled.
    [[nodiscard]] bool sendSpout2Heartbeat() noexcept;
    // Clear the independent output even if DComp has no Present opportunity.
    void clearSpout2Output() noexcept;
    CompositionFrameDiagnostics renderFrame(
        const bafx::fx::FrameSnapshot& snapshot,
        bafx::core::MonotonicTime wallTime = bafx::core::MonotonicTime::zero(),
        bool requireCurrentBackground = false);
    // Keeps the bounded WGC queue fresh while the Host intentionally skips
    // rendering. This never creates a batch snapshot or presents a frame.
    [[nodiscard]] BackgroundSensorMaintenanceDiagnostics
        serviceBackgroundCapture(
            bafx::core::MonotonicTime wallTime =
                bafx::core::MonotonicTime::zero()) noexcept;
    // SPK-001 must exercise the production FP16 swap chain and DComp target
    // without reconstructing them in a second renderer. The returned pixel is
    // captured before Present so DWM observation can be compared independently.
    [[nodiscard]] PixelF presentCompositionProbeColor(PixelF color);
    [[nodiscard]] bool tryEnableBackgroundCapture(
        HMONITOR monitor,
        bool exclusionConfirmed,
        bool cursorExcluded = true,
        bool allowSystemBorder = false,
        bool borderlessAccessConfirmed = false,
        BackgroundCaptureRequest::ExclusionMode exclusionMode =
            BackgroundCaptureRequest::ExclusionMode::LegacyGlobal,
        const std::optional<DisplayRefreshRate>& refreshRate =
            std::nullopt) noexcept;
    [[nodiscard]] std::optional<WindowSize>
        pendingBackgroundFramePoolSize() const noexcept;
    [[nodiscard]] BackgroundFramePoolRecreateStatus
        tryRecreateBackgroundFramePool(WindowSize size) noexcept;
    void disableBackgroundCapture() noexcept;
    [[nodiscard]] bool backgroundCaptureActive() const noexcept;
    [[nodiscard]] bool backgroundCaptureRestartAllowed() const noexcept;
    [[nodiscard]] bool backgroundCaptureBorderHidden() const noexcept;
    [[nodiscard]] bool backgroundCaptureCursorExcluded() const noexcept;
    [[nodiscard]] WgcProducerCadenceState
        backgroundCaptureProducerCadence() const noexcept;
    [[nodiscard]] BackgroundCadenceRefreshResult
        backgroundCaptureCadence() const noexcept;
    [[nodiscard]] BackgroundCadenceRefreshResult
        refreshBackgroundCadence(
            HMONITOR monitor,
            const std::optional<DisplayRefreshRate>& refreshRate) noexcept;
    [[nodiscard]] WgcBackgroundResourceLedgerSnapshot
        backgroundResourceLedger() const noexcept;
    [[nodiscard]] WgcBackgroundStopDiagnostics
        takeBackgroundStopDiagnostics() noexcept;
    [[nodiscard]] std::optional<BackgroundSnapshotInvalidation>
        takeBackgroundSnapshotInvalidation() noexcept;
    [[nodiscard]] bool backgroundParticipatedInLastFrame() const noexcept;
    [[nodiscard]] BackgroundCompositeStatus backgroundCompositeStatus() const noexcept;
    [[nodiscard]] std::string_view backgroundCaptureFailure() const noexcept;
    [[nodiscard]] WgcSessionWindowExclusionState
        backgroundSessionWindowExclusion() const noexcept;
    void setReadbackDiagnostics(bool enabled);

    [[nodiscard]] HANDLE frameLatencyWaitableObject() const noexcept;
    [[nodiscard]] HANDLE deviceRemovedWaitableObject() const noexcept;
    [[nodiscard]] HRESULT deviceRemovedNotificationResult() const noexcept;
    [[nodiscard]] HRESULT deviceRemovedReason() const noexcept;
    [[nodiscard]] HANDLE backgroundFrameAvailableObject() const noexcept;
    [[nodiscard]] WindowSize outputSize() const noexcept;
    [[nodiscard]] D3D_FEATURE_LEVEL featureLevel() const noexcept;
    [[nodiscard]] const GraphicsDeviceInfo& deviceInfo() const noexcept;
    // Re-probes only the explicitly requested LUID. This is used to wake a
    // stable WARP fallback after its physical adapter reappears.
    [[nodiscard]] bool requestedAdapterPresent() const noexcept;
    [[nodiscard]] const CompositionOutputState& outputState() const noexcept;
    [[nodiscard]] CompositionOutputPreference outputPreference() const noexcept;
    [[nodiscard]] const CompositionOutputPolicy& outputPolicy() const noexcept;
    [[nodiscard]] std::optional<PixelF> lastCenterPixel() const noexcept;

private:
    [[nodiscard]] OutputRenegotiationResult renegotiateOutputOnce(
        CompositionOutputPolicy policy);
    void createDevice();
    void createDeviceResources();
    void collectDeviceInfo();
    void createSwapChain(WindowSize size);
    void createComposition(HWND window);
    void createRenderTarget();
    void createSpout2RecordingTarget();
    void registerDeviceRemovedNotification() noexcept;
    void unregisterDeviceRemovedNotification() noexcept;
    void presentSwapChain(
        std::optional<bafx::core::RectI> dirtyRect = std::nullopt);
    void releaseDeviceResources() noexcept;
    void resetBackgroundSnapshot(
        BackgroundSnapshotInvalidationReason reason,
        std::uint64_t frameId) noexcept;
    void releaseBackgroundSnapshotResources(
        BackgroundSnapshotInvalidationReason reason) noexcept;
    void stopBackgroundSensor() noexcept;
    [[nodiscard]] BackgroundSensorMaintenanceDiagnostics
        drainBackgroundSensor(
            bool hasDrawableContent,
            bafx::core::MonotonicTime wallTime,
            std::uint64_t frameId) noexcept;
    [[nodiscard]] bool captureBackgroundSnapshot(
        ID3D11ShaderResourceView* source,
        std::uint64_t frameId) noexcept;
    void captureCenterPixel();
    void setBackgroundCaptureFailure(std::string_view message) noexcept;
    void setDeviceRecoveryFailure(std::string_view message) noexcept;
    [[nodiscard]] bool tryCreateBackgroundSensor(
        const std::optional<DisplayRefreshRate>& refreshRate) noexcept;

    HWND window_{nullptr};
    Microsoft::WRL::ComPtr<ID3D11Device> device_{};
    Microsoft::WRL::ComPtr<ID3D11Device4> device4_{};
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_{};
    Microsoft::WRL::ComPtr<IDXGISwapChain3> swapChain_{};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer_{};
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> renderTarget_{};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> recordingTexture_{};
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> recordingRenderTarget_{};
    // WGC owns and reuses its latest texture. Keep a ping-pong pair of owned
    // copies: one is the previous accepted sample and the other receives the
    // temporal filter output before the pair is swapped.
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backgroundSnapshotTexture_{};
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> backgroundSnapshotRenderTarget_{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> backgroundSnapshotShaderResource_{};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backgroundCandidateTexture_{};
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> backgroundCandidateRenderTarget_{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> backgroundCandidateShaderResource_{};
    WindowSize backgroundSnapshotSize_{};
    std::uint64_t backgroundSnapshotEpoch_{0U};
    std::uint64_t backgroundSnapshotGeneration_{0U};
    bool backgroundSnapshotValid_{false};
    Microsoft::WRL::ComPtr<IDCompositionDevice> compositionDevice_{};
    Microsoft::WRL::ComPtr<IDCompositionTarget> compositionTarget_{};
    Microsoft::WRL::ComPtr<IDCompositionVisual> rootVisual_{};
    UniqueHandle frameLatencyHandle_{};
    UniqueHandle deviceRemovedHandle_{};
    DWORD deviceRemovedCookie_{0U};
    HRESULT deviceRemovedNotificationResult_{E_NOINTERFACE};
    bool deviceRemovedNotificationRegistered_{false};
    std::unique_ptr<GpuTimestampProfiler> gpuTimestampProfiler_{};
    std::unique_ptr<FxGpuRenderer> fxRenderer_{};
    std::unique_ptr<Spout2Sender> spout2Sender_{};
    bool spout2Enabled_{false};
    std::unique_ptr<WgcBackgroundSensor> backgroundSensor_{};
    std::optional<PixelF> lastCenterPixel_{};
    bafx::core::MonotonicTime backgroundRefreshPeriod_{};
    std::optional<DisplayRefreshRate> backgroundTargetRefreshRate_{};
    HMONITOR backgroundMonitor_{nullptr};
    std::uint64_t backgroundEpoch_{1U};
    bool backgroundCaptureRequested_{false};
    bool backgroundRequireSessionWindowExclusion_{false};
    bool backgroundCursorExcluded_{true};
    bool backgroundSystemBorderAllowed_{false};
    bafx::core::BackgroundPathLatch backgroundPathLatch_{};
    detail::WgcDrainPolicyState wgcDrainPolicyState_{};
    bool backgroundParticipatedInLastFrame_{false};
    BackgroundCompositeStatus backgroundCompositeStatus_{
        BackgroundCompositeStatus::Inactive};
    // Failure reporting is used by noexcept fallback paths. Keep it inline so
    // a diagnostic allocation can never terminate the render process.
    std::array<char, 512U> backgroundCaptureFailure_{};
    std::size_t backgroundCaptureFailureLength_{0U};
    std::array<char, 512U> deviceRecoveryFailure_{};
    std::size_t deviceRecoveryFailureLength_{0U};
    bool readbackDiagnosticsEnabled_{false};
    D3D_FEATURE_LEVEL featureLevel_{D3D_FEATURE_LEVEL_11_0};
    GraphicsDeviceInfo deviceInfo_{};
    FxBloomSettings bloomSettings_{};
    std::string themeColor_{"#4ca7ff"};
    FxOverlayProfile overlayProfile_{FxOverlayProfile::FxOnlyFallback};
    std::optional<bafx::core::RectI> previousVisualBounds_{};
    bool activeFxRoiEnabled_{false};
    WindowSize size_{};
    std::shared_ptr<WgcBackgroundResourceLedger> backgroundResourceLedger_{};
    std::shared_ptr<WgcSessionWindowExclusionState>
        backgroundSessionWindowExclusionState_{};
    WgcBackgroundStopObserver backgroundStopObserver_{};
    detail::WgcBackgroundStopMailbox backgroundStopMailbox_{};
    detail::BackgroundSnapshotInvalidationMailbox
        backgroundSnapshotInvalidationMailbox_{};
    std::uint64_t frameId_{0U};
    bool deviceRecoveryAttempted_{false};
    bool backgroundCaptureAfterRecoveryAllowed_{true};
    DeviceRecoveryDiagnostics deviceRecoveryDiagnostics_{};
    std::optional<LUID> requestedAdapterLuid_{};
    CompositionOutputPolicy outputPolicy_{};
};

}
