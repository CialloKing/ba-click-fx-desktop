#include "test_support.hpp"

#include "host_control.hpp"
#include "display_state.hpp"
#include "host_state.hpp"

#include "bafx/windows/ipc_client.hpp"
#include "bafx/windows/recording_compatibility.hpp"
#include "product/version.hpp"

#include <windows.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <future>
#include <array>
#include <iterator>
#include <string>
#include <vector>

namespace
{

class TemporaryConfigDirectory final
{
public:
    TemporaryConfigDirectory()
    {
        const auto nonce = std::chrono::steady_clock::now()
                               .time_since_epoch()
                               .count();
        path_ = std::filesystem::temp_directory_path()
            / (L"bafx-host-control-tests-"
               + std::to_wstring(GetCurrentProcessId())
               + L"-"
               + std::to_wstring(nonce));
        std::filesystem::create_directories(path_);
    }

    ~TemporaryConfigDirectory()
    {
        // This process owns the PID/clock-scoped directory exclusively.
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    TemporaryConfigDirectory(const TemporaryConfigDirectory&) = delete;
    TemporaryConfigDirectory& operator=(
        const TemporaryConfigDirectory&) = delete;

    [[nodiscard]] std::filesystem::path configPath() const
    {
        return path_ / L"BAFX.config.json";
    }

    [[nodiscard]] const std::filesystem::path& directoryPath() const noexcept
    {
        return path_;
    }

private:
    std::filesystem::path path_{};
};

struct StartupRegistrationInvocation final
{
    bafx::config::SystemConfig system{};
    bafx::desktop::HostSystemIntegrationPhase phase{
        bafx::desktop::HostSystemIntegrationPhase::Apply};
};

struct FakeSystemIntegration final
{
    std::vector<bafx::windows::StartupRegistrationResult> results{};
    mutable std::vector<StartupRegistrationInvocation> invocations{};
    mutable std::size_t nextResult{0U};

    [[nodiscard]] bafx::desktop::HostSystemIntegration dependency() const noexcept
    {
        return bafx::desktop::HostSystemIntegration{
            this,
            &FakeSystemIntegration::apply};
    }

    [[nodiscard]] static bafx::windows::StartupRegistrationResult apply(
        const void* const context,
        const bafx::config::SystemConfig& system,
        const bafx::desktop::HostSystemIntegrationPhase phase) noexcept
    {
        const auto* const integration =
            static_cast<const FakeSystemIntegration*>(context);
        integration->invocations.push_back(
            StartupRegistrationInvocation{system, phase});
        if (integration->nextResult < integration->results.size())
        {
            return integration->results[integration->nextResult++];
        }
        return bafx::windows::StartupRegistrationResult{
            bafx::windows::StartupRegistrationStatus::Unchanged,
            bafx::windows::StartupRegistrationOperation::QueryValue,
            ERROR_SUCCESS,
            {}};
    }
};

struct GatedHostStorage
{
    mutable std::mutex mutex;
    mutable std::condition_variable ready;
    mutable bool entered{false};
    mutable bool released{false};
    mutable unsigned calls{0U};
    bool fail{false};

    bool waitUntilEntered() const
    {
        std::unique_lock lock(mutex);
        return ready.wait_for(lock, std::chrono::seconds(2), [&]
        {
            return entered;
        });
    }
    void release() const
    {
        std::lock_guard lock(mutex);
        released = true;
        ready.notify_all();
    }
    void enterAndWait() const
    {
        std::unique_lock lock(mutex);
        ++calls;
        entered = true;
        ready.notify_all();
        ready.wait(lock, [&]
        {
            return released;
        });
    }
    static bafx::config::ConfigSaveResult save(const void* context,
        const std::filesystem::path& path, const bafx::config::Config& config) noexcept
    {
        const auto& gate = *static_cast<const GatedHostStorage*>(context);
        gate.enterAndWait();
        return gate.fail
            ? bafx::config::ConfigSaveResult{bafx::config::ConfigStatus::WriteError, "injected storage failure"}
            : bafx::config::saveConfigAtomic(path, config);
    }
    static bafx::desktop::FxProfileStoreResult saveProfile(const void* context,
        bafx::desktop::FxProfileStore& store, const std::string_view name,
        const bafx::config::EffectsConfig& effects) noexcept
    {
        const auto& gate = *static_cast<const GatedHostStorage*>(context);
        const auto result = gate.fail
            ? bafx::desktop::FxProfileStoreResult{bafx::desktop::FxProfileStoreStatus::IoError, "injected profile failure"}
            : store.save(name, effects);
        // Pause after mutating the candidate to detect shared-directory leaks.
        gate.enterAndWait();
        return result;
    }
    static bafx::desktop::FxProfileStoreResult removeProfile(const void* context,
        bafx::desktop::FxProfileStore& store, const std::string_view name) noexcept
    {
        const auto& gate = *static_cast<const GatedHostStorage*>(context);
        const auto result = gate.fail
            ? bafx::desktop::FxProfileStoreResult{bafx::desktop::FxProfileStoreStatus::IoError, "injected profile failure"}
            : store.remove(name);
        gate.enterAndWait();
        return result;
    }
};

struct PendingGatedHostWork
{
    const GatedHostStorage& gate;
    std::future<bafx::windows::IpcClientResponse> writer;
    std::future<bafx::windows::IpcClientResponse> secondWriter;
    std::future<std::pair<bafx::desktop::HostRuntimeSnapshot, bafx::desktop::HostStateSnapshot>> reader;
    ~PendingGatedHostWork()
    {
        // Release first, even on an assertion/launch failure, before futures join.
        gate.release();
    }
};

[[nodiscard]] std::wstring testPipeName()
{
    return L"\\\\.\\pipe\\BAFX.HostControlTest."
        + std::to_wstring(GetCurrentProcessId())
        + L"."
        + std::to_wstring(GetTickCount64());
}

void checkEffectsEqual(
    const bafx::config::EffectsConfig& actual,
    const bafx::config::EffectsConfig& expected)
{
    BAFX_CHECK(actual.enabled == expected.enabled);
    BAFX_CHECK(actual.diskLayerEnabled == expected.diskLayerEnabled);
    BAFX_CHECK(actual.ringsLayerEnabled == expected.ringsLayerEnabled);
    BAFX_CHECK(
        actual.clickShardsLayerEnabled
        == expected.clickShardsLayerEnabled);
    BAFX_CHECK(
        actual.trailShardsLayerEnabled
        == expected.trailShardsLayerEnabled);
    BAFX_CHECK(actual.trailLayerEnabled == expected.trailLayerEnabled);
    BAFX_CHECK(actual.bloomLayerEnabled == expected.bloomLayerEnabled);
    BAFX_CHECK_NEAR(actual.globalScale, expected.globalScale, 0.00001F);
    BAFX_CHECK_NEAR(actual.opacity, expected.opacity, 0.00001F);
    BAFX_CHECK(actual.clickEnabled == expected.clickEnabled);
    BAFX_CHECK(actual.trailEnabled == expected.trailEnabled);
    BAFX_CHECK_NEAR(actual.trailLength, expected.trailLength, 0.00001F);
    BAFX_CHECK_NEAR(actual.trailWidth, expected.trailWidth, 0.00001F);
    BAFX_CHECK_NEAR(actual.clickTimeScale, expected.clickTimeScale, 0.00001F);
    BAFX_CHECK_NEAR(actual.trailTimeScale, expected.trailTimeScale, 0.00001F);
    BAFX_CHECK_NEAR(actual.trailLifetimeMs, expected.trailLifetimeMs, 0.00001F);
    BAFX_CHECK_NEAR(actual.diskLifetimeMs, expected.diskLifetimeMs, 0.00001F);
    BAFX_CHECK_NEAR(actual.diskRadius, expected.diskRadius, 0.00001F);
    BAFX_CHECK(actual.ringsCount == expected.ringsCount);
    BAFX_CHECK_NEAR(actual.ringsLifetimeMs, expected.ringsLifetimeMs, 0.00001F);
    BAFX_CHECK_NEAR(actual.ringsRadiusMin, expected.ringsRadiusMin, 0.00001F);
    BAFX_CHECK_NEAR(actual.ringsRadiusMax, expected.ringsRadiusMax, 0.00001F);
    BAFX_CHECK_NEAR(
        actual.ringsAngularVelocityMultiplier,
        expected.ringsAngularVelocityMultiplier,
        0.00001F);
    BAFX_CHECK_NEAR(
        actual.ringsRotationDirection,
        expected.ringsRotationDirection,
        0.00001F);
    BAFX_CHECK_NEAR(
        actual.ringsHdrIntensity,
        expected.ringsHdrIntensity,
        0.00001F);
    BAFX_CHECK_NEAR(
        actual.shardsHdrIntensity,
        expected.shardsHdrIntensity,
        0.00001F);
    BAFX_CHECK_NEAR(actual.trailOpacity, expected.trailOpacity, 0.00001F);
    BAFX_CHECK_NEAR(actual.bloomIntensity, expected.bloomIntensity, 0.00001F);
    BAFX_CHECK_NEAR(actual.bloomDiffusion, expected.bloomDiffusion, 0.00001F);
    BAFX_CHECK_NEAR(actual.bloomThreshold, expected.bloomThreshold, 0.00001F);
    BAFX_CHECK_NEAR(actual.bloomSoftKnee, expected.bloomSoftKnee, 0.00001F);
    BAFX_CHECK_NEAR(actual.bloomClamp, expected.bloomClamp, 0.00001F);
}

}

BAFX_TEST(host_control_runtime_snapshot_preserves_runtime_state)
{
    TemporaryConfigDirectory temporary;
    const bafx::config::Config initial = bafx::config::defaultConfig();
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        initial);

