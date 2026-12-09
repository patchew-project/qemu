/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "ui/egl-helpers.h"

enum {
    WIDTH = 5,
    HEIGHT = 4,
    PADDED_WIDTH = 7,
};

#define SENTINEL 0xa5a5a5a5U

static void test_rgba_to_argb(void)
{
    uint32_t pixels[HEIGHT][PADDED_WIDTH];
    uint8_t *rect = (uint8_t *)&pixels[1][1];
    const uint8_t rgba[2][12] = {
        { 0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0,
          0x11, 0x22, 0x33, 0x44 },
        { 0x9b, 0x8a, 0x79, 0x68, 0x57, 0x46, 0x35, 0x24,
          0x13, 0x02, 0x1f, 0x2e },
    };
    const uint32_t expected[2][3] = {
        { 0x78123456, 0xf09abcde, 0x44112233 },
        { 0x689b8a79, 0x24574635, 0x2e13021f },
    };

    memset(pixels, 0xa5, sizeof(pixels));
    for (int y = 0; y < 2; y++) {
        memcpy(rect + y * sizeof(pixels[0]), rgba[y], sizeof(rgba[y]));
    }
    egl_fb_rgba_to_argb(rect, sizeof(pixels[0]), 3, 2);
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < PADDED_WIDTH; x++) {
            uint32_t value = SENTINEL;

            if (y >= 1 && y <= 2 && x >= 1 && x <= 3) {
                value = expected[y - 1][x - 1];
            }
            g_assert_cmphex(pixels[y][x], ==, value);
        }
    }
}

