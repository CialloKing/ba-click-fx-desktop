#include "backend.hpp"
#include "gl_dispatch.hpp"
#include "gl_shaders.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>

namespace bafx::render::detail
{
namespace
{

struct Surface
{
    unsigned fbo{};
    unsigned color{};
    unsigned seed{}; // second attachment of the material pass only
    int width{}, height{};
};

enum class Stage { Prefilter, Downsample, Upsample, Resolve };

class GlBackend final : public Backend
{
public:
    GlBackend(bool es, Resolver resolve) : api(resolve), embedded(es)
    {
        const auto* version = api.GetString(gl::version);
        if (!version)
        {
            throw std::runtime_error("Missing current GL context");
        }
        const std::string_view text(reinterpret_cast<const char*>(version));
        int major{}, minor{};
        api.GetIntegerv(gl::majorVersion, &major);
        api.GetIntegerv(gl::minorVersion, &minor);
        if (text.starts_with("OpenGL ES") != es || major < 3 || (!es && major == 3 && minor < 3))
        {
            throw std::runtime_error(es ? "Requires OpenGL ES 3.0+" : "Requires OpenGL 3.3+");
        }
        int textureLimit{};
        api.GetIntegerv(gl::maxTextureSize, &textureLimit);
        api.GetIntegerv(gl::maxViewportDims, limits);
        for (auto& axis : limits)
        {
            axis = std::min(axis, textureLimit);
        }
        check();
    }

    GlBackend(const GlBackend&) = delete;
    GlBackend& operator=(const GlBackend&) = delete;

    ~GlBackend() override
    {
        clearTargets();
        api.DeleteTextures(static_cast<int>(textures.size()), textures.data());
        api.DeleteBuffers(1, &vbo);
        api.DeleteVertexArrays(1, &vao);
        api.DeleteProgram(material);
        api.DeleteProgram(bloom);
    }

    void initialize()
    {
        prepare();
        link(material, gl::materialVertex, gl::materialFragment);
        link(bloom, gl::fullscreenVertex, gl::bloomFragment);

        api.GenVertexArrays(1, &vao);
        api.BindVertexArray(vao);
        api.GenBuffers(1, &vbo);
        api.BindBuffer(gl::arrayBuffer, vbo);
        const auto attribute = [this](unsigned slot, int count, std::size_t offset)
        {
            api.VertexAttribPointer(slot, count, gl::float32, 0, sizeof(Vertex),
                reinterpret_cast<const void*>(offset));
            api.EnableVertexAttribArray(slot);
        };
        attribute(0, 2, offsetof(Vertex, position));
        attribute(1, 2, offsetof(Vertex, uv));
        attribute(2, 4, offsetof(Vertex, color));
        attribute(3, 1, offsetof(Vertex, intensity));
        attribute(4, 1, offsetof(Vertex, dissolveThreshold));
        attribute(5, 1, offsetof(Vertex, bloomEnabled));
        attribute(6, 1, offsetof(Vertex, coverageFactor));
        attribute(7, 1, offsetof(Vertex, globalOpacity));

        for (Texture id : {Texture::CenterDisk, Texture::DissolveRing,
                           Texture::TriangleAtlas, Texture::Trail})
        {
            const auto image = windows::decodePackedFxTexture(id);
            const bool wrap = id == Texture::CenterDisk || id == Texture::Trail;
            allocate(textures[static_cast<unsigned>(id)], static_cast<int>(image.width),
                static_cast<int>(image.height), wrap ? gl::repeat : gl::clampEdge, image.pixels.get());
        }
        api.BindVertexArray(0);
        check();
    }

    unsigned texture() const noexcept override { return output.color; }

    void draw(const Scene& scene, std::span<float> pixels) override
    {
        if (scene.width > limits[0] || scene.height > limits[1])
        {
            throw std::invalid_argument("GL viewport or texture limit exceeded");
        }
        if (scene.vertices.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())
            || scene.vertices.size() > std::numeric_limits<std::ptrdiff_t>::max() / sizeof(Vertex))
        {
            throw std::invalid_argument("GL vertex buffer too large");
        }

        prepare();
        resize(scene);
        api.BindVertexArray(vao);
        drawMaterials(scene);
        drawBloom(scene);
        if (!pixels.empty())
        {
            api.ReadPixels(0, 0, scene.width, scene.height, gl::rgba, gl::float32, pixels.data());
        }
        api.UseProgram(0);
        api.BindVertexArray(0);
        api.BindFramebuffer(gl::framebuffer, 0);
        api.ActiveTexture(gl::texture0);
        check();
    }

private:
    void check() const
    {
        if (const unsigned error = api.GetError())
        {
            throw std::runtime_error("GL error " + std::to_string(error));
        }
    }

