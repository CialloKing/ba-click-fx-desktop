#include <bafx/core/unity_trail_mesh.hpp>
#include <bafx/fx/frame_bounds.hpp>
#include <bafx/fx/simulation.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace
{

using namespace std::chrono_literals;
using namespace bafx::fx;

constexpr Viewport viewport{1950U, 1097U};
constexpr PointF center{975.0F, 548.5F};
constexpr std::uint64_t seed = 20260716U;

// Match the fixed two-endpoint diagnostic in src/capture/main.cpp. The
// stationary first step matters for emission along the next twelve moves.
FrameSnapshot dragTrail()
{
    constexpr PointF start{759.0F, center.y};
    constexpr PointF end{1191.0F, center.y};
    Simulation simulation(seed);
    simulation.pointerDown(start, viewport, 0ns);
    for (int step = 1; step <= 13; ++step)
    {
        const auto time = (140'000'000ns * step + 6ns) / 13;
        if (step > 1)
        {
            const float progress = static_cast<float>(step - 1) / 12.0F;
            const float x = start.x + (end.x - start.x) * progress;
            simulation.pointerMove({x, center.y}, viewport, time);
        }
        simulation.advance(time);
    }
    auto frame = simulation.snapshot(viewport, 140ms);
    frame.trail = {{start, 1.0F}, {end, 0.0F}};
    frame.trailStrokes.clear();
    return frame;
}

void writeFrame(const FrameSnapshot& frame, int ageMs, bool drag)
{
    const auto bounds = visualBounds(frame);
    const auto count = [&](SpriteKind kind) {
        return std::ranges::count(frame.sprites, kind, &Sprite::kind);
    };
    std::vector<bafx::core::UnityTrailPoint> points;
    for (const auto& point : frame.trail)
    {
        points.push_back({point.positionPixels.x, point.positionPixels.y});
    }
    const auto mesh = bafx::core::makeUnityTrailMesh(points, frame.trailWidthPixels);
    if (bounds.status != FrameBoundsStatus::Ok || !std::isfinite(frame.trailWidthPixels)
        || count(SpriteKind::CenterDisk) != (ageMs < 200 ? 1 : 0)
        || count(SpriteKind::DissolveRing) != 2
        || count(SpriteKind::Triangle) != (drag ? 7 : 4)
        || mesh.vertices.size() != (drag ? 12U : 0U))
    {
        throw std::runtime_error("Unexpected capture geometry");
    }

    const auto& rect = bounds.bounds;
    std::cout << "{\"case\":\"" << (drag ? "drag-trail" : "click")
              << "\",\"ageMs\":" << ageMs << ",\"seed\":" << seed
              << ",\"viewport\":[" << viewport.width << ',' << viewport.height
              << "],\"bounds\":[" << rect.left << ',' << rect.top << ','
              << rect.right << ',' << rect.bottom << "],\"sprites\":[";
    const char* separator = "";
    for (const auto& sprite : frame.sprites)
    {
        const auto& c = sprite.color;
        if (!std::isfinite(c.r) || !std::isfinite(c.g) || !std::isfinite(c.b)
            || !std::isfinite(c.a) || !std::isfinite(sprite.artisticIntensity)
            || !std::isfinite(sprite.dissolveThreshold))
        {
            throw std::runtime_error("Non-finite material");
        }
        const char* kind = sprite.kind == SpriteKind::CenterDisk ? "CenterDisk"
            : sprite.kind == SpriteKind::DissolveRing ? "DissolveRing" : "Triangle";
        std::cout << separator << "{\"kind\":\"" << kind << "\",\"centerPixels\":["
                  << sprite.centerPixels.x << ',' << sprite.centerPixels.y
                  << "],\"sizePixels\":" << sprite.sizePixels
                  << ",\"rotationRadians\":" << sprite.rotationRadians
                  << ",\"color\":[" << c.r << ',' << c.g << ',' << c.b << ',' << c.a
                  << "],\"artisticIntensity\":" << sprite.artisticIntensity
                  << ",\"dissolveThreshold\":" << sprite.dissolveThreshold
                  << ",\"atlasFrame\":" << sprite.atlasFrame
                  << ",\"renderQueue\":" << sprite.renderQueue
                  << ",\"contributesBloom\":" << sprite.contributesBloom << '}';
        separator = ",";
    }
    std::cout << "],\"trail\":{\"points\":" << points.size()
              << ",\"widthPixels\":" << frame.trailWidthPixels
              << ",\"vertices\":" << mesh.vertices.size() << "}}\n";
}

}

int main()
{
    try
    {
        std::cout << std::boolalpha << std::setprecision(std::numeric_limits<float>::max_digits10);
        // Each click capture is an independent simulation, not a cumulative timeline.
        for (int age : {50, 100, 110, 120, 130, 140, 150, 180, 250, 450})
        {
            Simulation simulation(seed);
            simulation.pointerDown(center, viewport, 0ns);
            const auto time = std::chrono::milliseconds(age);
            simulation.advance(time);
            writeFrame(simulation.snapshot(viewport, time), age, false);
        }
        writeFrame(dragTrail(), 140, true);
        return std::cout.flush() ? 0 : 1;
    }
    catch (const std::exception& error)
    {
        std::cerr << "bafx_replay: " << error.what() << '\n';
        return 1;
    }
}