    const bafx::desktop::HostRuntimeSnapshot runtime =
        control.runtimeSnapshot();
    BAFX_CHECK(runtime.configGeneration == 1U);
    BAFX_CHECK(control.runtimeSnapshot().config == runtime.config);
    BAFX_CHECK(!runtime.paused);
    BAFX_CHECK(!runtime.shutdownRequested);
    checkEffectsEqual(runtime.config->effects, initial.effects);

    const bafx::desktop::HostStateSnapshot full = control.snapshot();
    BAFX_CHECK(full.fxProfiles.size() == 4U);
    BAFX_CHECK(full.activeFxProfile == "Unity 原版");
}

BAFX_TEST(application_rules_preserve_manual_intent_and_render_generation)
{
    TemporaryConfigDirectory temporary;
    auto initial = bafx::config::defaultConfig();
    initial.applicationRules.enabled = true;
    initial.applicationRules.rules.push_back({true,
        bafx::config::ApplicationMatchMode::ExecutablePath,
        bafx::windows::processTextUtf8(
            bafx::windows::queryProcessExecutable(GetCurrentProcessId()).wstring())});
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName();
    bafx::desktop::HostControlPlane control(temporary.configPath(), initial, serverOptions);
    BAFX_CHECK(control.runtimeSnapshot().automaticSuppressed);
    BAFX_CHECK(control.start(false).serviceStarted);
    bafx::windows::IpcClientOptions options{};
    options.pipeName = serverOptions.pipeName;
    const bafx::windows::NamedPipeIpcClient client(options);
    BAFX_CHECK(client.transact("Pause").succeeded());
    BAFX_CHECK(control.runtimeSnapshot().paused);
    BAFX_CHECK(client.transact("Resume").succeeded());
    BAFX_CHECK(!control.runtimeSnapshot().paused);
    BAFX_CHECK(control.runtimeSnapshot().automaticSuppressed);
    BAFX_CHECK(client.transact("ResetFxConfig").succeeded());
    BAFX_CHECK(control.snapshot().config.applicationRules == initial.applicationRules);
    const auto state = client.transact("GetState");
    const auto parsed = bafx::control_center::parseHostState(state.payload);
    BAFX_CHECK(parsed.succeeded());
    BAFX_CHECK(parsed.state->automaticSuppressed);
    BAFX_CHECK(!parsed.state->paused);
    BAFX_CHECK(parsed.state->applicationRuleStates == "matched");
    const auto before = control.runtimeSnapshot();
    initial.applicationRules.enabled = false;
    BAFX_CHECK(client.transact("SetConfig {\"generation\":"
        + std::to_string(control.snapshot().generation)
        + ",\"path\":\"applicationRules\",\"value\":"
        + bafx::config::toJson(initial.applicationRules) + "}").succeeded());
    BAFX_CHECK(!control.runtimeSnapshot().automaticSuppressed);
    BAFX_CHECK(control.runtimeSnapshot().configGeneration == before.configGeneration);
    BAFX_CHECK(!control.runtimeSnapshot().paused);
    control.stop();
}

BAFX_TEST(host_control_start_latches_generation_before_accepting_set_config)
{
    TemporaryConfigDirectory temporary;
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName();
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        bafx::config::defaultConfig(),
        serverOptions,
        bafx::desktop::HostSystemIntegration{},
        bafx::windows::recordingCompatibleAvailabilityForBuild(26300U));

    const bafx::desktop::HostControlStartResult start = control.start(true);
    BAFX_CHECK(start.serviceStarted);
    BAFX_CHECK(start.appliedGeneration == 1U);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 500U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const bafx::windows::IpcClientResponse initial = client.transact("GetState");
    BAFX_CHECK(initial.succeeded());
    BAFX_CHECK(
        initial.payload.find(
            "\"productVersion\":\""
            + std::string(bafx::product::version)
            + "\"")
        != std::string::npos);
    BAFX_CHECK(initial.payload.find("\"generation\":1") != std::string::npos);
    BAFX_CHECK(
        initial.payload.find("\"backgroundCapture\":\"active\"")
        != std::string::npos);

    const bafx::windows::IpcClientResponse changed = client.transact(
        "SetConfig {\"generation\":1,\"path\":\"background.mode\","
        "\"value\":\"recording-compatible\"}");
    BAFX_CHECK(changed.succeeded());
    const auto stale = client.transact(
        "SetConfig {\"generation\":1,\"path\":\"effects.opacity\",\"value\":0.5}");
    BAFX_CHECK(!stale.succeeded());
    BAFX_CHECK(stale.errorCode == "generation_conflict");
    const bafx::desktop::HostStateSnapshot current = control.snapshot();
    control.stop();

    std::ifstream log(temporary.directoryPath() / L"ba-click-fx-desktop-support.log", std::ios::binary);
    const std::string diagnostics{std::istreambuf_iterator<char>(log), std::istreambuf_iterator<char>()};
    BAFX_CHECK(diagnostics.find("Event.Name=Control.Mutation.Completed") != std::string::npos);
    BAFX_CHECK(diagnostics.find("Control.Generation.Before=1\n") != std::string::npos);
    BAFX_CHECK(diagnostics.find("Control.Generation.After=2\n") != std::string::npos);
    BAFX_CHECK(diagnostics.find("\"path\":\"background.mode\",\"before\":\"background-aware\",\"after\":\"recording-compatible\"")
        != std::string::npos);
    BAFX_CHECK(diagnostics.find("Error.Code=generation_conflict") != std::string::npos);
    BAFX_CHECK(diagnostics.find("Control.Command=GetState") == std::string::npos);

    BAFX_CHECK(current.generation == 2U);
    BAFX_CHECK(current.generation != start.appliedGeneration);
    BAFX_CHECK(
        current.config.background.mode
        == bafx::config::RenderMode::RecordingCompatible);
}

BAFX_TEST(host_control_large_config_change_preserves_diagnostic_outcome)
{
    TemporaryConfigDirectory temporary;
    auto initial = bafx::config::defaultConfig();
    // Both array snapshots together exceed the writer's 64 KiB record budget.
    for (std::size_t index = 0U; index < 12U; ++index)
    {
        initial.display.overrides.push_back(bafx::config::DisplayOverrideConfig{
            std::string(3'000U, static_cast<char>('a' + index))});
    }
    BAFX_CHECK(bafx::config::validateConfig(initial));
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".large-diagnostic";
    bafx::desktop::HostControlPlane control(temporary.configPath(), initial, serverOptions);
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const auto removed = client.transact(
        "RemoveDisplayOverride {\"generation\":1,\"displayKey\":\""
        + initial.display.overrides.front().displayKey + "\"}");
    control.stop();
    BAFX_CHECK(removed.succeeded());

    std::ifstream log(temporary.directoryPath() / L"ba-click-fx-desktop-support.log", std::ios::binary);
    const std::string diagnostics{std::istreambuf_iterator<char>(log), std::istreambuf_iterator<char>()};
    BAFX_CHECK(diagnostics.find("Event.Name=Control.Mutation.Completed\n") != std::string::npos);
    BAFX_CHECK(diagnostics.find("Control.Succeeded=true\n") != std::string::npos);
    BAFX_CHECK(diagnostics.find("Control.Generation.After=2\n") != std::string::npos);
    BAFX_CHECK(diagnostics.find("Configuration.ChangedCount=1\n") != std::string::npos);
    BAFX_CHECK(diagnostics.find("Configuration.ChangesTruncated=true\n") != std::string::npos);
    BAFX_CHECK(diagnostics.find("\"path\":\"display.overrides\",\"before\":null,\"after\":null,")
        != std::string::npos);
    BAFX_CHECK(diagnostics.find("\"beforeOmitted\":true,\"afterOmitted\":true") != std::string::npos);
    BAFX_CHECK(diagnostics.find("Event.Name=Log.RecordTruncated") == std::string::npos);
    BAFX_CHECK(diagnostics.size() < bafx::windows::diagnosticLogMaximumRecordBytes);
}

BAFX_TEST(host_control_publishes_spout2_runtime_without_changing_generation)
{
    TemporaryConfigDirectory temporary;
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".spout2-runtime";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        bafx::config::defaultConfig(),
        serverOptions,
        bafx::desktop::HostSystemIntegration{},
        bafx::windows::recordingCompatibleAvailabilityForBuild(26300U));
    control.setSpout2RuntimeState(
        true,
        "ba-click-fx-desktop",
        bafx::windows::Spout2SenderStatus::Failed,
        "receiver said \"no\" \\ retry");
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 500U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const bafx::windows::IpcClientResponse state = client.transact("GetState");
    const bafx::desktop::HostStateSnapshot snapshot = control.snapshot();
    control.stop();

    BAFX_CHECK(state.succeeded());
    BAFX_CHECK(snapshot.generation == 1U);
    BAFX_CHECK(snapshot.spout2.enabled);
    BAFX_CHECK(snapshot.spout2.status == "failed");
    BAFX_CHECK(
        snapshot.spout2.outputContract
        == bafx::windows::spout2OutputContract);
    BAFX_CHECK(
        state.payload.find("\"spout2Enabled\":true")
        != std::string::npos);
    BAFX_CHECK(
        state.payload.find(
            "\"spout2Sender\":\"ba-click-fx-desktop\"")
        != std::string::npos);
    BAFX_CHECK(
        state.payload.find("\"spout2Status\":\"failed\"")
        != std::string::npos);
    BAFX_CHECK(
        state.payload.find("receiver said \\\"no\\\" \\\\ retry")
        != std::string::npos);
    BAFX_CHECK(
        state.payload.find(std::string(bafx::windows::spout2OutputContract))
        != std::string::npos);
}

BAFX_TEST(host_control_rejects_recording_mode_below_minimum_build)
{
    TemporaryConfigDirectory temporary;
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".unsupported-build";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        bafx::config::defaultConfig(),
        serverOptions,
        bafx::desktop::HostSystemIntegration{},
        bafx::windows::recordingCompatibleAvailabilityForBuild(26299U));
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const bafx::windows::IpcClientResponse response = client.transact(
        "SetConfig {\"generation\":1,\"path\":\"background.mode\","
        "\"value\":\"recording-compatible\"}");
    const bafx::desktop::HostStateSnapshot state = control.snapshot();
    control.stop();

    BAFX_CHECK(response.transportSucceeded());
    BAFX_CHECK(!response.succeeded());
    BAFX_CHECK(response.errorCode == "unsupported_os_build");
    BAFX_CHECK(response.errorMessage.find("26299") != std::string::npos);
    BAFX_CHECK(response.errorMessage.find("requires OS build 26300 or newer")
        != std::string::npos);
    BAFX_CHECK(state.generation == 1U);
    BAFX_CHECK(
        state.config.background.mode
        == bafx::config::RenderMode::BackgroundAware);
    BAFX_CHECK(!std::filesystem::exists(temporary.configPath()));
}

BAFX_TEST(host_control_falls_back_and_persists_light_background)
{
    TemporaryConfigDirectory temporary;
    bafx::config::Config initial = bafx::config::defaultConfig();
    initial.background.mode = bafx::config::RenderMode::RecordingCompatible;
    BAFX_CHECK(
        bafx::config::saveConfigAtomic(temporary.configPath(), initial)
            .succeeded());

    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".startup-fallback";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        initial,
        serverOptions,
        bafx::desktop::HostSystemIntegration{},
        bafx::windows::recordingCompatibleAvailabilityForBuild(26100U));
    BAFX_CHECK(control.start(false).serviceStarted);
    const bafx::desktop::HostStateSnapshot state = control.snapshot();
    const bafx::config::ConfigLoadResult persisted =
        bafx::config::loadConfig(temporary.configPath());
    control.stop();

    BAFX_CHECK(
        state.config.background.mode
        == bafx::config::RenderMode::LightBackground);
    BAFX_CHECK(persisted.succeeded());
    BAFX_CHECK(
        persisted.config.background.mode
        == bafx::config::RenderMode::LightBackground);
}

