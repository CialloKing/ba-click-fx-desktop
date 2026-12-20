#include <bafx/render/render.h>
#include <math.h>
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "failed: %s\n", #x); return 1; } } while (0)

static void* BAFX_RENDER_CALL missing_symbol(const char* name)
{
    (void)name;
    return NULL;
}

int main(void)
{
    enum { count = 160 * 90 * 4 };
    static float out[count + 1];
    bafx_renderer* fx = NULL;
    size_t i;
    int lit = 0;
    out[count] = 42;
    CHECK(bafx_render_version() == BAFX_RENDER_ABI_VERSION);
    CHECK(bafx_render_create(99, 1, 1, 0, NULL, &fx) == BAFX_RENDER_INVALID && !fx);
    CHECK(bafx_render_create(BAFX_RENDER_OPENGL, 1, 1, 0, NULL, &fx) == BAFX_RENDER_INVALID);
    CHECK(bafx_render_create(BAFX_RENDER_OPENGLES, 1, 1, 0, missing_symbol, &fx)
          == BAFX_RENDER_UNAVAILABLE && !fx);
    CHECK(bafx_render_create(BAFX_RENDER_CPU, 160, 90, 1, NULL, &fx) == 0);
    CHECK(bafx_render_resize(fx, 0, 1) == BAFX_RENDER_INVALID);
    CHECK(bafx_render_pointer(fx, BAFX_RENDER_MOVE, NAN, 0, 0) == BAFX_RENDER_INVALID);
    CHECK(bafx_render_pointer(fx, BAFX_RENDER_MOVE, 1.0e30f, 0, 0) == BAFX_RENDER_INVALID);
    CHECK(bafx_render_pointer(fx, BAFX_RENDER_DOWN, 80, 45, 0) == 0);
    CHECK(bafx_render_active(fx) == 1 && bafx_render_texture(fx) == 0);
    CHECK(bafx_render_frame(fx, 100000000, NULL, 0) == BAFX_RENDER_INVALID);
    CHECK(bafx_render_frame(fx, 100000000, out, count - 1) == BAFX_RENDER_INVALID);
    CHECK(bafx_render_frame(fx, 50000000, out, count + 1) == 0);
    CHECK(bafx_render_pointer(fx, BAFX_RENDER_UP, 0, 0, 1) == BAFX_RENDER_INVALID);
    for (i = 0; i < count; ++i)
    {
        CHECK(isfinite(out[i]));
        if (out[i] > 0) lit = 1;
    }
    CHECK(lit && out[count] == 42);
    CHECK(bafx_render_clear(fx) == 0 && bafx_render_active(fx) == 0);
    CHECK(bafx_render_resize(fx, 1, 1) == 0);
    for (i = 0; i < 4; ++i) out[i] = 7;
    CHECK(bafx_render_frame(fx, 50000000, out, 4) == 0);
    for (i = 0; i < 4; ++i) CHECK(out[i] == 0);
    bafx_render_destroy(fx);
    bafx_render_destroy(NULL);
    return 0;
}
