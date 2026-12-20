# Development guide

[Back to README](../README.en.md) · [中文指南](DEVELOPMENT.md)

Run commands from the repository root. See [SUPPORT.md](../SUPPORT.md) for diagnostics and evidence boundaries,
[ARCHITECTURE.md](../ARCHITECTURE.md) for rendering, and [ADR-0009](adr/0009-identity-installer-scheme-c.md) for installation transactions.

To use the C++20 simulation and mesh libraries independently, [install the SDK and run the replay example](../sdk/README.md).

## Building from source

### Prerequisites

Source builds target Windows x64. Install:

- Git.
- Visual Studio 2022 (17.x) with CMake 3.25+, or Visual Studio 2026 (18.x) with CMake 4.2+;
  [the VS 2026 generator was added in CMake 4.2](https://cmake.org/cmake/help/latest/generator/Visual%20Studio%2018%202026.html).
  Install the **Desktop development with C++** workload, MSVC x64/x86 build tools, and a Windows 10/11 SDK.
  Current release builds use Visual Studio 2026 and Windows SDK `10.0.28000.0` (servicing version `28000.2526`).
  Windows SDK 10.0.19041 or newer remains the compatibility baseline; CI checks 19041, 22621, and 26100 separately.
  Release builds and older-SDK compatibility checks do not establish recording-mode acceptance on target hardware.
- Windows PowerShell 5.1 or PowerShell 7 for the packaging and contract scripts. Python 3
  is recommended for the full set of Python contract tests; without it, those optional tests
  are not registered. Node.js is used to maintain Unity texture snapshots and Star history, not to build the product.

The full Python contract suite also requires NumPy and Pillow. Install the verified versions with
`python -m pip install -r tests/requirements.txt`. CI uses Python 3.14 and explicitly passes that same interpreter
to CMake so tests cannot select a different Python installation without those dependencies.

Start from a fresh checkout:

```powershell
git clone https://github.com/CialloKing/ba-click-fx-desktop.git
cd ba-click-fx-desktop
```

Run from **Developer PowerShell for VS**, or make sure `cmake.exe`, MSVC, and the Windows SDK
are available in the current terminal:

```powershell
cmake --version
git --version
```

### Full build (Spout2 enabled)

The standard `x64` preset enables Spout2. vcpkg itself is not committed to this repository;
install and bootstrap a separate checkout once:

```powershell
git clone https://github.com/microsoft/vcpkg.git C:\dev\vcpkg
& 'C:\dev\vcpkg\bootstrap-vcpkg.bat'
$env:VCPKG_ROOT = 'C:\dev\vcpkg'
```

If vcpkg is already installed, set `VCPKG_ROOT` to its absolute checkout path. Manifest mode
then installs `spout2[dx]` version `2.007.010#0` from `vcpkg.json` (builtin baseline
`a0400024711b283056538ac19ced80b91a83c24c`) into `build\x64\vcpkg_installed` using the
`x64-windows-static` triplet. The first configure
requires network access to download and build the dependency; later builds can reuse the
local vcpkg cache. Do not rely on an untracked Spout2 archive or edit the installed tree by
hand.

Run the complete Release configure, build, and CTest workflow:

```powershell
cmake --workflow --preset release-verify
```

### Slim build (Spout2 disabled)

Slim is useful when OBS/Spout2 output is not needed. It does not load the vcpkg toolchain and
does not require `VCPKG_ROOT`:

```powershell
cmake --workflow --preset slim-release-verify
```

Slim still builds the complete effects path, Host, and Control Center; only the Spout2 output
control is removed. Full and Slim use separate build trees (`build\x64` and
`build\x64-slim`). Do not switch presets inside the same build directory.

For a faster Full Host-only build, configure the Full tree first and run:

```powershell
cmake --build --preset host-release --parallel 4
```

There is currently no `slim-host-release` preset. For a faster Slim Host build, use:

```powershell
cmake --preset x64-slim
cmake --build build\x64-slim --config Release --target ba_click_fx_desktop --parallel 4
```

The workflows already run tests. They can also be run explicitly after configuration:

```powershell
ctest --preset release
ctest --preset slim-release
```

### Troubleshooting source builds

- If CMake cannot find `vcpkg.cmake`, set `VCPKG_ROOT` to a checkout containing
  `scripts\buildsystems\vcpkg.cmake`, remove the affected `build\x64` tree, and configure
  again. CMake caches the toolchain path.
- If CMake reports a missing Spout2 header or `SpoutDX_static.lib`, let the manifest install
  finish and verify that the Full build is using `x64-windows-static`.
- If `No CMAKE_CXX_COMPILER could be found` or the Windows SDK is missing, add the C++
  workload, MSVC x64 tools, and SDK in Visual Studio Installer, then open a new Developer
  PowerShell.
- A first Full configure needs network access. A failure while downloading the manifest
  dependency is not fixed by changing application source files.

## Launching development builds

Source builds place the two executables in different directories. Start both explicitly so the Control Center connects to the running Host:

```powershell
Start-Process .\build\x64\src\desktop\Release\ba-click-fx-desktop.exe
Start-Process .\build\x64\src\control-center\Release\BAFX.ControlCenter.exe
```

For Slim, replace `x64` with `x64-slim`. To exercise Start Host, use the Portable package below, which places both executables together.
Packaging examples use PowerShell 7's `pwsh`; on Windows PowerShell 5.1, use `powershell` instead.

## Smoke tests and visual demo

Both release workflows enable `BAFX_ENABLE_DESKTOP_SMOKE_TESTS=ON`. Their CTest runs therefore
register four desktop integration tests (smoke, timed-exit, device-recovery, and frame-pacing-stall)
that require a logged-in, unlocked interactive Windows desktop. The Full Debug smoke target is:

```powershell
cmake --build --preset debug --target smoke_desktop
```

That target runs the bounded `--smoke-test` check and exits with code 0 on success. Slim has no
Debug build preset, but its smoke target can be built explicitly:

```powershell
cmake --preset x64-slim
cmake --build build\x64-slim --config Debug --target smoke_desktop
```

The visual demo is a different, continuously running entry point and must not be confused with
the smoke test. The following is the Full Debug path; use the `build\x64-slim` path for Slim:

```powershell
build\x64\src\desktop\Debug\ba-click-fx-desktop.exe --demo-click
build\x64-slim\src\desktop\Debug\ba-click-fx-desktop.exe --demo-click
```

Headless compatibility CI uses an ordinary CMake configure with `BUILD_TESTING=OFF` and does
not enable Spout2. It proves compilation against the selected Windows SDK only; it does not
prove Full/Spout2, interactive smoke, WGC, HDR, or cross-adapter behavior.

## Packaging

The packaging scripts use CMake plus the selected Full/Slim prerequisites. When a script
configures/builds Full, it requires `VCPKG_ROOT` unless a maintainer checkout is available at
`..\SDK\vcpkg`; Slim packaging does not require vcpkg. With `-SkipBuild`, an existing matching
build tree is used and the script does not need to configure vcpkg again.

Portable Full package:

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\package-test-bundle.ps1
```

Portable Slim package:

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\package-test-bundle.ps1 -Slim
```

The script builds the Release Host and Win32 Control Center, writes the executables, support
documents, and per-file SHA-256 manifest to a ZIP, and verifies the archive. It also runs the
bounded smoke check during verification. `-SkipBuild` is only for an already built matching
tree; `-SkipVerification` is an explicit optional bypass and should not be used as release
evidence. The smoke verification requires a logged-in, unlocked interactive Windows desktop;
it should not be used as headless CI evidence.

The default output is `artifacts\local\ba-click-fx-desktop-<version>-Portable-windows-x64.zip`
with a matching `.sha256` file. The Host-only review package is written under
`artifacts\local\host-visual-review\<commit>\`. Host-review and installer scripts also require
an interactive desktop when they build or verify the workflow.

Keep the directory structure when extracting a Portable ZIP. Open `BAFX.ControlCenter.exe`
and click Start Host. The Control Center's Start Host button requires both
executables to remain in the same directory; closing the Control Center does not stop the Host,
which can be exited from the notification area. The Portable package can be copied to another
directory, but it has no Package Identity.

Host-only visual review package:

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\package-host-review-bundle.ps1
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\package-host-review-bundle.ps1 -Slim
```

Installer package:

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\package-user-installer.ps1
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\package-user-installer.ps1 -Slim
```

The installer script requires Inno Setup 6.3 or newer (`ISCC.exe`). It searches `PATH` and the
standard installation directories; use `-ISCC <path>` to select another copy. The installer
uses a target-machine certificate for the Sparse Package template and is not a public code
signature. `-SkipBuild` only applies when the matching Full or Slim outputs already exist.
Combine it with `-BuildDirectory <path>` to select a separate build tree matching the Full/Slim option.
The Portable script `package-test-bundle.ps1` supports the same arguments and variant checks.

Updates, uninstall and standalone repair share `Check`/`Stop` in `installer-processes.ps1`. The caller holds
`Global\BAFX.InstallerMaintenance.v1` throughout shutdown, file and identity operations, and rollback. Normal programs only query the event.
Mutating helper processes retain a query handle until exit so a coordinator crash cannot release protection while a phase is still writing.
Host and Control Center in the fixed installation directory return `1618` before initialization; Portable directories are unaffected.
Control Center replies to `BAFX.PrepareForMaintenance.v1` with `1` (saved and preparing to exit), `2` (refused), or the legacy `0` (unsupported).
Saving reuses `saveHotkeys()` and `commitPendingPatch()`. Failed or unknown saves never authorize forced Control Center termination.
The process helper does not modify configuration, certificates or transaction state. Uninstall freezes the helper before rollback can restore older scripts.

The internal Host argument `--installer-initialize-config` must appear alone and requires elevation, the official installation directory and active maintenance.
It reuses atomic saving to create missing configuration, preserves existing configuration, and creates no windows, GPU resources or IPC service.
The installer script still migrates old directory data. Normal `--support-info` does not bypass maintenance protection.
The new flow in 0.3.4 preserves configuration formats and data retention. Checks before mutation and copy/deletion error handling remain necessary:
older programs and external loaders do not cooperate with the startup guard.

Run `tools/verify-installer-processes.ps1` with Windows PowerShell 5.1 for isolated native child-process checks covering save acknowledgement,
graceful exit, timeout and termination policy. It also runs through `uninstall_process_preflight`. These checks do not replace AppX, certificate,
real file replacement and uninstall acceptance in an isolated machine. See the [maintenance validation record](validation/installer-maintenance-20261026.md).

## Maintenance entry points and automated tests

For embedding the effects, build the optional [C++20 renderer and C ABI](../sdk/render/README.md).
It provides CPU, OpenGL and OpenGL ES backends and a frame comparison tool. The desktop build still uses D3D11.

| Responsibility | Source |
|---|---|
| Control Center window, commands and connection coordination | [`control_center_window.cpp`](../src/control-center/control_center_window.cpp) |
| Fonts, control layout and page visibility | [`control_center_window_layout.cpp`](../src/control-center/control_center_window_layout.cpp) |
| Incremental control updates and list synchronization | [`control_updates.cpp`](../src/control-center/control_updates.cpp) |
| Slider bindings and page control descriptors | [`control_center_controls.cpp`](../src/control-center/control_center_controls.cpp) |
| Display status presentation and per-display policy actions | [`control_center_display.cpp`](../src/control-center/control_center_display.cpp) |
| Background display reads, parsing and stale-result rejection | [`display_state_poller.cpp`](../src/control-center/display_state_poller.cpp) |
| Host arguments and diagnostic startup isolation | [`run_options.cpp`](../src/desktop/run_options.cpp) |
| Effects configuration field registration and types | [`effects_fields.hpp`](../src/config/src/effects_fields.hpp) |
| Display runtime snapshot collection | [`display_runtime_summary.cpp`](../src/desktop/display_runtime_summary.cpp) |
| Primary display output negotiation, color refresh and bounded retries | [`coordinator_output_runtime.cpp`](../src/desktop/coordinator_output_runtime.cpp) |
| Secondary display capture, recovery and frame dispatch | [`secondary_display_runtime.cpp`](../src/desktop/secondary_display_runtime.cpp) |
| WGC retry identity, pending state and output retry budgets | [`host_recovery_state.hpp`](../src/desktop/host_recovery_state.hpp) |
| Shared visual configuration mapping for all displays | [`frame_visual_config.cpp`](../src/desktop/frame_visual_config.cpp) |
| Display output negotiation and retry diagnostics | [`display_output_diagnostics.cpp`](../src/desktop/display_output_diagnostics.cpp) |
| Renderer diagnostics to performance samples | [`performance_samples.cpp`](../src/desktop/performance_samples.cpp) |
| Shared installer state serialization and byte-pair validation | [`installer-state.ps1`](../tools/installer/installer-state.ps1) |
| Performance aggregation and log output | [`performance_window.cpp`](../src/desktop/performance_window.cpp), [`performance_logging.cpp`](../src/desktop/performance_logging.cpp) |

The application and existing UI tests share the `bafx::control_center_ui` static library. Add implementation files
once in [`src/control-center/CMakeLists.txt`](../src/control-center/CMakeLists.txt); tests inherit the sources,
dependencies and Full/Slim definitions through the library. Window resources and `main.cpp` remain application-only.

Host control, hotkeys and FX profiles share `bafx::host_control`; background capture transactions, display policies
and performance logging share `bafx::desktop_runtime`. List these implementations once in
[`src/desktop/CMakeLists.txt`](../src/desktop/CMakeLists.txt), then link the Host and corresponding tests to the targets.
Input and scheduling policies remain in `bafx::desktop_input`, avoiding dependencies between control and render coordination.

The Render Owner collects display runtime state at one timestamp; the Host publishes the same value to support logs
and IPC. The coordinator output runtime owns pending policies and bounded retries, color refresh, WGC teardown
and output recreation. The main loop invokes it only after capture transactions, resizes and target changes settle.
It runs on the same Render Owner and publishes through the shared snapshot callback. Output diagnostics only format observed state.

Installation, user registration and uninstall share state property extraction, JSON serialization, SHA-256 digests,
raw-file pairing and ledger parsing. The shared module preserves historical property order and PowerShell 5.1
digests; each entry script retains its own schema, transaction and permission checks. When adding an installer
runtime dependency, update the packaging whitelist, Inno temporary extraction and `.recovery-current` staging,
then run `tools/verify-user-installer-contract.ps1` so recovery can also load the dependency.

Slider descriptors register ranges, steps, configuration paths, readers and page membership in one place.
Page control descriptors also drive fonts and visibility; geometry stays in the layout module. The effects field
registry drives allowed keys, required reads of ordinary fields, patch dispatch and JSON output in the established
read/error order. Normalization, cross-field validation and historical schema migrations remain in the configuration parser.

Control updates compare native text, values, selection and enabled state before sending changes.
Profile and display lists rebuild only when labels or item identities change. Comparing actual controls also
repairs rejected optimistic edits, while preserving pending sliders, active drags, color input and existing
hotkey/profile drafts. Language changes still retranslate independently.

The display page requests background `GetDisplayState` reads only while connected, visible and not minimized.
One worker performs IPC and JSON parsing, coalescing duplicate requests. Page changes, disconnects and full refreshes
invalidate old requests; only the UI thread updates controls. Full refreshes retain the
`GetState → GetConfig → GetState` version/generation checks. Configuration writes and other actions remain synchronous.
On exit the worker finishes its bounded in-flight read and joins; the asynchronous module owns no HWND.

After configuring, layout and display-page changes can be checked with:

```powershell
cmake --build --preset release --target bafx_control_center bafx_control_center_tests
ctest --preset release -R '^control_center_activation$' --timeout 120
```

[`windows-build-compat.yml`](../.github/workflows/windows-build-compat.yml) retains the three SDK product builds
and adds a separate SDK 26100 build with Spout2 and interactive smoke tests disabled. It runs the existing CTest
suite and README checks, requires Python to prevent silently omitted contracts, and excludes the `hardware` and
`integration` labels while retaining WARP. Job/test timeouts and archived test reports bound failures.
This does not replace complete local Full/Slim checks or recording, HDR and multi-display hardware acceptance.

See the [current roadmap](ROADMAP.md) for outstanding work and the [historical snapshot](history/ROADMAP_2026-09-16.md)
for previous implementation and acceptance records.

## Control Center and runtime behavior

The Host and Control Center communicate through a versioned local Named Pipe. Portable builds
keep `BAFX.config.json`, `ba-click-fx-desktop-support.log`, and custom `fx-profiles` beside the
Host. Identity installs keep the same files under the writable `data` directory. A local
`BAFX.Host.v1` mutex enforces one Host instance.

Machine-local `applicationRules` stores `{"enabled":false,"rules":[]}`. Each rule has `enabled`,
`matchMode` (`path` / `name`) and `target`, with at most 64 rules and no duplicate normalized targets within a match mode.
Schema 20 → 21 adds a disabled empty list. Effect profiles and ResetFxConfig preserve it; a SetConfig patch replaces the object under the existing generation check and atomic save.
Host checks before creating visible surfaces, then scans the current login session every second. Rule edits wake the worker immediately and advance an independent revision to reject stale results; no active rules means no polling.
One match suppresses effects. Two consecutive successful clear scans release the hold. Unknown enumeration, session or path results retain the last decision; path failures never broaden to filename matching.
GetState adds `automaticSuppressed`, `applicationRulesRevision`, `applicationRulesError`, `applicationRuleReason`, and newline-separated `applicationRuleStates` in rule order
(disabled / unknown / matched / clear / waiting). The existing `paused` remains manual. Runtime transitions do not save configuration or advance the render configuration generation.
The render thread cancels presses, discards simulation contents, clears the OBS shared texture, hides desktop surfaces and stops WGC through the existing capture state machine.
Resume presents a transparent frame before showing a surface and reconciles capture against current settings. Hotplug, device recovery and asynchronous permission completion obey the same suppression gate, timeout and FX-only fallback.

The current configuration is explicit schema 21. Schemas 14 through 20 migrate in a fixed
order; unknown versions, missing sections, unknown fields, and enum aliases are rejected and
the Host uses in-memory defaults after logging the error. New defaults request
`background-aware`, allow the Windows capture border, keep HDR disabled, follow the display
refresh rate, and emit a pressed-only trail without an additional input sampling limit.

The Control Center exposes five top-level pages: Basic, Advanced, Display and Performance,
Hotkeys, and System. It can pause/resume the Host, edit effects and rendering settings, select
the built-in Unity Original, Lightweight, Click-only, and Trail-only profiles, and manage
effects-only custom profiles. Profile files never overwrite background, display, input,
performance, or system settings.

Recording-compatible diagnostics separate build support from target-machine API calls:

- `SessionLocalExclusion.CompileSupport` comes from compiling the selected SDK's `WindowId` collections, independently of the build machine's OS.
- `SessionLocalExclusion.RuntimeProbe` is `not-run`, `succeeded` or `failed`; success covers session configuration and readback only.
- `SessionLocalExclusion.RuntimeHRESULT` is emitted only for an actual call result; `FailureStage` names the failed operation. Missing build support is `compile-time-unavailable`.
- Uncalled `QI.*`, `WindowId.Get`, `Set`, `Get` and iteration queries display `not-run`, not an initial `S_FALSE` value.
- `FrameIterationConfirmed` separately confirms a frame with the matching configuration. Sustained external recording still requires visual validation.

The final fallback path retains the failed Session-local attempt. The following active-session
diagnostic describes the current sensor, which may use Legacy global exclusion; its `not-requested`
status does not erase the earlier attempt.

For borderless identity diagnostics, `EffectiveExternalPath.Query` is `not-run`, `api-unavailable`,
`query-failed` or `succeeded`; `EffectiveExternalPath.ApiModule` identifies `kernel32.dll`,
`kernelbase.dll` or `none`. Publisher information is read with `PACKAGE_INFORMATION_FULL`.
Installation state, paths, signatures and hashes must still pass validation before requesting
system permission. An ordinary package install path cannot replace the effective external path.

The Control Center uses `UiLanguage`, stable `TextId` values and compiled Chinese/English tables.
**System → System behavior → Language** saves `BAFX.ControlCenter.language` separately in the configuration directory.
Portable stores it beside the executables; installed builds use the installation directory's `data` folder. It contains `auto`, `zh-CN`, or `en-US` and is excluded from release packages.
Retranslation preserves drafts and reuses cached status; it does not write Host settings or start an update check.

The Display and Performance page reports the actual per-display bounds, DPI, physical/capture
refresh rates, DRR, color query results, SDR white level, output fallback, WGC state, and
failure state returned by `GetDisplayState`. It also exposes the opt-in experimental Active-FX
ROI switch. ROI telemetry describes measured execution paths and does not infer GPU savings
from rectangle area.

Host and Control Center must have the same normalized `MAJOR.MINOR.PATCH` product version before
the Control Center enables settings writes. A mismatch is shown explicitly and still permits
starting or stopping the Host. The overlay remains mouse-transparent and does not take focus;
the notification-area menu can pause/resume the Host, and the Host can be exited from that menu.
The default trail is pressed-only; enabling always-on trail makes ordinary pointer movement emit
trail only, without creating a click disk or ring. All global hotkeys are unbound by default.

The three display modes use these wire values:

```text
background-aware
recording-compatible
light-background
```

Both `background-aware` and `recording-compatible` request WGC; `light-background` disables it.
If capture or self-exclusion cannot be established safely, the current batch falls back to FX-only.
Portable builds do not claim borderless capture capability because they have no Package Identity.

`recording-compatible` is a test mode for Windows 11 26H2 and later (minimum OS build `26300`).
It attempts session-local window exclusion, then falls back to global window exclusion and finally
FX-only if needed. Global exclusion may hide effects from external recordings. Passing the version
check does not establish runtime API support or recording compatibility; target-hardware validation remains incomplete.
OBS can receive a separate transparent effects layer through Spout2 without enabling this test mode.

The `effects.bloomIntensity` value is the Unity Bloom scalar (default `1.7`, range `0..10`),
not a multiplier relative to `1.0`. Bloom quality presets map to diffusion values `4/6/7/10`.
Active-FX ROI remains disabled by default and is experimental; WARP and dirty-present counters
are renderer/path contracts, not proof of visible DWM results or whole-system speedups.

Each process's diagnostic log rotates at 8 MiB and keeps up to three backups (about 32 MiB per process).
The System page can open the log folder and clear both Control Center and Host logs after confirmation.
While disconnected, cleanup handles only Control Center logs. When reporting a problem, provide both
current logs and any remaining backups. See [SUPPORT.md](../SUPPORT.md) for event and sampling details.
Current source builds also correlate input health, routing, simulation decisions, foreground and surface
state, scheduling, and per-session Present counts. Input activity is aggregated at most once per second;
window state is sampled at most every 250 ms, with 10-second idle heartbeats. These observations do not
establish visible DWM pixels. See the [runtime logging guide (Chinese)](diagnostics/runtime-logging.md).

## IPC examples

The underlying protocol can be checked with PowerShell or another Named Pipe client:

```text
GetState
GetDisplayState
GetConfig
GetFxConfig
GetHotkeyState
BeginHotkeyCapture
EndHotkeyCapture 42
RetryHotkeys
SetConfig {"generation":1,"path":"effects.globalScale","value":1.25}
SetConfig {"generation":1,"path":"input.trailOnlyWhilePressed","value":false}
SetConfig {"generation":1,"path":"background.mode","value":"recording-compatible"}
SetConfig {"generation":1,"path":"background.allowSystemBorder","value":false}
SetFxParam {"generation":1,"path":"effects.diskRadius","value":40}
SetHotkeys 1 {"togglePause":{"modifiers":["ctrl"],"key":80}}
SaveFxProfile 1 Night Soft
ApplyFxProfile 2 Night Soft
DeleteFxProfile 3 Night Soft
ResetFxConfig
ClearLogs
Pause
Resume
Shutdown
```

`GetDisplayState` accepts only the current strict schema 4 and does not modify configuration.
`GetFxConfig`, `SetFxParam`, `SetFxParams`, and `ResetFxConfig` operate on the native flat
`effects.*` namespace. Generation mismatches return `generation_conflict`; rendering changes
are applied on the next frame. `ResetFxConfig` resets effects only, while the Control Center's
full reset restores other persisted settings and preserves the saved hotkey group.

## Unity reference validation

After configuring a build tree, this read-only command verifies the checked-in Unity reference
file hashes without copying or modifying game assets:

```powershell
cmake --build build\x64 --config Release --target verify_unity_reference
```

## Global hotkeys

The Hotkeys page records, clears, saves, and retries four actions: pause/resume, toggle
always-on trail, next effects profile, and Host shutdown. Registration uses
`RegisterHotKey`/`WM_HOTKEY` with `MOD_NOREPEAT`. A binding may be one non-modifier key or one
key combined with Ctrl, Alt, Shift, or Win. F12, modifier-only bindings, multi-key macros, and
guaranteed Win combinations are not supported. Registration can affect another application;
input is not transparently forwarded.

Recording keeps old registrations active but does not execute their actions. Focus loss,
cancellation, a 30-second timeout, or a five-second disconnect ends capture. Saving is atomic:
new combinations are reserved before the complete configuration is written, and the old set
is retained if registration, generation checks, or disk writes fail. A restart is requested
when activation or old-registration cleanup cannot be confirmed.

## README and Star history maintenance

See the [preview asset notes](images/README.md) for the README image's origin and reproduction commands. After rendering changes, regenerate it and check both language captions.

Use Node.js 24 with no npm installation:

```powershell
node tools/verify-readme.mjs
node tests/star-history.mjs
```

`verify-readme.mjs` checks local links and heading anchors in the maintained entry documents, the current roadmap,
and every Markdown snapshot in `docs/history/`. New snapshots are discovered automatically. The check runs on a
clean checkout without a product build or locally generated capture files.

`.github/workflows/star-history.yml` checks documentation and the updater with read-only repository permissions on relevant PRs/main pushes.
Only the daily 03:17 Asia/Shanghai schedule or a manual dispatch writes to `star-history`.
Data commits contain only `README.md`, `stars.csv`, and `star-history.svg`; they do not modify product source or version.

To reproduce an update locally, check out the data branch into a separate directory, then run from this repository root:

```powershell
$env:GITHUB_REPOSITORY = 'CialloKing/ba-click-fx-desktop'
node tools/update-star-history.mjs --data-dir ..\ba-click-fx-desktop-star-history
```

The script reads `GITHUB_TOKEN` or `GH_TOKEN`; without a token it uses public API limits. Never save tokens in files or commits.
Use `--bootstrap` only for an empty data directory: it reconstructs past dates from current stargazers, then records today's actual total.
Reconstruction cannot recover removed Stars. CSV fields `source` and `observed_at` distinguish reconstruction from observations.
Missed dates stay absent; repeating the same day's count leaves files unchanged. API/data validation failures do not write results.
This maintenance task is independent of product builds and Windows graphics acceptance.

## Unity resource maintenance

The packed texture generator is a maintainer tool only. Unity PNGs, Node.js, and the Unity
project are not build or runtime dependencies:

```powershell
node tools\generate-packed-fx-textures.mjs `
  --project "D:\path\to\UnityProject"
```