BAFX_TEST(host_control_keeps_light_background_when_fallback_save_fails)
{
    TemporaryConfigDirectory temporary;
    bafx::config::Config initial = bafx::config::defaultConfig();
    initial.background.mode = bafx::config::RenderMode::RecordingCompatible;
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".fallback-save-failure";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.directoryPath(),
        initial,
        serverOptions,
        bafx::desktop::HostSystemIntegration{},
        bafx::windows::recordingCompatibleAvailabilityForBuild(26100U));
    BAFX_CHECK(control.start(false).serviceStarted);
    const bafx::desktop::HostStateSnapshot state = control.snapshot();
    control.stop();

    BAFX_CHECK(
        state.config.background.mode
        == bafx::config::RenderMode::LightBackground);
}

BAFX_TEST(host_control_rejects_system_patch_when_external_apply_fails)
{
    TemporaryConfigDirectory temporary;
    FakeSystemIntegration integration{};
    integration.results.push_back(
        bafx::windows::StartupRegistrationResult{
            bafx::windows::StartupRegistrationStatus::Failed,
            bafx::windows::StartupRegistrationOperation::SetValue,
            ERROR_ACCESS_DENIED,
            {}});
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".system-apply-failure";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        bafx::config::defaultConfig(),
        serverOptions,
        integration.dependency(),
        bafx::windows::recordingCompatibleAvailabilityForBuild(26300U));
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const bafx::windows::IpcClientResponse response = client.transact(
        "SetConfig {\"generation\":1,\"path\":\"system.startWithWindows\","
        "\"value\":true}");
    const bafx::desktop::HostStateSnapshot current = control.snapshot();
    control.stop();

    BAFX_CHECK(response.transportSucceeded());
    BAFX_CHECK(!response.succeeded());
    BAFX_CHECK(response.errorCode == "system_integration_failed");
    BAFX_CHECK(response.errorMessage.find("phase=apply") != std::string::npos);
    BAFX_CHECK(
        response.errorMessage.find("operation=set-value")
        != std::string::npos);
    BAFX_CHECK(
        response.errorMessage.find("win32-error=5")
        != std::string::npos);
    BAFX_CHECK(current.generation == 1U);
    BAFX_CHECK(!current.config.system.startWithWindows);
    BAFX_CHECK(!std::filesystem::exists(temporary.configPath()));
    BAFX_CHECK(integration.invocations.size() == 1U);
    BAFX_CHECK(integration.invocations[0].system.startWithWindows);
    BAFX_CHECK(
        integration.invocations[0].phase
        == bafx::desktop::HostSystemIntegrationPhase::Apply);
}

BAFX_TEST(host_control_full_config_applies_system_integration_before_commit)
{
    TemporaryConfigDirectory temporary;
    FakeSystemIntegration integration{};
    integration.results.push_back(
        bafx::windows::StartupRegistrationResult{
            bafx::windows::StartupRegistrationStatus::Updated,
            bafx::windows::StartupRegistrationOperation::SetValue,
            ERROR_SUCCESS,
            {}});
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".system-full-config";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        bafx::config::defaultConfig(),
        serverOptions,
        integration.dependency(),
        bafx::windows::recordingCompatibleAvailabilityForBuild(26300U));
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::config::Config candidate = bafx::config::defaultConfig();
    candidate.system.startWithWindows = true;
    candidate.system.startMinimized = true;
    candidate.system.closeToTray = false;
    candidate.background.mode =
        bafx::config::RenderMode::RecordingCompatible;
    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const bafx::windows::IpcClientResponse response = client.transact(
        "SetConfig " + bafx::config::toJson(candidate, false));
    const bafx::desktop::HostStateSnapshot current = control.snapshot();
    control.stop();

    BAFX_CHECK(response.succeeded());
    BAFX_CHECK(current.generation == 2U);
    BAFX_CHECK(current.config.system.startWithWindows);
    BAFX_CHECK(current.config.system.startMinimized);
    BAFX_CHECK(!current.config.system.closeToTray);
    BAFX_CHECK(integration.invocations.size() == 1U);
    BAFX_CHECK(integration.invocations[0].system.startWithWindows);
    BAFX_CHECK(integration.invocations[0].system.startMinimized);
    const bafx::config::ConfigLoadResult persisted =
        bafx::config::loadConfig(temporary.configPath());
    BAFX_CHECK(persisted.status == bafx::config::ConfigStatus::Ok);
    BAFX_CHECK(persisted.config.system.startWithWindows);
    BAFX_CHECK(persisted.config.system.startMinimized);
}

BAFX_TEST(host_control_compensates_external_state_when_config_save_fails)
{
    TemporaryConfigDirectory temporary;
    FakeSystemIntegration integration{};
    integration.results = {
        bafx::windows::StartupRegistrationResult{
            bafx::windows::StartupRegistrationStatus::Updated,
            bafx::windows::StartupRegistrationOperation::SetValue,
            ERROR_SUCCESS,
            {}},
        bafx::windows::StartupRegistrationResult{
            bafx::windows::StartupRegistrationStatus::Removed,
            bafx::windows::StartupRegistrationOperation::DeleteValue,
            ERROR_SUCCESS,
            {}}};
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".system-compensation";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.directoryPath(),
        bafx::config::defaultConfig(),
        serverOptions,
        integration.dependency());
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const bafx::windows::IpcClientResponse response = client.transact(
        "SetConfig {\"generation\":1,\"path\":\"system.startWithWindows\","
        "\"value\":true}");
    const bafx::desktop::HostStateSnapshot current = control.snapshot();
    control.stop();

    BAFX_CHECK(!response.succeeded());
    BAFX_CHECK(response.errorCode == "config_write_failed");
    BAFX_CHECK(
        response.errorMessage.find("phase=compensate")
        != std::string::npos);
    BAFX_CHECK(
        response.errorMessage.find("operation=delete-value")
        != std::string::npos);
    BAFX_CHECK(
        response.errorMessage.find("win32-error=0")
        != std::string::npos);
    BAFX_CHECK(current.generation == 1U);
    BAFX_CHECK(!current.config.system.startWithWindows);
    BAFX_CHECK(integration.invocations.size() == 2U);
    BAFX_CHECK(integration.invocations[0].system.startWithWindows);
    BAFX_CHECK(!integration.invocations[1].system.startWithWindows);
    BAFX_CHECK(
        integration.invocations[1].phase
        == bafx::desktop::HostSystemIntegrationPhase::Compensate);
}

BAFX_TEST(host_control_reports_compensation_phase_and_win32_failure)
{
    TemporaryConfigDirectory temporary;
    FakeSystemIntegration integration{};
    integration.results = {
        bafx::windows::StartupRegistrationResult{
            bafx::windows::StartupRegistrationStatus::Updated,
            bafx::windows::StartupRegistrationOperation::SetValue,
            ERROR_SUCCESS,
            {}},
        bafx::windows::StartupRegistrationResult{
            bafx::windows::StartupRegistrationStatus::Failed,
            bafx::windows::StartupRegistrationOperation::DeleteValue,
            ERROR_ACCESS_DENIED,
            {}}};
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".system-compensation-failure";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.directoryPath(),
        bafx::config::defaultConfig(),
        serverOptions,
        integration.dependency());
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const bafx::windows::IpcClientResponse response = client.transact(
        "SetConfig {\"generation\":1,\"path\":\"system.startWithWindows\","
        "\"value\":true}");
    const bafx::desktop::HostStateSnapshot current = control.snapshot();
    control.stop();

    BAFX_CHECK(!response.succeeded());
    BAFX_CHECK(response.errorCode == "system_integration_failed");
    BAFX_CHECK(
        response.errorMessage.find("phase=compensate")
        != std::string::npos);
    BAFX_CHECK(
        response.errorMessage.find("operation=delete-value")
        != std::string::npos);
    BAFX_CHECK(
        response.errorMessage.find("win32-error=5")
        != std::string::npos);
    BAFX_CHECK(
        response.errorMessage.find("config-write-error=")
        != std::string::npos);
    BAFX_CHECK(current.generation == 1U);
    BAFX_CHECK(!current.config.system.startWithWindows);
    BAFX_CHECK(integration.invocations.size() == 2U);
}

