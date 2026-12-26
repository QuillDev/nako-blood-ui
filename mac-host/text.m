#include "bridge.h"
#import <CoreText/CoreText.h>

// One alpha atlas per window, in physical pixels. A line may use many fallback
// fonts, so cache by the actual CoreText font and glyph, not by source bytes.
enum { Side = 2048 };
@interface FontBook : NSObject {
@public
    NSFontDescriptor *faces[256];
    NSArray *features[256];
    NSMutableDictionary<NSNumber *, NSFont *> *sizes;
    NSMutableDictionary *tiles;
    CGContextRef atlas;
    int x, y, row;
    float scale;
    bool dirty, reset;
}
@end
@implementation FontBook
- (void)dealloc { if (atlas) CGContextRelease(atlas); }
@end

FontBook *font_book(void) {
    FontBook *b = [FontBook new];
    b->sizes = [NSMutableDictionary dictionary];
    b->tiles = [NSMutableDictionary dictionary];
    return b;
}

static NSString *string(const uint8_t *bytes, uint64_t n) {
    return [[NSString alloc] initWithBytes:bytes length:n encoding:NSUTF8StringEncoding];
}
static NSFontWeight weight(unsigned slot) {
    switch (slot) {
        case 1: return NSFontWeightMedium;
        case 2: return NSFontWeightSemibold;
        case 3: return NSFontWeightBold;
        case 5: return NSFontWeightLight;
        default: return NSFontWeightRegular;
    }
}
static NSFont *named(NSString *name, CGFloat size, unsigned slot) {
    NSFont *f = [NSFont fontWithName:name size:size];
    if (slot == 0 && f) return f;
    return [NSFontManager.sharedFontManager fontWithFamily:name traits:0 weight:5 + slot size:size] ?: f;
}
static NSFont *font(FontBook *b, unsigned slot, CGFloat size) {
    if (!(size > 0 && size <= 4096)) return nil;
    if (slot > 255) slot = 0;
    size = MAX(1, round(size * 16)) / 16;
    NSNumber *key = @(lround(size * 16) * 256 + slot);
    NSFont *f = b->sizes[key];
    if (f) return f;
    if (b->faces[slot]) f = [NSFont fontWithDescriptor:b->faces[slot] size:size];
    if (slot == 4) f = [NSFont monospacedSystemFontOfSize:size weight:NSFontWeightRegular];
    if (slot == 6) f = [NSFont monospacedDigitSystemFontOfSize:size weight:NSFontWeightRegular];
    if (!f) f = [NSFont systemFontOfSize:size weight:weight(slot)];
    if (b->features[slot]) {
        NSFontDescriptor *desc = [f.fontDescriptor fontDescriptorByAddingAttributes:@{NSFontFeatureSettingsAttribute:b->features[slot]}];
        f = [NSFont fontWithDescriptor:desc size:size] ?: f;
    }
    b->sizes[key] = f;
    return f;
}

