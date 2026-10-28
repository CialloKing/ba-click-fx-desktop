#pragma once

#include "bafx/core/background_freshness.hpp"
#include "bafx/windows/overlay_window.hpp"

#include <d3d11.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace bafx::windows
{

struct WgcBackgroundResourceLedgerSnapshot
{
    std::uint64_t framesAcquired{0U};
    std::uint64_t framesClosed{0U};
    std::uint64_t framePoolsCreated{0U};
    std::uint64_t framePoolsClosed{0U};
    std::uint64_t framePoolsRecreated{0U};
    std::uint64_t sessionsCreated{0U};
    std::uint64_t sessionsClosed{0U};
    std::uint64_t frameArrivedRegistrations{0U};
    std::uint64_t frameArrivedUnregistrations{0U};
    std::uint64_t itemClosedRegistrations{0U};
    std::uint64_t itemClosedUnregistrations{0U};
    std::uint64_t liveFrames{0U};
    std::uint64_t liveFramePools{0U};
    std::uint64_t liveSessions{0U};
    std::uint64_t liveFrameArrivedRegistrations{0U};
    std::uint64_t liveItemClosedRegistrations{0U};
    std::uint64_t failures{0U};

    [[nodiscard]] bool allReleased() const noexcept;
};

enum class WgcSessionWindowExclusionStatus : std::uint8_t
{
    NotRequested,
    Applied,
    InterfaceUnavailable,
    Rejected,
    CompileTimeUnavailable
};

enum class WgcSessionWindowExclusionProbeStatus : std::uint8_t
{
    NotRun,
    Succeeded,
    Failed
};

[[nodiscard]] bool wgcSessionWindowExclusionCompileSupport() noexcept;

struct WgcSessionWindowExclusionState final
{
    WgcSessionWindowExclusionStatus status{
        WgcSessionWindowExclusionStatus::NotRequested};
    bool compileSupport{wgcSessionWindowExclusionCompileSupport()};
    WgcSessionWindowExclusionProbeStatus runtimeProbe{
        WgcSessionWindowExclusionProbeStatus::NotRun};
    std::optional<HRESULT> runtimeResult{};
    std::string_view failureStage{};
    // No value means the API was not called, including steps after a failure.
    std::optional<HRESULT> displaySessionQueryResult{};
    std::optional<HRESULT> sessionIterationQueryResult{};
    std::optional<HRESULT> windowIdResult{};
    std::optional<HRESULT> setResult{};
    std::optional<HRESULT> getResult{};
    std::optional<HRESULT> sessionIterationResult{};
    std::optional<HRESULT> frameQueryResult{};
    std::optional<HRESULT> frameIterationResult{};
    std::uint64_t requestedWindowId{0U};
    std::uint64_t observedWindowId{0U};
    std::uint64_t setIteration{0U};
    std::uint64_t sessionIteration{0U};
    std::uint64_t lastFrameIteration{0U};
    std::uint64_t rejectedFrameCount{0U};
    std::uint64_t consecutiveRejectedFrameCount{0U};
    bool windowIdRoundTripConfirmed{false};
    bool frameIterationConfirmed{false};
};

[[nodiscard]] std::string_view wgcSessionWindowExclusionStatusName(
    WgcSessionWindowExclusionStatus status) noexcept;

[[nodiscard]] std::string wgcSessionWindowExclusionDiagnostic(
    const WgcSessionWindowExclusionState& state);

namespace detail
{

[[nodiscard]] bool sessionWindowExclusionFrameMatches(
    bool required,
    HRESULT frameQueryResult,
    HRESULT frameIterationResult,
    std::uint64_t expectedIteration,
    std::uint64_t frameIteration) noexcept;

[[nodiscard]] bool observeSessionWindowExclusionFrame(
    WgcSessionWindowExclusionState& state,
    HRESULT frameQueryResult,
    HRESULT frameIterationResult,
    std::uint64_t frameIteration) noexcept;

}

enum class WgcBackgroundStopStage : std::uint8_t
{
    Stop,
    FrameArrivedUnregister,
    ItemClosedUnregister,
    SessionClose,
    FramePoolClose
};

enum class WgcBackgroundStopStageState : std::uint8_t
{
    Begin,
    Succeeded,
    Failed
};

struct WgcBackgroundStopProgress
{
    WgcBackgroundStopStage stage{WgcBackgroundStopStage::Stop};
    WgcBackgroundStopStageState state{WgcBackgroundStopStageState::Begin};
    DWORD ownerThreadId{0U};
    DWORD callerThreadId{0U};

    [[nodiscard]] bool ownerThreadMatched() const noexcept
    {
        return ownerThreadId == callerThreadId;
    }
};

using WgcBackgroundStopProgressCallback = void (*)(
    const void* context,
    const WgcBackgroundStopProgress& progress) noexcept;

struct WgcBackgroundStopObserver
{
    const void* context{nullptr};
    WgcBackgroundStopProgressCallback callback{nullptr};

    void notify(const WgcBackgroundStopProgress& progress) const noexcept
    {
        if (callback != nullptr)
        {
            callback(context, progress);
        }
    }
};

struct WgcBackgroundStopDiagnostics;

using WgcBackgroundStopResultCallback = void (*)(
    const void* context,
    const WgcBackgroundStopDiagnostics& diagnostics) noexcept;

struct WgcBackgroundStopResultObserver
{
    const void* context{nullptr};
    WgcBackgroundStopResultCallback callback{nullptr};

    void notify(const WgcBackgroundStopDiagnostics& diagnostics) const noexcept
    {
        if (callback != nullptr)
        {
            callback(context, diagnostics);
        }
    }
};

[[nodiscard]] std::string_view wgcBackgroundStopStageName(
    WgcBackgroundStopStage stage) noexcept;
[[nodiscard]] std::string_view wgcBackgroundStopStageStateName(
    WgcBackgroundStopStageState state) noexcept;

// Keep the production lifecycle evidence in the same stable key/value form
// as the support log.  The formatter is also used by offline tests so a
// future resource can not silently disappear from diagnostics.
[[nodiscard]] std::string wgcBackgroundResourceLedgerDiagnostic(
    const WgcBackgroundResourceLedgerSnapshot& snapshot);

class WgcBackgroundResourceLedger final
{
public:
    [[nodiscard]] WgcBackgroundResourceLedgerSnapshot snapshot() const noexcept;

private:
    friend class WgcBackgroundSensor;

    std::atomic<std::uint64_t> framesAcquired_{0U};
    std::atomic<std::uint64_t> framesClosed_{0U};
    std::atomic<std::uint64_t> framePoolsCreated_{0U};
    std::atomic<std::uint64_t> framePoolsClosed_{0U};
    std::atomic<std::uint64_t> framePoolsRecreated_{0U};
    std::atomic<std::uint64_t> sessionsCreated_{0U};
    std::atomic<std::uint64_t> sessionsClosed_{0U};
    std::atomic<std::uint64_t> frameArrivedRegistrations_{0U};
    std::atomic<std::uint64_t> frameArrivedUnregistrations_{0U};
    std::atomic<std::uint64_t> itemClosedRegistrations_{0U};
    std::atomic<std::uint64_t> itemClosedUnregistrations_{0U};
    std::atomic<std::uint64_t> liveFrames_{0U};
    std::atomic<std::uint64_t> liveFramePools_{0U};
    std::atomic<std::uint64_t> liveSessions_{0U};
    std::atomic<std::uint64_t> liveFrameArrivedRegistrations_{0U};
    std::atomic<std::uint64_t> liveItemClosedRegistrations_{0U};
    std::atomic<std::uint64_t> failures_{0U};
};

struct WgcBackgroundSensorOptions
{
    std::uint64_t epoch{1U};
    bool excludesOwnOverlay{false};
    // Cursor capture is optional because older Windows builds may not expose
    // IGraphicsCaptureSession2. The product default keeps this enabled.
    bool cursorExcluded{true};
    // Windows may require a visible privacy border for WGC. Keep it opt-in so
    // the default desktop experience falls back instead of showing a yellow frame.
    bool allowSystemBorder{false};
    // A caller-owned ledger keeps constructor-failure evidence available to
    // hardware collectors after a sensor instance fails to materialize.
    std::shared_ptr<WgcBackgroundResourceLedger> resourceLedger{};
    // Hardware probes can require an explicit enable/disable write and
    // readback. Product callers leave this unset to preserve old-OS fallback.
    std::optional<bool> cursorCaptureEnabledOverride{};
    // Windows 11 24H2 can throttle the producer itself. Older systems keep
    // the complete binary and use the renderer's bounded consumer cadence.
    std::optional<bafx::core::MonotonicTime> minimumUpdateInterval{};
    // Called synchronously immediately before and after each uncancellable
    // WinRT stop operation. The observer must return promptly.
    WgcBackgroundStopObserver stopObserver{};
    // Publish the aggregate synchronously even when sensor construction fails
    // after owning WinRT resources. The observer must return promptly because
    // the partially built object cannot be queried after this callback.
    WgcBackgroundStopResultObserver stopResultObserver{};
    // Session-local exclusion keeps the Overlay visible to external capture
    // while this sensor receives only the desktop beneath its own HWND.
    bool requireSessionWindowExclusion{false};
    HWND excludedWindow{nullptr};
    // Keep capability and failure evidence alive if construction rolls back
    // before a WgcBackgroundSensor object can be published. These fields stay
    // at the end to preserve existing positional aggregate initializers.
    std::shared_ptr<WgcSessionWindowExclusionState>
        sessionWindowExclusionState{};
};

enum class WgcProducerCadenceStatus : std::uint8_t
{
    NotRequested,
    Applied,
    InterfaceUnavailable,
    Rejected
};

struct WgcProducerCadenceState final
{
    WgcProducerCadenceStatus status{
        WgcProducerCadenceStatus::NotRequested};
    bafx::core::MonotonicTime requested{};
    bafx::core::MonotonicTime applied{};
    HRESULT result{S_FALSE};
};

struct WgcBackgroundSample
{
    // The sensor owns this view. It remains valid until stop or a size change.
    ID3D11ShaderResourceView* texture{nullptr};
    bafx::core::BackgroundFrameStamp stamp{};
    WindowSize size{};
    std::uint64_t generation{0U};
};

struct WgcBackgroundSessionCapabilities
{
    // A false value is accepted only when allowSystemBorder was requested;
    // otherwise sensor construction fails before StartCapture.
    bool borderHidden{false};
    bool cursorExcluded{false};
    bool cursorCaptureEnabled{false};
    bool cursorControlConfirmed{false};
    WgcSessionWindowExclusionState sessionWindowExclusion{};
    WgcProducerCadenceState producerCadence{};
};

[[nodiscard]] std::string_view wgcProducerCadenceStatusName(
    WgcProducerCadenceStatus status) noexcept;

enum class WgcBackgroundDrainStatus : std::uint8_t
{
    NoFrame,
    Updated,
    ReconfigureRequired,
    Stopped
};

struct WgcBackgroundDrainDiagnostics
{
    WgcBackgroundDrainStatus status{WgcBackgroundDrainStatus::NoFrame};
    std::uint32_t framesAcquired{0U};
    std::uint32_t framesSuperseded{0U};
    std::uint32_t timestampRejectedFrames{0U};
    std::uint32_t configurationIterationRejectedFrames{0U};
    bool ownedCopySubmitted{false};
    bool accepted{false};
    std::uint64_t epoch{0U};
    std::uint64_t frameArrivedCallbacksTotal{0U};
    std::uint64_t acceptedGeneration{0U};
    HRESULT frameConfigurationQueryResult{S_FALSE};
    HRESULT frameConfigurationIterationResult{S_FALSE};
    std::uint64_t expectedFrameConfigurationIteration{0U};
    std::uint64_t frameConfigurationIteration{0U};
    std::uint64_t configurationIterationRejectedFramesTotal{0U};
    std::uint64_t configurationIterationConsecutiveRejectedFrames{0U};
    bool frameConfigurationIterationConfirmed{false};
    // This is only the CPU duration of issuing CopySubresourceRegion.
    std::chrono::nanoseconds acquireCpu{};
    std::chrono::nanoseconds closeCpu{};
    std::chrono::nanoseconds ownedCopySubmitCpu{};
};

struct WgcBackgroundTransportSnapshot
{
    std::uint64_t epoch{0U};
    std::uint64_t frameArrivedCallbacksTotal{0U};
    std::uint64_t acceptedGeneration{0U};
    bool running{false};
    bool itemClosed{false};
};

struct WgcBackgroundStopDiagnostics
{
    std::chrono::nanoseconds frameArrivedUnregister{};
    std::chrono::nanoseconds itemClosedUnregister{};
    std::chrono::nanoseconds sessionClose{};
    std::chrono::nanoseconds framePoolClose{};
    std::chrono::nanoseconds total{};
    bool sensorPresent{false};
    bool frameArrivedUnregisterFailed{false};
    bool itemClosedUnregisterFailed{false};
    bool sessionCloseFailed{false};
    bool framePoolCloseFailed{false};
    bool ownerThreadMismatch{false};
    bool completed{false};
    bool overallSucceeded{false};
    bool deferredReport{false};
};

[[nodiscard]] std::string wgcBackgroundStopDiagnostic(
    const WgcBackgroundStopDiagnostics& diagnostics);

namespace detail
{

// A render-side failure can stop WGC before the Host enters its cleanup
// transaction. Preserve that one meaningful result until the logger consumes
// it; the transaction's required no-sensor stop must not erase the evidence.
class WgcBackgroundStopMailbox final
{
public:
    void record(WgcBackgroundStopDiagnostics diagnostics) noexcept;
    void recordNoSensor() noexcept;
    [[nodiscard]] WgcBackgroundStopDiagnostics take() noexcept;
    [[nodiscard]] bool restartAllowed() const noexcept;
    [[nodiscard]] WgcBackgroundStopResultObserver resultObserver() noexcept;

private:
    static void observeResult(
        const void* context,
        const WgcBackgroundStopDiagnostics& diagnostics) noexcept;

    WgcBackgroundStopDiagnostics diagnostics_{};
    bool sensorStopPending_{false};
    bool restartBlocked_{false};
};

}

class WgcBackgroundSensor final
{
public:
    WgcBackgroundSensor(
        ID3D11Device* device,
        HMONITOR monitor,
        WgcBackgroundSensorOptions options = {});
    WgcBackgroundSensor(
        ID3D11Device* device,
        HWND window,
        WgcBackgroundSensorOptions options = {});
    ~WgcBackgroundSensor();

    WgcBackgroundSensor(const WgcBackgroundSensor&) = delete;
    WgcBackgroundSensor& operator=(const WgcBackgroundSensor&) = delete;

    [[nodiscard]] static bool isSupported() noexcept;

    // Must be called by the owner of the D3D11 immediate context.
    [[nodiscard]] WgcBackgroundDrainStatus drainLatest(
        ID3D11DeviceContext* context);
    [[nodiscard]] WgcBackgroundDrainDiagnostics drainLatestDetailed(
        ID3D11DeviceContext* context);
    [[nodiscard]] std::optional<WindowSize> pendingFramePoolSize() const noexcept;
    // Must run on the same owner that drains and uses the immediate context.
    void recreateFramePool(WindowSize size);
    [[nodiscard]] std::optional<WgcBackgroundSample> latestSample() const noexcept;
    // The render owner can observe producer progress between bounded drains
    // without touching the capture queue or issuing an immediate-context copy.
    [[nodiscard]] WgcBackgroundTransportSnapshot transportSnapshot() const noexcept;
    [[nodiscard]] std::uint64_t expectedEpoch() const noexcept;
    [[nodiscard]] WgcBackgroundSessionCapabilities capabilities() const noexcept;
    [[nodiscard]] WgcProducerCadenceState configureMinimumUpdateInterval(
        bafx::core::MonotonicTime interval) noexcept;
    [[nodiscard]] WgcBackgroundResourceLedgerSnapshot resourceLedger() const noexcept;
    [[nodiscard]] WgcBackgroundStopDiagnostics stopDiagnostics() const noexcept;
    [[nodiscard]] HANDLE frameAvailableObject() const noexcept;
    [[nodiscard]] bool running() const noexcept;

    void stop() noexcept;

private:
    enum class ResourceLedgerEvent : std::uint8_t;
    static void recordResourceLedgerEvent(
        const std::shared_ptr<WgcBackgroundResourceLedger>& ledger,
        ResourceLedgerEvent event) noexcept;

    struct Implementation;
    std::unique_ptr<Implementation> implementation_;
};

}
