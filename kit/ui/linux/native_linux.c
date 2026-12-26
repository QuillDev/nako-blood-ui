// Retain the kit's shell, text engine and headless PNG writer. Linux
// desktops and Android use this adapter.
#define _GNU_SOURCE
#define UI_NATIVE 1
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../ui_clips.h"
#include "wgpu_linux.c"
#if UI_LINUX_HAS_SHELL
#include <xcb/xcb.h>
#include <wayland-client.h>
#endif

#ifdef __ANDROID__
// The app's library loads after this one, so its renderer is looked up by name.
#include <dlfcn.h>
#include "../android/shell_android.h"
static uint64_t (*nako_linux_open)(uint32_t kind, uint64_t display, uint64_t window);
static void (*nako_linux_close)(uint64_t handle);
static void (*nako_android_window)(uint64_t handle, uint64_t window);
static uint32_t (*nako_linux_image)(uint64_t handle, uint64_t slot, const uint8_t *, uint64_t, uint64_t w, uint64_t h);
static uint32_t (*nako_linux_show)(uint64_t handle, uint32_t w, uint32_t h, float scale, float side,
    const QuadInst *, uint64_t, const TriInst *, uint64_t, const ImageInst *, uint64_t,
    const StrokeInst *, uint64_t, const ClipRect *, uint64_t, const GlyphInst *, uint64_t,
    const uint32_t *, uint64_t, const uint8_t *, uint64_t, uint32_t *, uint64_t);
bool ui_android_renderer(void *library) {
    *(void **)&nako_linux_open = dlsym(library, "nako_android_open");
    *(void **)&nako_linux_close = dlsym(library, "nako_android_close");
    *(void **)&nako_android_window = dlsym(library, "nako_android_window");
    *(void **)&nako_linux_image = dlsym(library, "nako_android_image");
    *(void **)&nako_linux_show = dlsym(library, "nako_android_show");
    return nako_linux_open && nako_linux_close && nako_android_window && nako_linux_image && nako_linux_show;
}
#else
// A library using only kit layout or measurement can link without linux_host.
// The four callbacks are one unit: never create a window with a partial host.
#pragma weak nako_linux_open
#pragma weak nako_linux_close
#pragma weak nako_linux_image
#pragma weak nako_linux_show
extern uint64_t nako_linux_open(uint32_t kind, uint64_t display, uint64_t window);
extern void nako_linux_close(uint64_t handle);
extern uint32_t nako_linux_image(uint64_t handle, uint64_t slot, const uint8_t *, uint64_t, uint64_t w, uint64_t h);
extern uint32_t nako_linux_show(uint64_t handle, uint32_t w, uint32_t h, float scale, float side,
    const QuadInst *, uint64_t, const TriInst *, uint64_t, const ImageInst *, uint64_t,
    const StrokeInst *, uint64_t, const ClipRect *, uint64_t, const GlyphInst *, uint64_t,
    const uint32_t *, uint64_t, const uint8_t *, uint64_t, uint32_t *, uint64_t);
#endif

enum { GLYPHS = 32768, PICTURES = 256, IMAGES = 1024 };
struct UiGpu {
    uint64_t handle;
    UiSurface surface;
    UiText *text;
    uint32_t w, h, pw, ph;
    float scale;
    bool software, ready, allocated[PICTURES];
    uint32_t *pixels;
    ClipRect clips[UI_CLIP_CAP];
    GlyphInst glyphs[GLYPHS];
    uint32_t keys[GLYPHS];
    ImageInst images[IMAGES];
};

UiGpu *ui_gpu_create(const UiSurface *surface, uint32_t w, uint32_t h, float scale) {
    if (!nako_linux_open || !nako_linux_close || !nako_linux_image || !nako_linux_show) return NULL;
    UiGpu *g = calloc(1, sizeof(*g));
    if (!g) return NULL;
    if (surface) g->surface = *surface;
    uint64_t window = g->surface.kind == UI_SURFACE_XCB ? g->surface.xcb_window : (uintptr_t)g->surface.wl_surface;
    g->handle = nako_linux_open(g->surface.kind, (uintptr_t)g->surface.display, window);
    g->text = ui_text_create(scale);
    if (!g->handle || !g->text) { ui_gpu_destroy(g); return NULL; }
    ui_gpu_resize(g, w, h, scale);
    return g;
}

void ui_gpu_destroy(UiGpu *g) {
    if (!g) return;
    if (g->handle) nako_linux_close(g->handle);
#if UI_LINUX_MEASURE_DIRECT_HB
    ui_measure_forget_text(g->text);
#endif
    if (g->text) ui_text_destroy(g->text);
    free(g->pixels);
    free(g);
}

void ui_gpu_resize(UiGpu *g, uint32_t w, uint32_t h, float scale) {
    if (!g) return;
    g->w = w; g->h = h; g->scale = scale;
    g->ready = false;
    ui_text_set_scale(g->text, scale);
}

