// Adapted from ba-click-fx native test helpers (MIT), see ../THIRD_PARTY_NOTICES.md.

#include "context.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <filesystem>
#include <windows.h>
#define EGL_CALL __stdcall
#else
#include <dlfcn.h>
#define EGL_CALL
#endif

namespace
{
struct Module
{
    Module() = default;
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;

#ifdef _WIN32
    HMODULE library{};
    void open(const std::filesystem::path& path)
    {
        const DWORD flags = LOAD_LIBRARY_SEARCH_SYSTEM32
            | (path.is_absolute() ? LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR : 0U);
        library = LoadLibraryExW(path.c_str(), nullptr, flags);
        if (!library)
            throw std::runtime_error("Unable to load " + path.filename().string());
    }
    void* find(const char* name) const
    {
        return reinterpret_cast<void*>(GetProcAddress(library, name));
    }
    ~Module() { if (library) FreeLibrary(library); }
#else
    void* library{};
    void open(const char* path)
    {
        library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (!library)
            throw std::runtime_error(std::string("Unable to load ") + path);
    }
    void* find(const char* name) const { return dlsym(library, name); }
    ~Module() { if (library) dlclose(library); }
#endif

    template<class Function>
    Function get(const char* name) const
    {
        auto* address = find(name);
        if (!address)
            throw std::runtime_error(std::string("Missing entry point: ") + name);
        return reinterpret_cast<Function>(address);
    }
};
}

struct TestContext::State
{
    Module client;
    Module egl;
    using Handle = void*;
    using Proc = void (EGL_CALL*)();
    Proc (EGL_CALL* eglProc)(const char*){};
    unsigned (EGL_CALL* makeCurrent)(Handle, Handle, Handle, Handle){};
    unsigned (EGL_CALL* destroyContext)(Handle, Handle){};
    unsigned (EGL_CALL* destroySurface)(Handle, Handle){};
    unsigned (EGL_CALL* terminate)(Handle){};
    Handle display{}, surface{}, context{};

    void startEgl(bool es)
    {
#ifdef _WIN32
        wchar_t path[32768]{};
        const DWORD size = GetEnvironmentVariableW(L"BAFX_EGL_DIR", path, 32768);
        if (!size || size >= 32768 || !std::filesystem::path(path).is_absolute())
            throw std::runtime_error("Set BAFX_EGL_DIR to the absolute path of trusted ANGLE DLLs");
        client.open(std::filesystem::path(path) / L"libGLESv2.dll");
        egl.open(std::filesystem::path(path) / L"libEGL.dll");
#else
        client.open(es ? "libGLESv2.so.2" : "libGL.so.1");
        egl.open("libEGL.so.1");
#endif
        eglProc = egl.get<decltype(eglProc)>("eglGetProcAddress");
        makeCurrent = egl.get<decltype(makeCurrent)>("eglMakeCurrent");
        destroyContext = egl.get<decltype(destroyContext)>("eglDestroyContext");
        destroySurface = egl.get<decltype(destroySurface)>("eglDestroySurface");
        terminate = egl.get<decltype(terminate)>("eglTerminate");
        const auto initialize = egl.get<unsigned (EGL_CALL*)(Handle, int*, int*)>("eglInitialize");
        Handle candidate{};
#ifdef __linux__
        using PlatformDisplay = Handle (*)(unsigned, Handle, const std::intptr_t*);
        if (auto platform = reinterpret_cast<PlatformDisplay>(egl.find("eglGetPlatformDisplay")))
        {
            candidate = platform(0x31DD, nullptr, nullptr); // EGL_PLATFORM_SURFACELESS_MESA
            if (candidate && initialize(candidate, nullptr, nullptr))
                display = candidate;
        }
#endif
        if (!display)
        {
            candidate = egl.get<Handle (EGL_CALL*)(Handle)>("eglGetDisplay")(nullptr);
            if (!candidate || !initialize(candidate, nullptr, nullptr))
                throw std::runtime_error("EGL display unavailable");
            display = candidate;
        }
        const auto bind = egl.get<unsigned (EGL_CALL*)(unsigned)>("eglBindAPI");
        if (!bind(es ? 0x30A0 : 0x30A2)) // EGL_OPENGL_ES_API / EGL_OPENGL_API
            throw std::runtime_error("EGL client API unavailable");

        constexpr int end = 0x3038;
        const int attributes[]{
            0x3033, 1,              // EGL_SURFACE_TYPE, EGL_PBUFFER_BIT
            0x3040, es ? 64 : 8,    // EGL_RENDERABLE_TYPE, ES3 / OpenGL
            0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8, end};
        using Choose = unsigned (EGL_CALL*)(Handle, const int*, Handle*, int, int*);
        Handle config{};
        int count{};
        if (!egl.get<Choose>("eglChooseConfig")(display, attributes, &config, 1, &count) || !count)
            throw std::runtime_error("No EGL RGBA8 pbuffer configuration");
        using Pbuffer = Handle (EGL_CALL*)(Handle, Handle, const int*);
        const int extent[]{0x3057, 1, 0x3056, 1, end};
        surface = egl.get<Pbuffer>("eglCreatePbufferSurface")(display, config, extent);
        using Create = Handle (EGL_CALL*)(Handle, Handle, Handle, const int*);
        const int core33[]{0x3098, 3, 0x30FB, 3, 0x30FD, 1, end};
        const int es30[]{0x3098, 3, end};
        context = egl.get<Create>("eglCreateContext")(display, config, nullptr, es ? es30 : core33);
        if (!surface || !context || !makeCurrent(display, surface, surface, context))
            throw std::runtime_error("Cannot bind EGL test context");
    }

#ifdef _WIN32
    HWND window{};
    HDC dc{};
    HGLRC rc{};
    decltype(&wglGetProcAddress) wglProc{};
    decltype(&wglMakeCurrent) activate{};
    decltype(&wglDeleteContext) release{};

