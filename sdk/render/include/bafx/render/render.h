#ifndef BAFX_RENDER_H
#define BAFX_RENDER_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
# if defined(BAFX_RENDER_EXPORTS)
#  define BAFX_RENDER_API __declspec(dllexport)
# else
#  define BAFX_RENDER_API __declspec(dllimport)
# endif
# define BAFX_RENDER_CALL __cdecl
#else
# define BAFX_RENDER_API __attribute__((visibility("default")))
# define BAFX_RENDER_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define BAFX_RENDER_ABI_VERSION 1u

typedef struct bafx_renderer bafx_renderer;
typedef void* (BAFX_RENDER_CALL *bafx_render_resolver)(const char* name);

enum { BAFX_RENDER_CPU, BAFX_RENDER_OPENGL, BAFX_RENDER_OPENGLES };
enum { BAFX_RENDER_DOWN, BAFX_RENDER_MOVE, BAFX_RENDER_UP, BAFX_RENDER_CANCEL };
enum {
    BAFX_RENDER_OK = 0,
    BAFX_RENDER_INVALID = -1,
    BAFX_RENDER_UNAVAILABLE = -2,
    BAFX_RENDER_NO_MEMORY = -3,
    BAFX_RENDER_FAILED = -4
};

/* One handle per surface. Keep the same thread and dedicated GL context current
   for the handle lifetime. CPU needs no resolver. No automatic fallback. */
BAFX_RENDER_API uint32_t BAFX_RENDER_CALL bafx_render_version(void);
BAFX_RENDER_API int32_t BAFX_RENDER_CALL bafx_render_create(
    int32_t api, uint32_t width, uint32_t height, uint64_t seed,
    bafx_render_resolver resolve, bafx_renderer** result);
BAFX_RENDER_API void BAFX_RENDER_CALL bafx_render_destroy(bafx_renderer* handle);
BAFX_RENDER_API int32_t BAFX_RENDER_CALL bafx_render_resize(
    bafx_renderer* handle, uint32_t width, uint32_t height);

/* Top-left pixel coordinates in [-16384, 16384]. Use the same nondecreasing monotonic nanosecond
   clock for input and frames. One active pointer. Clear on surface loss. */
BAFX_RENDER_API int32_t BAFX_RENDER_CALL bafx_render_pointer(
    bafx_renderer* handle, int32_t action, float x, float y, int64_t time_ns);
BAFX_RENDER_API int32_t BAFX_RENDER_CALL bafx_render_clear(bafx_renderer* handle);
BAFX_RENDER_API int32_t BAFX_RENDER_CALL bafx_render_active(const bafx_renderer* handle);

/* Float count, not bytes. Output is top-down, tightly packed, linear extended
   RGBA with coverage alpha. On GL, NULL with zero capacity skips readback. */
BAFX_RENDER_API int32_t BAFX_RENDER_CALL bafx_render_frame(
    bafx_renderer* handle, int64_t time_ns, float* rgba, size_t capacity);
/* Borrowed GL texture name after a successful draw, zero for CPU. */
BAFX_RENDER_API uint32_t BAFX_RENDER_CALL bafx_render_texture(const bafx_renderer* handle);

#ifdef __cplusplus
}
#endif
#endif
