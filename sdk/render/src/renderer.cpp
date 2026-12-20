#include "backend.hpp"
#include <bafx/core/color_space.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace bafx::render
{
namespace
{
using namespace detail;

bool valid(float value, float maximum)
{
    return value >= 0.0F && value <= maximum;
}

void append(Scene& scene, Texture texture, std::span<const Vertex> vertices)
{
    if (vertices.empty())
        return;
    for (const auto& v : vertices)
    {
        for (float channel : v.color)
            if (!std::isfinite(channel))
                throw std::invalid_argument("Non-finite material");
        if (!std::isfinite(v.position[0]) || !std::isfinite(v.position[1])
            || !std::isfinite(v.intensity) || !std::isfinite(v.dissolveThreshold)
            || !std::isfinite(v.uv[0]) || !std::isfinite(v.uv[1])
            || !std::isfinite(v.coverageFactor))
            throw std::invalid_argument("Invalid geometry or material");
    }
    if (scene.batches.empty() || scene.batches.back().texture != texture)
        scene.batches.push_back({texture, scene.vertices.size(), 0});
    scene.batches.back().count += vertices.size();
    scene.vertices.insert(scene.vertices.end(), vertices.begin(), vertices.end());
}

void prepare(Scene& scene, fx::geometry::TrailVertexWorkspace& workspace,
             const fx::FrameSnapshot& frame, const Settings& settings)
{
    using namespace fx::geometry;
    const auto theme = core::createRelativeOklchTheme(settings.theme);
    if (!theme || !valid(settings.threshold, 64) || !valid(settings.softKnee, 1)
        || !valid(settings.clampValue, core::halfFloatMaximum)
        || !valid(settings.intensity, 10) || !valid(settings.diffusion, 10)
        || !valid(frame.globalOpacity, 1))
        throw std::invalid_argument("Invalid FX settings");

    const auto plan = core::planUnityBloom({scene.width, scene.height},
        {settings.diffusion, 0.0F, settings.intensity});
    if (plan.status != core::UnityBloomStatus::Ok)
        throw std::invalid_argument("Cannot plan Bloom");
    scene.bloom = plan.plan;
    scene.threshold = core::unityGammaToLinearChannel(settings.threshold);
    scene.knee = scene.threshold * settings.softKnee + 0.00001F;
    scene.clampValue = core::unityGammaToLinearChannel(settings.clampValue);
    scene.vertices.clear();
    scene.batches.clear();

    const auto sprite = [&](const fx::Sprite& s) {
        switch (s.kind)
        {
        case fx::SpriteKind::CenterDisk:
            append(scene, Texture::CenterDisk, makeSpriteVertices(s, frame.globalOpacity, *theme));
            break;
        case fx::SpriteKind::DissolveRing:
            append(scene, Texture::DissolveRing, makeRingVertices(s, frame.globalOpacity, *theme));
            break;
        case fx::SpriteKind::Triangle:
            append(scene, Texture::TriangleAtlas, makeSpriteVertices(s, frame.globalOpacity, *theme));
            break;
        default:
            throw std::invalid_argument("Invalid sprite kind");
        }
    };
    const auto trail = [&](const auto& points, float width, float opacity) {
        append(scene, Texture::Trail, makeTrailVertices(
            points, width, opacity, frame.globalOpacity, *theme, workspace));
    };

    // Preserve the D3D11 insertion point and stable material order.
    auto it = frame.sprites.begin();
    while (it != frame.sprites.end() && it->renderQueue <= trailRenderQueue)
        sprite(*it++);
    if (frame.trailStrokes.empty())
        trail(frame.trail, frame.trailWidthPixels, frame.trailOpacity);
    else
        for (const auto& stroke : frame.trailStrokes)
            trail(stroke.points, stroke.widthPixels, stroke.opacity);
    std::for_each(it, frame.sprites.end(), sprite);
}
}

struct Renderer::Impl
{
    std::unique_ptr<detail::Backend> backend;
    detail::Scene scene;
    fx::geometry::TrailVertexWorkspace workspace;
    bool gpu{};
};

Renderer::Renderer(Api api, Resolver resolver) : impl_(std::make_unique<Impl>())
{
    switch (api)
    {
    case Api::Cpu:
        impl_->backend = detail::makeCpu();
        break;
    case Api::OpenGL:
    case Api::OpenGLES:
        if (!resolver)
            throw std::invalid_argument("GL requires a procedure resolver");
#if defined(BAFX_RENDER_GL)
        impl_->backend = detail::makeGL(api == Api::OpenGLES, resolver);
        impl_->gpu = true;
        break;
#else
        throw std::runtime_error("GL disabled at build time");
#endif
    default:
        throw std::invalid_argument("Unknown backend");
    }
}

Renderer::~Renderer() = default;

void Renderer::render(const fx::FrameSnapshot& frame, fx::Viewport viewport,
                      std::span<float> rgba, const Settings& settings)
{
    if (viewport.width == 0 || viewport.height == 0
        || viewport.width > 16384 || viewport.height > 16384)
        throw std::invalid_argument("Invalid viewport");
    const auto count = static_cast<std::size_t>(viewport.width) * viewport.height * 4;
    if (rgba.size() != count && !(impl_->gpu && rgba.empty()))
        throw std::invalid_argument("Expected tightly packed RGBA32F");
    auto& scene = impl_->scene;
    scene.width = static_cast<int>(viewport.width);
    scene.height = static_cast<int>(viewport.height);
    prepare(scene, impl_->workspace, frame, settings);
    impl_->backend->draw(scene, rgba);
}

unsigned Renderer::texture() const noexcept
{
    return impl_->backend->texture();
}
}