#ifdef __ANDROID__
void ui_gpu_set_window(UiGpu *g, void *window) {
    g->ready = false;
    nako_android_window(g->handle, (uintptr_t)window);
}
#endif

UiText *ui_gpu_text(UiGpu *g) { return g ? g->text : NULL; }
bool ui_gpu_register_face(UiGpu *g, uint32_t face, const uint8_t *spec, uint64_t len, uint32_t weight) {
    if (!g) return false;
    bool ok = ui_text_register_face(g->text, face, spec, len, weight);
#if UI_LINUX_MEASURE_DIRECT_HB
    ui_measure_note_face(g->text, face, spec, len, weight, ok);
#endif
    return ok;
}

uint32_t ui_gpu_upload_image(UiGpu *g, uint32_t id, const uint8_t *rgba, uint64_t len, uint32_t w, uint32_t h) {
    if (!g || !rgba || w == 0 || h == 0 || w > 16384 || h > 16384 || len < 4ull*w*h) return 0;
    if (!id) { for (id = 1; id <= PICTURES && g->allocated[id-1]; ++id) {} }
    if (id > PICTURES || !nako_linux_image(g->handle, id-1, rgba, 4ull*w*h, w, h)) return 0;
    g->allocated[id-1] = true;
    return id;
}
void ui_gpu_release_image(UiGpu *g, uint32_t id) {
    if (!g || !id || id > PICTURES) return;
    nako_linux_image(g->handle, id-1, NULL, 0, 0, 0);
    g->allocated[id-1] = false;
}

// A color glyph samples the RGBA sheet, not the single-channel text mask.
static ImageInst emoji(GlyphInst glyph, uint32_t key, float scale) {
    float x = glyph.uv_pos[0], y = glyph.uv_pos[1];
    float a = glyph.color[3];
    return (ImageInst){
        .image = UI_IMAGE_EXTERNAL | 1u,
        .flags = UI_FLAG_CLIP_INDEX | ((glyph.clip_ix & 65535u) << 16) | ((key & 255u) << 8) | (key >= 256 ? UI_FLAG_OVERLAY : 0),
        .rect = {glyph.pos[0]/scale, glyph.pos[1]/scale, glyph.size[0]/scale, glyph.size[1]/scale},
        .uv = {x, y, x + glyph.uv_size[0], y + glyph.uv_size[1]}, .tint = {a,a,a,a}
    };
}

// Copy CPU pixels only if the renderer could not present with Vulkan.
static bool blit(UiGpu *g) {
    if (g->surface.kind == UI_SURFACE_HEADLESS) return true;
#if UI_LINUX_HAS_SHELL
    if (g->surface.kind == UI_SURFACE_XCB) {
        xcb_connection_t *c = g->surface.display;
        xcb_window_t win = g->surface.xcb_window;
        xcb_gcontext_t gc = xcb_generate_id(c);
        xcb_create_gc(c, gc, win, 0, NULL);
        uint32_t rows = (xcb_get_maximum_request_length(c) - 16) / g->pw;
        for (uint32_t y = 0; rows && y < g->ph; y += rows) {
            uint32_t n = g->ph-y < rows ? g->ph-y : rows;
            xcb_put_image(c, XCB_IMAGE_FORMAT_Z_PIXMAP, win, gc, g->pw, n, 0, y, 0, g->surface.xcb_depth,
                          4*g->pw*n, (uint8_t *)(g->pixels + g->pw*y));
        }
        xcb_free_gc(c, gc);
        return rows && xcb_flush(c) > 0;
    }
    if (g->surface.kind == UI_SURFACE_WAYLAND && g->surface.shm) {
        size_t n = 4ull*g->pw*g->ph;
        int fd = memfd_create("ui-frame", MFD_CLOEXEC);
        if (fd < 0) return false;
        if (write(fd, g->pixels, n) != (ssize_t)n) { close(fd); return false; }
        struct wl_shm_pool *pool = wl_shm_create_pool(g->surface.shm, fd, (int)n);
        close(fd);
        if (!pool) return false;
        struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, g->pw, g->ph, 4*g->pw, WL_SHM_FORMAT_ARGB8888);
        wl_shm_pool_destroy(pool);
        if (!buffer) return false;
        struct wl_surface *surface = g->surface.wl_surface;
        wl_surface_attach(surface, buffer, 0, 0);
        wl_surface_damage(surface, 0, 0, INT32_MAX, INT32_MAX);
        wl_surface_commit(surface);
        wl_buffer_destroy(buffer);
        return true;
    }
#endif
    return false;
}