BAFX_TEST(host_control_serializes_display_override_mutations_by_generation)
{
    TemporaryConfigDirectory temporary;
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".display-override";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        bafx::config::defaultConfig(),
        serverOptions);
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const std::string key = "displayconfig-v1-sha256:test-panel";
    const bafx::windows::IpcClientResponse added = client.transact(
        "SetDisplayOverride {\"generation\":1,\"displayKey\":\""
        + key
        + "\",\"enabled\":false,\"hdrEnabled\":true,"
          "\"framePacing\":\"120\"}");
    BAFX_CHECK(added.succeeded());

    const bafx::windows::IpcClientResponse stale = client.transact(
        "RemoveDisplayOverride {\"generation\":1,\"displayKey\":\""
        + key + "\"}");
    BAFX_CHECK(!stale.succeeded());
    BAFX_CHECK(stale.errorCode == "generation_conflict");

    const bafx::windows::IpcClientResponse removed = client.transact(
        "RemoveDisplayOverride {\"generation\":2,\"displayKey\":\""
        + key + "\"}");
    BAFX_CHECK(removed.succeeded());
    const bafx::desktop::HostStateSnapshot current = control.snapshot();
    control.stop();

    BAFX_CHECK(current.generation == 3U);
    BAFX_CHECK(current.config.display.overrides.empty());
}

BAFX_TEST(host_control_observes_shutdown_after_the_client_receives_its_ack)
{
    TemporaryConfigDirectory temporary;
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName();
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        bafx::config::defaultConfig(),
        serverOptions);
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const bafx::windows::IpcClientResponse response =
        client.transact("Shutdown");
    bafx::desktop::HostStateSnapshot stopped = control.snapshot();
    for (std::size_t attempt = 0U;
         attempt < 200U && !stopped.shutdownRequested;
         ++attempt)
    {
        Sleep(1U);
        stopped = control.snapshot();
    }
    control.stop();

    BAFX_CHECK(response.succeeded());
    BAFX_CHECK(response.payload == "{\"shutdownRequested\":true}");
    BAFX_CHECK(stopped.shutdownRequested);
}

