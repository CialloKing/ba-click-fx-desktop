#include <bafx/render/render.h>
#include <bafx/render/renderer.hpp>
#include <bafx/fx/simulation_runtime.hpp>
#include <cmath>
#include <limits>
#include <new>
#include <stdexcept>

using namespace bafx;

struct bafx_renderer
{
    fx::Viewport viewport;
    fx::SimulationRuntime simulation;
    fx::FrameSnapshotWorkspace workspace;
    fx::SimulationTime clock{};
    render::Renderer renderer;
    bool cpu;

    bafx_renderer(fx::Viewport size, uint64_t seed, render::Api api, render::Resolver resolver)
        : viewport(size), simulation(seed), renderer(api, resolver), cpu(api == render::Api::Cpu)
    {
    }
};

namespace
{
bool valid(uint32_t w, uint32_t h)
{
    return w > 0 && h > 0 && w <= 16384 && h <= 16384
        && static_cast<size_t>(w) * h <= std::numeric_limits<size_t>::max() / (4 * sizeof(float));
}

template<class Operation>
int32_t checked(Operation operation, int32_t failure = BAFX_RENDER_FAILED) noexcept
{
    try
    {
        operation();
        return BAFX_RENDER_OK;
    }
    catch (const std::bad_alloc&) { return BAFX_RENDER_NO_MEMORY; }
    catch (const std::invalid_argument&) { return BAFX_RENDER_INVALID; }
    catch (...) { return failure; }
}
}

extern "C"
{
uint32_t BAFX_RENDER_CALL bafx_render_version()
{
    return BAFX_RENDER_ABI_VERSION;
}

int32_t BAFX_RENDER_CALL bafx_render_create(
    int32_t api, uint32_t width, uint32_t height, uint64_t seed,
    bafx_render_resolver resolve, bafx_renderer** result)
{
    if (!result)
        return BAFX_RENDER_INVALID;
    *result = nullptr;
    if (!valid(width, height) || api < BAFX_RENDER_CPU || api > BAFX_RENDER_OPENGLES
        || (api != BAFX_RENDER_CPU && !resolve))
        return BAFX_RENDER_INVALID;
    return checked([&] {
        const auto mode = api == BAFX_RENDER_CPU ? render::Api::Cpu :
            api == BAFX_RENDER_OPENGL ? render::Api::OpenGL : render::Api::OpenGLES;
        *result = new bafx_renderer({width, height}, seed, mode, resolve);
    }, BAFX_RENDER_UNAVAILABLE);
}

void BAFX_RENDER_CALL bafx_render_destroy(bafx_renderer* handle)
{
    delete handle;
}

int32_t BAFX_RENDER_CALL bafx_render_resize(bafx_renderer* handle, uint32_t width, uint32_t height)
{
    if (!handle || !valid(width, height))
        return BAFX_RENDER_INVALID;
    handle->viewport = {width, height};
    return BAFX_RENDER_OK;
}

int32_t BAFX_RENDER_CALL bafx_render_pointer(
    bafx_renderer* handle, int32_t action, float x, float y, int64_t time_ns)
{
    const fx::SimulationTime time{time_ns};
    if (!handle || time < handle->clock || !std::isfinite(x) || !std::isfinite(y)
        // Bound the length of an off-surface drag before distance-based emission.
        || std::abs(x) > 16384 || std::abs(y) > 16384
        || action < BAFX_RENDER_DOWN || action > BAFX_RENDER_CANCEL)
        return BAFX_RENDER_INVALID;
    return checked([&] {
        auto& sim = handle->simulation;
        switch (action)
        {
        case BAFX_RENDER_DOWN: sim.pointerDown({x, y}, handle->viewport, time); break;
        case BAFX_RENDER_MOVE: sim.pointerMove({x, y}, handle->viewport, time); break;
        case BAFX_RENDER_UP: sim.pointerUp(time); break;
        case BAFX_RENDER_CANCEL: sim.pointerCancel(time); break;
        }
        handle->clock = time;
    });
}

int32_t BAFX_RENDER_CALL bafx_render_clear(bafx_renderer* handle)
{
    if (!handle)
        return BAFX_RENDER_INVALID;
    handle->simulation.discardActiveEffects();
    return BAFX_RENDER_OK;
}

int32_t BAFX_RENDER_CALL bafx_render_active(const bafx_renderer* handle)
{
    return handle ? static_cast<int32_t>(handle->simulation.renderingRequired(handle->clock))
                  : BAFX_RENDER_INVALID;
}

int32_t BAFX_RENDER_CALL bafx_render_frame(
    bafx_renderer* handle, int64_t time_ns, float* rgba, size_t capacity)
{
    const fx::SimulationTime time{time_ns};
    if (!handle || time < handle->clock)
        return BAFX_RENDER_INVALID;
    const auto size = handle->viewport;
    const size_t count = static_cast<size_t>(size.width) * size.height * 4;
    if (rgba ? capacity < count : (handle->cpu || capacity != 0))
        return BAFX_RENDER_INVALID;
    return checked([&] {
        handle->clock = time;
        auto& sim = handle->simulation;
        sim.advance(time);
        const auto& frame = sim.snapshotInto(size, time, handle->workspace);
        handle->renderer.render(frame, size, {rgba, rgba ? count : 0});
        sim.onFrameRendered(time);
    });
}

uint32_t BAFX_RENDER_CALL bafx_render_texture(const bafx_renderer* handle)
{
    return handle ? handle->renderer.texture() : 0;
}
}