uint64_t ui_gpu_render_scene(UiGpu *g, const TriInst *tris, uint32_t tn, const QuadInst *quads, uint32_t qn,
    const TextRun *runs, uint32_t rn, const uint8_t *bytes, uint64_t len, const StrokeInst *strokes, uint32_t sn,
    const ImageInst *images, uint32_t in, const ClipRect *clips, uint32_t cn, float side) {
    if (!g || cn > UI_CLIP_CAP || in > IMAGES) return 0;
    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);
    float pw = roundf(g->w*g->scale), ph = roundf(g->h*g->scale);
    if (!(pw >= 1 && pw <= 16384 && ph >= 1 && ph <= 16384)) return 0;
    if (pw != g->pw || ph != g->ph) {
        free(g->pixels);
        g->pixels = NULL;
        g->pw = pw; g->ph = ph;
    }
    bool screen = g->surface.kind == UI_SURFACE_ANDROID;
    if (!screen && !g->pixels) g->pixels = calloc((size_t)g->pw*g->ph, 4);
    if (!screen && !g->pixels) return 0;
    if (cn) memcpy(g->clips, clips, sizeof(*clips)*cn);
    if (in) memcpy(g->images, images, sizeof(*images)*in);
    uint32_t frame_clips = cn, count = 0;
    ui_text_begin_frame(g->text);
    for (uint32_t i = 0; i < rn && count < GLYPHS; i++) {
        bool over = (runs[i].align & UI_RUN_OVERLAY) != 0;
        uint32_t key = ui_run_band(runs+i) + (over ? 256 : 0);
        uint32_t n = ui_text_shape(g->text, runs+i, 1, bytes, len, over, g->glyphs, count, GLYPHS,
                                   g->clips, &cn, UI_CLIP_CAP, frame_clips);
        uint32_t first = count;
        for (uint32_t j = first; j < first+n; ++j) {
            GlyphInst glyph = g->glyphs[j];
            if (glyph.clip_ix >> 30 == UI_GLYPH_EMOJI) {
                if (in < IMAGES) g->images[in++] = emoji(glyph, key, g->scale);
            } else {
                g->glyphs[count] = glyph;
                g->keys[count++] = key;
            }
        }
    }
    uint32_t lo, hi;
    if (ui_text_take_colors(g->text, &lo, &hi)) {
        if (!nako_linux_image(g->handle, PICTURES, ui_text_colors(g->text), 4ull*UI_COLORS_DIM*UI_COLORS_DIM, UI_COLORS_DIM, UI_COLORS_DIM)) return 0;
    }
    bool dirty = ui_text_take_dirty(g->text, &lo, &hi);
    uint32_t result = nako_linux_show(g->handle, g->w, g->h, g->scale, side, quads, qn, tris, tn,
        g->images, in, strokes, sn, g->clips, cn, g->glyphs, count, g->keys, count,
        dirty ? ui_text_atlas(g->text) : NULL, dirty ? UI_ATLAS_DIM*UI_ATLAS_DIM : 0, g->pixels, screen ? 0 : g->pw*g->ph);
    g->software = result == 2;
    g->ready = result == 1 || (g->software && blit(g));
    if (!g->ready) return 0;
    clock_gettime(CLOCK_MONOTONIC, &end);
    return 1 + ((end.tv_sec-start.tv_sec)*1000000000ll + end.tv_nsec-start.tv_nsec)/1000;
}

void ui_gpu_set_icon_run_prefix(UiGpu *g, uint32_t n) { (void)g; (void)n; }
void ui_gpu_show_again(UiGpu *g) { (void)g; }
bool ui_gpu_skipped(const UiGpu *g) { return !g || !g->ready; }
bool ui_gpu_on_cpu(const UiGpu *g) { return g && g->software; }
bool ui_gpu_post_next(UiGpu *g, UiLinuxPostPass fn, void *ctx) { (void)g; (void)fn; (void)ctx; return false; }

uint64_t ui_gpu_read_pixels(UiGpu *g, uint8_t *dst, uint64_t cap) {
    if (!g || !g->ready || g->surface.kind != UI_SURFACE_HEADLESS) return 0;
    if (!cap) return ((uint64_t)g->pw << 32) | g->ph;
    size_t n = 4ull*g->pw*g->ph;
    if (!dst || cap < n) return 0;
    memcpy(dst, g->pixels, n);
    return n;
}

bool ui_gpu_save_png(UiGpu *g, const char *path) {
    if (!ui_gpu_read_pixels(g, NULL, 0)) return false;
    size_t n = (size_t)g->pw*g->ph;
    uint8_t *px = malloc(4*n);
    if (!px) return false;
    for (size_t i = 0; i < n; i++) {
        uint32_t v = g->pixels[i];
        px[i*4] = v >> 16; px[i*4+1] = v >> 8; px[i*4+2] = v; px[i*4+3] = v >> 24;
    }
    bool ok = write_png(path, px, g->pw, g->ph);
    free(px);
    return ok;
}