BAFX_TEST(host_control_publishes_one_immutable_display_state_snapshot)
{
    TemporaryConfigDirectory temporary;
    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".display-state";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::config::Config initialConfig = bafx::config::defaultConfig();
    BAFX_CHECK(bafx::config::setDisplayOverride(
        initialConfig,
        bafx::config::DisplayOverrideConfig{
            "displayconfig-v1-sha256:test-display",
            false,
            true,
            bafx::config::FramePacing::Fixed120}));
    BAFX_CHECK(bafx::config::setDisplayOverride(
        initialConfig,
        bafx::config::DisplayOverrideConfig{
            "displayconfig-v1-sha256:offline-display",
            true,
            false,
            bafx::config::FramePacing::Fixed60}));
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        initialConfig,
        serverOptions);
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::DisplaySessionRuntimeSummary session{};
    session.monitor = "monitor-1";
    session.device = R"(\\.\DISPLAY1)";
    session.displayKey = "displayconfig-v1-sha256:test-display";
    session.bounds = RECT{0, 0, 3840, 2160};
    session.targetDpiX = 144U;
    session.targetDpiY = 144U;
    session.windowDpi = 144U;
    session.displayRefreshRate = bafx::windows::DisplayRefreshRate{
        144'000U,
        1'001U,
        bafx::windows::DisplayRefreshRateSource::DisplayConfigPath};
    session.captureRefreshRate = bafx::windows::DisplayRefreshRate{
        60U,
        1U,
        bafx::windows::DisplayRefreshRateSource::DisplayConfigPath};
    session.captureCadenceStatus =
        bafx::windows::BackgroundCadenceRefreshStatus::TargetRate;
    session.captureCadenceFallbackReason =
        bafx::windows::DisplayCaptureCadenceFallbackReason::None;
    session.producerPolicyRefreshRate = session.displayRefreshRate;
    session.freshnessPolicyRefreshRate = session.captureRefreshRate;
    session.freshnessPolicyPeriod = std::chrono::microseconds(16'667);
    session.producerCadence.status =
        bafx::windows::WgcProducerCadenceStatus::Applied;
    session.producerCadence.requested = std::chrono::microseconds(6'951);
    session.producerCadence.applied = std::chrono::microseconds(6'951);
    session.producerCadence.result = S_OK;
    session.physicalCadence.push_back(
        bafx::windows::DisplayPhysicalCadenceRuntimeSummary{
            session.displayRefreshRate,
            session.displayRefreshRate,
            session.displayRefreshRate,
            true,
            true});
    session.sourceAdapterResolved = true;
    session.sourceIdentityResolved = true;
    session.sourceId = 7U;
    session.physicalTargetCount = 1U;
    session.deviceInfo.adapterDescription = L"Test Adapter";
    session.deviceInfo.driverType = bafx::windows::GraphicsDriverType::Hardware;
    session.requestedOutputPreference =
        bafx::windows::CompositionOutputPreference::PreferLinearScRgb;
    session.resolvedOutputPolicy = bafx::windows::compositionOutputPolicyFor(
        bafx::windows::CompositionOutputPreference::PreferLinearScRgb);
    session.deviceInfo.output.transfer =
        bafx::windows::CompositionOutputTransfer::LinearScRgb;
    session.deviceInfo.output.mapping = session.resolvedOutputPolicy.mapping;
    session.outputPolicySatisfied = true;
    session.coordinator = true;
    session.primary = true;
    session.backgroundCaptureActive = true;
    session.backgroundCaptureRestartAllowed = true;
    session.effectsEnabled = false;
    session.hdrEnabled = true;
    session.framePacing = "120";
    session.activeFxRoi.enabled = true;
    session.activeFxRoi.sampleWindowMs = 5'000U;
    session.activeFxRoi.sampleAgeMs = 750U;
    session.activeFxRoi.lastFrameId = 42U;
    session.activeFxRoi.primary.requested = true;
    session.activeFxRoi.primary.executed = true;
    session.activeFxRoi.primary.eligible = true;
    session.activeFxRoi.primary.actualPath =
        bafx::windows::ActiveFxRoiRuntimePath::RoiPyramid;
    session.activeFxRoi.primary.decisionReason =
        bafx::windows::ActiveFxRoiRuntimeReason::Applied;
    session.activeFxRoi.primary.observedFrames = 10U;
    session.activeFxRoi.primary.requestedFrames = 8U;
    session.activeFxRoi.primary.eligibleFrames = 7U;
    session.activeFxRoi.primary.appliedFrames = 6U;
    session.activeFxRoi.primary.warmupFrames = 1U;
    session.activeFxRoi.primary.fallbackFrames = 1U;
    session.activeFxRoi.primary.fullPixels = 82'944'000U;
    session.activeFxRoi.primary.candidatePixels = 24'000'000U;
    session.activeFxRoi.primary.drawnPixels = 31'000'000U;
    session.activeFxRoi.primary.clearedPixels = 2'000'000U;
    session.activeFxRoi.primary.stages.prefilter =
        bafx::windows::ActiveFxRoiStageRuntimeSummary{
            82'944'000U,
            24'000'000U,
            31'000'000U,
            2'000'000U};
    session.activeFxRoi.primary.guardX = 762U;
    session.activeFxRoi.primary.guardY = 430U;
    session.activeFxRoi.primary.phase = 128U;
    session.activeFxRoi.primary.dirtyRect = RECT{-20, 10, 240, 180};
    session.activeFxRoi.primary.alignedRect = RECT{-128, 0, 512, 512};
    session.activeFxRoi.primary.gpu.prefilter.p50Microseconds = 120.5;
    session.activeFxRoi.primary.gpu.prefilter.p95Microseconds = 175.25;
    session.activeFxRoi.primary.reasonCounts[
        static_cast<std::size_t>(
            bafx::windows::ActiveFxRoiRuntimeReason::NoContent)] = 3U;
    session.activeFxRoi.primary.reasonCounts[
        static_cast<std::size_t>(
            bafx::windows::ActiveFxRoiRuntimeReason::Applied)] = 6U;
    session.activeFxRoi.primary.reasonCounts[
        static_cast<std::size_t>(
            bafx::windows::ActiveFxRoiRuntimeReason::RendererFallback)] = 1U;

    bafx::windows::DisplayColorCapabilities color{};
    color.displayPathResolved = true;
    color.advancedColorQueryResult = ERROR_SUCCESS;
    color.advancedColorStateConsistent = true;
    color.activeColorMode = bafx::windows::DisplayColorMode::Hdr;
    color.advancedColorActive = true;
    color.advancedColorInfoV2 = true;
    color.highDynamicRangeSupported = true;
    color.highDynamicRangeUserEnabled = true;
    color.sdrWhiteLevelQueryResult = ERROR_SUCCESS;
    color.sdrWhiteLevelConsistent = true;
    color.sdrWhiteLevelValid = true;
    color.sdrWhiteLevelNits = 203.0F;
    session.colorCapabilities = color;
    session.colorObservation = color;
    session.colorMonitorResult.status =
        bafx::windows::DisplayColorMonitorStatus::Active;
    session.colorMonitorResult.error = S_OK;
    session.colorMonitorResult.generation = 9U;
    session.colorSnapshotDisposition = "fresh";
    session.colorQueryGeneration = 4U;

    bafx::windows::DisplayRuntimeSummary summary{};
    summary.sessionCount = 1U;
    summary.topologyStatus =
        bafx::windows::DisplayTopologyStatus::Complete;
    summary.topologyError = ERROR_SUCCESS;
    summary.sessions.push_back(session);
    control.setDisplayRuntimeSummary(summary, 1U);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);
    const bafx::windows::IpcClientResponse response =
        client.transact("GetDisplayState");
    const bafx::desktop::DisplayStateSnapshot snapshot =
        control.displaySnapshot();

    color.advancedColorInfoV2 = false;
    session.colorCapabilities = color;
    session.colorObservation = color;
    summary.sessions.clear();
    summary.sessions.push_back(session);
    control.setDisplayRuntimeSummary(summary, 1U);
    const bafx::windows::IpcClientResponse legacyColorResponse =
        client.transact("GetDisplayState");
    control.stop();

    BAFX_CHECK(response.succeeded());
    BAFX_CHECK(response.payload.find("\"schemaVersion\":4")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"runtimeGeneration\":1")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"configGeneration\":1")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"appliedConfigGeneration\":1")
        != std::string::npos);
    BAFX_CHECK(response.payload.find(
        "\"offlineOverridesAuthoritative\":true")
        != std::string::npos);
    BAFX_CHECK(response.payload.find(
        "\"displayKey\":\"displayconfig-v1-sha256:offline-display\"")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"device\":\"\\\\\\\\.\\\\DISPLAY1\"")
        != std::string::npos);
    BAFX_CHECK(response.payload.find(
        "\"displayKey\":\"displayconfig-v1-sha256:test-display\"")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"displayRefresh\":{\"numerator\":144000")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"requestedOutput\":\"linear-scrgb\"")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"resolvedOutput\":\"linear-scrgb\"")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"actualOutput\":\"linear-scrgb\"")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"hdrSupported\":true")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"hdrActive\":true")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"effectsEnabled\":false")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"hdrEnabled\":true")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"framePacing\":\"120\"")
        != std::string::npos);
    BAFX_CHECK(response.payload.find(
        "\"captureCadenceStatus\":\"target-rate\"")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"producerAppliedPeriodUs\":6951")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"hdrUserEnabled\":true")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"sdrWhiteLevelNits\":203")
        != std::string::npos);
    BAFX_CHECK(response.payload.find("\"outputFallbackResult\":0")
        != std::string::npos);
    BAFX_CHECK(response.payload.find(
        "\"actualPath\":\"roi-pyramid\"") != std::string::npos);
    BAFX_CHECK(response.payload.find("\"fallbackFrames\":1")
        != std::string::npos);
    BAFX_CHECK(response.payload.find(
        "\"stages\":{\"prefilter\":{\"fullPixels\":82944000,"
        "\"candidatePixels\":24000000,\"drawnPixels\":31000000,"
        "\"clearedPixels\":2000000}") != std::string::npos);
    BAFX_CHECK(response.payload.find(
        "\"sampleAgeMs\":") != std::string::npos);
    BAFX_CHECK(response.payload.find(
        "\"prefilter\":{\"p50Us\":120.5,\"p95Us\":175.25}")
        != std::string::npos);
    BAFX_CHECK(snapshot.runtimeGeneration == 1U);
    BAFX_CHECK(snapshot.configGeneration == 1U);
    BAFX_CHECK(snapshot.appliedConfigGeneration == 1U);
    BAFX_CHECK(snapshot.offlineOverridesAuthoritative);
    BAFX_CHECK(snapshot.offlineOverrides.size() == 1U);
    BAFX_CHECK(snapshot.offlineOverrides.front().displayKey
        == "displayconfig-v1-sha256:offline-display");
    BAFX_CHECK(snapshot.runtime.sessions.size() == 1U);
    BAFX_CHECK(snapshot.runtime.sessions.front().device == session.device);

    const bafx::control_center::DisplayStateParseResult parsed =
        bafx::control_center::parseDisplayState(response.payload);
    BAFX_CHECK(parsed.succeeded());
    BAFX_CHECK(parsed.state->schemaVersion == 4U);
    BAFX_CHECK(parsed.state->runtimeGeneration == 1U);
    BAFX_CHECK(parsed.state->configGeneration == 1U);
    BAFX_CHECK(parsed.state->offlineOverrides.size() == 1U);
    BAFX_CHECK(parsed.state->offlineOverrides.front().displayKey
        == "displayconfig-v1-sha256:offline-display");
    BAFX_CHECK(parsed.state->sessions.size() == 1U);
    BAFX_CHECK(parsed.state->sessions.front().colorQueryGeneration == 4U);
    BAFX_CHECK(parsed.state->sessions.front().physicalCadence.size() == 1U);
    const auto& parsedRoi = parsed.state->sessions.front().activeFxRoi;
    BAFX_CHECK(parsedRoi.enabled);
    BAFX_CHECK(parsedRoi.sampleAgeMs >= 750U);
    BAFX_CHECK(parsedRoi.lastFrameId == 42U);
    BAFX_CHECK(parsedRoi.primary.actualPath
        == bafx::control_center::ActiveFxRoiPathState::RoiPyramid);
    BAFX_CHECK(parsedRoi.primary.fallbackFrames == 1U);
    BAFX_CHECK(
        parsedRoi.primary.stages.prefilter.candidatePixels == 24'000'000U);
    BAFX_CHECK(parsedRoi.primary.dirtyRect.has_value());
    BAFX_CHECK(parsedRoi.primary.dirtyRect->left == -20);
    BAFX_CHECK(parsedRoi.primary.gpu.prefilter.p95Microseconds == 175.25);

    std::string unknownSessionField = response.payload;
    unknownSessionField.insert(
        unknownSessionField.find("\"monitor\":"),
        "\"futureSessionField\":true,");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        unknownSessionField).succeeded());

    std::string duplicateSessionField = response.payload;
    duplicateSessionField.insert(
        duplicateSessionField.find("\"monitor\":"),
        "\"monitor\":\"duplicate\",");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        duplicateSessionField).succeeded());

    std::string unknownRoiField = response.payload;
    unknownRoiField.insert(
        unknownRoiField.find("\"enabled\":true", unknownRoiField.find(
            "\"activeFxRoi\":")),
        "\"futureRoiField\":true,");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        unknownRoiField).succeeded());

    std::string duplicateRoiField = response.payload;
    duplicateRoiField.insert(
        duplicateRoiField.find(
            "\"requested\":true",
            duplicateRoiField.find("\"activeFxRoi\":")),
        "\"requested\":false,");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        duplicateRoiField).succeeded());

    std::string missingRoiField = response.payload;
    const std::size_t executedPosition = missingRoiField.find(
        "\"executed\":true,",
        missingRoiField.find("\"activeFxRoi\":"));
    BAFX_CHECK(executedPosition != std::string::npos);
    missingRoiField.erase(executedPosition, 16U);
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        missingRoiField).succeeded());

    std::string invalidRoiPath = response.payload;
    const std::size_t actualPathPosition = invalidRoiPath.find(
        "\"actualPath\":\"roi-pyramid\"");
    BAFX_CHECK(actualPathPosition != std::string::npos);
    invalidRoiPath.replace(
        actualPathPosition,
        26U,
        "\"actualPath\":\"future-path\"");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        invalidRoiPath).succeeded());

    std::string oldSchema = response.payload;
    oldSchema.replace(
        oldSchema.find("\"schemaVersion\":4"),
        17U,
        "\"schemaVersion\":3");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(oldSchema).succeeded());

    std::string futureSchema = response.payload;
    futureSchema.replace(
        futureSchema.find("\"schemaVersion\":4"),
        17U,
        "\"schemaVersion\":5");
    BAFX_CHECK(
        !bafx::control_center::parseDisplayState(futureSchema).succeeded());

    const std::size_t stagesPosition = response.payload.find("\"stages\":");
    BAFX_CHECK(stagesPosition != std::string::npos);

    std::string unknownStageField = response.payload;
    unknownStageField.insert(
        unknownStageField.find("\"fullPixels\":", stagesPosition),
        "\"futureStageField\":0,");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        unknownStageField).succeeded());

    std::string duplicateStageField = response.payload;
    duplicateStageField.insert(
        duplicateStageField.find("\"drawnPixels\":", stagesPosition),
        "\"drawnPixels\":0,");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        duplicateStageField).succeeded());

    std::string missingStageField = response.payload;
    const std::size_t stageCandidatePosition = missingStageField.find(
        "\"candidatePixels\":24000000,",
        stagesPosition);
    BAFX_CHECK(stageCandidatePosition != std::string::npos);
    missingStageField.erase(stageCandidatePosition, 27U);
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        missingStageField).succeeded());

    std::string invalidFallbackCount = response.payload;
    const std::size_t fallbackPosition = invalidFallbackCount.find(
        "\"fallbackFrames\":1",
        invalidFallbackCount.find("\"activeFxRoi\":"));
    BAFX_CHECK(fallbackPosition != std::string::npos);
    invalidFallbackCount.replace(
        fallbackPosition,
        18U,
        "\"fallbackFrames\":9");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        invalidFallbackCount).succeeded());

    std::string invalidStageCoverage = response.payload;
    const std::size_t stageDrawnPosition = invalidStageCoverage.find(
        "\"drawnPixels\":31000000",
        stagesPosition);
    BAFX_CHECK(stageDrawnPosition != std::string::npos);
    invalidStageCoverage.replace(
        stageDrawnPosition,
        22U,
        "\"drawnPixels\":90000000");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        invalidStageCoverage).succeeded());

    std::string inconsistentStageTotals = response.payload;
    const std::size_t pathCandidatePosition = inconsistentStageTotals.find(
        "\"candidatePixels\":24000000",
        inconsistentStageTotals.find("\"activeFxRoi\":"));
    BAFX_CHECK(pathCandidatePosition != std::string::npos);
    inconsistentStageTotals.replace(
        pathCandidatePosition,
        26U,
        "\"candidatePixels\":23999999");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        inconsistentStageTotals).succeeded());

    std::string saturatedStageTotals = response.payload;
    const std::size_t pathFullPosition = saturatedStageTotals.find(
        "\"fullPixels\":82944000",
        saturatedStageTotals.find("\"activeFxRoi\":"));
    BAFX_CHECK(pathFullPosition != std::string::npos);
    saturatedStageTotals.replace(
        pathFullPosition,
        21U,
        "\"fullPixels\":18446744073709551615");
    const std::size_t saturatedStagesPosition = saturatedStageTotals.find(
        "\"stages\":");
    const std::size_t downsamplePosition = saturatedStageTotals.find(
        "\"downsample\":",
        saturatedStagesPosition);
    const std::size_t downsampleFullPosition = saturatedStageTotals.find(
        "\"fullPixels\":0",
        downsamplePosition);
    BAFX_CHECK(downsampleFullPosition != std::string::npos);
    saturatedStageTotals.replace(
        downsampleFullPosition,
        14U,
        "\"fullPixels\":18446744073709551615");
    BAFX_CHECK(bafx::control_center::parseDisplayState(
        saturatedStageTotals).succeeded());

    std::string inconsistentRoiCounts = response.payload;
    const std::size_t observedPosition = inconsistentRoiCounts.find(
        "\"observedFrames\":10",
        inconsistentRoiCounts.find("\"activeFxRoi\":"));
    BAFX_CHECK(observedPosition != std::string::npos);
    inconsistentRoiCounts.replace(
        observedPosition,
        19U,
        "\"observedFrames\":11");
    BAFX_CHECK(!bafx::control_center::parseDisplayState(
        inconsistentRoiCounts).succeeded());

    BAFX_CHECK(legacyColorResponse.succeeded());
    BAFX_CHECK(legacyColorResponse.payload.find("\"hdrSupported\":null")
        != std::string::npos);
    BAFX_CHECK(legacyColorResponse.payload.find("\"hdrUserEnabled\":null")
        != std::string::npos);
}

