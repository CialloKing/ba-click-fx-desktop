#include "bafx/windows/overlay_window.hpp"

#include "bafx/windows/error.hpp"

#include <dbt.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace bafx::windows
{
namespace
{

constexpr wchar_t windowClassName[] = L"BaClickFxDesktopOverlay";
constexpr UINT notificationIconIdentifier = 0xBAF2U;
constexpr UINT notificationExitCommandIdentifier = 0xBAF3U;
constexpr UINT notificationIconMessage = WM_APP + 1U;
// WM_COLORSPACECHANGE is a stable Windows message ABI that may be absent from
// an older build SDK. The runtime still delivers 0x032D when its output color
// contract changes, so every build must keep this fallback listener.
constexpr UINT colorSpaceChangeMessage = 0x032DU;
constexpr std::size_t maximumPendingPointerEvents = 2048U;
constexpr std::size_t pointerEventCompactionThreshold = 256U;
// WDA_EXCLUDEFROMCAPTURE was added after the original Windows 10 SDK. Its
// Win32 value is stable, so keep the build contract independent of SDK age and
// let SetWindowDisplayAffinity decide support on the target system.
constexpr DWORD excludeFromCaptureAffinity = 0x00000011UL;
constexpr GUID consoleDisplayStateSetting{
    0x6FE69556,
    0x704A,
    0x47A0,
    {0x8F, 0x24, 0xC2, 0x8D, 0x93, 0x6F, 0xDA, 0x47}};

[[nodiscard]] constexpr std::uint8_t rawPointerButtonMask(
    const RawPointerButton button) noexcept
{
    return static_cast<std::uint8_t>(1U << static_cast<std::uint8_t>(button));
}

[[nodiscard]] std::uint32_t checkedDimension(const LONG value)
{
    if (value <= 0)
    {
        throw std::invalid_argument("Overlay bounds must have positive dimensions");
    }
    return static_cast<std::uint32_t>(value);
}

[[nodiscard]] DWORD applyExtendedStyle(
    const HWND window,
    const LONG_PTR extendedStyle) noexcept
{
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR previous = SetWindowLongPtrW(
        window,
        GWL_EXSTYLE,
        extendedStyle);
    const DWORD styleError = GetLastError();
    if (previous == 0 && styleError != ERROR_SUCCESS)
    {
        return styleError;
    }
    if (!SetWindowPos(
            window,
            nullptr,
            0,
            0,
            0,
            0,
            SWP_FRAMECHANGED
                | SWP_NOACTIVATE
                | SWP_NOMOVE
                | SWP_NOSIZE
                | SWP_NOZORDER))
    {
        return GetLastError();
    }
    return ERROR_SUCCESS;
}

[[nodiscard]] std::optional<DWORD> consoleDisplayState(
    const LPARAM lParam) noexcept
{
    const auto* const setting =
        reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
    if (setting == nullptr
        || !IsEqualGUID(setting->PowerSetting, consoleDisplayStateSetting)
        || setting->DataLength < sizeof(DWORD))
    {
        return std::nullopt;
    }

    DWORD state = 0U;
    std::memcpy(&state, setting->Data, sizeof(state));
    return state;
}

}

RawPointerButtonMerger::RawPointerButtonMerger(
    const PointerButtonPolicy policy) noexcept
    : policy_(policy)
{
}

PointerButtonMergeResult RawPointerButtonMerger::update(
    const RawPointerButton button,
    const bool down) noexcept
{
    const std::uint8_t buttonMask = rawPointerButtonMask(button);
    const bool wasDown = (physicalDownMask_ & buttonMask) != 0U;
    if (down)
    {
        physicalDownMask_ |= buttonMask;
        if (!wasDown && (enabledMask() & buttonMask) != 0U)
        {
            participatingDownMask_ |= buttonMask;
            if (!held_)
            {
                held_ = true;
                return PointerButtonMergeResult::Down;
            }
        }
        return PointerButtonMergeResult::None;
    }

    physicalDownMask_ &= static_cast<std::uint8_t>(~buttonMask);
    participatingDownMask_ &= static_cast<std::uint8_t>(~buttonMask);
    if (held_ && participatingDownMask_ == 0U)
    {
        held_ = false;
        return PointerButtonMergeResult::Up;
    }
    return PointerButtonMergeResult::None;
}

bool RawPointerButtonMerger::setPolicy(
    const PointerButtonPolicy policy) noexcept
{
    policy_ = policy;
    participatingDownMask_ &= enabledMask();
    if (held_ && participatingDownMask_ == 0U)
    {
        // A policy edit is not a physical button release. End the old stroke
        // with Cancel. The participation mask stays clear so re-enabling a
        // physically held button cannot influence a later stroke.
        held_ = false;
        return true;
    }
    return false;
}

bool RawPointerButtonMerger::reset() noexcept
{
    const bool wasHeld = held_;
    physicalDownMask_ = 0U;
    participatingDownMask_ = 0U;
    held_ = false;
    return wasHeld;
}

bool RawPointerButtonMerger::held() const noexcept
{
    return held_;
}

std::uint8_t RawPointerButtonMerger::enabledMask() const noexcept
{
    std::uint8_t mask = 0U;
    if (policy_.left)
    {
        mask |= rawPointerButtonMask(RawPointerButton::Left);
    }
    if (policy_.right)
    {
        mask |= rawPointerButtonMask(RawPointerButton::Right);
    }
    if (policy_.middle)
    {
        mask |= rawPointerButtonMask(RawPointerButton::Middle);
    }
    return mask;
}

std::vector<PointerEvent> coalescePointerMoves(
    std::vector<PointerEvent> events) noexcept
{
    std::size_t writeIndex = 0U;
    for (const PointerEvent& event : events)
    {
        if (event.kind == PointerEventKind::Move
            && writeIndex > 0U
            && events[writeIndex - 1U].kind == PointerEventKind::Move)
        {
            // Keep the latest queued position without crossing a button or
            // cancellation edge. Frame-level Unity input state remains a
            // separate desktop-owner contract after this edge compaction.
            events[writeIndex - 1U] = event;
            continue;
        }
        events[writeIndex] = event;
        ++writeIndex;
    }
    events.resize(writeIndex);
    return events;
}

std::vector<PointerEvent> compactPointerEventBacklog(
    std::vector<PointerEvent> events) noexcept
{
    return coalescePointerMoves(std::move(events));
}

PointerFrameSnapshot PointerFrameAdapter::consume(
    const std::span<const PointerEvent> events)
{
    PointerFrameSnapshot frame{};
    frame.heldBefore = held_;

    for (const PointerEvent& event : events)
    {
        if (event.kind != PointerEventKind::Cancel)
        {
            // Even a duplicate edge carries the newest cursor sample. The
            // desktop host can therefore use one final frame position without
            // treating the duplicate as another state transition.
            frame.latestNonCancelSample = event;
        }

        switch (event.kind)
        {
        case PointerEventKind::Move:
            frame.latestMoveSample = event;
            if (held_)
            {
                frame.hasFinalHeldMove = true;
            }
            else
            {
                frame.hasFinalFreeMove = true;
            }
            break;

        case PointerEventKind::LeftButtonDown:
            if (!held_)
            {
                held_ = true;
                frame.hasFinalFreeMove = false;
                frame.hasFinalHeldMove = false;
                frame.edges.push_back(PointerFrameEdge{event.kind, event});
            }
            break;

        case PointerEventKind::LeftButtonUp:
            if (held_)
            {
                held_ = false;
                frame.hasFinalFreeMove = false;
                frame.hasFinalHeldMove = false;
                frame.edges.push_back(PointerFrameEdge{event.kind, event});
            }
            break;

        case PointerEventKind::Cancel:
            // Cancellation is also a frame boundary while already free: the
            // host must be able to retire ambient input before any later move.
            held_ = false;
            frame.hasFinalFreeMove = false;
            frame.hasFinalHeldMove = false;
            frame.edges.push_back(PointerFrameEdge{event.kind, event});
            break;
        }
    }

    frame.heldAfter = held_;
    return frame;
}

bool PointerFrameAdapter::held() const noexcept
{
    return held_;
}

bool CaptureExclusionStatus::confirmed() const noexcept
{
    return setSucceeded
        && querySucceeded
        && observedAffinity == requestedAffinity;
}

bool CaptureExclusionQueryStatus::confirmed() const noexcept
{
    return querySucceeded && observedAffinity == expectedAffinity;
}

OverlayWindow::OverlayWindow(
    HINSTANCE instance,
    const RECT bounds,
    const std::wstring_view title,
    const RawMouseRegistration rawMouseRegistration)
    : OverlayWindow(
          instance,
          bounds,
          title,
          OverlayWindowOptions::hostShell(rawMouseRegistration))
{
}

OverlayWindow::OverlayWindow(
    HINSTANCE instance,
    const RECT bounds,
    const std::wstring_view title,
    const OverlayWindowOptions options)
    : instance_(instance),
      role_(options.role),
      pointerButtons_(options.pointerButtons)
{
    if (role_ != OverlayWindowRole::HostShell
        && role_ != OverlayWindowRole::RenderSurface)
    {
        throw std::invalid_argument("Overlay window role is not recognized");
    }

    registerWindowClass(instance_);

    const LONG width = bounds.right - bounds.left;
    const LONG height = bounds.bottom - bounds.top;
    size_ = WindowSize{checkedDimension(width), checkedDimension(height)};

    // Cross-process hit testing does not reliably honor HTTRANSPARENT alone.
    // Keep the layered style so the full-screen overlay can never trap desktop input;
    // capture exclusion remains optional and falls back to FX-only when unavailable.
    const DWORD extendedStyle = WS_EX_NOACTIVATE
        | WS_EX_TOOLWINDOW
        | WS_EX_TOPMOST
        | WS_EX_LAYERED
        | WS_EX_TRANSPARENT
        | WS_EX_NOREDIRECTIONBITMAP;
    const std::wstring ownedTitle(title);
    window_ = CreateWindowExW(
        extendedStyle,
        windowClassName,
        ownedTitle.c_str(),
        WS_POPUP,
        bounds.left,
        bounds.top,
        width,
        height,
        nullptr,
        nullptr,
        instance_,
        this);
    if (window_ == nullptr)
    {
        throwLastError("CreateWindowExW");
    }

    try
    {
        if (role_ == OverlayWindowRole::HostShell)
        {
            pendingPointerEvents_.reserve(64);
            registerDisplayPowerNotification();
            if (options.rawMouseRegistration == RawMouseRegistration::Enabled)
            {
                registerRawMouse();
            }
            taskbarCreatedMessage_ = RegisterWindowMessageW(L"TaskbarCreated");
            addNotificationIcon();
        }
    }
    catch (...)
    {
        // A throwing constructor does not run the destructor. Release every
        // process-global registration acquired after CreateWindowExW before
        // propagating the original initialization failure.
        releaseHostShellRegistrations(window_);
        if (window_ != nullptr)
        {
            const HWND window = window_;
            DestroyWindow(window);
            window_ = nullptr;
        }
        throw;
    }
}

OverlayWindow::~OverlayWindow()
{
    releaseHostShellRegistrations(window_);
    if (window_ != nullptr)
    {
        const HWND window = window_;
        DestroyWindow(window);
        window_ = nullptr;
    }
}

HWND OverlayWindow::handle() const noexcept
{
    return window_;
}

WindowSize OverlayWindow::size() const noexcept
{
    return size_;
}

RECT OverlayWindow::bounds() const
{
    if (window_ == nullptr)
    {
        throw std::runtime_error("Overlay window is not available");
    }

    RECT bounds{};
    if (GetWindowRect(window_, &bounds) == FALSE)
    {
        throwLastError("GetWindowRect(overlay bounds)");
    }
    return bounds;
}

OverlayWindowRole OverlayWindow::role() const noexcept
{
    return role_;
}

std::uint32_t OverlayWindow::effectiveDpi() const noexcept
{
    constexpr std::uint32_t defaultDpi = 96U;
    if (window_ == nullptr)
    {
        return defaultDpi;
    }

    const UINT dpi = GetDpiForWindow(window_);
    if (dpi != 0U)
    {
        return static_cast<std::uint32_t>(dpi);
    }

    // GetDpiForWindow can return zero while a window is being destroyed. Keep
    // diagnostics deterministic and avoid exposing an invalid scale factor.
    const UINT systemDpi = GetDpiForSystem();
    return systemDpi == 0U
        ? defaultDpi
        : static_cast<std::uint32_t>(systemDpi);
}

bool OverlayWindow::closeRequested() const noexcept
{
    return closeRequested_;
}

ExitUiStatus OverlayWindow::exitUiStatus() const noexcept
{
    return ExitUiStatus{notificationIconAdded_};
}

CaptureExclusionStatus OverlayWindow::setCaptureExcluded(
    const bool excluded) noexcept
{
    CaptureExclusionStatus status{};
    status.requestedAffinity = excluded
        ? excludeFromCaptureAffinity
        : WDA_NONE;
    if (window_ == nullptr)
    {
        status.setError = ERROR_INVALID_WINDOW_HANDLE;
        status.queryError = ERROR_INVALID_WINDOW_HANDLE;
        return status;
    }

    const auto applyAffinity = [this, &status]() noexcept
    {
        SetLastError(ERROR_SUCCESS);
        status.setSucceeded = SetWindowDisplayAffinity(
            window_,
            status.requestedAffinity) != FALSE;
        status.setError = status.setSucceeded ? ERROR_SUCCESS : GetLastError();
    };

    SetLastError(ERROR_SUCCESS);
    const LONG_PTR originalStyle = GetWindowLongPtrW(window_, GWL_EXSTYLE);
    const DWORD readStyleError = GetLastError();
    const bool styleAvailable = originalStyle != 0
        || readStyleError == ERROR_SUCCESS;
    const bool transitionLayered = excluded
        && styleAvailable
        && (originalStyle & WS_EX_LAYERED) != 0;
    if (!styleAvailable)
    {
        status.setError = readStyleError;
    }
    else if (!transitionLayered)
    {
        applyAffinity();
    }
    else
    {
        // Windows 10 rejects first-time capture exclusion on a layered HWND.
        // Establish affinity before restoring the style required for reliable
        // cross-process click-through; the effective value survives the change.
        const DWORD removeError = applyExtendedStyle(
            window_,
            originalStyle & ~static_cast<LONG_PTR>(WS_EX_LAYERED));
        if (removeError == ERROR_SUCCESS)
        {
            applyAffinity();
        }
        else
        {
            status.setError = removeError;
        }

        const DWORD restoreError = applyExtendedStyle(window_, originalStyle);
        if (restoreError != ERROR_SUCCESS)
        {
            status.setSucceeded = false;
            status.setError = restoreError;
        }
        else if (status.setSucceeded)
        {
            // Reapply after the transition so success describes the final HWND.
            applyAffinity();
        }
    }

    // Set may report success while an older compositor applies WDA_MONITOR.
    // Always query the effective value before trusting capture exclusion.
    const CaptureExclusionQueryStatus query =
        queryCaptureExcluded(excluded);
    status.observedAffinity = query.observedAffinity;
    status.queryError = query.queryError;
    status.querySucceeded = query.querySucceeded;
    return status;
}

CaptureExclusionQueryStatus OverlayWindow::queryCaptureExcluded(
    const bool excluded) const noexcept
{
    CaptureExclusionQueryStatus status{};
    status.expectedAffinity = excluded
        ? excludeFromCaptureAffinity
        : WDA_NONE;
    if (window_ == nullptr)
    {
        status.queryError = ERROR_INVALID_WINDOW_HANDLE;
        return status;
    }

    SetLastError(ERROR_SUCCESS);
    status.querySucceeded = GetWindowDisplayAffinity(
        window_,
        &status.observedAffinity) != FALSE;
    if (!status.querySucceeded)
    {
        status.queryError = GetLastError();
    }
    return status;
}

std::optional<DisplayTopologyChange>
OverlayWindow::takeDisplayTopologyChange() noexcept
{
    return std::exchange(pendingDisplayTopologyChange_, std::nullopt);
}

bool OverlayWindow::takeDisplayColorChange() noexcept
{
    const bool pending = displayColorChangePending_;
    displayColorChangePending_ = false;
    return pending;
}

std::optional<WindowSize> OverlayWindow::takePendingResize() noexcept
{
    return std::exchange(pendingResize_, std::nullopt);
}

WindowResizeDiagnostics OverlayWindow::takeWindowResizeDiagnostics() noexcept
{
    return std::exchange(
        resizeDiagnostics_,
        WindowResizeDiagnostics{});
}

bool OverlayWindow::pointerEventsPending() const noexcept
{
    return !pendingPointerEvents_.empty();
}

std::vector<PointerEvent> OverlayWindow::takePointerEvents() noexcept
{
    std::vector<PointerEvent> events;
    takePointerEvents(events);
    return events;
}

void OverlayWindow::takePointerEvents(std::vector<PointerEvent>& events) noexcept
{
    events.clear();
    events.swap(pendingPointerEvents_);
    pendingPointerEvents_.reserve(64);
    if (events.size() > pointerEventCompactionThreshold)
    {
        const std::size_t before = events.size();
        events = compactPointerEventBacklog(std::move(events));
        pointerQueueDiagnostics_.compactedMoveEvents += before - events.size();
    }
}

PointerQueueDiagnostics OverlayWindow::takePointerQueueDiagnostics() noexcept
{
    return std::exchange(
        pointerQueueDiagnostics_,
        PointerQueueDiagnostics{});
}

PointerHealthSnapshot OverlayWindow::pointerHealth() const noexcept
{
    PointerHealthSnapshot snapshot = pointerHealth_;
    snapshot.registered = rawMouseRegistered_;
    snapshot.held = pointerButtons_.held();
    return snapshot;
}

void OverlayWindow::setPointerButtonPolicy(
    const PointerButtonPolicy policy) noexcept
{
    if (pointerButtons_.setPolicy(policy))
    {
        ++pointerHealth_.policyCancellations;
        pushPointerCancellation();
    }
}

void OverlayWindow::setBounds(const RECT bounds)
{
    const LONG width = bounds.right - bounds.left;
    const LONG height = bounds.bottom - bounds.top;
    if (window_ == nullptr || width <= 0 || height <= 0)
    {
        throw std::invalid_argument(
            "Overlay bounds require a live window and positive dimensions");
    }

    applyingBounds_ = true;
    const bool positioned = SetWindowPos(
            window_,
            nullptr,
            bounds.left,
            bounds.top,
            width,
            height,
            SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOZORDER) != FALSE;
    applyingBounds_ = false;
    if (!positioned)
    {
        throwLastError("SetWindowPos(overlay bounds)");
    }

    RECT appliedBounds{};
    RECT clientBounds{};
    if (!GetWindowRect(window_, &appliedBounds)
        || !GetClientRect(window_, &clientBounds))
    {
        throwLastError("GetWindowRect/GetClientRect(overlay bounds)");
    }
    if (appliedBounds.left != bounds.left
        || appliedBounds.top != bounds.top
        || appliedBounds.right != bounds.right
        || appliedBounds.bottom != bounds.bottom
        || clientBounds.right - clientBounds.left != width
        || clientBounds.bottom - clientBounds.top != height)
    {
        throw std::runtime_error(
            "Overlay window did not apply the requested physical bounds");
    }
}

void OverlayWindow::show()
{
    ShowWindow(window_, SW_SHOWNOACTIVATE);
    if (!SetWindowPos(
            window_,
            HWND_TOPMOST,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW))
    {
        throwLastError("SetWindowPos");
    }
}

void OverlayWindow::hide() noexcept
{
    // A faulted DirectComposition surface can otherwise retain its last frame
    // indefinitely. Hiding the HWND is the fail-closed boundary even when the
    // graphics device can no longer submit a transparent replacement frame.
    ShowWindow(window_, SW_HIDE);
}

void OverlayWindow::setHostMessageHandler(std::function<bool(UINT, WPARAM, LPARAM)> handler)
{
    hostMessageHandler_ = std::move(handler);
}

void OverlayWindow::showWarning(const std::wstring_view message) noexcept
{
    if (notificationIconAdded_)
    {
        NOTIFYICONDATAW notification = notificationIcon_;
        notification.uFlags = NIF_INFO;
        notification.dwInfoFlags = NIIF_WARNING;
        wcsncpy_s(notification.szInfoTitle, L"BAFX 快捷键", _TRUNCATE);
        const std::wstring text(message);
        wcsncpy_s(notification.szInfo, text.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &notification);
    }
}

LRESULT CALLBACK OverlayWindow::windowProcedure(
    const HWND window,
    const UINT message,
    const WPARAM wParam,
    const LPARAM lParam)
{
    OverlayWindow* self = nullptr;
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<OverlayWindow*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->window_ = window;
    }
    else
    {
        self = reinterpret_cast<OverlayWindow*>(
            GetWindowLongPtrW(window, GWLP_USERDATA));
    }

    if (self != nullptr)
    {
        const LRESULT result = self->handleMessage(message, wParam, lParam);
        if (message == WM_NCDESTROY)
        {
            // WM_NCDESTROY is the last message that can reach this instance.
            // Clear the backlink only after default processing has received
            // the real HWND, so teardown cannot dispatch through stale state.
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            self->window_ = nullptr;
        }
        return result;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT OverlayWindow::handleMessage(
    const UINT message,
    const WPARAM wParam,
    const LPARAM lParam)
{
    if (role_ == OverlayWindowRole::HostShell && hostMessageHandler_
        && hostMessageHandler_(message, wParam, lParam))
    {
        return 0;
    }
    if (role_ == OverlayWindowRole::HostShell
        && taskbarCreatedMessage_ != 0U
        && message == taskbarCreatedMessage_)
    {
        notificationIconAdded_ = false;
        addNotificationIcon();
        return 0;
    }

    if (role_ == OverlayWindowRole::HostShell
        && message == notificationIconMessage)
    {
        const UINT notificationMessage = LOWORD(lParam);
        if (notificationMessage == WM_CONTEXTMENU
            || notificationMessage == WM_RBUTTONUP)
        {
            showNotificationMenu();
        }
        else if (notificationMessage == WM_LBUTTONDBLCLK)
        {
            requestClose();
        }
        return 0;
    }

    switch (message)
    {
    case WM_NCHITTEST:
        return HTTRANSPARENT;

    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_ERASEBKGND:
        return 1;

    case WM_INPUT:
        if (rawMouseRegistered_)
        {
            handleRawInput(lParam);
        }
        return DefWindowProcW(window_, message, wParam, lParam);

    case WM_INPUT_DEVICE_CHANGE:
        if (role_ == OverlayWindowRole::HostShell
            && rawPointerMessageCancelsStroke(message, wParam))
        {
            ++pointerHealth_.deviceRemovalNotices;
            cancelPointer();
        }
        return 0;

    case WM_COMMAND:
        if (role_ == OverlayWindowRole::HostShell
            && LOWORD(wParam) == notificationExitCommandIdentifier)
        {
            requestClose();
            return 0;
        }
        return DefWindowProcW(window_, message, wParam, lParam);

    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED)
        {
            RECT clientBounds{};
            SetLastError(ERROR_SUCCESS);
            if (GetClientRect(window_, &clientBounds) == FALSE)
            {
                const DWORD error = GetLastError();
                ++resizeDiagnostics_.clientRectQueryFailures;
                // Some Win32 failures do not publish a last-error value. Keep
                // the diagnostic actionable without changing the last valid size.
                resizeDiagnostics_.lastClientRectQueryError =
                    error == ERROR_SUCCESS ? ERROR_GEN_FAILURE : error;
                return 0;
            }

            const LONG width = clientBounds.right - clientBounds.left;
            const LONG height = clientBounds.bottom - clientBounds.top;
            if (width > 0 && height > 0)
            {
                size_ = WindowSize{
                    static_cast<std::uint32_t>(width),
                    static_cast<std::uint32_t>(height)};
                pendingResize_ = size_;
            }
        }
        return 0;

    case WM_WINDOWPOSCHANGED:
    {
        const auto* position = reinterpret_cast<const WINDOWPOS*>(lParam);
        const bool geometryChanged = position != nullptr
            && ((position->flags & SWP_NOMOVE) == 0U
                || (position->flags & SWP_NOSIZE) == 0U);
        if (window_ != nullptr && !applyingBounds_ && geometryChanged)
        {
            recordDisplayTopologyChange(
                DisplayTopologyChangeSource::WindowPosition);
            invalidatePointerGeometry();
        }
        // DefWindowProc emits the corresponding WM_MOVE/WM_SIZE messages.
        return DefWindowProcW(window_, message, wParam, lParam);
    }

    case WM_DISPLAYCHANGE:
        recordDisplayTopologyChange(
            DisplayTopologyChangeSource::DisplayConfiguration);
        invalidatePointerGeometry();
        return 0;

    case WM_DEVICECHANGE:
        if (role_ == OverlayWindowRole::HostShell
            && (wParam == DBT_DEVNODES_CHANGED
                || wParam == DBT_CONFIGCHANGED))
        {
            // A same-resolution monitor replacement may not emit
            // WM_DISPLAYCHANGE. Feed device-tree changes into the existing
            // coalesced topology transaction so target identity is rechecked.
            recordDisplayTopologyChange(
                DisplayTopologyChangeSource::DisplayConfiguration);
            invalidatePointerGeometry();
        }
        return DefWindowProcW(window_, message, wParam, lParam);

    case colorSpaceChangeMessage:
        // Advanced Color/HDR changes are not guaranteed to alter rcMonitor.
        // This dedicated message covers runtimes where per-monitor
        // DisplayInformation interop is unavailable. Generic settings and
        // refresh-rate broadcasts must not reopen the finite query budget.
        displayColorChangePending_ = true;
        return DefWindowProcW(window_, message, wParam, lParam);

    case WM_POWERBROADCAST:
    {
        if (role_ != OverlayWindowRole::HostShell)
        {
            return DefWindowProcW(window_, message, wParam, lParam);
        }
        const std::optional<DWORD> previousDisplayState =
            consoleDisplayState_;
        const bool systemSuspending = wParam == PBT_APMSUSPEND;
        const bool systemResumed = wParam == PBT_APMRESUMEAUTOMATIC
            || wParam == PBT_APMRESUMESUSPEND
            || wParam == PBT_APMRESUMECRITICAL;
        const std::optional<DWORD> displayState =
            wParam == PBT_POWERSETTINGCHANGE
            ? consoleDisplayState(lParam)
            : std::nullopt;
        const bool displayUnavailable = displayState.has_value()
            && *displayState == 0U;
        const bool displayBecameUnavailable = systemSuspending
            || (displayUnavailable
                && (!previousDisplayState.has_value()
                    || *previousDisplayState != 0U));
        const bool displayRestored = displayState.has_value()
            && previousDisplayState.has_value()
            && *previousDisplayState == 0U
            && *displayState != 0U;
        if (systemSuspending)
        {
            consoleDisplayState_ = 0U;
        }
        if (displayState.has_value())
        {
            consoleDisplayState_ = *displayState;
        }
        if (systemResumed)
        {
            consoleDisplayState_ = 1U;
        }
        if (wParam == PBT_APMSUSPEND
            || systemResumed
            || displayState.has_value())
        {
            // The display can retain its monitor handle while the scan-out,
            // adapter or Advanced Color contract changes underneath it. The
            // render owner re-queries first and transacts every detected change.
            recordDisplayTopologyChange(
                DisplayTopologyChangeSource::Power,
                0U,
                0U,
                nullptr,
                displayBecameUnavailable,
                systemResumed || displayRestored);
            displayColorChangePending_ = displayColorChangePending_
                || systemResumed
                || displayRestored;
            invalidatePointerGeometry();
            return TRUE;
        }
        return DefWindowProcW(window_, message, wParam, lParam);
    }

    case WM_DPICHANGED:
        // The suggested rectangle preserves a normal window's logical size,
        // but this surface must cover rcMonitor in physical pixels. Defer the
        // move until the owner can stop and retarget WGC in the same update.
        recordDisplayTopologyChange(
            DisplayTopologyChangeSource::Dpi,
            static_cast<std::uint32_t>(LOWORD(wParam)),
            static_cast<std::uint32_t>(HIWORD(wParam)),
            reinterpret_cast<const RECT*>(lParam));
        invalidatePointerGeometry();
        return 0;

    case WM_CLOSE:
        requestClose();
        return 0;

    case WM_DESTROY:
        releaseHostShellRegistrations(window_);
        closeRequested_ = true;
        if (role_ == OverlayWindowRole::HostShell)
        {
            // Surface windows are topology-owned. Destroying one monitor must
            // not terminate the process that owns the remaining surfaces.
            PostQuitMessage(0);
        }
        return 0;

    case WM_NCDESTROY:
        return DefWindowProcW(window_, message, wParam, lParam);

    default:
        return DefWindowProcW(window_, message, wParam, lParam);
    }
}

void OverlayWindow::recordDisplayTopologyChange(
    const DisplayTopologyChangeSource source,
    const std::uint32_t latestDpiX,
    const std::uint32_t latestDpiY,
    const RECT* const suggestedBounds,
    const bool powerUnavailable,
    const bool powerRestored) noexcept
{
    if (!pendingDisplayTopologyChange_.has_value())
    {
        pendingDisplayTopologyChange_.emplace();
    }

    DisplayTopologyChange& pending = *pendingDisplayTopologyChange_;
    // A display transition can deliver several different messages before the
    // owner runs. Preserve every cause while keeping only the newest payload.
    pending.sourceMask |= displayTopologyChangeSourceMask(source);
    pending.powerUnavailable = pending.powerUnavailable || powerUnavailable;
    pending.powerRestored = pending.powerRestored || powerRestored;
    if (latestDpiX != 0U && latestDpiY != 0U)
    {
        pending.latestDpiX = latestDpiX;
        pending.latestDpiY = latestDpiY;
        pending.dpiValid = true;
    }
    if (suggestedBounds != nullptr
        && suggestedBounds->right > suggestedBounds->left
        && suggestedBounds->bottom > suggestedBounds->top)
    {
        pending.suggestedBounds = *suggestedBounds;
        pending.suggestedBoundsValid = true;
    }
}

ATOM OverlayWindow::registerWindowClass(const HINSTANCE instance)
{
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &OverlayWindow::windowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = windowClassName;

    const ATOM atom = RegisterClassExW(&windowClass);
    if (atom == 0)
    {
        const DWORD error = GetLastError();
        if (error != ERROR_CLASS_ALREADY_EXISTS)
        {
            throwLastError("RegisterClassExW");
        }
    }
    return atom;
}

void OverlayWindow::registerRawMouse()
{
    RAWINPUTDEVICE mouse{};
    mouse.usUsagePage = 0x01;
    mouse.usUsage = 0x02;
    // INPUTSINK delivers the matching Raw Up while this non-activating overlay
    // is in the background. Do not mix this ordered stream with an asynchronous
    // key-state poll: that query may be unavailable across desktop or integrity
    // boundaries and would turn a valid held stroke into a false cancellation.
    mouse.dwFlags = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
    mouse.hwndTarget = window_;
    if (!RegisterRawInputDevices(&mouse, 1, sizeof(mouse)))
    {
        throwLastError("RegisterRawInputDevices");
    }
    rawMouseRegistered_ = true;
}

void OverlayWindow::unregisterRawMouse() noexcept
{
    if (!rawMouseRegistered_)
    {
        return;
    }

    RAWINPUTDEVICE mouse{};
    mouse.usUsagePage = 0x01;
    mouse.usUsage = 0x02;
    mouse.dwFlags = RIDEV_REMOVE;
    mouse.hwndTarget = nullptr;
    RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
    rawMouseRegistered_ = false;
}

void OverlayWindow::registerDisplayPowerNotification() noexcept
{
    if (window_ == nullptr || role_ != OverlayWindowRole::HostShell)
    {
        return;
    }

    // Registration is optional on old or restricted systems. Suspend/resume
    // broadcasts still provide a bounded fallback without failing the Host.
    displayPowerNotification_ = RegisterPowerSettingNotification(
        window_,
        &consoleDisplayStateSetting,
        DEVICE_NOTIFY_WINDOW_HANDLE);
}

void OverlayWindow::unregisterDisplayPowerNotification() noexcept
{
    if (displayPowerNotification_ == nullptr)
    {
        return;
    }
    static_cast<void>(UnregisterPowerSettingNotification(
        displayPowerNotification_));
    displayPowerNotification_ = nullptr;
}

void OverlayWindow::releaseHostShellRegistrations(const HWND) noexcept
{
    removeNotificationIcon();
    unregisterRawMouse();
    unregisterDisplayPowerNotification();
}

void OverlayWindow::handleRawInput(const LPARAM lParam) noexcept
{
    ++pointerHealth_.receivedMessages;
    pointerHealth_.lastReceivedTickMs = GetTickCount64();
    RAWINPUT input{};
    UINT size = sizeof(input);
    SetLastError(ERROR_SUCCESS);
    const UINT bytes = GetRawInputData(
        reinterpret_cast<HRAWINPUT>(lParam),
        RID_INPUT,
        &input,
        &size,
        sizeof(RAWINPUTHEADER));
    if (bytes == static_cast<UINT>(-1))
    {
        pointerHealth_.lastFailureStage = "raw-data";
        pointerHealth_.lastFailureTickMs = pointerHealth_.lastReceivedTickMs;
        ++pointerHealth_.dataReadFailures;
        const DWORD error = GetLastError();
        pointerHealth_.lastDataReadError =
            error == ERROR_SUCCESS ? ERROR_GEN_FAILURE : error;
        return;
    }
    if (bytes < sizeof(RAWINPUTHEADER))
    {
        pointerHealth_.lastFailureStage = "packet-header";
        pointerHealth_.lastFailureTickMs = pointerHealth_.lastReceivedTickMs;
        ++pointerHealth_.invalidPackets;
        return;
    }
    if (input.header.dwType != RIM_TYPEMOUSE)
    {
        ++pointerHealth_.nonMousePackets;
        return;
    }
    if (bytes < offsetof(RAWINPUT, data) + sizeof(RAWMOUSE))
    {
        pointerHealth_.lastFailureStage = "mouse-payload";
        pointerHealth_.lastFailureTickMs = pointerHealth_.lastReceivedTickMs;
        ++pointerHealth_.invalidPackets;
        return;
    }

    POINT screenPosition{};
    LARGE_INTEGER qpc{};
    SetLastError(ERROR_SUCCESS);
    if (!GetCursorPos(&screenPosition))
    {
        pointerHealth_.lastFailureStage = "cursor-position";
        pointerHealth_.lastFailureTickMs = pointerHealth_.lastReceivedTickMs;
        ++pointerHealth_.cursorQueryFailures;
        const DWORD error = GetLastError();
        pointerHealth_.lastCursorQueryError =
            error == ERROR_SUCCESS ? ERROR_GEN_FAILURE : error;
        return;
    }
    if (!QueryPerformanceCounter(&qpc))
    {
        pointerHealth_.lastFailureStage = "clock";
        pointerHealth_.lastFailureTickMs = pointerHealth_.lastReceivedTickMs;
        // QPC does not define a GetLastError contract.
        ++pointerHealth_.clockQueryFailures;
        return;
    }
    ++pointerHealth_.acceptedMouseMessages;
    pointerHealth_.lastAcceptedTickMs = pointerHealth_.lastReceivedTickMs;
    const DWORD messageTime = GetMessageTime();
    const std::uint32_t messageTimeMilliseconds = messageTime == 0xFFFFFFFFU
        ? 0U
        : static_cast<std::uint32_t>(messageTime);
    ++pointerQueueDiagnostics_.rawInputMessages;
    if (messageTime == 0xFFFFFFFFU)
    {
        ++pointerQueueDiagnostics_.messageTimeUnavailable;
    }
    else
    {
        // Both values use the wrapping 32-bit system tick domain. Unsigned
        // subtraction therefore remains correct across the 49.7-day wrap.
        const std::uint32_t queueAge = win32MessageQueueAgeMilliseconds(
            GetTickCount(),
            messageTimeMilliseconds);
        pointerQueueDiagnostics_.maximumWin32QueueAgeMilliseconds = std::max(
            pointerQueueDiagnostics_.maximumWin32QueueAgeMilliseconds,
            queueAge);
    }

    const USHORT buttons = input.data.mouse.usButtonFlags;
    const auto applyButton = [this,
                              screenPosition,
                              qpc,
                              messageTimeMilliseconds,
                              messageTime](
                                 const RawPointerButton button,
                                 const bool down) noexcept
    {
        const PointerButtonMergeResult result = pointerButtons_.update(
            button,
            down);
        if (result == PointerButtonMergeResult::Down)
        {
            pushPointerEvent(
                PointerEventKind::LeftButtonDown,
                screenPosition,
                qpc.QuadPart,
                messageTimeMilliseconds,
                messageTime != 0xFFFFFFFFU);
        }
        else if (result == PointerButtonMergeResult::Up)
        {
            pushPointerEvent(
                PointerEventKind::LeftButtonUp,
                screenPosition,
                qpc.QuadPart,
                messageTimeMilliseconds,
                messageTime != 0xFFFFFFFFU);
        }
    };

    // Process every Down before Move and every Up after Move. When Windows
    // reports a button handoff in one packet this preserves one uninterrupted
    // logical stroke instead of creating an artificial Up/Down pair.
    if ((buttons & RI_MOUSE_LEFT_BUTTON_DOWN) != 0U)
    {
        applyButton(RawPointerButton::Left, true);
    }
    if ((buttons & RI_MOUSE_RIGHT_BUTTON_DOWN) != 0U)
    {
        applyButton(RawPointerButton::Right, true);
    }
    if ((buttons & RI_MOUSE_MIDDLE_BUTTON_DOWN) != 0U)
    {
        applyButton(RawPointerButton::Middle, true);
    }

    if (input.data.mouse.lLastX != 0 || input.data.mouse.lLastY != 0)
    {
        pushPointerEvent(
            PointerEventKind::Move,
            screenPosition,
            qpc.QuadPart,
            messageTimeMilliseconds,
            messageTime != 0xFFFFFFFFU);
    }

    if ((buttons & RI_MOUSE_LEFT_BUTTON_UP) != 0U)
    {
        applyButton(RawPointerButton::Left, false);
    }
    if ((buttons & RI_MOUSE_RIGHT_BUTTON_UP) != 0U)
    {
        applyButton(RawPointerButton::Right, false);
    }
    if ((buttons & RI_MOUSE_MIDDLE_BUTTON_UP) != 0U)
    {
        applyButton(RawPointerButton::Middle, false);
    }
}

void OverlayWindow::pushPointerEvent(
    const PointerEventKind kind,
    const POINT position,
    const std::int64_t qpc,
    const std::uint32_t messageTimeMilliseconds,
    const bool messageTimeValid) noexcept
{
    switch (kind)
    {
    case PointerEventKind::Move:
        ++pointerHealth_.moves;
        ++pointerQueueDiagnostics_.moveEvents;
        break;
    case PointerEventKind::LeftButtonDown:
        ++pointerHealth_.downs;
        ++pointerQueueDiagnostics_.buttonEdges;
        break;
    case PointerEventKind::LeftButtonUp:
        ++pointerHealth_.ups;
        ++pointerQueueDiagnostics_.buttonEdges;
        break;
    case PointerEventKind::Cancel:
        ++pointerHealth_.cancellations;
        ++pointerQueueDiagnostics_.cancelEvents;
        break;
    }

    if (pendingPointerEvents_.size() >= maximumPendingPointerEvents)
    {
        // Compact first so a stalled renderer cannot push a button edge behind
        // thousands of obsolete Move samples. Button and cancellation edges
        // are state changes and must remain ordered, so they may temporarily
        // exceed the nominal queue bound until a Move can reclaim a slot.
        compactPendingPointerEvents();
        if (pendingPointerEvents_.size() >= maximumPendingPointerEvents
            && kind == PointerEventKind::Move)
        {
            const auto move = std::find_if(
                pendingPointerEvents_.begin(),
                pendingPointerEvents_.end(),
                [](const PointerEvent& event)
                {
                    return event.kind == PointerEventKind::Move;
                });
            if (move != pendingPointerEvents_.end())
            {
                pendingPointerEvents_.erase(move);
                ++pointerQueueDiagnostics_.overflowMoveDrops;
            }
        }
    }
    pendingPointerEvents_.push_back(
        PointerEvent{
            kind,
            position,
            qpc,
            messageTimeMilliseconds,
            messageTimeValid});
    pointerQueueDiagnostics_.maximumPendingEvents = std::max(
        pointerQueueDiagnostics_.maximumPendingEvents,
        static_cast<std::uint32_t>(std::min<std::size_t>(
            pendingPointerEvents_.size(),
            std::numeric_limits<std::uint32_t>::max())));
}

void OverlayWindow::compactPendingPointerEvents() noexcept
{
    const std::size_t before = pendingPointerEvents_.size();
    pendingPointerEvents_ = compactPointerEventBacklog(
        std::move(pendingPointerEvents_));
    pointerQueueDiagnostics_.compactedMoveEvents +=
        before - pendingPointerEvents_.size();
}

void OverlayWindow::cancelPointer() noexcept
{
    if (!pointerButtons_.reset())
    {
        return;
    }

    pushPointerCancellation();
}

void OverlayWindow::pushPointerCancellation() noexcept
{
    POINT screenPosition{};
    LARGE_INTEGER qpc{};
    GetCursorPos(&screenPosition);
    QueryPerformanceCounter(&qpc);
    pushPointerEvent(PointerEventKind::Cancel, screenPosition, qpc.QuadPart);
}

void OverlayWindow::invalidatePointerGeometry() noexcept
{
    if (role_ != OverlayWindowRole::HostShell)
    {
        return;
    }

    // Screen-to-client conversion changes with the monitor origin. Discard
    // queued coordinates and emit one hard release so no old-screen sample can
    // create a click or trail after the fullscreen surface is repositioned.
    ++pointerHealth_.geometryResets;
    pointerHealth_.geometryDiscardedEvents += pendingPointerEvents_.size();
    pendingPointerEvents_.clear();
    POINT screenPosition{};
    LARGE_INTEGER qpc{};
    GetCursorPos(&screenPosition);
    QueryPerformanceCounter(&qpc);
    static_cast<void>(pointerButtons_.reset());
    pushPointerEvent(PointerEventKind::Cancel, screenPosition, qpc.QuadPart);
}

void OverlayWindow::requestClose() noexcept
{
    closeRequested_ = true;
    if (window_ != nullptr)
    {
        PostMessageW(window_, WM_NULL, 0, 0);
    }
}

void OverlayWindow::addNotificationIcon() noexcept
{
    if (window_ == nullptr || notificationIconAdded_)
    {
        return;
    }

    notificationIcon_ = NOTIFYICONDATAW{};
    notificationIcon_.cbSize = sizeof(notificationIcon_);
    notificationIcon_.hWnd = window_;
    notificationIcon_.uID = notificationIconIdentifier;
    notificationIcon_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    notificationIcon_.uCallbackMessage = notificationIconMessage;
    notificationIcon_.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    constexpr wchar_t tooltip[] = L"ba-click-fx-desktop - right-click to exit";
    static_assert(std::size(tooltip) <= std::size(notificationIcon_.szTip));
    std::copy(std::begin(tooltip), std::end(tooltip), notificationIcon_.szTip);

    notificationIconAdded_ = Shell_NotifyIconW(NIM_ADD, &notificationIcon_) != FALSE;
    if (notificationIconAdded_)
    {
        notificationIcon_.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &notificationIcon_);
    }
}

void OverlayWindow::removeNotificationIcon() noexcept
{
    if (!notificationIconAdded_)
    {
        return;
    }
    Shell_NotifyIconW(NIM_DELETE, &notificationIcon_);
    notificationIconAdded_ = false;
}

void OverlayWindow::showNotificationMenu() noexcept
{
    const HMENU menu = CreatePopupMenu();
    if (menu == nullptr)
    {
        return;
    }

    if (!AppendMenuW(
            menu,
            MF_STRING,
            notificationExitCommandIdentifier,
            L"Exit"))
    {
        DestroyMenu(menu);
        return;
    }

    SetMenuDefaultItem(menu, notificationExitCommandIdentifier, FALSE);
    POINT cursor{};
    if (!GetCursorPos(&cursor))
    {
        DestroyMenu(menu);
        return;
    }

    SetForegroundWindow(window_);
    const UINT command = TrackPopupMenuEx(
        menu,
        TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
        cursor.x,
        cursor.y,
        window_,
        nullptr);
    DestroyMenu(menu);
    PostMessageW(window_, WM_NULL, 0, 0);
    if (command == notificationExitCommandIdentifier)
    {
        requestClose();
    }
}

}
