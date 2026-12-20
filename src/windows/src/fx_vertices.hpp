#pragma once

// Shared CPU-side material geometry for D3D11 and the optional rendering SDK.
// This header does not depend on a graphics API or on the Windows SDK.
#include "bafx/core/theme_color.hpp"
#include "bafx/core/unity_ring_mesh.hpp"
#include "bafx/core/unity_trail_mesh.hpp"
#include "bafx/fx/simulation.hpp"

#include <array>
#include <cmath>
#include <span>
#include <vector>

namespace bafx::fx::geometry
{
inline constexpr float trailArtisticIntensity = 23.968628F;
inline constexpr std::int32_t trailRenderQueue = 4499;
inline constexpr float trailCoverageFadeStart = 0.248532F;
inline constexpr float trailCoverageFadeEnd = 0.97941558F;

struct SpriteVertex
{
    float position[2]{};
    float uv[2]{};
    float color[4]{};
    float intensity{1.0F};
    float dissolveThreshold{0.0F};
    float bloomEnabled{0.0F};
    float coverageFactor{1.0F};
    float globalOpacity{1.0F};
};

struct TrailVertexWorkspace
{
    std::vector<bafx::core::UnityTrailPoint> points{};
    bafx::core::UnityTrailMesh mesh{};
    bafx::core::UnityTrailMeshWorkspace meshWorkspace{};
    std::vector<SpriteVertex> vertices{};
};

[[nodiscard]] inline SpriteVertex makeVertex(
    const float x,
    const float y,
    const float u,
    const float v,
    const bafx::fx::ColorF color,
    const float intensity,
    const float dissolveThreshold,
    const bool contributesBloom,
    const float coverageFactor = 1.0F,
    const float globalOpacity = 1.0F) noexcept
{
    return SpriteVertex{
        {x, y},
        {u, v},
        {color.r, color.g, color.b, color.a},
        intensity,
        dissolveThreshold,
        contributesBloom ? 1.0F : 0.0F,
        coverageFactor,
        globalOpacity};
}

[[nodiscard]] inline float evaluateTrailLongitudinalCoverage(const float progress) noexcept
{
    if (progress <= trailCoverageFadeStart)
    {
        return 0.0F;
    }
    if (progress >= trailCoverageFadeEnd)
    {
        return 1.0F;
    }

    const float value = (progress - trailCoverageFadeStart)
        / (trailCoverageFadeEnd - trailCoverageFadeStart);
    // Match the WebGPU transport curve with flat derivatives at both
    // deletion boundaries.
    return value * value * value * (value * (value * 6.0F - 15.0F) + 10.0F);
}

[[nodiscard]] inline std::array<SpriteVertex, 6> makeSpriteVertices(
    const bafx::fx::Sprite& sprite,
    const float globalOpacity,
    const bafx::core::RelativeOklchTheme& theme) noexcept
{
    const float halfSize = sprite.sizePixels * 0.5F;
    const float cosine = std::cos(sprite.rotationRadians);
    const float sine = std::sin(sprite.rotationRadians);
    constexpr std::array<std::array<float, 2>, 4> corners{{
        {-1.0F, -1.0F},
        {1.0F, -1.0F},
        {1.0F, 1.0F},
        {-1.0F, 1.0F}}};
    std::array<std::array<float, 2>, 4> positions{};
    for (std::size_t index = 0; index < corners.size(); ++index)
    {
        const float localX = corners[index][0] * halfSize;
        const float localY = corners[index][1] * halfSize;
        positions[index] = {
            sprite.centerPixels.x + localX * cosine - localY * sine,
            sprite.centerPixels.y + localX * sine + localY * cosine};
    }

    float minimumU = 0.0F;
    float maximumU = 1.0F;
    if (sprite.kind == bafx::fx::SpriteKind::Triangle)
    {
        minimumU = sprite.atlasFrame == 0U ? 0.0F : 0.5F;
        maximumU = minimumU + 0.5F;
    }
    const std::array<std::array<float, 2>, 4> uvs{{
        {minimumU, 0.0F},
        {maximumU, 0.0F},
        {maximumU, 1.0F},
        {minimumU, 1.0F}}};

    const bafx::core::Float3 mappedColor = bafx::core::applyRelativeOklchTheme(
        bafx::core::Float3{sprite.color.r, sprite.color.g, sprite.color.b},
        theme);
    const auto vertex = [
                            &sprite,
                            &positions,
                            &uvs,
                            globalOpacity,
                            mappedColor](const std::size_t index)
    {
        return makeVertex(
            positions[index][0],
            positions[index][1],
            uvs[index][0],
            uvs[index][1],
            bafx::fx::ColorF{
                mappedColor.r,
                mappedColor.g,
                mappedColor.b,
                sprite.color.a},
            sprite.artisticIntensity,
            sprite.dissolveThreshold,
            sprite.contributesBloom,
            1.0F,
            globalOpacity);
    };
    return {vertex(0), vertex(1), vertex(2), vertex(0), vertex(2), vertex(3)};
}

[[nodiscard]] inline std::array<SpriteVertex, bafx::core::unityRingIndexCount>
makeRingVertices(
    const bafx::fx::Sprite& sprite,
    const float globalOpacity,
    const bafx::core::RelativeOklchTheme& theme) noexcept
{
    // Cylinder002 is regular, so its exact topology can remain code-generated.
    static const bafx::core::UnityRingMesh mesh = bafx::core::makeUnityRingMesh();
    std::array<SpriteVertex, bafx::core::unityRingIndexCount> vertices{};
    const float scale = sprite.sizePixels
        / (2.0F * bafx::core::unityRingOuterRadius);
    const float cosine = std::cos(sprite.rotationRadians);
    const float sine = std::sin(sprite.rotationRadians);
    const bafx::core::Float3 mappedColor = bafx::core::applyRelativeOklchTheme(
        bafx::core::Float3{sprite.color.r, sprite.color.g, sprite.color.b},
        theme);
    for (std::size_t index = 0U; index < mesh.indices.size(); ++index)
    {
        const bafx::core::UnityRingVertex& source =
            mesh.vertices[mesh.indices[index]];
        const float rotatedX = source.x * cosine - source.y * sine;
        const float rotatedY = source.x * sine + source.y * cosine;
        vertices[index] = makeVertex(
            sprite.centerPixels.x + rotatedX * scale,
            sprite.centerPixels.y - rotatedY * scale,
            source.u,
            source.v,
            bafx::fx::ColorF{
                mappedColor.r,
                mappedColor.g,
                mappedColor.b,
                sprite.color.a},
            sprite.artisticIntensity,
            sprite.dissolveThreshold,
            sprite.contributesBloom,
            1.0F,
            globalOpacity);
    }
    return vertices;
}

[[nodiscard]] inline std::span<const SpriteVertex> makeTrailVertices(
    const std::span<const bafx::fx::TrailPoint> trail,
    const float trailWidthPixels,
    const float opacity,
    const float globalOpacity,
    const bafx::core::RelativeOklchTheme& theme,
    TrailVertexWorkspace& workspace)
{
    auto& vertices = workspace.vertices;
    vertices.clear();
    if (trail.size() < 2U || trailWidthPixels <= 0.0F)
    {
        return {};
    }

    auto& points = workspace.points;
    points.clear();
    points.reserve(trail.size());
    for (const bafx::fx::TrailPoint& point : trail)
    {
        points.push_back(bafx::core::UnityTrailPoint{
            point.positionPixels.x,
            point.positionPixels.y});
    }

    auto& mesh = workspace.mesh;
    bafx::core::makeUnityTrailMeshInto(points, trailWidthPixels, mesh, workspace.meshWorkspace);
    vertices.reserve(mesh.vertices.size());
    for (const bafx::core::UnityTrailVertex& vertex : mesh.vertices)
    {
        const bafx::core::Float3 trailColor =
            bafx::core::evaluateUnityTrailColor(vertex.progress);
        const bafx::core::Float3 mappedColor =
            bafx::core::applyRelativeOklchTheme(trailColor, theme);
        vertices.push_back(makeVertex(
            vertex.x,
            vertex.y,
            1.0F - vertex.progress,
            vertex.transverse,
            bafx::fx::ColorF{
                mappedColor.r,
                mappedColor.g,
                mappedColor.b,
                opacity},
            trailArtisticIntensity,
            0.0F,
            true,
            evaluateTrailLongitudinalCoverage(vertex.progress),
            globalOpacity));
    }
    return vertices;
}
}