BAFX_TEST(host_control_fx_config_and_single_param_round_trip_over_ipc)
{
    TemporaryConfigDirectory temporary;
    bafx::config::Config initial = bafx::config::defaultConfig();
    initial.effects.opacity = 0.5F;
    initial.effects.clickTimeScale = 2.0F;
    initial.effects.trailTimeScale = 3.0F;
    initial.effects.trailLifetimeMs = 600.0F;
    initial.effects.trailLength = 2.0F;
    initial.effects.trailWidth = 2.0F;
    initial.effects.diskLifetimeMs = 350.0F;
    initial.effects.ringsCount = 4U;
    initial.effects.ringsLifetimeMs = 900.0F;
    initial.effects.ringsRadiusMin = 45.0F;
    initial.effects.ringsRadiusMax = 95.0F;
    initial.effects.ringsAngularVelocityMultiplier = 14.5F;
    initial.effects.ringsRotationDirection = 0.5F;
    initial.effects.bloomIntensity = 3.5F;
    initial.effects.bloomDiffusion = 8.0F;
    initial.input.trailOnlyWhilePressed = false;
    initial.input.samplingRateHz = 120U;

    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".fx-single";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        initial,
        serverOptions,
        bafx::desktop::HostSystemIntegration{},
        bafx::windows::recordingCompatibleAvailabilityForBuild(26300U));
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);

    const bafx::windows::IpcClientResponse fetched =
        client.transact("GetFxConfig");
    BAFX_CHECK(fetched.succeeded());
    BAFX_CHECK(fetched.payload == bafx::config::getFxConfig(initial, false));
    BAFX_CHECK(fetched.payload.find("\"schemaVersion\"") == std::string::npos);
    BAFX_CHECK(
        fetched.payload.find("\"trailOnlyWhilePressed\"")
        == std::string::npos);
    BAFX_CHECK(
        fetched.payload.find("\"samplingRateHz\"")
        == std::string::npos);
    BAFX_CHECK(fetched.payload.find("\"diskLifetimeMs\":350")
        != std::string::npos);
    BAFX_CHECK(fetched.payload.find("\"ringsCount\":4") != std::string::npos);
    BAFX_CHECK(fetched.payload.find("\"ringsRadiusMin\":45")
        != std::string::npos);
    BAFX_CHECK(fetched.payload.find("\"ringsRadiusMax\":95")
        != std::string::npos);
    BAFX_CHECK(fetched.payload.find("\"ringsAngularVelocityMultiplier\":14.5")
        != std::string::npos);
    BAFX_CHECK(fetched.payload.find("\"ringsRotationDirection\":0.5")
        != std::string::npos);

    const bafx::windows::IpcClientResponse changed = client.transact(
        "SetFxParam {\"generation\":1,\"path\":\"effects.diskLifetimeMs\",\"value\":500}");
    BAFX_CHECK(changed.succeeded());
    const bafx::desktop::HostStateSnapshot applied = control.snapshot();
    BAFX_CHECK(applied.generation == 2U);
    BAFX_CHECK_NEAR(applied.config.effects.diskLifetimeMs, 500.0F, 0.00001F);

    const auto persisted = bafx::config::loadConfig(temporary.configPath());
    BAFX_CHECK(persisted.status == bafx::config::ConfigStatus::Ok);
    BAFX_CHECK_NEAR(
        persisted.config.effects.diskLifetimeMs,
        500.0F,
        0.00001F);

    const bafx::windows::IpcClientResponse rejectedDisplay = client.transact(
        "SetFxParam {\"generation\":2,\"path\":\"display.hdrEnabled\",\"value\":true}");
    const bafx::desktop::HostStateSnapshot afterRejectedDisplay =
        control.snapshot();
    BAFX_CHECK(rejectedDisplay.transportSucceeded());
    BAFX_CHECK(!rejectedDisplay.succeeded());
    BAFX_CHECK(rejectedDisplay.errorCode == "invalid_fx_params");
    BAFX_CHECK(afterRejectedDisplay.generation == 2U);
    BAFX_CHECK(!afterRejectedDisplay.config.display.hdrEnabled);

    const bafx::windows::IpcClientResponse stale = client.transact(
        "SetFxParam {\"generation\":1,\"path\":\"effects.diskLifetimeMs\",\"value\":750}");
    const bafx::desktop::HostStateSnapshot afterStale = control.snapshot();
    control.stop();

    BAFX_CHECK(stale.transportSucceeded());
    BAFX_CHECK(!stale.succeeded());
    BAFX_CHECK(stale.errorCode == "generation_conflict");
    BAFX_CHECK(afterStale.generation == 2U);
    BAFX_CHECK_NEAR(afterStale.config.effects.diskLifetimeMs, 500.0F, 0.00001F);
}

