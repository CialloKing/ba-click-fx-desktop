#include "backend.hpp"

#include <bafx/core/color_space.hpp>
#include <bafx/core/roi.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace bafx::render::detail
{
namespace
{

using core::BloomExtent;
using core::RectI;
using windows::DecodedPackedFxTexture;

struct Pixel
{
    float r, g, b, a;

    Pixel operator+(Pixel p) const noexcept
    {
        return {r + p.r, g + p.g, b + p.b, a + p.a};
    }

    Pixel operator*(float factor) const noexcept
    {
        return {r * factor, g * factor, b * factor, a * factor};
    }
};

// Match the non-negative FP16 render-target writes in the WARP capture.
// Truncate at pass boundaries, including the 2^-24 spacing below 2^-14.
float halfStore(float value) noexcept
{
    static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4);
    value = std::min(core::halfFloatMaximum, std::max(0.0F, value));
    if (value < 0x1p-14F)
    {
        return std::trunc(value * 0x1p24F) * 0x1p-24F;
    }
    return std::bit_cast<float>(std::bit_cast<std::uint32_t>(value) & 0xFFFFE000U);
}

Pixel store(Pixel p) noexcept
{
    return {halfStore(p.r), halfStore(p.g), halfStore(p.b), halfStore(p.a)};
}

Pixel mix(Pixel a, Pixel b, float t) noexcept
{
    return a * (1.0F - t) + b * t;
}

// Keep the full viewport for UV mapping. Only the active rectangle and a
// transparent one-pixel border need storage. Clamp at the actual texture edge.
struct Image
{
    BloomExtent extent{};
    RectI rect{};
    std::size_t stride{};
    std::vector<Pixel> pixels;

    void reset(BloomExtent size, RectI region)
    {
        extent = size;
        rect = region;
        stride = static_cast<std::size_t>(region.right - region.left + 2);
        pixels.assign(stride * static_cast<std::size_t>(region.bottom - region.top + 2), Pixel{});
    }

    Pixel& at(int x, int y) noexcept
    {
        return pixels[static_cast<std::size_t>(y - rect.top + 1) * stride
                      + static_cast<std::size_t>(x - rect.left + 1)];
    }

    Pixel read(int x, int y) noexcept
    {
        return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom
            ? at(x, y) : Pixel{};
    }
};

struct Axis
{
    int lo, hi;
    float weight;
};

Axis sampleAxis(float uv, int size, bool repeat, bool material) noexcept
{
    const float unit = repeat ? uv - std::floor(uv) : std::clamp(uv, 0.0F, 1.0F);
    // Both paths use eight fractional bits. WARP's sRGB material lookup drops
    // the low bits while its FP16 Bloom lookups round to the nearest step.
    const float scaled = (unit * static_cast<float>(size) - 0.5F) * 256.0F;
    const float texel = (material ? std::floor(scaled) : std::nearbyint(scaled)) / 256.0F;
    const int lo = static_cast<int>(std::floor(texel));
    const auto address = [size, repeat](int x) {
        if (!repeat)
        {
            return std::clamp(x, 0, size - 1);
        }
        return x < 0 ? size - 1 : (x == size ? 0 : x);
    };
    return {address(lo), address(lo + 1), texel - static_cast<float>(lo)};
}

Pixel sampleTexture(const DecodedPackedFxTexture& texture, float u, float v, bool repeat)
{
    static const auto linear = [] {
        std::array<float, 256> table{};
        for (std::size_t i = 0; i < table.size(); ++i)
        {
            table[i] = core::srgbToLinearChannel(static_cast<float>(i) / 255.0F);
        }
        return table;
    }();
    const Axis x = sampleAxis(u, static_cast<int>(texture.width), repeat, true);
    const Axis y = sampleAxis(v, static_cast<int>(texture.height), repeat, true);
    const auto texel = [&](int column, int row) {
        const auto* p = texture.pixels.get() + static_cast<std::size_t>(row) * texture.rowPitch
            + static_cast<std::size_t>(column) * 4U;
        return Pixel{linear[p[0]], linear[p[1]], linear[p[2]], static_cast<float>(p[3]) / 255.0F};
    };
    return mix(mix(texel(x.lo, y.lo), texel(x.hi, y.lo), x.weight),
               mix(texel(x.lo, y.hi), texel(x.hi, y.hi), x.weight), y.weight);
}

void blend(Pixel& target, Pixel source, bool over)
{
    const float remaining = 1.0F - source.a;
    Pixel result = source + target * (over ? remaining : 1.0F);
    result.a = source.a + remaining * target.a;
    target = store(result);
}

// Match D3D's top-left rule on a grid of 256 subpixels per pixel. Edge values
// also provide barycentric coordinates. Attribute interpolation uses the
// original edge values, never the bias used to break shared-edge ties.
struct Point
{
    std::int64_t x, y;

    explicit Point(const Vertex& vertex)
        : x(static_cast<std::int64_t>(std::nearbyint(vertex.position[0] * 256.0F))),
          y(static_cast<std::int64_t>(std::nearbyint(vertex.position[1] * 256.0F)))
    {
    }
};

struct Edge
{
    std::int64_t dx, dy, offset;
    bool inclusive;

    Edge(Point a, Point b)
        : dx(b.x - a.x), dy(b.y - a.y), offset(a.x * b.y - a.y * b.x),
          inclusive(dy < 0 || (dy == 0 && dx > 0))
    {
    }

    std::int64_t value(std::int64_t x, std::int64_t y) const
    {
        return offset + dx * y - dy * x;
    }

    bool outside(std::int64_t valueAtCenter) const
    {
        return valueAtCenter < (inclusive ? 0 : 1);
    }
};

void triangle(Image& direct, Image& seed, Texture material, const DecodedPackedFxTexture& texture,
              const Vertex& a, const Vertex& b, const Vertex& c)
{
    const Point p(a), q(b), r(c);
    const Edge ab(p, q), bc(q, r), ca(r, p);
    const auto area = ab.value(r.x, r.y);
    if (area < 0)
    {
        triangle(direct, seed, material, texture, a, c, b);
        return;
    }
    if (!area)
    {
        return;
    }

    const int left = std::max(direct.rect.left, static_cast<int>(std::min({p.x, q.x, r.x}) / 256));
    const int right = std::min(direct.rect.right, static_cast<int>((std::max({p.x, q.x, r.x}) + 255) / 256));
    const int top = std::max(direct.rect.top, static_cast<int>(std::min({p.y, q.y, r.y}) / 256));
    const int bottom = std::min(direct.rect.bottom, static_cast<int>((std::max({p.y, q.y, r.y}) + 255) / 256));
    const bool disk = material == Texture::CenterDisk;
    const bool trail = material == Texture::Trail;
    const float inv = 1.0F / static_cast<float>(area);
    const auto slope = [&](std::int64_t caDelta, std::int64_t abDelta) {
        return std::abs((b.uv[1] - a.uv[1]) * static_cast<float>(caDelta)
                        + (c.uv[1] - a.uv[1]) * static_cast<float>(abDelta));
    };
    const float footprint = std::max(0.000001F,
        (slope(ca.dx, ab.dx) + slope(ca.dy, ab.dy)) * 128.0F * inv);
    const float opacity = std::clamp(a.globalOpacity, 0.0F, 1.0F);

    for (int y = top; y < bottom; ++y)
    {
        const int x0 = left * 256 + 128;
        const int y0 = y * 256 + 128;
        auto wa = bc.value(x0, y0), wb = ca.value(x0, y0), wc = ab.value(x0, y0);
        for (int x = left; x < right; ++x, wa -= bc.dy * 256, wb -= ca.dy * 256, wc -= ab.dy * 256)
        {
            if (bc.outside(wa) || ca.outside(wb) || ab.outside(wc))
            {
                continue;
            }
            const auto interpolate = [&](float first, float second, float third) {
                return first + ((second - first) * static_cast<float>(wb)
                                + (third - first) * static_cast<float>(wc)) * inv;
            };
            const float u = interpolate(a.uv[0], b.uv[0], c.uv[0]);
            const float v = interpolate(a.uv[1], b.uv[1], c.uv[1]);
            const Pixel texel = sampleTexture(texture, u, v, disk || trail);
            float emission = texel.a * a.color[3];
            float coverage = emission;
            if (material == Texture::DissolveRing && coverage < a.dissolveThreshold)
            {
                continue;
            }
            if (disk)
            {
                emission = texel.r;
                coverage = std::clamp(emission * a.color[3], 0.0F, 1.0F);
            }
            if (trail)
            {
                // Coverage fades across the stroke independently of its HDR emission.
                emission = std::clamp(a.color[3], 0.0F, 1.0F);
                const float fade = interpolate(a.coverageFactor, b.coverageFactor, c.coverageFactor);
                const float edge = std::clamp(std::min(v, 1.0F - v) / footprint, 0.0F, 1.0F);
                coverage = texel.a * emission * std::clamp(fade, 0.0F, 1.0F)
                    * (edge * edge * (3.0F - 2.0F * edge));
            }
            const auto channel = [&](float value, int i) {
                return value * interpolate(a.color[i], b.color[i], c.color[i])
                    * a.intensity * emission * opacity;
            };
            const Pixel color{channel(texel.r, 0), channel(texel.g, 1), channel(texel.b, 2),
                              coverage * opacity};
            blend(direct.at(x, y), color, disk);
            blend(seed.at(x, y), color * a.bloomEnabled, disk);
        }
    }
}

using Pair = std::array<Axis, 2>;

Pair taps(int pixel, int destination, int source, int origin, int end, float radius)
{
    const float center = (static_cast<float>(pixel) + 0.5F) / static_cast<float>(destination);
    const float delta = radius / static_cast<float>(source);
    const auto local = [&](float uv) {
        Axis axis = sampleAxis(uv, source, false, false);
        axis.lo = std::clamp(axis.lo, origin - 1, end) - origin + 1;
        axis.hi = std::clamp(axis.hi, origin - 1, end) - origin + 1;
        return axis;
    };
    return {local(center - delta), local(center + delta)};
}

// Four bilinear samples per pixel. All passes use the same full-viewport
// coordinates even for odd mip extents and partially off-screen effects.
template<typename Write>
void fourTap(const Image& source, BloomExtent size, RectI rect, float radius, Write write)
{
    std::vector<Pair> columns;
    columns.reserve(static_cast<std::size_t>(rect.right - rect.left));
    for (int x = rect.left; x < rect.right; ++x)
    {
        columns.push_back(taps(x, size.width, source.extent.width,
                               source.rect.left, source.rect.right, radius));
    }
    for (int y = rect.top; y < rect.bottom; ++y)
    {
        const Pair ys = taps(y, size.height, source.extent.height,
                             source.rect.top, source.rect.bottom, radius);
        for (int x = rect.left; x < rect.right; ++x)
        {
            const Pair& xs = columns[static_cast<std::size_t>(x - rect.left)];
            const auto bilinear = [&](const Axis& column, const Axis& row) {
                const auto horizontal = [&](int index) {
                    const Pixel* line = source.pixels.data()
                        + static_cast<std::size_t>(index) * source.stride;
                    return mix(line[column.lo], line[column.hi], column.weight);
                };
                return mix(horizontal(row.lo), horizontal(row.hi), row.weight);
            };
            const Pixel sum = bilinear(xs[0], ys[0]) + bilinear(xs[1], ys[0])
                + bilinear(xs[0], ys[1]) + bilinear(xs[1], ys[1]);
            write(x, y, sum * 0.25F);
        }
    }
}

Pixel brightPass(Pixel p, const Scene& scene)
{
    p.r = std::min(p.r, scene.clampValue);
    p.g = std::min(p.g, scene.clampValue);
    p.b = std::min(p.b, scene.clampValue);
    const float brightness = std::max({p.r, p.g, p.b});
    const float knee = scene.knee;
    const float soft = std::clamp(brightness - (scene.threshold - knee), 0.0F, 2.0F * knee);
    const float energy = std::max(soft * soft * (0.25F / knee), brightness - scene.threshold);
    p.a = brightness;
    return p * (energy / std::max(brightness, 0.0001F));
}

RectI support(const Scene& scene)
{
    RectI box{scene.width, scene.height, 0, 0};
    for (const Vertex& v : scene.vertices)
    {
        const float x = v.position[0];
        const float y = v.position[1];
        // Keep signed 64-bit edge products in range before conversion.
        if (!(std::abs(x) <= 1.0e6F && std::abs(y) <= 1.0e6F))
        {
            throw std::invalid_argument("CPU vertex position outside rasterizer range");
        }
        box.left = std::min(box.left, static_cast<int>(std::floor(x)));
        box.top = std::min(box.top, static_cast<int>(std::floor(y)));
        box.right = std::max(box.right, static_cast<int>(std::ceil(x)));
        box.bottom = std::max(box.bottom, static_cast<int>(std::ceil(y)));
    }
    return {std::max(0, box.left), std::max(0, box.top),
            std::min(scene.width, box.right), std::min(scene.height, box.bottom)};
}

class Cpu final : public Backend
{
    Image direct_, seed_, scratch_;
    std::array<Image, core::unityBloomMaxMipCount> levels_;

    static const DecodedPackedFxTexture& textureFor(Texture id)
    {
        static const std::array images{
            windows::decodePackedFxTexture(Texture::CenterDisk),
            windows::decodePackedFxTexture(Texture::DissolveRing),
            windows::decodePackedFxTexture(Texture::TriangleAtlas),
            windows::decodePackedFxTexture(Texture::Trail)};
        return images.at(static_cast<std::size_t>(id));
    }

public:
    void draw(const Scene& scene, std::span<float> rgba) override
    {
        const BloomExtent size{scene.width, scene.height};
        const RectI rect = support(scene);
        const auto count = static_cast<std::size_t>(size.width)
            * static_cast<std::size_t>(size.height) * 4U;
        std::fill_n(rgba.data(), count, 0.0F);
        if (rect.left >= rect.right || rect.top >= rect.bottom)
        {
            return;
        }
        direct_.reset(size, rect);
        seed_.reset(size, rect);
        for (const Batch& batch : scene.batches)
        {
            const auto& texture = textureFor(batch.texture);
            for (std::size_t i = batch.first; i < batch.first + batch.count; i += 3U)
            {
                const auto* v = scene.vertices.data() + i;
                triangle(direct_, seed_, batch.texture, texture, v[0], v[1], v[2]);
            }
        }

        const auto resolve = [&](int x, int y, Pixel bloom) {
            const Pixel direct = direct_.read(x, y);
            const Pixel light = bloom * scene.bloom.exposureGain;
            Pixel final = direct + light;
            final.a = std::max(direct.a, std::clamp(light.a, 0.0F, 1.0F));
            final = store(final);
            const auto index = static_cast<std::size_t>(y) * static_cast<std::size_t>(scene.width)
                + static_cast<std::size_t>(x);
            float* dst = rgba.data() + 4U * index;
            dst[0] = final.r;
            dst[1] = final.g;
            dst[2] = final.b;
            dst[3] = final.a;
        };
        const auto& plan = scene.bloom;
        if (plan.exposureGain == 0.0F || plan.mipCount == 0)
        {
            for (int y = rect.top; y < rect.bottom; ++y)
            {
                for (int x = rect.left; x < rect.right; ++x)
                {
                    resolve(x, y, {});
                }
            }
            return;
        }
        const RectI full{0, 0, size.width, size.height};
        const auto roi = core::planUnityBloomPassRoi(rect, full, plan);
        const bool useRoi = roi.status == core::RoiStatus::Ok;
        const Image* source = &seed_;
        for (std::size_t i = 0; i < plan.mipCount; ++i)
        {
            const auto extent = plan.mipChain[i];
            const auto region = useRoi ? roi.plan.downRects[i] : RectI{0, 0, extent.width, extent.height};
            Image& down = levels_[i];
            down.reset(extent, region);
            fourTap(*source, extent, region, 1.0F, [&](int x, int y, Pixel p) {
                down.at(x, y) = store(i == 0 ? brightPass(p, scene) : p);
            });
            source = &down;
        }
        const float radius = plan.sampleScale * 0.5F;
        for (std::size_t i = plan.mipCount - 1U; i > 0; --i)
        {
            Image& fine = levels_[i - 1U];
            const auto extent = fine.extent;
            const auto region = useRoi ? roi.plan.upRects[i - 1U] : RectI{0, 0, extent.width, extent.height};
            scratch_.reset(extent, region);
            fourTap(*source, extent, region, radius, [&](int x, int y, Pixel p) {
                scratch_.at(x, y) = store(p + fine.read(x, y));
            });
            std::swap(scratch_, fine);
            source = &fine;
        }
        fourTap(*source, size, useRoi ? core::unite(roi.plan.resolveRect, rect) : full,
                radius, resolve);
    }
};

}

std::unique_ptr<Backend> makeCpu()
{
    return std::make_unique<Cpu>();
}

}
