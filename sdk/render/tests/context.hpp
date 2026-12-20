#pragma once

#include <memory>

// One dedicated offscreen context per test process. Destroy the renderer first.
class TestContext final
{
public:
    explicit TestContext(bool es);
    ~TestContext();
    TestContext(const TestContext&) = delete;
    TestContext& operator=(const TestContext&) = delete;
    static void* resolve(const char* name);

private:
    struct State;
    std::unique_ptr<State> state_;
    static thread_local State* current_;
};