    void startWgl()
    {
        client.open(L"opengl32.dll");
        wglProc = client.get<decltype(wglProc)>("wglGetProcAddress");
        activate = client.get<decltype(activate)>("wglMakeCurrent");
        release = client.get<decltype(release)>("wglDeleteContext");
        window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr,
            nullptr, GetModuleHandleW(nullptr), nullptr); // Never shown.
        if (!window || !(dc = GetDC(window)))
            throw std::runtime_error("WGL hidden window unavailable");
        PIXELFORMATDESCRIPTOR format{};
        format.nSize = sizeof(format);
        format.nVersion = 1;
        format.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        format.iPixelType = PFD_TYPE_RGBA;
        format.cColorBits = 32;
        format.cAlphaBits = 8;
        const int index = ChoosePixelFormat(dc, &format);
        if (!index || !SetPixelFormat(dc, index, &format))
            throw std::runtime_error("WGL pixel format unavailable");
        rc = client.get<decltype(&wglCreateContext)>("wglCreateContext")(dc);
        if (!rc || !activate(dc, rc))
            throw std::runtime_error("Cannot bind bootstrap WGL context");
        using Create = HGLRC (WINAPI*)(HDC, HGLRC, const int*);
        const auto create = reinterpret_cast<Create>(lookup("wglCreateContextAttribsARB"));
        const int core33[]{0x2091, 3, 0x2092, 3, 0x9126, 1, 0};
        HGLRC core = create ? create(dc, nullptr, core33) : nullptr;
        if (!core || !activate(dc, core))
        {
            if (core) release(core);
            throw std::runtime_error("WGL OpenGL 3.3 core unavailable");
        }
        release(rc);
        rc = core;
    }
#endif

    void* lookup(const char* name) const
    {
        if (void* p = client.find(name))
            return p;
#ifdef _WIN32
        if (wglProc)
        {
            const auto p = wglProc(name);
            const auto value = reinterpret_cast<std::intptr_t>(p);
            return (value >= -1 && value <= 3) ? nullptr : reinterpret_cast<void*>(p);
        }
#endif
        return reinterpret_cast<void*>(eglProc(name));
    }

    ~State()
    {
#ifdef _WIN32
        if (rc)
        {
            activate(nullptr, nullptr);
            release(rc);
        }
        if (dc) ReleaseDC(window, dc);
        if (window) DestroyWindow(window);
#endif
        if (display)
        {
            makeCurrent(display, nullptr, nullptr, nullptr);
            if (context) destroyContext(display, context);
            if (surface) destroySurface(display, surface);
            terminate(display);
        }
    }
};

thread_local TestContext::State* TestContext::current_{};

TestContext::TestContext(bool es) : state_(std::make_unique<State>())
{
    if (current_)
        throw std::runtime_error("A test context is already active");
#ifdef _WIN32
    if (!es)
        state_->startWgl();
    else
#endif
        state_->startEgl(es);
    current_ = state_.get();
}

TestContext::~TestContext()
{
    current_ = nullptr;
}

void* TestContext::resolve(const char* name)
{
    return current_ && name ? current_->lookup(name) : nullptr;
}