bool ui_metal_register_face(UiMetal *m, uint32_t slot, const uint8_t *spec, uint64_t n, uint32_t style) {
    if (slot < 16 || slot > 255 || !spec || !n || n > 4096 || memchr(spec, 0, n)) return false;
    NSString *name = string(spec, n);
    if (!name) return false;
    NSFontDescriptor *desc;
    if ([name containsString:@"/"]) {
        NSURL *url = [NSURL fileURLWithPath:name];
        NSArray *fonts = CFBridgingRelease(CTFontManagerCreateFontDescriptorsFromURL((__bridge CFURLRef)url));
        desc = fonts.firstObject;
    } else desc = named(name, 16, style).fontDescriptor;
    m->book->faces[slot] = desc;
    [m->book->sizes removeAllObjects];
    m->book->reset = true;
    return desc != nil;
}
bool ui_metal_set_face_features(UiMetal *m, uint32_t slot, const uint8_t *spec, uint64_t n) {
    if (slot > 255 || (slot > 6 && slot < 16) || n > 4096 || (n && !spec)) return false;
    NSCharacterSet *spaces = NSCharacterSet.whitespaceAndNewlineCharacterSet;
    NSString *list = n ? [string(spec, n) stringByTrimmingCharactersInSet:spaces] : @"";
    if (!list) return false;
    NSMutableArray *settings = [NSMutableArray array];
    if (list.length) for (NSString *raw in [list componentsSeparatedByString:@","]) {
        NSString *tag = [raw stringByTrimmingCharactersInSet:spaces];
        int value = 1;
        if ([tag hasPrefix:@"-"] || [tag hasPrefix:@"+"]) {
            value = [tag hasPrefix:@"+"];
            tag = [tag substringFromIndex:1];
        } else if (tag.length > 5 && [tag characterAtIndex:4] == '=') {
            NSScanner *s = [NSScanner scannerWithString:[tag substringFromIndex:5]];
            if (![s scanInt:&value] || !s.isAtEnd || value < 0 || value > 65535) return false;
            tag = [tag substringToIndex:4];
        }
        if (tag.length != 4 || ![tag canBeConvertedToEncoding:NSASCIIStringEncoding] || settings.count >= 64) return false;
        [settings addObject:@{(__bridge NSString *)kCTFontOpenTypeFeatureTag:tag,
                              (__bridge NSString *)kCTFontOpenTypeFeatureValue:@(value)}];
    }
    m->book->features[slot] = settings.count ? settings : nil;
    [m->book->sizes removeAllObjects];
    m->book->reset = true;
    return true;
}
static NSAttributedString *attributed(NSString *s, NSFont *f) {
    return [[NSAttributedString alloc] initWithString:s attributes:@{NSFontAttributeName:f}];
}
static CTLineRef line_for(NSString *s, NSFont *f) CF_RETURNS_RETAINED {
    return CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)attributed(s, f));
}
bool ui_metal_measure_text_cached(UiMetal *m, const uint8_t *text, uint64_t len, float size, uint32_t face, float *width) {
    return false;
}
float ui_metal_measure_text(UiMetal *m, const uint8_t *text, uint64_t len, float size, uint32_t face,
                             const uint8_t *family, uint64_t n) {
    NSString *s = string(text, len);
    NSFont *f = font(m->book, face, size);
    if (!s.length || !f) return 0;
    if (n) f = named(string(family, n), size, face) ?: f;
    CTLineRef line = line_for(s, f);
    float width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    CFRelease(line);
    return width;
}
bool ui_metal_font_metrics(UiMetal *m, float size, uint32_t face, float out[4]) {
    @autoreleasepool {
        CTFontRef f = (__bridge CTFontRef)font(m->book, face, size);
        if (!f) return false;
        out[0] = CTFontGetAscent(f);
        out[1] = CTFontGetDescent(f);
        out[2] = CTFontGetLeading(f);
        out[3] = CTFontGetCapHeight(f);
        return true;
    }
}
uint64_t ui_metal_field_offsets(UiMetal *m, const uint8_t *text, uint64_t len, float size, uint64_t face,
                                const uint64_t *bytes, uint64_t count, float *out, uint64_t cap) {
    if (!count || count > cap || !bytes || !out || !text || face > 255) return 0;
    NSString *s = string(text, len);
    NSFont *f = font(m->book, face, size);
    if (!s.length || !f) return 0;
    CTLineRef line = line_for(s, f);
    uint64_t pos = 0;
    CFIndex index = 0;
    for (uint64_t i = 0; i < count; ++i) {
        if (bytes[i] > len || (bytes[i] < len && (text[bytes[i]] & 0xc0) == 0x80)) { count = 0; break; }
        if (bytes[i] < pos) { pos = 0; index = 0; }
        // UTF-8 leading bytes consume one UTF-16 unit, or two above U+FFFF.
        while (pos < bytes[i]) {
            uint8_t c = text[pos++];
            if ((c & 0xc0) != 0x80) index += c >= 0xf0 ? 2 : 1;
        }
        out[i] = CTLineGetOffsetForStringIndex(line, index, NULL);
    }
    CFRelease(line);
    return count;
}

