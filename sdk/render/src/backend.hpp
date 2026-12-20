#pragma once
#include <bafx/core/unity_bloom.hpp>
#include <bafx/render/renderer.hpp>
#include "packed_fx_textures.hpp"
#include "fx_vertices.hpp"
#include <vector>

namespace bafx::render::detail
{
using Texture = windows::PackedFxTextureId; // CenterDisk, DissolveRing, TriangleAtlas, Trail
using Vertex = fx::geometry::SpriteVertex;
struct Batch
{
    Texture texture;
    std::size_t first, count;
};
struct Scene
{
    int width{}, height{};
    std::vector<Vertex> vertices;
    std::vector<Batch> batches;
    core::UnityBloomPlan bloom;
    float threshold{1.0F}, knee{0.00001F}, clampValue{65472.0F};
};
struct Backend
{
    virtual ~Backend() = default;
    // linear extended RGBA32F in top-left order, row 0 first. Empty output skips readback on GPU.
    virtual void draw(const Scene& scene, std::span<float> rgba) = 0;
    virtual unsigned texture() const noexcept { return 0; }
};
std::unique_ptr<Backend> makeCpu();
std::unique_ptr<Backend> makeGL(bool es, Resolver resolve);
}
