// Reuse the kit's AppKit event loop, panels, IME, accessibility and pasteboard.
// Its private UiMetal interface below submits only to the Blood renderer.
#import <objc/runtime.h>
#include "bridge.h"
#define blood_ui_open shell_open
#define blood_ui_capabilities shell_capabilities
#include "../renderer/pkg/ui/mac/shell_mac.m"
#undef blood_ui_open
#undef blood_ui_capabilities
#include "../kit/ui/ui_host_abi.h"

uint64_t blood_ui_capabilities(void) {
    return UI_CAP_MAC_ALL & ~(UI_CAP_SHADER_RELOAD | UI_CAP_LAYER_OVERLAY);
}

// Drag state belongs to the receiving view, not the whole application.
@interface WindowInput : NSObject
@property BOOL bare, over;
@property NSPoint point, pinchPoint;
@property CGFloat pinch;
@property (copy) NSData *files;
@end
@implementation WindowInput
@end

static char inputKey;
static WindowInput *input(NSView *view) {
    return objc_getAssociatedObject(view, &inputKey);
}

uint64_t blood_ui_open(uint64_t w, uint64_t h, const uint8_t *title, uint64_t len, uint64_t kind) {
    uint64_t host = shell_open(w, h, title, len, kind);
    BORROW_SHELL(s, host);
    if (!s || !s->metal_view) return host;
    @autoreleasepool {
        WindowInput *state = [WindowInput new];
        objc_setAssociatedObject(s->metal_view, &inputKey, state, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [s->metal_view registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
        state.bare = !s->is_panel && (kind & UI_WINDOW_FRAMELESS) != 0;
        // Retain the native resize rim, key-window behaviour and full-screen support.
        if (state.bare) {
            for (NSUInteger i = NSWindowCloseButton; i <= NSWindowZoomButton; ++i)
                [s->window standardWindowButton:i].hidden = YES;
            s->window.movableByWindowBackground = NO;
        }
    }
    return host;
}

@implementation UiMetalView (KitInput)
- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
    BORROW_SHELL(s, self.shellHandle);
    if (!s || !(sender.draggingSourceOperationMask & NSDragOperationCopy)) return NSDragOperationNone;
    WindowInput *state = input(self);
    NSPoint p = [self convertPoint:sender.draggingLocation fromView:nil];
    state.point = NSMakePoint(p.x / s->ui_scale, p.y / s->ui_scale);
    state.over = YES;
    inbox_push(s, (HostEvent){ .kind = 1, .t_ns = shell_now_ns(s) });
    post_wakeup_event();
    return NSDragOperationCopy;
}
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender { return [self draggingUpdated:sender]; }
- (void)draggingExited:(id<NSDraggingInfo>)sender {
    input(self).over = NO;
    blood_ui_post_event(self.shellHandle, 1, 0, 0, 0);
}
- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSMutableString *list = [NSMutableString string];
    NSDictionary *options = @{NSPasteboardURLReadingFileURLsOnlyKey: @YES};
    for (NSURL *url in [sender.draggingPasteboard readObjectsForClasses:@[NSURL.class] options:options]) {
        if (url.isFileURL) [list appendFormat:@"%@\r\n", url.absoluteString];
    }
    input(self).files = [list dataUsingEncoding:NSUTF8StringEncoding];
    [self draggingExited:sender];
    return list.length > 0;
}
- (void)magnifyWithEvent:(NSEvent *)e {
    BORROW_SHELL(s, self.shellHandle);
    if (!s) return;
    WindowInput *state = input(self);
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    state.pinchPoint = NSMakePoint(p.x / s->ui_scale, p.y / s->ui_scale);
    state.pinch = (state.pinch ?: 1) * MAX(0.01, 1 + e.magnification);
    inbox_push(s, (HostEvent){ .kind = 1, .t_ns = shell_now_ns(s) });
}
- (void)button:(NSEvent *)e kind:(uint32_t)kind {
    BORROW_SHELL(s, self.shellHandle);
    if (!s) return;
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    uint32_t button = e.buttonNumber == 1 ? 1 : 2;
    inbox_push(s, (HostEvent){ .kind = kind, .mods = (button << 16) | translate_mods(e.modifierFlags),
        .a = lround(p.x * 16 / s->ui_scale), .b = lround(p.y * 16 / s->ui_scale), .t_ns = shell_now_ns(s) });
}
- (void)rightMouseDown:(NSEvent *)e { [self button:e kind:4]; }
- (void)rightMouseUp:(NSEvent *)e { [self button:e kind:5]; }
- (void)otherMouseDown:(NSEvent *)e { [self button:e kind:4]; }
- (void)otherMouseUp:(NSEvent *)e { [self button:e kind:5]; }
@end

