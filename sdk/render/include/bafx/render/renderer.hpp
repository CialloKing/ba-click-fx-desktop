#pragma once

#include <bafx/fx/simulation.hpp>
#include <memory>
#include <span>
#include <string_view>

namespace bafx::render
{
using Resolver = void* (*)(const char* name);
enum class Api { Cpu, OpenGL, OpenGLES };

struct Settings
{
    std::string_view theme{"#4ca7ff"};
    float intensity{1.7F};
    float diffusion{7.0F};
    float threshold{1.0F};
    float softKnee{0.0F};
    float clampValue{65472.0F};
};

class Renderer final
{
public:
    explicit Renderer(Api api = Api::Cpu, Resolver resolver = nullptr);
    ~Renderer();
    // Four floats per pixel, linear extended RGBA, top row first. RGB may exceed alpha.
    // Empty output requests GPU texture only. Use a dedicated, current context throughout.
    void render(const fx::FrameSnapshot& frame, fx::Viewport viewport,
                std::span<float> rgba, const Settings& settings = {});
    [[nodiscard]] unsigned texture() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
