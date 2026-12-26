#pragma once
#import <Cocoa/Cocoa.h>
#include "../renderer/pkg/ui/mac/ui_abi.h"

// No native code owns a Blood pointer. The handle names a thread-local box.
uint64_t mac_frame_open(uint64_t layer);
void mac_frame_close(uint64_t handle);
uint64_t mac_frame_image(uint64_t handle, uint64_t id, const uint8_t *rgba, uint64_t len,
                         uint64_t width, uint64_t height, uint64_t stride, uint32_t bgra);
void mac_frame_forget(uint64_t handle, uint64_t id);
uint32_t mac_frame_present(uint64_t handle, UiMetal *ctx, uint32_t w, uint32_t h, float scale,
    float sidebar, const QuadInst *, uint64_t, const TriInst *, uint64_t,
    const IconRun *, uint64_t, const TextRun *, uint64_t, const uint8_t *, uint64_t,
    const StrokeInst *, uint64_t, const ImageInst *, uint64_t, const ClipRect *, uint64_t);

uint64_t mac_frame_read(uint64_t handle, uint8_t *dst, uint64_t len);

@class FontBook;
struct UiMetal {
    uint64_t handle;
    uint32_t w, h;
    float scale;
    bool headless;
    FontBook *book;
};
FontBook *font_book(void);
void begin_text(FontBook *, float scale);