BAFX_TEST(host_control_fx_batch_is_atomic_and_reset_preserves_other_sections)
{
    TemporaryConfigDirectory temporary;
    bafx::config::Config initial = bafx::config::defaultConfig();
    initial.background.mode = bafx::config::RenderMode::RecordingCompatible;
    initial.display.hdrEnabled = true;
    initial.input.trailOnlyWhilePressed = false;
    initial.input.samplingRateHz = 144U;
    initial.system.closeToTray = false;

    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".fx-batch";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        initial,
        serverOptions,
        bafx::desktop::HostSystemIntegration{},
        bafx::windows::recordingCompatibleAvailabilityForBuild(26300U));
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);

    const bafx::windows::IpcClientResponse changed = client.transact(
        "SetFxParams {\"generation\":1,\"patch\":{"
        "\"effects.opacity\":0.25,\"effects.clickTimeScale\":2,"
        "\"effects.trailTimeScale\":3,\"effects.trailLifetimeMs\":600,"
        "\"effects.trailWidth\":2,\"effects.diskLifetimeMs\":350,"
        "\"effects.ringsCount\":4,\"effects.ringsLifetimeMs\":900,"
        "\"effects.ringsRadiusMin\":45,\"effects.ringsRadiusMax\":95,"
        "\"effects.ringsAngularVelocityMultiplier\":14.5,"
        "\"effects.ringsRotationDirection\":0.5,"
        "\"effects.bloomIntensity\":4.2,\"effects.bloomDiffusion\":0,"
        "\"effects.bloomThreshold\":2,\"effects.bloomSoftKnee\":0.5,"
        "\"effects.bloomClamp\":4096}}");
    BAFX_CHECK(changed.succeeded());
    const bafx::desktop::HostStateSnapshot applied = control.snapshot();
    BAFX_CHECK(applied.generation == 2U);
    BAFX_CHECK(changed.payload == bafx::config::getFxConfig(applied.config, false));
    BAFX_CHECK_NEAR(applied.config.effects.opacity, 0.25F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.clickTimeScale, 2.0F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.trailTimeScale, 3.0F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.trailLifetimeMs, 600.0F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.trailLength, 2.0F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.trailWidth, 2.0F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.diskLifetimeMs, 350.0F, 0.00001F);
    BAFX_CHECK(applied.config.effects.ringsCount == 4U);
    BAFX_CHECK_NEAR(applied.config.effects.ringsLifetimeMs, 900.0F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.ringsRadiusMin, 45.0F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.ringsRadiusMax, 95.0F, 0.00001F);
    BAFX_CHECK_NEAR(
        applied.config.effects.ringsAngularVelocityMultiplier,
        14.5F,
        0.00001F);
    BAFX_CHECK_NEAR(
        applied.config.effects.ringsRotationDirection,
        0.5F,
        0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.bloomIntensity, 4.2F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.bloomDiffusion, 0.0F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.bloomThreshold, 2.0F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.bloomSoftKnee, 0.5F, 0.00001F);
    BAFX_CHECK_NEAR(applied.config.effects.bloomClamp, 4096.0F, 0.00001F);

    const auto persistedBatch = bafx::config::loadConfig(temporary.configPath());
    BAFX_CHECK(persistedBatch.status == bafx::config::ConfigStatus::Ok);
    BAFX_CHECK_NEAR(persistedBatch.config.effects.opacity, 0.25F, 0.00001F);
    BAFX_CHECK_NEAR(
        persistedBatch.config.effects.trailLifetimeMs,
        600.0F,
        0.00001F);
    BAFX_CHECK_NEAR(
        persistedBatch.config.effects.diskLifetimeMs,
        350.0F,
        0.00001F);
    BAFX_CHECK(persistedBatch.config.effects.ringsCount == 4U);
    BAFX_CHECK_NEAR(
        persistedBatch.config.effects.ringsLifetimeMs,
        900.0F,
        0.00001F);
    BAFX_CHECK_NEAR(
        persistedBatch.config.effects.ringsRadiusMin,
        45.0F,
        0.00001F);
    BAFX_CHECK_NEAR(
        persistedBatch.config.effects.ringsRadiusMax,
        95.0F,
        0.00001F);
    BAFX_CHECK_NEAR(
        persistedBatch.config.effects.ringsAngularVelocityMultiplier,
        14.5F,
        0.00001F);
    BAFX_CHECK_NEAR(
        persistedBatch.config.effects.ringsRotationDirection,
        0.5F,
        0.00001F);
    BAFX_CHECK_NEAR(
        persistedBatch.config.effects.bloomIntensity,
        4.2F,
        0.00001F);

    const bafx::windows::IpcClientResponse rejected = client.transact(
        "SetFxParams {\"generation\":2,\"patch\":{"
        "\"effects.opacity\":0.75,\"effects.bloomSoftKnee\":2}}");
    const bafx::desktop::HostStateSnapshot afterRejected = control.snapshot();
    BAFX_CHECK(rejected.transportSucceeded());
    BAFX_CHECK(!rejected.succeeded());
    BAFX_CHECK(rejected.errorCode == "invalid_fx_params");
    BAFX_CHECK(afterRejected.generation == 2U);
    BAFX_CHECK_NEAR(afterRejected.config.effects.opacity, 0.25F, 0.00001F);
    BAFX_CHECK_NEAR(afterRejected.config.effects.bloomSoftKnee, 0.5F, 0.00001F);
    const auto persistedAfterRejected = bafx::config::loadConfig(
        temporary.configPath());
    BAFX_CHECK(
        persistedAfterRejected.status == bafx::config::ConfigStatus::Ok);
    BAFX_CHECK_NEAR(
        persistedAfterRejected.config.effects.opacity,
        0.25F,
        0.00001F);
    BAFX_CHECK_NEAR(
        persistedAfterRejected.config.effects.bloomSoftKnee,
        0.5F,
        0.00001F);

    const bafx::windows::IpcClientResponse rejectedProductPath = client.transact(
        "SetFxParams {\"generation\":2,\"patch\":{"
        "\"effects.opacity\":0.75,\"input.samplingRateHz\":30}}");
    const bafx::desktop::HostStateSnapshot afterRejectedProductPath =
        control.snapshot();
    BAFX_CHECK(rejectedProductPath.transportSucceeded());
    BAFX_CHECK(!rejectedProductPath.succeeded());
    BAFX_CHECK(rejectedProductPath.errorCode == "invalid_fx_params");
    BAFX_CHECK(afterRejectedProductPath.generation == 2U);
    BAFX_CHECK_NEAR(
        afterRejectedProductPath.config.effects.opacity,
        0.25F,
        0.00001F);
    BAFX_CHECK(afterRejectedProductPath.config.input.samplingRateHz == 144U);

    const bafx::windows::IpcClientResponse reset =
        client.transact("ResetFxConfig");
    const bafx::desktop::HostStateSnapshot afterReset = control.snapshot();
    control.stop();

    BAFX_CHECK(reset.succeeded());
    BAFX_CHECK(afterReset.generation == 3U);
    BAFX_CHECK(reset.payload == bafx::config::getFxConfig(afterReset.config, false));
    const bafx::config::Config defaults = bafx::config::defaultConfig();
    checkEffectsEqual(afterReset.config.effects, defaults.effects);

    BAFX_CHECK(
        afterReset.config.background.mode
        == bafx::config::RenderMode::RecordingCompatible);
    BAFX_CHECK(afterReset.config.display.hdrEnabled);
    BAFX_CHECK(!afterReset.config.input.trailOnlyWhilePressed);
    BAFX_CHECK(afterReset.config.input.samplingRateHz == 144U);
    BAFX_CHECK(!afterReset.config.system.closeToTray);

    const auto persisted = bafx::config::loadConfig(temporary.configPath());
    BAFX_CHECK(persisted.status == bafx::config::ConfigStatus::Ok);
    checkEffectsEqual(persisted.config.effects, defaults.effects);
    BAFX_CHECK(
        persisted.config.background.mode
        == bafx::config::RenderMode::RecordingCompatible);
    BAFX_CHECK(persisted.config.display.hdrEnabled);
    BAFX_CHECK(!persisted.config.input.trailOnlyWhilePressed);
    BAFX_CHECK(persisted.config.input.samplingRateHz == 144U);
    BAFX_CHECK(!persisted.config.system.closeToTray);
}

BAFX_TEST(host_control_fx_profiles_are_atomic_effects_only_transactions)
{
    TemporaryConfigDirectory temporary;
    bafx::config::Config initial = bafx::config::defaultConfig();
    initial.effects.opacity = 0.25F;
    initial.background.mode = bafx::config::RenderMode::LightBackground;
    initial.display.hdrEnabled = true;
    initial.input.samplingRateHz = 144U;
    initial.performance.activeFxRoiEnabled = true;
    initial.system.closeToTray = false;

    const std::filesystem::path corruptProfileDirectory =
        temporary.directoryPath() / L"fx-profiles";
    std::filesystem::create_directories(corruptProfileDirectory);
    {
        std::ofstream corrupt(
            corruptProfileDirectory / L"损坏.json",
            std::ios::binary | std::ios::trunc);
        corrupt << "{\"opacity\":0.5}";
    }

    bafx::windows::NamedPipeIpcServer::Options serverOptions{};
    serverOptions.pipeName = testPipeName() + L".fx-profiles";
    serverOptions.ioTimeoutMilliseconds = 500U;
    serverOptions.retryDelayMilliseconds = 10U;
    bafx::desktop::HostControlPlane control(
        temporary.configPath(),
        initial,
        serverOptions,
        bafx::desktop::HostSystemIntegration{},
        bafx::windows::recordingCompatibleAvailabilityForBuild(26300U));
    BAFX_CHECK(control.start(false).serviceStarted);

    bafx::windows::IpcClientOptions clientOptions{};
    clientOptions.pipeName = serverOptions.pipeName;
    clientOptions.timeoutMilliseconds = 1'000U;
    const bafx::windows::NamedPipeIpcClient client(clientOptions);

    const bafx::windows::IpcClientResponse initialState = client.transact(
        "GetState");
    BAFX_CHECK(initialState.succeeded());
    const auto parsedInitial = bafx::control_center::parseHostState(
        initialState.payload);
    BAFX_CHECK(parsedInitial.succeeded());
    BAFX_CHECK(parsedInitial.state->fxProfiles.size() == 4U);
    BAFX_CHECK(parsedInitial.state->activeFxProfile == "自定义");
    BAFX_CHECK(!parsedInitial.state->fxProfileWarning.empty());
    BAFX_CHECK(control.snapshot().configGeneration == 1U);

    const bafx::windows::IpcClientResponse saved = client.transact(
        "SaveFxProfile 1 夜间 柔和");
    BAFX_CHECK(saved.succeeded());
    BAFX_CHECK(control.snapshot().generation == 2U);
    BAFX_CHECK(control.snapshot().configGeneration == 1U);
    BAFX_CHECK(std::filesystem::is_regular_file(
        temporary.directoryPath() / L"fx-profiles" / L"夜间 柔和.json"));
    {
        std::ifstream input(
            temporary.directoryPath()
                / L"fx-profiles"
                / L"夜间 柔和.json",
            std::ios::binary);
        const std::string profileJson{
            std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>()};
        const bafx::config::EffectsConfigParseResult parsedProfile =
            bafx::config::parseEffectsJson(profileJson);
        BAFX_CHECK(parsedProfile.succeeded());
        BAFX_CHECK_NEAR(
            parsedProfile.config->opacity,
            0.25F,
            0.00001F);
        BAFX_CHECK(profileJson.find("background") == std::string::npos);
        BAFX_CHECK(profileJson.find("activeFxRoiEnabled")
            == std::string::npos);
    }

    const bafx::windows::IpcClientResponse changed = client.transact(
        "SetFxParam {\"generation\":2,\"path\":\"effects.opacity\",\"value\":0.8}");
    BAFX_CHECK(changed.succeeded());
    BAFX_CHECK(control.snapshot().generation == 3U);
    BAFX_CHECK(control.snapshot().configGeneration == 2U);

    const bafx::windows::IpcClientResponse stale = client.transact(
        "ApplyFxProfile 2 夜间 柔和");
    BAFX_CHECK(!stale.succeeded());
    BAFX_CHECK(stale.errorCode == "generation_conflict");

    const bafx::windows::IpcClientResponse applied = client.transact(
        "ApplyFxProfile 3 夜间 柔和");
    BAFX_CHECK(applied.succeeded());
    const bafx::desktop::HostStateSnapshot afterApply = control.snapshot();
    BAFX_CHECK(afterApply.generation == 4U);
    BAFX_CHECK(afterApply.configGeneration == 3U);
    BAFX_CHECK_NEAR(afterApply.config.effects.opacity, 0.25F, 0.00001F);
    BAFX_CHECK(
        afterApply.config.background.mode
        == bafx::config::RenderMode::LightBackground);
    BAFX_CHECK(afterApply.config.display.hdrEnabled);
    BAFX_CHECK(afterApply.config.input.samplingRateHz == 144U);
    BAFX_CHECK(afterApply.config.performance.activeFxRoiEnabled);
    BAFX_CHECK(!afterApply.config.system.closeToTray);
    BAFX_CHECK(afterApply.activeFxProfile == "夜间 柔和");

    const bafx::windows::IpcClientResponse builtInDelete = client.transact(
        "DeleteFxProfile 4 Unity 原版");
    BAFX_CHECK(!builtInDelete.succeeded());
    BAFX_CHECK(builtInDelete.errorCode == "invalid_fx_profile");
    BAFX_CHECK(control.snapshot().generation == 4U);
    BAFX_CHECK(control.snapshot().configGeneration == 3U);

    const bafx::windows::IpcClientResponse removed = client.transact(
        "DeleteFxProfile 4 夜间 柔和");
    BAFX_CHECK(removed.succeeded());
    const bafx::desktop::HostStateSnapshot afterRemove = control.snapshot();
    control.stop();

    BAFX_CHECK(afterRemove.generation == 5U);
    BAFX_CHECK(afterRemove.configGeneration == 3U);
    BAFX_CHECK(afterRemove.fxProfiles.size() == 4U);
    BAFX_CHECK(afterRemove.activeFxProfile == "自定义");
    BAFX_CHECK(!std::filesystem::exists(
        temporary.directoryPath() / L"fx-profiles" / L"夜间 柔和.json"));
}