uint64_t blood_ui_drop_point(uint64_t host, float *out, uint64_t cap) {
    BORROW_SHELL(s, host);
    if (!s || !out || cap < 2) return 0;
    WindowInput *state = input(s->metal_view);
    out[0] = state.point.x;
    out[1] = state.point.y;
    return state.over;
}
uint64_t blood_ui_drop_read(uint64_t host, uint8_t *out, uint64_t cap) {
    BORROW_SHELL(s, host);
    if (!s) return 0;
    WindowInput *state = input(s->metal_view);
    NSUInteger n = state.files.length;
    if (n && out && cap >= n) {
        [state.files getBytes:out length:n];
        state.files = nil;
    }
    return n;
}
uint64_t blood_ui_pinch(uint64_t host, float *out, uint64_t cap) {
    BORROW_SHELL(s, host);
    if (!s || !out || cap < 3) return 0;
    WindowInput *state = input(s->metal_view);
    if (!state.pinch) return 0;
    out[0] = state.pinch;
    out[1] = state.pinchPoint.x;
    out[2] = state.pinchPoint.y;
    state.pinch = 0;
    return 1;
}
uint64_t blood_ui_window_state(uint64_t host) {
    BORROW_SHELL(s, host);
    if (!s || !s->window) return 0;
    if (s->window.styleMask & NSWindowStyleMaskFullScreen) return UI_WINDOW_FULLSCREEN;
    if (s->window.isZoomed) return UI_WINDOW_MAXIMIZED;
    return input(s->metal_view).bare ? UI_WINDOW_BARE : 0;
}
uint64_t blood_ui_raise(uint64_t host, const uint8_t *token, uint64_t len) {
    BORROW_SHELL(s, host);
    if (!s || !s->window) return 0;
    if (s->window.isMiniaturized) [s->window deminiaturize:nil];
    return blood_ui_set_visible(host, 1);
}
uint64_t blood_ui_window_act(uint64_t host, uint64_t act, uint64_t edges) {
    BORROW_SHELL(s, host);
    if (!s || !s->window) return 0;
    NSWindow *win = s->window;
    switch (act) {
        case UI_WINDOW_ACT_MINIMIZE: [win miniaturize:nil]; return 1;
        case UI_WINDOW_ACT_MAXIMIZE: [win zoom:nil]; return 1;
        case UI_WINDOW_ACT_MOVE: {
            NSEvent *e = NSApp.currentEvent;
            if (e.window != win || (e.type != NSEventTypeLeftMouseDown && e.type != NSEventTypeLeftMouseDragged)) return 0;
            [win performWindowDragWithEvent:e];
            blood_ui_post_event(host, 5, 0, -16, -16);
            return 1;
        }
        default: return 0; // AppKit handles rim resizing before mouseDown:.
    }
}

UiMetal *ui_metal_create(void *layer, uint32_t w, uint32_t h, float scale, bool headless) {
    UiMetal *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    if (layer) ((__bridge CAMetalLayer *)layer).opaque = NO;
    m->handle = mac_frame_open((uintptr_t)layer);
    if (!m->handle) { free(m); return NULL; }
    m->headless = headless;
    m->book = font_book();
    ui_metal_resize(m, w, h, scale);
    return m;
}
void ui_metal_destroy(UiMetal *m) {
    if (!m) return;
    mac_frame_close(m->handle);
    m->book = nil;
    free(m);
}
void ui_metal_resize(UiMetal *m, uint32_t w, uint32_t h, float scale) {
    m->w = w;
    m->h = h;
    m->scale = scale;
}
uint64_t ui_metal_render_frame(UiMetal *m, const QuadInst *q, uint32_t nq, const TriInst *t, uint32_t nt,
    const IconRun *icons, uint32_t ni, const TextRun *text, uint32_t nr, const uint8_t *bytes, uint64_t len,
    const StrokeInst *strokes, uint32_t ns, const ImageInst *images, uint32_t np, const ClipRect *clips,
    uint32_t nc, float side, uint32_t flags) {
    if (!m || (!m->headless && (flags & UI_METAL_FRAME_OFFSCREEN))) return 0;
    @autoreleasepool {
        uint64_t start = mac_mono_ns();
        begin_text(m->book, m->scale);
        if (!mac_frame_present(m->handle, m, m->w, m->h, m->scale, side, q, nq, t, nt, icons, ni,
                text, nr, bytes, len, strokes, ns, images, np, clips, nc)) return 0;
        return MAX(1, (mac_mono_ns() - start) / 1000);
    }
}
uint64_t ui_metal_read_pixels(UiMetal *m, uint8_t *dst, uint64_t cap) {
    if (!m) return 0;
    uint32_t w = lroundf(m->w * m->scale), h = lroundf(m->h * m->scale);
    if (!cap) return ((uint64_t)w << 32) | h;
    uint64_t bytes = (uint64_t)w * h * 4;
    return m->headless && dst && cap >= bytes ? mac_frame_read(m->handle, dst, bytes) : 0;
}

