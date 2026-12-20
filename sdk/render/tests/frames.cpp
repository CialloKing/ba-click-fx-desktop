#include <bafx/fx/simulation_runtime.hpp>
#include <bafx/reference/unity_particle_fixture.hpp>
#include <bafx/render/renderer.hpp>
#include <bafx/render/render.h>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#ifdef BAFX_RENDER_GL
#include "context.hpp"
#endif
#ifdef _WIN32
#include "warp.hpp"
#endif

namespace
{
using namespace bafx;
using namespace std::chrono_literals;
constexpr fx::Viewport large{1950, 1097}, compact{512, 288};
constexpr uint64_t seed = 20260716;

void check(bool ok, const char* what)
{
    if (!ok)
        throw std::runtime_error(what);
}

fx::FrameSnapshot drag()
{
    fx::Simulation sim(seed);
    sim.pointerDown({759, 548.5F}, large, 0ns);
    for (int step = 1; step <= 13; ++step)
    {
        const auto time = (140000000ns * step + 6ns) / 13;
        if (step > 1)
            sim.pointerMove({759 + 36.0F * static_cast<float>(step - 1), 548.5F}, large, time);
        sim.advance(time);
    }
    auto frame = sim.snapshot(large, 140ms);
    frame.trail = {{{759, 548.5F}, 1}, {{1191, 548.5F}, 0}};
    frame.trailStrokes.clear();
    return frame;
}

void run(const std::string& mode, const std::filesystem::path& out)
{
    const bool useD3D = mode == "warp" || mode == "d3d";
    const bool gpu = mode == "gl" || mode == "gles";
    const auto api = !gpu ? render::Api::Cpu :
        mode == "gl" ? render::Api::OpenGL : render::Api::OpenGLES;
    render::Resolver resolve = nullptr;
#ifdef BAFX_RENDER_GL
    if (gpu)
        resolve = TestContext::resolve;
#endif
    std::unique_ptr<render::Renderer> renderer;
#ifdef _WIN32
    std::unique_ptr<D3DReference> d3d;
    if (useD3D)
        d3d = std::make_unique<D3DReference>(mode == "d3d");
    else
#endif
    {
        check(gpu || mode == "cpu", "Unsupported backend");
        renderer = std::make_unique<render::Renderer>(api, resolve);
    }
    std::vector<float> pixels;
    const auto save = [&](const std::string& name) {
        check(std::ranges::all_of(pixels, [](float f){ return std::isfinite(f); }),
            "Non-finite frame");
        if (out.empty())
            return;
        std::ofstream file(out / (name + ".f32"), std::ios::binary);
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.write(reinterpret_cast<const char*>(pixels.data()),
                   static_cast<std::streamsize>(pixels.size() * sizeof(float)));
        file.close();
    };
    const auto draw = [&](const fx::FrameSnapshot& frame, fx::Viewport view) {
        pixels.resize(static_cast<size_t>(view.width) * view.height * 4);
#ifdef _WIN32
        if (d3d)
            return d3d->draw(frame, view, pixels.data());
#endif
        renderer->render(frame, view, pixels);
        check((renderer->texture() != 0) == gpu, "Invalid texture handle");
    };

    if (!out.empty())
    {
        check(std::endian::native == std::endian::little, "Capture requires little endian");
        check(std::filesystem::create_directories(out), "Use a fresh output directory");
        for (int age : {50, 100, 110, 120, 130, 140, 150, 180, 250, 450})
        {
            fx::Simulation sim(seed);
            sim.pointerDown({975, 548.5F}, large, 0ns);
            const auto time = std::chrono::milliseconds(age);
            sim.advance(time);
            draw(sim.snapshot(large, time), large);
            save("click-" + std::to_string(age));
        }
        for (const auto& descriptor : reference::unityParticleFixtureV2Descriptors())
        {
            const auto age = descriptor.ageMilliseconds;
            draw(reference::makeUnityParticleFixtureV2Snapshot(age), large);
            save("fixture-" + std::to_string(age));
        }
        auto frame = drag();
        draw(frame, large);
        save("drag");
        frame.trail.clear();
        frame.trailWidthPixels = 0;
        draw(frame, large);
        save("no-trail");
        frame = {};
        frame.trail = {{{965, 548.5F}, 1}, {{985, 548.5F}, 0}};
        frame.trailWidthPixels = 0.005F * 548.5F;
        draw(frame, large);
        save("trail-only");
    }

    // Run the same sequence through the C entry points and the C++ runtime.
    // The oracle is the production D3D11 FX-only path on a WARP device.
    std::unique_ptr<bafx_renderer, decltype(&bafx_render_destroy)> handle(nullptr, bafx_render_destroy);
    if (!useD3D)
    {
        bafx_renderer* value = nullptr;
        const int backend = !gpu ? BAFX_RENDER_CPU :
            mode == "gl" ? BAFX_RENDER_OPENGL : BAFX_RENDER_OPENGLES;
        check(bafx_render_create(backend, compact.width, compact.height, seed, resolve, &value) == 0,
              "Cannot create C renderer");
        handle.reset(value);
    }

    fx::SimulationRuntime sim(seed);
    std::vector<float> output(compact.width * compact.height * 4);
    bool visible = false;
    for (int i = 0; i < 120; ++i)
    {
        const auto time = 16ms * i;
        const auto ns = std::chrono::duration_cast<fx::SimulationTime>(time).count();
        const auto send = [&](int event, float x, float y) {
            if (handle)
                check(bafx_render_pointer(handle.get(), event, x, y, ns) == 0, "C input failed");
            switch (event)
            {
            case BAFX_RENDER_DOWN: sim.pointerDown({x, y}, compact, time); break;
            case BAFX_RENDER_MOVE: sim.pointerMove({x, y}, compact, time); break;
            case BAFX_RENDER_UP: sim.pointerUp(time); break;
            case BAFX_RENDER_CANCEL: sim.pointerCancel(time); break;
            }
        };
        if (i == 0) send(BAFX_RENDER_DOWN, 8, 10);
        if (i == 2) send(BAFX_RENDER_UP, 0, 0);
        if (i == 5) send(BAFX_RENDER_DOWN, 40, 95);
        if (i >= 7 && i <= 29)
            send(BAFX_RENDER_MOVE, 40.0F + 19.0F * static_cast<float>(i - 6),
                95.0F + 3.0F * static_cast<float>(i));
        if (i == 30) send(BAFX_RENDER_UP, 0, 0);
        if (i == 33) send(BAFX_RENDER_DOWN, 271, 133);
        if (i == 37) send(BAFX_RENDER_CANCEL, 0, 0);
        sim.advance(time);
        draw(sim.snapshot(compact, time), compact);
        sim.onFrameRendered(time);
        if (handle)
        {
            check(bafx_render_frame(handle.get(), ns, output.data(), output.size()) == 0,
                  "C rendering failed");
            check(output == pixels, "C and C++ differ");
        }
        visible |= std::ranges::any_of(pixels, [](float f){ return f > 0.0F; });
        save("sequence-" + std::to_string(i));
    }
    check(visible && std::ranges::all_of(pixels, [](float f){ return f == 0.0F; }),
          "Missing visible or final transparent frame");
    if (gpu)
    {
        check(bafx_render_frame(handle.get(), 2000000000, nullptr, 0) == 0
            && bafx_render_texture(handle.get()) != 0, "Texture-only draw failed");
    }
}
}

int main(int argc, char** argv)
{
    if (argc < 2 || argc > 3)
        return 2;
    const std::string mode = argv[1];
#ifdef BAFX_RENDER_GL
    std::unique_ptr<TestContext> context;
    if (mode == "gl" || mode == "gles")
    {
        try { context = std::make_unique<TestContext>(mode == "gles"); }
        catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 77; }
    }
#endif
    try
    {
        run(mode, argc == 3 ? argv[2] : "");
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << mode << ": " << e.what() << '\n';
        return 1;
    }
}