BAFX_TEST(host_control_slow_and_failed_saves_publish_complete_snapshots_without_blocking_render)
{
    const std::array requests{
        R"(SetConfig {"generation":1,"path":"effects.opacity","value":0.25})",
        R"(SetFxParam {"generation":1,"path":"effects.opacity","value":0.25})",
        R"(SetFxParams {"generation":1,"patch":{"effects.opacity":0.25}})",
        "ResetFxConfig",
        R"(SetDisplayOverride {"generation":1,"displayKey":"displayconfig-v1-sha256:gate","enabled":false,"hdrEnabled":false,"framePacing":"120"})"};
    for (const bool fail : {false, true})
    {
        for (const auto request : requests)
        {
            TemporaryConfigDirectory temporary;
            auto initial = bafx::config::defaultConfig();
            initial.background.mode = bafx::config::RenderMode::LightBackground;
            initial.effects.opacity = 0.75F;
            BAFX_CHECK(bafx::config::saveConfigAtomic(temporary.configPath(), initial).succeeded());
            GatedHostStorage storage;
            storage.fail = fail;
            bafx::windows::NamedPipeIpcServer::Options options;
            options.pipeName = testPipeName();
            bafx::desktop::HostControlPlane control(temporary.configPath(), initial, options, {},
                bafx::windows::recordingCompatibleAvailabilityForBuild(26300U), {&storage, &GatedHostStorage::save});
            BAFX_CHECK(control.start(false).serviceStarted);
            bafx::windows::IpcClientOptions clientOptions;
            clientOptions.pipeName = options.pipeName;
            clientOptions.timeoutMilliseconds = 4'000U;
            const bafx::windows::NamedPipeIpcClient client(clientOptions);
            PendingGatedHostWork work{storage};
            work.writer = std::async(std::launch::async, [&]
            {
                return client.transact(request);
            });
            const bool entered = storage.waitUntilEntered();
            work.reader = std::async(std::launch::async, [&]
            {
                return std::pair{control.runtimeSnapshot(), control.snapshot()};
            });
            const bool readable = work.reader.wait_for(std::chrono::milliseconds(500)) == std::future_status::ready;
            // Queue a stale mutation while the first transaction still owns persistence.
            if (!fail)
            {
                work.secondWriter = std::async(std::launch::async, [&]
                {
                    return client.transact(R"(SetConfig {"generation":1,"path":"effects.opacity","value":0.5})");
                });
            }
            storage.release();
            const auto saved = work.writer.get();
            const auto observed = work.reader.get();
            bafx::test::check(entered && readable, std::string(request) + ": " + saved.errorCode + ": " + saved.errorMessage);
            BAFX_CHECK(observed.first.config->effects.opacity == 0.75F);
            BAFX_CHECK((control.runtimeSnapshot().config == observed.first.config) == fail);
            BAFX_CHECK(observed.first.configGeneration == 1U);
            BAFX_CHECK(observed.second.config.effects.opacity == 0.75F);
            BAFX_CHECK(observed.second.generation == 1U);
            BAFX_CHECK(saved.succeeded() == !fail);
            if (fail)
            {
                BAFX_CHECK(saved.errorCode == "config_write_failed");
            }
            else
            {
                BAFX_CHECK(work.secondWriter.get().errorCode == "generation_conflict");
            }
            const auto published = control.snapshot();
            BAFX_CHECK(published.generation == (fail ? 1U : 2U));
            BAFX_CHECK(published.configGeneration == (fail ? 1U : 2U));
            BAFX_CHECK(storage.calls == 1U);
            const auto disk = bafx::config::loadConfig(temporary.configPath());
            BAFX_CHECK(disk.succeeded());
            BAFX_CHECK(bafx::config::toJson(disk.config) == bafx::config::toJson(published.config));
            if (fail)
            {
                BAFX_CHECK(bafx::config::toJson(published.config) == bafx::config::toJson(initial));
            }
        }
    }
}

BAFX_TEST(host_control_profile_io_publishes_an_immutable_catalog_only_after_success)
{
    for (const bool fail : {false, true})
    {
        for (const bool remove : {false, true})
        {
            TemporaryConfigDirectory temporary;
            auto initial = bafx::config::defaultConfig();
            initial.background.mode = bafx::config::RenderMode::LightBackground;
            initial.effects.opacity = 0.37F;
            if (remove)
            {
                bafx::desktop::FxProfileStore store(temporary.directoryPath() / L"fx-profiles");
                BAFX_CHECK(store.save("gate-profile", initial.effects).succeeded());
            }
            GatedHostStorage storage;
            storage.fail = fail;
            bafx::windows::NamedPipeIpcServer::Options options;
            options.pipeName = testPipeName();
            bafx::desktop::HostControlPlane control(temporary.configPath(), initial, options, {},
                bafx::windows::recordingCompatibleAvailabilityForBuild(26300U),
                {&storage, nullptr, &GatedHostStorage::saveProfile, &GatedHostStorage::removeProfile});
            BAFX_CHECK(control.start(false).serviceStarted);
            bafx::windows::IpcClientOptions clientOptions;
            clientOptions.pipeName = options.pipeName;
            clientOptions.timeoutMilliseconds = 4'000U;
            const bafx::windows::NamedPipeIpcClient client(clientOptions);
            const auto before = control.snapshot();
            PendingGatedHostWork work{storage};
            work.writer = std::async(std::launch::async, [&]
            {
                return client.transact(remove ? "DeleteFxProfile 1 gate-profile" : "SaveFxProfile 1 gate-profile");
            });
            const bool entered = storage.waitUntilEntered();
            work.reader = std::async(std::launch::async, [&]
            {
                return std::pair{control.runtimeSnapshot(), control.snapshot()};
            });
            const bool readable = work.reader.wait_for(std::chrono::milliseconds(500)) == std::future_status::ready;
            storage.release();
            const auto saved = work.writer.get();
            const auto observed = work.reader.get();
            BAFX_CHECK(entered && readable);
            BAFX_CHECK(observed.second.fxProfiles.size() == before.fxProfiles.size());
            BAFX_CHECK(observed.second.activeFxProfile == before.activeFxProfile);
            BAFX_CHECK(observed.second.generation == 1U);
            BAFX_CHECK(observed.first.configGeneration == 1U);
            BAFX_CHECK(saved.succeeded() == !fail);
            const auto after = control.snapshot();
            BAFX_CHECK(after.generation == (fail ? 1U : 2U));
            BAFX_CHECK(after.configGeneration == 1U);
            BAFX_CHECK(after.fxProfiles.size() == (fail ? before.fxProfiles.size() : (remove ? 4U : 5U)));
            BAFX_CHECK(bafx::config::toJson(after.config) == bafx::config::toJson(before.config));
        }
    }
}

BAFX_TEST(host_control_queued_pause_profile_and_shutdown_finish_after_a_gated_save)
{
    for (const auto operation : {"Pause", "ApplyFxProfile", "Shutdown"})
    {
        TemporaryConfigDirectory temporary;
        auto initial = bafx::config::defaultConfig();
        initial.background.mode = bafx::config::RenderMode::LightBackground;
        GatedHostStorage storage;
        bafx::windows::NamedPipeIpcServer::Options options;
        options.pipeName = testPipeName();
        bafx::desktop::HostControlPlane control(temporary.configPath(), initial, options, {},
            bafx::windows::recordingCompatibleAvailabilityForBuild(26300U), {&storage, &GatedHostStorage::save});
        BAFX_CHECK(control.start(false).serviceStarted);
        bafx::windows::IpcClientOptions clientOptions;
        clientOptions.pipeName = options.pipeName;
        clientOptions.timeoutMilliseconds = 4'000U;
        const bafx::windows::NamedPipeIpcClient client(clientOptions);
        std::string command(operation);
        if (command == "ApplyFxProfile")
        {
            command += " 2 " + control.snapshot().fxProfiles.front().name;
        }
        std::promise<void> secondStarted;
        auto secondReady = secondStarted.get_future();
        PendingGatedHostWork work{storage};
        work.writer = std::async(std::launch::async, [&]
        {
            return client.transact(R"(SetConfig {"generation":1,"path":"effects.opacity","value":0.25})");
        });
        const bool entered = storage.waitUntilEntered();
        work.secondWriter = std::async(std::launch::async, [&]
        {
            secondStarted.set_value();
            return client.transact(command);
        });
        const bool queued = secondReady.wait_for(std::chrono::milliseconds(500)) == std::future_status::ready;
        storage.release();
        const auto saved = work.writer.get();
        const auto next = work.secondWriter.get();
        BAFX_CHECK(entered && queued && saved.succeeded() && next.succeeded());
    }
}
