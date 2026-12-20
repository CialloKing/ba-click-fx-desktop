#pragma once

#include <bafx/render/renderer.hpp>

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace bafx::render::detail::gl
{

// Only GL 3.3 / ES 3.0 shared entry points. No link dependency, platform
// headers or process-global loader. WGL resolvers must also supply GL 1.1.
constexpr unsigned version = 0x1F02, majorVersion = 0x821B, minorVersion = 0x821C;
constexpr unsigned maxTextureSize = 0x0D33, maxViewportDims = 0x0D3A;
constexpr unsigned texture2d = 0x0DE1, texture0 = 0x84C0, linear = 0x2601;
constexpr unsigned minFilter = 0x2801, magFilter = 0x2800, wrapS = 0x2802, wrapT = 0x2803;
constexpr int clampEdge = 0x812F, repeat = 0x2901, srgb8Alpha8 = 0x8C43, rgba16f = 0x881A;
constexpr unsigned rgba = 0x1908, unsignedByte = 0x1401, halfFloat = 0x140B, float32 = 0x1406;
constexpr unsigned framebuffer = 0x8D40, complete = 0x8CD5, color0 = 0x8CE0;
constexpr unsigned colorBit = 0x4000, arrayBuffer = 0x8892, streamDraw = 0x88E0;
constexpr unsigned triangles = 0x0004, blend = 0x0BE2, add = 0x8006, invAlpha = 0x0303;
constexpr unsigned vertexShader = 0x8B31, fragmentShader = 0x8B30;
constexpr unsigned compileStatus = 0x8B81, linkStatus = 0x8B82;
constexpr unsigned packBuffer = 0x88EB, unpackBuffer = 0x88EC;
constexpr unsigned packAlignment = 0x0D05, unpackAlignment = 0x0CF5;
constexpr unsigned packRowLength = 0x0D02, unpackRowLength = 0x0CF2;
constexpr unsigned packSkipRows = 0x0D03, unpackSkipRows = 0x0CF3;
constexpr unsigned packSkipPixels = 0x0D04, unpackSkipPixels = 0x0CF4;
constexpr unsigned depthTest = 0x0B71, stencilTest = 0x0B90, scissorTest = 0x0C11;
constexpr unsigned cullFace = 0x0B44, discard = 0x8C89, dither = 0x0BD0;

struct Dispatch final
{
    explicit Dispatch(Resolver resolver) : resolve(resolver) {}

private:
    Resolver resolve;

    template<class Function>
    Function load(const char* name) const
    {
        void* address = resolve ? resolve(name) : nullptr;
        const auto value = reinterpret_cast<std::intptr_t>(address);
        if (value >= -1 && value <= 3)
        {
            throw std::runtime_error(std::string("Missing GL function: ") + name);
        }
        return reinterpret_cast<Function>(address);
    }

public:
#if defined(_WIN32)
#define BAFX_APIENTRY __stdcall
#else
#define BAFX_APIENTRY
#endif
#define BAFX_GL(result, name, ...) \
    using name##Proc = result (BAFX_APIENTRY *)(__VA_ARGS__); \
    name##Proc name = load<name##Proc>("gl" #name)

    BAFX_GL(const unsigned char*, GetString, unsigned);
    BAFX_GL(void, GetIntegerv, unsigned, int*);
    BAFX_GL(unsigned, GetError);
    BAFX_GL(void, Enable, unsigned);
    BAFX_GL(void, Disable, unsigned);
    BAFX_GL(void, ColorMask, unsigned char, unsigned char, unsigned char, unsigned char);
    BAFX_GL(void, BlendEquation, unsigned);
    BAFX_GL(void, BlendFuncSeparate, unsigned, unsigned, unsigned, unsigned);
    BAFX_GL(void, ClearColor, float, float, float, float);
    BAFX_GL(void, Clear, unsigned);
    BAFX_GL(void, Viewport, int, int, int, int);
    BAFX_GL(void, GenTextures, int, unsigned*);
    BAFX_GL(void, DeleteTextures, int, const unsigned*);
    BAFX_GL(void, ActiveTexture, unsigned);
    BAFX_GL(void, BindTexture, unsigned, unsigned);
    BAFX_GL(void, BindSampler, unsigned, unsigned);
    BAFX_GL(void, TexImage2D, unsigned, int, int, int, int, int, unsigned, unsigned, const void*);
    BAFX_GL(void, TexParameteri, unsigned, unsigned, int);
    BAFX_GL(void, GenFramebuffers, int, unsigned*);
    BAFX_GL(void, DeleteFramebuffers, int, const unsigned*);
    BAFX_GL(void, BindFramebuffer, unsigned, unsigned);
    BAFX_GL(void, FramebufferTexture2D, unsigned, unsigned, unsigned, unsigned, int);
    BAFX_GL(unsigned, CheckFramebufferStatus, unsigned);
    BAFX_GL(void, DrawBuffers, int, const unsigned*);
    BAFX_GL(void, PixelStorei, unsigned, int);
    BAFX_GL(void, ReadPixels, int, int, int, int, unsigned, unsigned, void*);
    BAFX_GL(unsigned, CreateShader, unsigned);
    BAFX_GL(void, DeleteShader, unsigned);
    BAFX_GL(void, ShaderSource, unsigned, int, const char* const*, const int*);
    BAFX_GL(void, CompileShader, unsigned);
    BAFX_GL(void, GetShaderiv, unsigned, unsigned, int*);
    BAFX_GL(void, GetShaderInfoLog, unsigned, int, int*, char*);
    BAFX_GL(unsigned, CreateProgram);
    BAFX_GL(void, DeleteProgram, unsigned);
    BAFX_GL(void, AttachShader, unsigned, unsigned);
    BAFX_GL(void, LinkProgram, unsigned);
    BAFX_GL(void, GetProgramiv, unsigned, unsigned, int*);
    BAFX_GL(void, GetProgramInfoLog, unsigned, int, int*, char*);
    BAFX_GL(void, UseProgram, unsigned);
    BAFX_GL(int, GetUniformLocation, unsigned, const char*);
    BAFX_GL(void, Uniform1i, int, int);
    BAFX_GL(void, Uniform1f, int, float);
    BAFX_GL(void, Uniform2f, int, float, float);
    BAFX_GL(void, Uniform3f, int, float, float, float);
    BAFX_GL(void, GenVertexArrays, int, unsigned*);
    BAFX_GL(void, DeleteVertexArrays, int, const unsigned*);
    BAFX_GL(void, BindVertexArray, unsigned);
    BAFX_GL(void, GenBuffers, int, unsigned*);
    BAFX_GL(void, DeleteBuffers, int, const unsigned*);
    BAFX_GL(void, BindBuffer, unsigned, unsigned);
    BAFX_GL(void, BufferData, unsigned, std::ptrdiff_t, const void*, unsigned);
    BAFX_GL(void, EnableVertexAttribArray, unsigned);
    BAFX_GL(void, VertexAttribPointer, unsigned, int, unsigned, unsigned char, int, const void*);
    BAFX_GL(void, DrawArrays, unsigned, int, int);

#undef BAFX_GL
#undef BAFX_APIENTRY
};

}