static void test_readback(gconstpointer opaque)
{
    EGLint renderable_type = GPOINTER_TO_INT(opaque);
    bool desktop = renderable_type == EGL_OPENGL_BIT;
    int es_version = renderable_type == EGL_OPENGL_ES3_BIT ? 3 : 2;
    const EGLint es_attrs[] = {
        EGL_CONTEXT_CLIENT_VERSION, es_version, EGL_NONE,
    };
    static const EGLint core_attrs[] = {
        EGL_CONTEXT_MAJOR_VERSION_KHR, 3,
        EGL_CONTEXT_MINOR_VERSION_KHR, 3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR,
        EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,
        EGL_NONE,
    };
    const EGLint cfg_attrs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, renderable_type,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE,
    };
    const EGLint pbuffer_attrs[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
    EGLDisplay dpy;
    EGLContext ctx;
    EGLSurface pbuffer;
    EGLConfig cfg;
    EGLint count;
    GLuint other_fb;
    GLint bound_fb;
    egl_fb fb = EGL_FB_INIT;
    DisplaySurface dst = { 0 };
    uint32_t pixels[HEIGHT * PADDED_WIDTH];
    const int stride = PADDED_WIDTH;
    const int rect_y = 1;
    const uint32_t background = 0xdd1166bb;
    const uint32_t highlight = 0x55449922;

    if (!epoxy_has_egl_extension(EGL_NO_DISPLAY,
                                  "EGL_MESA_platform_surfaceless") ||
        !epoxy_has_egl_extension(EGL_NO_DISPLAY, "EGL_EXT_platform_base")) {
        g_test_skip("Surfaceless EGL platform unavailable");
        return;
    }

    dpy = eglGetPlatformDisplayEXT(EGL_PLATFORM_SURFACELESS_MESA,
                                   EGL_DEFAULT_DISPLAY, NULL);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, NULL, NULL)) {
        g_test_skip("Headless EGL display unavailable");
        return;
    }

    if (!eglBindAPI(desktop ? EGL_OPENGL_API : EGL_OPENGL_ES_API) ||
        !eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &count) || !count) {
        g_test_skip("Headless EGL config unavailable for requested API");
        goto terminate;
    }
    ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT,
                           desktop ? core_attrs : es_attrs);
    if (ctx == EGL_NO_CONTEXT) {
        g_test_skip("Headless EGL context unavailable for requested API");
        goto terminate;
    }
    pbuffer = eglCreatePbufferSurface(dpy, cfg, pbuffer_attrs);
    if (pbuffer == EGL_NO_SURFACE ||
        !eglMakeCurrent(dpy, pbuffer, pbuffer, ctx)) {
        g_test_skip("Headless EGL pbuffer unavailable for requested API");
        goto destroy;
    }

    g_test_message("GL_VERSION: %s; GL_RENDERER: %s",
                   (const char *)glGetString(GL_VERSION),
                   (const char *)glGetString(GL_RENDERER));
    g_assert_cmpint(epoxy_is_desktop_gl(), ==, desktop);
    if (desktop) {
        GLint profile;

        glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile);
        g_assert_true(profile & GL_CONTEXT_CORE_PROFILE_BIT);
    } else if (es_version == 2 && epoxy_gl_version() >= 30) {
        g_test_skip("EGL returned GLES 3 for a GLES 2 context request");
        goto release;
    } else {
        g_assert_cmpint(epoxy_gl_version(), >=, es_version * 10);
    }
    g_assert_cmphex(glGetError(), ==, GL_NO_ERROR);
    egl_fb_setup_new_tex(&fb, WIDTH, HEIGHT);
    g_assert_cmphex(glGetError(), ==, GL_NO_ERROR);
    g_assert_cmphex(glCheckFramebufferStatus(GL_FRAMEBUFFER), ==,
                    GL_FRAMEBUFFER_COMPLETE);

    glDisable(GL_DITHER);
    glClearColor(0x11 / 255.0f, 0x66 / 255.0f, 0xbb / 255.0f, 0xdd / 255.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    glScissor(1, rect_y, 3, 2);
    glClearColor(0x44 / 255.0f, 0x99 / 255.0f, 0x22 / 255.0f, 0x55 / 255.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    g_assert_cmphex(glGetError(), ==, GL_NO_ERROR);

    glGenFramebuffers(1, &other_fb);
    glBindFramebuffer(GL_FRAMEBUFFER, other_fb);

    dst.image = pixman_image_create_bits(PIXMAN_x8r8g8b8, WIDTH, HEIGHT, pixels,
                                        stride * sizeof(pixels[0]));
    g_assert_nonnull(dst.image);
    memset(pixels, 0xa5, sizeof(pixels));
    egl_fb_read(&dst, &fb);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound_fb);
    g_assert_cmpuint(bound_fb, ==, other_fb);
    g_assert_cmphex(glGetError(), ==, GL_NO_ERROR);
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < stride; x++) {
            bool inside = (x >= 1 && x <= 3 && y >= rect_y && y < rect_y + 2);
            uint32_t expected = inside ? highlight : background;
            uint32_t actual = pixels[y * stride + x];

            if (x >= WIDTH) {
                expected = SENTINEL;
            }

            g_assert_cmphex(actual, ==, expected);
        }
    }
    pixman_image_unref(dst.image);

    dst.image = pixman_image_create_bits(PIXMAN_a8r8g8b8, WIDTH, HEIGHT, pixels,
                                       stride * sizeof(pixels[0]));
    g_assert_nonnull(dst.image);
    memset(pixels, 0xa5, sizeof(pixels));
    egl_fb_read_rect(&dst, &fb, 1, rect_y, 3, 2);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound_fb);
    g_assert_cmpuint(bound_fb, ==, other_fb);
    g_assert_cmphex(glGetError(), ==, GL_NO_ERROR);
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < stride; x++) {
            bool inside = (x >= 1 && x <= 3 && y >= rect_y && y < rect_y + 2);
            uint32_t actual = pixels[y * stride + x];

            g_assert_cmphex(actual, ==, inside ? highlight : SENTINEL);
        }
    }

    pixman_image_unref(dst.image);
    glDeleteFramebuffers(1, &other_fb);
    egl_fb_destroy(&fb);
    g_assert_cmphex(glGetError(), ==, GL_NO_ERROR);
release:
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
destroy:
    if (pbuffer != EGL_NO_SURFACE) {
        eglDestroySurface(dpy, pbuffer);
    }
    eglDestroyContext(dpy, ctx);
terminate:
    eglTerminate(dpy);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/egl/rgba-to-argb", test_rgba_to_argb);
    g_test_add_data_func("/egl/gles2", GINT_TO_POINTER(EGL_OPENGL_ES2_BIT),
                         test_readback);
    g_test_add_data_func("/egl/gles3", GINT_TO_POINTER(EGL_OPENGL_ES3_BIT),
                         test_readback);
    g_test_add_data_func("/egl/desktop", GINT_TO_POINTER(EGL_OPENGL_BIT),
                         test_readback);
    return g_test_run();
}