void begin_text(FontBook *b, float scale) {
    // Never recycle live UVs while building the frame.
    if (b->atlas && !b->reset && b->scale == scale && b->y + b->row < Side - 128) return;
    b->scale = scale;
    b->reset = b->dirty = false;
    [b->tiles removeAllObjects];
    b->x = b->y = b->row = 0;
    if (b->atlas) CGContextRelease(b->atlas);
    b->atlas = CGBitmapContextCreate(NULL, Side, Side, 8, Side, NULL, kCGImageAlphaOnly);
    if (b->atlas) {
        CGContextSetShouldSmoothFonts(b->atlas, false);
        CGContextSetShouldAntialias(b->atlas, true);
        CGContextSetGrayFillColor(b->atlas, 1, 1);
    }
}
uint32_t mac_frame_changed(UiMetal *m) { return m->book->dirty; }
void mac_frame_mask(UiMetal *m, uint8_t *dst, uint64_t cap) {
    FontBook *b = m->book;
    if (!b->atlas || cap < Side * Side) return;
    memcpy(dst, CGBitmapContextGetData(b->atlas), Side * Side);
    b->dirty = false;
}

typedef struct { int x, y, w, h, left, top; } Tile;
static bool pack(FontBook *b, Tile *t) {
    if (!b->atlas || t->w > Side || t->h > Side || t->w <= 0 || t->h <= 0) return false;
    if (b->x + t->w > Side) { b->y += b->row; b->row = b->x = 0; }
    if (b->y + t->h > Side) { b->reset = true; return false; }
    t->x = b->x;
    t->y = b->y;
    b->x += t->w;
    b->row = MAX(b->row, t->h);
    b->dirty = true;
    return true;
}
static GlyphInst instance(Tile t, float x, float y) {
    return (GlyphInst){ .pos = {x + t.left, y - t.top}, .size = {t.w, t.h},
        .uv_pos = {(float)t.x / Side, (float)t.y / Side}, .uv_size = {(float)t.w / Side, (float)t.h / Side} };
}
// AppKit symbols and bitmap fonts need an RGB context. The presenter
// takes a single mask, so preserve interior detail as varying coverage.
static CGContextRef bitmap_for(Tile t) CF_RETURNS_RETAINED {
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGContextRef bitmap = CGBitmapContextCreate(NULL, t.w, t.h, 8, t.w * 4, rgb, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(rgb);
    return bitmap;
}
static void copy_coverage(FontBook *b, Tile t, CGContextRef bitmap, bool shaded) {
    const uint8_t *rgba = CGBitmapContextGetData(bitmap);
    uint8_t *mask = CGBitmapContextGetData(b->atlas);
    for (int y = 0; y < t.h; ++y) for (int x = 0; x < t.w; ++x) {
        const uint8_t *p = rgba + 4 * (y * t.w + x);
        mask[(t.y + y) * Side + t.x + x] = shaded ? (p[0] + p[1] * 2 + p[2] + p[3]) / 5 : p[3];
    }
}
static Tile glyph(FontBook *b, CTFontRef f, CGGlyph glyph, NSMutableDictionary *cache) {
    Tile t = {};
    NSNumber *key = @(glyph);
    NSValue *hit = cache[key];
    if (hit) { [hit getValue:&t size:sizeof t]; return t; }
    CGRect r = CTFontGetBoundingRectsForGlyphs(f, kCTFontOrientationDefault, &glyph, NULL, 1);
    if (!CGRectIsEmpty(r)) {
        t.left = floor(CGRectGetMinX(r) * b->scale) - 1;
        t.top = ceil(CGRectGetMaxY(r) * b->scale) + 1;
        t.w = ceil(CGRectGetMaxX(r) * b->scale) + 1 - t.left;
        t.h = t.top - floor(CGRectGetMinY(r) * b->scale) + 1;
        if (!pack(b, &t)) return (Tile){};
        // CoreGraphics grows upwards; the mask's first scanline is the top.
        bool color = (CTFontGetSymbolicTraits(f) & kCTFontColorGlyphsTrait) != 0;
        CGContextRef ctx = color ? bitmap_for(t) : b->atlas;
        if (!ctx) return (Tile){};
        CGContextSaveGState(ctx);
        if (!color) CGContextTranslateCTM(ctx, t.x, Side - t.y - t.h);
        CGContextClipToRect(ctx, CGRectMake(0, 0, t.w, t.h));
        CGContextTranslateCTM(ctx, -t.left, t.h - t.top);
        CGContextScaleCTM(ctx, b->scale, b->scale);
        CGPoint origin = CGPointZero;
        CTFontDrawGlyphs(f, &glyph, &origin, 1, ctx);
        CGContextRestoreGState(ctx);
        if (color) { copy_coverage(b, t, ctx, true); CGContextRelease(ctx); }
    }
    cache[key] = [NSValue valueWithBytes:&t objCType:@encode(Tile)];
    return t;
}
static uint64_t emit(FontBook *b, CTLineRef line, const TextRun *r, CGFloat baseline, GlyphInst *out, uint64_t cap) {
    CGFloat width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    CGFloat spare = MAX(0, r->rect[2] - width);
    int align = r->align & 3;
    CGFloat x = r->rect[0] + (align == 1 ? spare / 2 : align == 2 ? spare : 0);
    if (align == 1 && (r->align & 4) && CTLineGetGlyphCount(line) <= 4) {
        CGRect bounds = CTLineGetBoundsWithOptions(line, kCTLineBoundsUseGlyphPathBounds);
        if (!CGRectIsEmpty(bounds)) x = r->rect[0] + r->rect[2] / 2 - CGRectGetMidX(bounds);
    }
    float loose = isfinite(r->loose) ? MIN(1, MAX(0, r->loose)) : 0;
    uint64_t n = 0;
    for (id object in (__bridge NSArray *)CTLineGetGlyphRuns(line)) {
        CTRunRef run = (__bridge CTRunRef)object;
        CTFontRef f = CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName);
        if (!f) continue;
        NSFont *key = (__bridge NSFont *)f;
        NSMutableDictionary *cache = b->tiles[key];
        if (!cache) b->tiles[key] = cache = [NSMutableDictionary dictionary];
        CFIndex count = CTRunGetGlyphCount(run);
        for (CFIndex i = 0; i < count && n < cap; i += 128) {
            CGGlyph glyphs[128];
            CGPoint positions[128];
            CFRange part = CFRangeMake(i, MIN(count - i, 128));
            CTRunGetGlyphs(run, part, glyphs);
            CTRunGetPositions(run, part, positions);
            for (CFIndex j = 0; j < part.length && n < cap; ++j) {
                Tile t = glyph(b, f, glyphs[j], cache);
                if (!t.w) continue;
                CGFloat px = (x + positions[j].x) * b->scale;
                CGFloat py = (baseline - positions[j].y) * b->scale;
                out[n++] = instance(t,
                    round(px) + (px - round(px)) * loose + r->shift[0] * b->scale,
                    round(py) + (py - round(py)) * loose + r->shift[1] * b->scale);
            }
        }
    }
    return n;
}
uint64_t mac_frame_shape(UiMetal *m, const TextRun *r, const uint8_t *bytes, uint64_t len,
                         uint32_t scroll, GlyphInst *out, uint64_t cap) {
    FontBook *b = m->book;
    CGFloat size = r->size_milli / 16.0, w = r->rect[2], h = r->rect[3];
    NSString *s = string(bytes, len);
    NSFont *f = font(b, r->face, size);
    if (!s || !f || !(w > 0 && h > 0)) return 0;
    uint64_t n = 0;
    if (!scroll && !(r->align & 4) && h > size * 2.2) {
        CTFramesetterRef setter = CTFramesetterCreateWithAttributedString((__bridge CFAttributedStringRef)attributed(s, f));
        CGPathRef box = CGPathCreateWithRect(CGRectMake(0, 0, w, h), NULL);
        CTFrameRef frame = CTFramesetterCreateFrame(setter, CFRangeMake(0, 0), box, NULL);
        CFArrayRef lines = CTFrameGetLines(frame);
        for (CFIndex i = 0; i < CFArrayGetCount(lines) && n < cap; ++i) {
            CGPoint p;
            CTFrameGetLineOrigins(frame, CFRangeMake(i, 1), &p);
            n += emit(b, CFArrayGetValueAtIndex(lines, i), r, r->rect[1] + h - p.y, out + n, cap - n);
        }
        CFRelease(frame);
        CGPathRelease(box);
        CFRelease(setter);
    } else {
        CTLineRef line = line_for(s, f);
        if (!scroll && w > size && CTLineGetTypographicBounds(line, NULL, NULL, NULL) > w + 1) {
            CTLineRef ellipsis = line_for(@"…", f);
            CTLineRef shortLine = CTLineCreateTruncatedLine(line, w, kCTLineTruncationEnd, ellipsis);
            if (shortLine) { CFRelease(line); line = shortLine; }
            CFRelease(ellipsis);
        }
        CGFloat offset = r->align & 4 ? f.capHeight : f.ascender + f.descender;
        n = emit(b, line, r, r->rect[1] + (h + offset) / 2, out, cap);
        CFRelease(line);
    }
    return n;
}