    // Dedicated context. In particular, client pointers must never be
    // interpreted as offsets into pixel buffer objects supplied by a host.
    void prepare() const
    {
        for (unsigned cap : {gl::depthTest, gl::stencilTest, gl::scissorTest,
                             gl::cullFace, gl::discard, gl::dither})
        {
            api.Disable(cap);
        }
        api.ColorMask(1, 1, 1, 1);
        api.BindBuffer(gl::packBuffer, 0);
        api.BindBuffer(gl::unpackBuffer, 0);
        api.PixelStorei(gl::packAlignment, 4);
        api.PixelStorei(gl::unpackAlignment, 4);
        for (unsigned key : {gl::packRowLength, gl::unpackRowLength, gl::packSkipPixels,
                             gl::unpackSkipPixels, gl::packSkipRows, gl::unpackSkipRows})
        {
            api.PixelStorei(key, 0);
        }
        api.BindSampler(0, 0);
        api.BindSampler(1, 0);
        api.ActiveTexture(gl::texture0);
    }

    void link(unsigned& program, const char* vertex, const char* fragment)
    {
        const char* header = embedded
            ? "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\n"
            : "#version 330 core\n";
        program = api.CreateProgram();
        if (!program)
        {
            throw std::runtime_error("GL program allocation failed");
        }
        int ok{};
        char log[4096]{};
        for (unsigned type : {gl::vertexShader, gl::fragmentShader})
        {
            const unsigned shader = api.CreateShader(type);
            if (!shader)
            {
                throw std::runtime_error("GL shader allocation failed");
            }
            const char* sources[] = {header, type == gl::vertexShader ? vertex : fragment};
            api.ShaderSource(shader, 2, sources, nullptr);
            api.CompileShader(shader);
            api.GetShaderiv(shader, gl::compileStatus, &ok);
            if (!ok)
            {
                api.GetShaderInfoLog(shader, sizeof(log), nullptr, log);
                api.DeleteShader(shader);
                throw std::runtime_error(std::string("GL shader compile: ") + log);
            }
            api.AttachShader(program, shader);
            api.DeleteShader(shader);
        }
        api.LinkProgram(program);
        api.GetProgramiv(program, gl::linkStatus, &ok);
        if (!ok)
        {
            api.GetProgramInfoLog(program, sizeof(log), nullptr, log);
            throw std::runtime_error(std::string("GL program link: ") + log);
        }
    }

    void allocate(unsigned& textureId, int width, int height, int wrap,
                  const std::uint8_t* pixels = nullptr)
    {
        api.GenTextures(1, &textureId);
        api.BindTexture(gl::texture2d, textureId);
        api.TexParameteri(gl::texture2d, gl::wrapS, wrap);
        api.TexParameteri(gl::texture2d, gl::wrapT, wrap);
        api.TexParameteri(gl::texture2d, gl::minFilter, gl::linear);
        api.TexParameteri(gl::texture2d, gl::magFilter, gl::linear);
        api.TexImage2D(gl::texture2d, 0, pixels ? gl::srgb8Alpha8 : gl::rgba16f,
            width, height, 0, gl::rgba, pixels ? gl::unsignedByte : gl::halfFloat, pixels);
    }

    void create(Surface& target, int width, int height, bool withSeed = false)
    {
        target.width = width;
        target.height = height;
        api.GenFramebuffers(1, &target.fbo);
        api.BindFramebuffer(gl::framebuffer, target.fbo);
        constexpr unsigned attachments[] = {gl::color0, gl::color0 + 1};
        allocate(target.color, width, height, gl::clampEdge);
        api.FramebufferTexture2D(gl::framebuffer, attachments[0], gl::texture2d, target.color, 0);
        if (withSeed)
        {
            allocate(target.seed, width, height, gl::clampEdge);
            api.FramebufferTexture2D(gl::framebuffer, attachments[1], gl::texture2d, target.seed, 0);
            api.DrawBuffers(2, attachments);
        }
        if (api.CheckFramebufferStatus(gl::framebuffer) != gl::complete)
        {
            throw std::runtime_error("GL requires renderable RGBA16F color attachments");
        }
        check();
    }

    void clearTargets() noexcept
    {
        const auto release = [this](Surface& target)
        {
            if (target.fbo)
            {
                api.DeleteFramebuffers(1, &target.fbo);
            }
            const unsigned ids[] = {target.color, target.seed};
            api.DeleteTextures(2, ids);
            target = {};
        };
        release(layers);
        release(output);
        for (auto& level : down) release(level);
        for (auto& level : up) release(level);
        down.clear();
        up.clear();
    }

