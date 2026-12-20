#pragma once

// FX-only passes of src/windows/src/embedded_fx_shaders.hpp. The first
// physical GL row is the logical top row, including in intermediate targets.
namespace bafx::render::detail::gl
{

constexpr const char* materialVertex = R"glsl(
layout(location=0) in vec2 position;
layout(location=1) in vec2 texCoord;
layout(location=2) in vec4 tint;
layout(location=3) in float intensity;
layout(location=4) in float threshold;
layout(location=5) in float bloom;
layout(location=6) in float coverage;
layout(location=7) in float opacity;
uniform vec2 sizePixels;
out vec2 uv;
out vec4 color;
out vec4 parameters;
out float globalOpacity;
void main()
{
    gl_Position = vec4(position / sizePixels * 2.0 - 1.0, 0.0, 1.0);
    uv = texCoord;
    color = tint;
    parameters = vec4(intensity, threshold, bloom, coverage);
    globalOpacity = opacity;
}
)glsl";

constexpr const char* materialFragment = R"glsl(
in vec2 uv;
in vec4 color;
in vec4 parameters;
in float globalOpacity;
uniform sampler2D image;
uniform int kind;
layout(location=0) out vec4 direct;
layout(location=1) out vec4 seed;

void main()
{
    vec4 texel = texture(image, uv);
    float opacity = clamp(globalOpacity, 0.0, 1.0);
    float coverage = texel.a * color.a;
    float emission = coverage;
    if (kind == 0) // Cross
    {
        emission = texel.r;
        coverage = clamp(texel.r * color.a, 0.0, 1.0);
    }
    else if (kind == 1 && coverage < parameters.y) // Dissolve before global opacity
    {
        discard;
    }
    else if (kind == 3) // Trail uses edge coverage only for alpha
    {
        emission = clamp(color.a, 0.0, 1.0);
        float footprint = max(fwidth(uv.y) * 0.5, 1e-6);
        float edge = smoothstep(0.0, footprint, min(uv.y, 1.0 - uv.y));
        coverage = clamp(texel.a * emission * clamp(parameters.w, 0.0, 1.0) * edge, 0.0, 1.0);
    }

    direct = vec4(texel.rgb * color.rgb * parameters.x * emission * opacity, coverage * opacity);
    seed = direct * parameters.z;
}
)glsl";

constexpr const char* fullscreenVertex = R"glsl(
out vec2 uv;
void main()
{
    uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
)glsl";

constexpr const char* bloomFragment = R"glsl(
in vec2 uv;
uniform sampler2D source;
uniform sampler2D detailLayer;
uniform vec2 stepSize;
uniform int stage;
uniform vec3 prefilter; // linear threshold, knee with epsilon, clamp
uniform float exposure;
layout(location=0) out vec4 result;

void main()
{
    vec4 taps = 0.25 * (texture(source, uv - stepSize)
                     + texture(source, uv + vec2(stepSize.x, -stepSize.y))
                     + texture(source, uv + vec2(-stepSize.x, stepSize.y))
                     + texture(source, uv + stepSize));

    if (stage == 0)
    {
        vec3 color = clamp(taps.rgb, 0.0, prefilter.z);
        float peak = max(max(color.r, color.g), color.b);
        float knee = prefilter.y;
        float soft = clamp(peak - (prefilter.x - knee), 0.0, 2.0 * knee);
        soft = soft * soft * (0.25 / knee);
        float amount = max(soft, peak - prefilter.x) / max(peak, 0.0001);
        result = vec4(color, peak) * amount;
    }
    else if (stage == 1)
    {
        result = taps;
    }
    else if (stage == 2)
    {
        result = taps + texture(detailLayer, uv);
    }
    else
    {
        vec4 direct = texture(detailLayer, uv);
        vec4 halo = taps * exposure;
        result = vec4(direct.rgb + halo.rgb, max(direct.a, clamp(halo.a, 0.0, 1.0)));
    }
}
)glsl";

}
