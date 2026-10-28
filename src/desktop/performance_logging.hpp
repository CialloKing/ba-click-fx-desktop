#pragma once

#include "bafx/config/config.hpp"
#include "bafx/windows/composition_renderer.hpp"
#include "performance_window.hpp"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <atomic>
#include <string_view>

namespace bafx::desktop
{

struct PerformanceLogTiming
{
    std::chrono::nanoseconds summary{};
    std::chrono::nanoseconds fields{};
    std::chrono::nanoseconds lockAndPrepare{};
    std::chrono::nanoseconds format{};
    std::chrono::nanoseconds fileOperations{};
    std::chrono::nanoseconds logWrite{};
    std::chrono::nanoseconds total{};
};

struct PerformanceLogContext
{
    bafx::windows::WindowSize outputSize{};
    bafx::windows::BackgroundCompositeStatus backgroundStatus{
        bafx::windows::BackgroundCompositeStatus::Inactive};
    bool paused{false};
    PerformanceLogTiming previousTiming{};
    std::uint64_t windowSequence{0U};
    std::chrono::system_clock::time_point captureEndedAt{};
    std::uint64_t droppedReports{0U};
    std::uint64_t workerFailures{0U};
    bool asynchronous{false};
    std::chrono::steady_clock::time_point capturedSteady{};
    std::chrono::nanoseconds queueDelay{};
};

void appendAppliedConfiguration(
    const std::filesystem::path& logPath,
    const bafx::config::Config& config,
    bafx::windows::WindowSize outputSize,
    std::string_view reason,
    std::uint64_t generation = 0U) noexcept;

[[nodiscard]] std::chrono::nanoseconds appendPerformanceInterval(
    const std::filesystem::path& logPath,
    const RuntimePerformanceSummary& summary,
    const bafx::config::Config& config,
    const PerformanceLogContext& context,
    std::chrono::nanoseconds intervalDuration,
    std::chrono::nanoseconds previousLogWriteCpu,
    bool finalInterval,
    PerformanceLogTiming* timing = nullptr) noexcept;

// Include aggregation in the measured/reporting boundary so copying and
// sorting samples cannot disappear from diagnostics or escape into rendering.
[[nodiscard]] PerformanceLogTiming appendPerformanceWindow(
    const std::filesystem::path& logPath,
    const RuntimePerformanceWindow& window,
    const bafx::config::Config& config,
    const PerformanceLogContext& context,
    std::chrono::nanoseconds intervalDuration,
    bool finalInterval) noexcept;

// Three bounded windows: caller-owned collection, pending, and worker-owned.
// Only this periodic reporter runs off-thread; lifecycle diagnostics stay local.
class PerformanceReporter final
{
public:
    using Writer = std::function<PerformanceLogTiming(const std::filesystem::path&,
        const RuntimePerformanceWindow&, const bafx::config::Config&,
        const PerformanceLogContext&, std::chrono::nanoseconds, bool)>;
    explicit PerformanceReporter(std::filesystem::path logPath, Writer writer = {});
    ~PerformanceReporter();
    PerformanceReporter(const PerformanceReporter&) = delete;
    PerformanceReporter& operator=(const PerformanceReporter&) = delete;

    // A full/contended queue discards this report and reuses its collection capacity.
    bool submit(RuntimePerformanceWindow& window, const bafx::config::Config& config,
        PerformanceLogContext context, std::chrono::nanoseconds duration) noexcept;
    // Rendering has stopped: drain pending reports and preserve the final window.
    void finish(RuntimePerformanceWindow& window, const bafx::config::Config& config,
        PerformanceLogContext context, std::chrono::nanoseconds duration) noexcept;

private:
    struct Worker;
    void stamp(PerformanceLogContext& context) noexcept;
    void write(const RuntimePerformanceWindow& window, const bafx::config::Config& config,
        PerformanceLogContext context, std::chrono::nanoseconds duration, bool final) noexcept;
    std::filesystem::path logPath_;
    Writer writer_;
    PerformanceLogTiming previousTiming_{};
    std::uint64_t nextSequence_{1U};
    std::uint64_t droppedReports_{0U};
    std::atomic<std::uint64_t> workerFailures_{0U};
    bool finished_{false};
    std::unique_ptr<Worker> worker_;
};

}