    void resize(const Scene& scene)
    {
        const auto& plan = scene.bloom;
        if (output.width == scene.width && output.height == scene.height
            && down.size() == plan.mipCount)
        {
            return;
        }

        clearTargets();
        try
        {
            create(layers, scene.width, scene.height, true);
            create(output, scene.width, scene.height);
            down.resize(plan.mipCount);
            up.resize(plan.mipCount - 1U);
            for (std::size_t i = 0; i < down.size(); ++i)
            {
                const auto size = plan.mipChain[i];
                create(down[i], size.width, size.height);
                if (i < up.size())
                {
                    create(up[i], size.width, size.height);
                }
            }
        }
        catch (...)
        {
            clearTargets();
            throw;
        }
    }

    void select(const Surface& target) const
    {
        api.BindFramebuffer(gl::framebuffer, target.fbo);
        api.Viewport(0, 0, target.width, target.height);
    }

    void drawMaterials(const Scene& scene) const
    {
        select(layers);
        api.ClearColor(0.0F, 0.0F, 0.0F, 0.0F);
        api.Clear(gl::colorBit);
        api.UseProgram(material);
        api.Uniform2f(api.GetUniformLocation(material, "sizePixels"),
            static_cast<float>(scene.width), static_cast<float>(scene.height));
        api.Uniform1i(api.GetUniformLocation(material, "image"), 0);
        const int kind = api.GetUniformLocation(material, "kind");

        api.BindBuffer(gl::arrayBuffer, vbo);
        api.BufferData(gl::arrayBuffer,
            static_cast<std::ptrdiff_t>(scene.vertices.size() * sizeof(Vertex)),
            scene.vertices.data(), gl::streamDraw);
        api.Enable(gl::blend);
        api.BlendEquation(gl::add);
        for (const Batch& batch : scene.batches)
        {
            // Only Cross occludes prior RGB. Both outputs union their own
            // coverage in alpha for every material, including additive ones.
            const unsigned destination = batch.texture == Texture::CenterDisk ? gl::invAlpha : 1U;
            api.BlendFuncSeparate(1, destination, 1, gl::invAlpha);
            api.BindTexture(gl::texture2d, textures[static_cast<unsigned>(batch.texture)]);
            api.Uniform1i(kind, static_cast<int>(batch.texture));
            api.DrawArrays(gl::triangles, static_cast<int>(batch.first), static_cast<int>(batch.count));
        }
        api.Disable(gl::blend);
    }

    void drawBloom(const Scene& scene) const
    {
        api.UseProgram(bloom);
        const auto uniform = [this](const char* name) { return api.GetUniformLocation(bloom, name); };
        api.Uniform1i(uniform("source"), 0);
        api.Uniform1i(uniform("detailLayer"), 1);
        api.Uniform3f(uniform("prefilter"), scene.threshold, scene.knee, scene.clampValue);
        api.Uniform1f(uniform("exposure"), scene.bloom.exposureGain);
        const int stageId = uniform("stage");
        const int stepId = uniform("stepSize");
        const auto pass = [&](Stage stage, const Surface& target, const Surface& source,
                              unsigned detailTexture = 0U)
        {
            select(target);
            api.Uniform1i(stageId, static_cast<int>(stage));
            const float scale = stage == Stage::Upsample || stage == Stage::Resolve
                ? scene.bloom.sampleScale * 0.5F : 1.0F;
            api.Uniform2f(stepId, (1.0F / static_cast<float>(source.width)) * scale,
                (1.0F / static_cast<float>(source.height)) * scale);
            const unsigned input = stage == Stage::Prefilter ? source.seed : source.color;
            api.ActiveTexture(gl::texture0);
            api.BindTexture(gl::texture2d, input);
            api.ActiveTexture(gl::texture0 + 1);
            api.BindTexture(gl::texture2d, detailTexture ? detailTexture : input);
            api.DrawArrays(gl::triangles, 0, 3);
        };

        pass(Stage::Prefilter, down.front(), layers);
        for (std::size_t i = 1; i < down.size(); ++i)
        {
            pass(Stage::Downsample, down[i], down[i - 1]);
        }
        const Surface* coarse = &down.back();
        for (std::size_t i = up.size(); i > 0; --i)
        {
            pass(Stage::Upsample, up[i - 1], *coarse, down[i - 1].color);
            coarse = &up[i - 1];
        }
        pass(Stage::Resolve, output, *coarse, layers.color);
    }

    gl::Dispatch api;
    bool embedded;
    int limits[2]{};
    unsigned material{}, bloom{}, vao{}, vbo{};
    std::array<unsigned, 4> textures{};
    Surface layers, output;
    std::vector<Surface> down, up;
};

}

std::unique_ptr<Backend> makeGL(bool es, Resolver resolve)
{
    auto renderer = std::make_unique<GlBackend>(es, resolve);
    renderer->initialize();
    return renderer;
}

}