uint32_t mac_frame_icon(UiMetal *m, const IconRun *r, const uint8_t *bytes, uint64_t len, GlyphInst *out) {
    FontBook *b = m->book;
    NSString *name = string(bytes, len);
    int kind = r->kind & 3, style = r->weight & 7;
    CGFloat size = r->size_milli ? r->size_milli / 16.0 : MIN(r->rect[2], r->rect[3]);
    if (!name || !(size > 0 && size * b->scale < Side - 2)) return 0;
    NSArray *key = @[name, @(kind), @(style), @(size)];
    Tile t;
    NSValue *hit = b->tiles[key];
    if (hit) [hit getValue:&t size:sizeof t];
    else {
        NSImage *image = nil;
        if (kind == UI_ICON_SYMBOL) {
            image = [NSImage imageWithSystemSymbolName:name accessibilityDescription:nil];
            image = [image imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPointSize:size weight:weight(style)]];
        } else if (kind == UI_ICON_FILE) image = [NSWorkspace.sharedWorkspace iconForFile:name];
        if (kind != UI_ICON_EMOJI && !image) return 0;
        CGFloat side = ceil(size * b->scale);
        NSSize fit = image ? image.size : NSMakeSize(size, size);
        CGFloat factor = side / MAX(fit.width, fit.height);
        t = (Tile){.w = ceil(fit.width * factor) + 2, .h = ceil(fit.height * factor) + 2};
        if (!pack(b, &t)) return 0;
        NSRect box = NSMakeRect(1, 1, t.w - 2, t.h - 2);
        CGContextRef bitmap = bitmap_for(t);
        if (!bitmap) return 0;
        [NSGraphicsContext saveGraphicsState];
        NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:bitmap flipped:NO];
        if (image) [image drawInRect:box];
        else [name drawInRect:box withAttributes:@{NSFontAttributeName:[NSFont systemFontOfSize:side * 0.8]}];
        [NSGraphicsContext restoreGraphicsState];
        copy_coverage(b, t, bitmap, kind != UI_ICON_SYMBOL);
        CGContextRelease(bitmap);
        b->tiles[key] = [NSValue valueWithBytes:&t objCType:@encode(Tile)];
    }
    *out = instance(t, round((r->rect[0] + r->rect[2] / 2) * b->scale - t.w / 2.),
                       round((r->rect[1] + r->rect[3] / 2) * b->scale - t.h / 2.));
    return 1;
}
uint64_t ui_metal_evict_icon(UiMetal *m, const uint8_t *key, uint64_t len) {
    NSString *name = string(key, len);
    uint64_t n = 0;
    for (id k in m->book->tiles.allKeys) {
        if ([k isKindOfClass:NSArray.class] && [k[0] isEqual:name]) { [m->book->tiles removeObjectForKey:k]; ++n; }
    }
    return n;
}