uint32_t ui_metal_upload_image(UiMetal *m, uint32_t id, const uint8_t *data, uint64_t n, uint32_t w, uint32_t h) {
    return id <= 256 && data ? mac_frame_image(m->handle, id, data, n, w, h, 4ull * w, 0) : 0;
}
void ui_metal_release_image(UiMetal *m, uint32_t id) {
    if (id <= 256) mac_frame_forget(m->handle, id);
}
bool ui_metal_upload_external(UiMetal *m, uint32_t slot, const uint8_t *data, uint64_t n,
                              uint32_t w, uint32_t h, uint64_t stride, uint32_t order) {
    return slot && slot <= UI_MAX_EXTERNAL && data && order <= 1 &&
        mac_frame_image(m->handle, 256 + slot, data, n, w, h, stride, order);
}
bool ui_metal_clear_external(UiMetal *m, uint32_t slot) {
    if (!slot || slot > UI_MAX_EXTERNAL) return false;
    mac_frame_forget(m->handle, 256 + slot);
    return true;
}

// The presenter owns its pipelines and composites both kit layers in one pass.
// Do not accept native GPU handles or claim a shader update or capture succeeded.
bool ui_metal_set_external(UiMetal *m, uint32_t slot, uint32_t kind, void *ptr, uint32_t flags) { return false; }
void ui_metal_set_overlay_layer(UiMetal *m, void *layer) {}
void ui_metal_set_icon_ready_cb(UiMetal *m, void (*cb)(void *), void *ctx) {}
void ui_metal_set_shader_ready_cb(UiMetal *m, void (*cb)(void *), void *ctx) {}
void ui_metal_set_post_pass(UiMetal *m, UiMetalPostPassFn fn, void *ctx) {}
bool ui_metal_register_material(UiMetal *m, uint32_t slot, const char *src, size_t len, const char *name, size_t n, char *err, size_t cap) { return false; }
bool ui_metal_reload_shaders_async(UiMetal *m, const uint8_t *src, uint64_t n) { return false; }
uint64_t ui_metal_shader_reload_status(UiMetal *m, uint8_t *msg, uint64_t n) { return 0; }
uint64_t ui_metal_gpu_fence(UiMetal *m, uint64_t token) { return 0; }
bool ui_metal_trace_enabled(const UiMetal *m) { return false; }
void ui_metal_trace_sync_tx(UiMetal *m, uint32_t reason, bool flushed, uint64_t ns) {}

// --headless-render saves only the window's own offscreen surface.
bool ui_metal_save_png(UiMetal *m, const char *path) {
    if (!m || !m->headless || !path) return false;
    uint64_t size = ui_metal_read_pixels(m, NULL, 0);
    uint32_t w = size >> 32, h = (uint32_t)size;
    if (!w || !h || w > 16384 || h > 16384) return false;
    NSBitmapImageRep *image = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:w pixelsHigh:h
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bytesPerRow:4 * w bitsPerPixel:32];
    uint8_t *rgba = image.bitmapData;
    if (!ui_metal_read_pixels(m, rgba, 4ull * w * h)) return false;
    for (uint64_t i = 0; i < 4ull * w * h; i += 4) {
        uint8_t blue = rgba[i];
        rgba[i] = rgba[i + 2];
        rgba[i + 2] = blue;
    }
    NSData *png = [image representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    return [png writeToFile:[NSString stringWithUTF8String:path] atomically:YES];
}
bool ui_metal_screenshot(UiMetal *m, const char *path) { return ui_metal_save_png(m, path); }
