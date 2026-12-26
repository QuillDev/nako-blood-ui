// PNG writing and text measurement for native_linux.c.
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "ui_linux.h"
#include "../ui_ime.h"

// Direct single-pass HarfBuzz/FreeType/Fontconfig measurement whenever those headers are in the
// include path (every real desktop Linux build). When -DUI_LINUX_HAS_TEXT=1 is forced without
// those headers (e.g. headerless ui_text_shape mock unit tests), the fallback path below is used.
#if UI_LINUX_HAS_TEXT && defined(__has_include)
#  if __has_include(<fontconfig/fontconfig.h>) && __has_include(<ft2build.h>) && \
      __has_include(<hb.h>) && __has_include(<hb-ft.h>)
#    define UI_LINUX_MEASURE_DIRECT_HB 1
#  endif
#endif
#ifndef UI_LINUX_MEASURE_DIRECT_HB
#  define UI_LINUX_MEASURE_DIRECT_HB 0
#endif

#if (UI_LINUX_HAS_WGPU || defined(UI_NATIVE)) && UI_LINUX_MEASURE_DIRECT_HB
static void ui_measure_note_face(const UiText *t, uint32_t face, const uint8_t *spec, uint64_t spec_len, uint32_t weight, bool registered);
static void ui_measure_forget_text(const UiText *t);
#endif

#if UI_LINUX_HAS_WGPU || defined(UI_NATIVE)
// PNG writing without a PNG library: rows filtered Sub (1), wrapped in single-block fixed-Huffman
// deflate (falling back to stored blocks when incompressible), so the bytes need no external zlib.
static uint32_t crc32_of(uint32_t crc, const uint8_t *p, size_t n) {
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static bool write_chunk(FILE *fp, const char *type, const uint8_t *data, uint32_t len) {
    uint8_t head[8];
    put_be32(head, len);
    memcpy(head + 4, type, 4);
    uint32_t crc = crc32_of(crc32_of(0, head + 4, 4), data, len);
    uint8_t tail[4];
    put_be32(tail, crc);
    return fwrite(head, 1, 8, fp) == 8 && (len == 0 || fwrite(data, 1, len, fp) == len) && fwrite(tail, 1, 4, fp) == 4;
}

typedef struct {
    uint8_t *out;
    size_t   cap;
    size_t   len;
    uint32_t bits;
    uint32_t nbits;
    bool     full;
} PngBitW;

static void png_bw_put(PngBitW *bw, uint32_t val, uint32_t n) {
    if (bw->full) return;
    bw->bits |= val << bw->nbits;
    bw->nbits += n;
    while (bw->nbits >= 8u) {
        if (bw->len >= bw->cap) { bw->full = true; bw->nbits = 0u; bw->bits = 0u; return; }
        bw->out[bw->len++] = (uint8_t)bw->bits;
        bw->bits >>= 8u;
        bw->nbits -= 8u;
    }
}

static void png_bw_huff(PngBitW *bw, uint32_t code, uint32_t n) {
    uint32_t rev = 0u;
    for (uint32_t i = 0u; i < n; i++) rev = (rev << 1u) | ((code >> i) & 1u);
    png_bw_put(bw, rev, n);
}

static void png_bw_sym(PngBitW *bw, uint32_t sym) {
    if (sym <= 143u)      png_bw_huff(bw, 0x30u + sym, 8u);
    else if (sym <= 255u) png_bw_huff(bw, 0x190u + (sym - 144u), 9u);
    else if (sym <= 279u) png_bw_huff(bw, sym - 256u, 7u);
    else                  png_bw_huff(bw, 0xC0u + (sym - 280u), 8u);
}

static uint32_t adler32_of(const uint8_t *p, size_t n) {
    uint32_t a = 1u, b = 0u;
    size_t i = 0u;
    while (i < n) {
        size_t chunk = n - i;
        if (chunk > 5552u) chunk = 5552u;
        for (size_t k = 0u; k < chunk; k++) { a += p[i + k]; b += a; }
        a %= 65521u;
        b %= 65521u;
        i += chunk;
    }
    return (b << 16u) | a;
}

// Single-block RFC 1950/1951 fixed-Huffman LZ77 deflate; keeps zero extra shared-library deps
// (no libz/libpng link entry). Returns 0 if cap is reached or hash allocation fails.
static size_t zlib_deflate_fixed(const uint8_t *src, size_t n, uint8_t *out, size_t cap, uint32_t adler) {
    static const uint16_t lbase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const uint8_t lext[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static const uint16_t dbase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static const uint8_t dext[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    enum { HASH_BITS = 14, HASH_SIZE = 1 << HASH_BITS, HASH_MASK = HASH_SIZE - 1 };
    if (cap < 10u) return 0u;
    uint32_t *ht = calloc((size_t)HASH_SIZE, sizeof(uint32_t));
    if (!ht) return 0u;
    out[0] = 0x78u;
    out[1] = 0x01u;
    PngBitW bw = { .out = out + 2, .cap = cap - 6u };
    png_bw_put(&bw, 3u, 3u); // BFINAL=1, BTYPE=01 (fixed Huffman)
    size_t i = 0u;
    while (i < n && !bw.full) {
        size_t best_len = 0u, best_dist = 0u;
        if (i + 3u <= n) {
            uint32_t h = ((uint32_t)src[i] << 16u) | ((uint32_t)src[i + 1u] << 8u) | src[i + 2u];
            h = (h * 0x1E35A7BDu) >> (32u - HASH_BITS);
            uint32_t prev1 = ht[h & HASH_MASK];
            ht[h & HASH_MASK] = (uint32_t)(i + 1u); // 1-based so 0 marks empty; n <= 0x7FFFFFFF
            if (prev1 > 0u) {
                size_t p = (size_t)(prev1 - 1u);
                size_t dist = i - p;
                if (dist >= 1u && dist <= 32768u &&
                    src[p] == src[i] && src[p + 1u] == src[i + 1u] && src[p + 2u] == src[i + 2u]) {
                    size_t lim = n - i;
                    if (lim > 258u) lim = 258u;
                    size_t ml = 3u;
                    while (ml < lim && src[p + ml] == src[i + ml]) ml++;
                    best_len = ml;
                    best_dist = dist;
                }
            }
        }
        if (best_len >= 3u) {
            uint32_t li = 0u;
            while (li < 28u && best_len >= (size_t)lbase[li + 1u]) li++;
            png_bw_sym(&bw, 257u + li);
            if (lext[li]) png_bw_put(&bw, (uint32_t)(best_len - lbase[li]), lext[li]);
            uint32_t di = 0u;
            while (di < 29u && best_dist >= (size_t)dbase[di + 1u]) di++;
            png_bw_huff(&bw, di, 5u);
            if (dext[di]) png_bw_put(&bw, (uint32_t)(best_dist - dbase[di]), dext[di]);
            i += best_len;
        } else {
            png_bw_sym(&bw, src[i++]);
        }
    }
    free(ht);
    png_bw_sym(&bw, 256u);
    if (bw.nbits > 0u) png_bw_put(&bw, 0u, 8u - bw.nbits);
    if (bw.full) return 0u;
    size_t total = 2u + bw.len;
    put_be32(out + total, adler);
    return total + 4u;
}

static bool write_png(const char *path, const uint8_t *rgba, uint32_t w, uint32_t h) {
    if (!path || !rgba || w == 0u || h == 0u || (size_t)w > (SIZE_MAX - 1u) / 4u) return false;
    size_t bpr = (size_t)w * 4u;
    size_t row = bpr + 1u;
    if ((size_t)h > SIZE_MAX / row) return false;
    size_t raw_len = row * (size_t)h;
    if (raw_len > 0x7FFFFFFFu) return false;
    size_t blocks = (raw_len + 65534u) / 65535u;
    size_t z_cap = 2u + raw_len + blocks * 5u + 4u;
    if (z_cap > 0x7FFFFFFFu) return false;
    uint8_t *raw = malloc(raw_len);
    uint8_t *z = malloc(z_cap);
    if (!raw || !z) { free(raw); free(z); return false; }
    // PNG Sub filter (1): turns flat UI fills and horizontal gradients into zero runs.
    for (uint32_t y = 0u; y < h; y++) {
        uint8_t *dst = raw + (size_t)y * row;
        const uint8_t *src = rgba + (size_t)y * bpr;
        dst[0] = 1u;
        for (size_t x = 0u; x < bpr; x++) {
            dst[1u + x] = (uint8_t)(src[x] - (x >= 4u ? src[x - 4u] : 0u));
        }
    }
    uint32_t adler = adler32_of(raw, raw_len);
    size_t o = zlib_deflate_fixed(raw, raw_len, z, z_cap, adler);
    if (o == 0u) {
        z[0] = 0x78u;
        z[1] = 0x01u;
        o = 2u;
        size_t left = raw_len, pos = 0u;
        while (left > 0u) {
            uint16_t n = (uint16_t)(left > 65535u ? 65535u : left);
            z[o++] = left <= 65535u ? 1u : 0u;
            uint16_t nn = (uint16_t)~n;
            z[o++] = (uint8_t)n; z[o++] = (uint8_t)(n >> 8u);
            z[o++] = (uint8_t)nn; z[o++] = (uint8_t)(nn >> 8u);
            memcpy(z + o, raw + pos, n);
            o += n;
            pos += n;
            left -= n;
        }
        put_be32(z + o, adler);
        o += 4u;
    }
    free(raw);
    FILE *fp = fopen(path, "wb");
    bool ok = fp != NULL;
    if (ok) {
        static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
        uint8_t ihdr[13];
        put_be32(ihdr, w);
        put_be32(ihdr + 4, h);
        ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
        static const uint8_t srgb_intent[1] = { 0 }; // Perceptual sRGB
        ok = fwrite(sig, 1, 8, fp) == 8 && write_chunk(fp, "IHDR", ihdr, 13) &&
             write_chunk(fp, "sRGB", srgb_intent, 1) &&
             write_chunk(fp, "IDAT", z, (uint32_t)o) && write_chunk(fp, "IEND", NULL, 0);
        ok = fclose(fp) == 0 && ok;
    }
    free(z);
    return ok;
}

#endif

#if UI_LINUX_HAS_TEXT
#include <math.h>
#include <string.h>

// Matches ui.engine.size_pt_to_milli (pkg/ui/gpu/abi.blood) for finite sizes and ft_size_milli (text_linux.c); invalid/non-finite sizes return 0.
static uint16_t ui_linux_size_milli(float size_pt) {
    if (!(size_pt > 0.0f) || !isfinite(size_pt)) return 0u;
    if (size_pt >= 4095.9375f) return 65535u;
    long long sm = llround((double)size_pt * 16.0);
    if (sm < 1) sm = 1;
    return (uint16_t)sm;
}

// Matches get_font (text_linux.c) quarter-pixel sizing from size_milli.
static uint32_t ui_linux_px_q4(uint16_t size_milli, float sc) {
    float pt = (float)size_milli / 16.0f;
    if (pt < 6.0f) pt = 6.0f;
    float q4 = roundf(pt * sc * 4.0f);
    return q4 < 24.0f ? 24u : (q4 > 65535.0f ? 65535u : (uint32_t)q4);
}

static uint64_t ui_measure_fnv1a(const uint8_t *bytes, size_t len) {
    uint64_t hv = 14695981039346656037uLL;
    for (size_t i = 0; i < len; i++) {
        hv = (hv ^ bytes[i]) * 1099511628211uLL;
    }
    return hv == 0uLL ? 1uLL : hv;
}

// Room for every line of a long chat: a layout measures them all, in view or not.
#define MEASURE_WIDTH_CAP       8192u
#define MEASURE_WIDTH_MAX_BYTES 248u

typedef struct {
    const UiText *owner;
    uint64_t      hash;
    float         width_pt;
    uint32_t      px_q4;
    uint16_t      size_milli;
    uint8_t       face;
    uint8_t       len;
    bool          used;
    uint8_t       bytes[MEASURE_WIDTH_MAX_BYTES];
} MeasureWidthEntry;

#if UI_LINUX_MEASURE_DIRECT_HB
UI_LINUX_DEP_LIB("harfbuzz");
UI_LINUX_DEP_LIB("fontconfig");
UI_LINUX_DEP_LIB("freetype");
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>
#include <hb-ft.h>
#include "emoji_linux.h"

#define MEASURE_PATH_CAP  1024u
#define MEASURE_FONT_CAP  64u
#define MEASURE_REG_CAP   256u

typedef struct {
    char     path[MEASURE_PATH_CAP];
    uint64_t path_hash;
    int      face_ix;
    bool     set;
} MeasureFaceFile;

typedef struct {
    const UiText   *owner;
    uint8_t         face;
    bool            used;
    MeasureFaceFile file;
} MeasureRegFace;

typedef struct {
    char       path[MEASURE_PATH_CAP];
    uint64_t   path_hash;
    int        face_ix;
    uint32_t   px_q4;
    FT_Face    ft;
    hb_font_t *hb;
    uint64_t   last_use;
    bool       used;
} MeasureSizedFont;

typedef struct {
    bool              inited;
    bool              failed;
    FT_Library        ft;
    hb_buffer_t      *buf;
    MeasureFaceFile   sys_faces[UI_FACE_USER];
    MeasureFaceFile   fallback;
    UiEmoji           emoji;
    MeasureRegFace    reg_faces[MEASURE_REG_CAP];
    MeasureSizedFont  fonts[MEASURE_FONT_CAP];
    uint64_t          clock;
    MeasureWidthEntry widths[MEASURE_WIDTH_CAP];
} UiMeasureCtx;

static pthread_mutex_t g_measure_mu = PTHREAD_MUTEX_INITIALIZER;
static UiMeasureCtx    g_measure = { 0 };

static int ui_measure_fc_weight(uint32_t w) {
    if (w == UI_FACE_LIGHT) return FC_WEIGHT_LIGHT;
    return w == 0u ? FC_WEIGHT_REGULAR : (w == 1u ? FC_WEIGHT_MEDIUM : (w == 2u ? FC_WEIGHT_SEMIBOLD : FC_WEIGHT_BOLD));
}

static bool ui_measure_name_matches(FcPattern *m, const char *object, const char *want) {
    FcChar8 *got = NULL;
    for (int i = 0; FcPatternGetString(m, object, i, &got) == FcResultMatch; i++) {
        if (got && strcasecmp((const char *)got, want) == 0) return true;
    }
    return false;
}

static bool ui_measure_fc_find(const char *object, const char *name, int weight, bool exact, MeasureFaceFile *out) {
    FcPattern *pat = FcPatternCreate();
    if (!pat) return false;
    FcPatternAddString(pat, object, (const FcChar8 *)name);
    FcPatternAddInteger(pat, FC_WEIGHT, weight);
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res = FcResultNoMatch;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    bool ok = false;
    if (m) {
        FcChar8 *file = NULL;
        int fix = 0;
        if (FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch && file &&
            (!exact || ui_measure_name_matches(m, object, name))) {
            if (FcPatternGetInteger(m, FC_INDEX, 0, &fix) != FcResultMatch) fix = 0;
            int nw = snprintf(out->path, sizeof(out->path), "%s", (const char *)file);
            if (nw > 0 && (size_t)nw < sizeof(out->path)) {
                out->path_hash = ui_measure_fnv1a((const uint8_t *)out->path, (size_t)nw);
                out->face_ix = fix;
                out->set = true;
                ok = true;
            }
        }
        FcPatternDestroy(m);
    }
    FcPatternDestroy(pat);
    return ok;
}

static bool ui_measure_resolve_spec(FT_Library ft, const char *name, size_t len, uint32_t weight, bool allow_alias, MeasureFaceFile *out) {
    memset(out, 0, sizeof(*out));
    if (memchr(name, '/', len) != NULL) {
        FT_Face probe = NULL;
        if (FT_New_Face(ft, name, 0, &probe) == 0) {
            FT_Done_Face(probe);
            if (len < sizeof(out->path)) {
                memcpy(out->path, name, len);
                out->path[len] = '\0';
                out->path_hash = ui_measure_fnv1a((const uint8_t *)out->path, len);
                out->face_ix = 0;
                out->set = true;
                return true;
            }
        }
        return false;
    }
    int fw = ui_measure_fc_weight(weight == UI_FACE_LIGHT ? UI_FACE_LIGHT : (weight > 3u ? 3u : weight));
    if (ui_measure_fc_find(FC_FAMILY, name, fw, true, out)) return true;
    if (ui_measure_fc_find(FC_POSTSCRIPT_NAME, name, fw, true, out)) return true;
    if (allow_alias) return ui_measure_fc_find(FC_FAMILY, name, fw, false, out);
    return false;
}

static bool ui_measure_ensure_init_locked(void) {
    if (g_measure.inited) return !g_measure.failed;
    g_measure.inited = true;
    g_measure.buf = hb_buffer_create();
    if (!hb_buffer_allocation_successful(g_measure.buf) || FT_Init_FreeType(&g_measure.ft) != 0 || !FcInit()) {
        if (g_measure.buf) { hb_buffer_destroy(g_measure.buf); g_measure.buf = NULL; }
        if (g_measure.ft) { FT_Done_FreeType(g_measure.ft); g_measure.ft = NULL; }
        g_measure.failed = true;
        return false;
    }
    for (uint32_t w = 0; w < 4u; w++) {
        ui_measure_fc_find(FC_FAMILY, "sans-serif", ui_measure_fc_weight(w), false, &g_measure.sys_faces[w]);
    }
    ui_measure_fc_find(FC_FAMILY, "monospace", FC_WEIGHT_REGULAR, false, &g_measure.sys_faces[UI_FACE_MONO]);
    ui_measure_fc_find(FC_FAMILY, "sans-serif", FC_WEIGHT_LIGHT, false, &g_measure.sys_faces[UI_FACE_LIGHT]);
    ui_measure_fc_find(FC_FAMILY, "monospace", FC_WEIGHT_REGULAR, false, &g_measure.sys_faces[UI_FACE_TABULAR_MONO]);
    if (!ui_measure_fc_find(FC_FAMILY, "DejaVu Sans", FC_WEIGHT_REGULAR, true, &g_measure.fallback) &&
        !ui_measure_fc_find(FC_FAMILY, "Noto Sans", FC_WEIGHT_REGULAR, true, &g_measure.fallback)) {
        g_measure.fallback = g_measure.sys_faces[0];
    }
    if (!g_measure.sys_faces[0].set) {
        g_measure.failed = true;
        return false;
    }
    ui_emoji_open(g_measure.ft, &g_measure.emoji);
    return true;
}

static MeasureSizedFont *ui_measure_get_sized_locked(const MeasureFaceFile *ff, uint32_t px_q4) {
    if (!ff || !ff->set) return NULL;
    uint32_t free_ix = MEASURE_FONT_CAP;
    uint32_t cold = MEASURE_FONT_CAP;
    for (uint32_t i = 0; i < MEASURE_FONT_CAP; i++) {
        MeasureSizedFont *e = &g_measure.fonts[i];
        if (e->used && e->px_q4 == px_q4 && e->face_ix == ff->face_ix &&
            e->path_hash == ff->path_hash && strcmp(e->path, ff->path) == 0) {
            e->last_use = ++g_measure.clock;
            return e;
        }
        if (!e->used) {
            if (free_ix == MEASURE_FONT_CAP) free_ix = i;
        } else if (cold == MEASURE_FONT_CAP || e->last_use < g_measure.fonts[cold].last_use) {
            cold = i;
        }
    }
    MeasureSizedFont *slot = &g_measure.fonts[free_ix < MEASURE_FONT_CAP ? free_ix : cold];
    if (slot->used) {
        if (slot->hb) hb_font_destroy(slot->hb);
        if (slot->ft) FT_Done_Face(slot->ft);
        memset(slot, 0, sizeof(*slot));
    }
    FT_Face ft_face = NULL;
    if (FT_New_Face(g_measure.ft, ff->path, ff->face_ix, &ft_face) != 0) return NULL;
    if (FT_Set_Char_Size(ft_face, 0, (FT_F26Dot6)(px_q4 * 16u), 72, 72) != 0) {
        bool selected = false;
        if (ft_face->num_fixed_sizes > 0 && ft_face->available_sizes) {
            int best = 0;
            double want_px = (double)px_q4 * 0.25;
            double best_diff = fabs((double)ft_face->available_sizes[0].height - want_px);
            for (int si = 1; si < ft_face->num_fixed_sizes; si++) {
                double d = fabs((double)ft_face->available_sizes[si].height - want_px);
                if (d < best_diff) { best_diff = d; best = si; }
            }
            selected = FT_Select_Size(ft_face, best) == 0;
        }
        if (!selected) {
            FT_Done_Face(ft_face);
            return NULL;
        }
    }
    hb_font_t *hb = hb_ft_font_create_referenced(ft_face);
    if (!hb) {
        FT_Done_Face(ft_face);
        return NULL;
    }
    memcpy(slot->path, ff->path, sizeof(slot->path));
    slot->path_hash = ff->path_hash;
    slot->face_ix = ff->face_ix;
    slot->px_q4 = px_q4;
    slot->ft = ft_face;
    slot->hb = hb;
    slot->last_use = ++g_measure.clock;
    slot->used = true;
    return slot;
}

#if UI_LINUX_HAS_WGPU || defined(UI_NATIVE)
static void ui_measure_clear_widths_for_locked(const UiText *t) {
    for (uint32_t i = 0; i < MEASURE_WIDTH_CAP; i++) {
        if (g_measure.widths[i].used && g_measure.widths[i].owner == t) {
            g_measure.widths[i].used = false;
        }
    }
}

static void ui_measure_note_face(const UiText *t, uint32_t face, const uint8_t *spec, uint64_t spec_len, uint32_t weight, bool registered) {
    if (!t || face < UI_FACE_USER || face >= UI_FACE_SLOTS) return;
    pthread_mutex_lock(&g_measure_mu);
    ui_measure_clear_widths_for_locked(t);
    uint32_t slot = MEASURE_REG_CAP;
    uint32_t free_ix = MEASURE_REG_CAP;
    for (uint32_t i = 0; i < MEASURE_REG_CAP; i++) {
        if (g_measure.reg_faces[i].used && g_measure.reg_faces[i].owner == t && g_measure.reg_faces[i].face == (uint8_t)face) {
            slot = i;
            break;
        }
        if (!g_measure.reg_faces[i].used && free_ix == MEASURE_REG_CAP) free_ix = i;
    }
    if (!registered || !spec || spec_len == 0 || spec_len >= MEASURE_PATH_CAP || memchr(spec, 0, (size_t)spec_len) != NULL) {
        if (slot < MEASURE_REG_CAP) memset(&g_measure.reg_faces[slot], 0, sizeof(g_measure.reg_faces[slot]));
        pthread_mutex_unlock(&g_measure_mu);
        return;
    }
    if (ui_measure_ensure_init_locked()) {
        char name[MEASURE_PATH_CAP];
        memcpy(name, spec, (size_t)spec_len);
        name[spec_len] = '\0';
        MeasureFaceFile ff;
        if (ui_measure_resolve_spec(g_measure.ft, name, (size_t)spec_len, weight, false, &ff)) {
            uint32_t dst_ix = slot < MEASURE_REG_CAP ? slot : free_ix;
            if (dst_ix < MEASURE_REG_CAP) {
                g_measure.reg_faces[dst_ix].owner = t;
                g_measure.reg_faces[dst_ix].face = (uint8_t)face;
                g_measure.reg_faces[dst_ix].used = true;
                g_measure.reg_faces[dst_ix].file = ff;
            }
        } else if (slot < MEASURE_REG_CAP) {
            memset(&g_measure.reg_faces[slot], 0, sizeof(g_measure.reg_faces[slot]));
        }
    }
    pthread_mutex_unlock(&g_measure_mu);
}

static void ui_measure_forget_text(const UiText *t) {
    if (!t) return;
    pthread_mutex_lock(&g_measure_mu);
    ui_measure_clear_widths_for_locked(t);
    for (uint32_t i = 0; i < MEASURE_REG_CAP; i++) {
        if (g_measure.reg_faces[i].used && g_measure.reg_faces[i].owner == t) {
            memset(&g_measure.reg_faces[i], 0, sizeof(g_measure.reg_faces[i]));
        }
    }
    pthread_mutex_unlock(&g_measure_mu);
}
#endif

// The width in pixels of text[at, end) without its emoji, as shape_plain in text_linux.c lays it out.
static double ui_measure_plain_locked(MeasureSizedFont *f, MeasureSizedFont *fb, const uint8_t *text, uint64_t text_len, uint32_t at, uint32_t end) {
    if (at >= end) return 0.0;
    hb_buffer_clear_contents(g_measure.buf);
    hb_buffer_add_utf8(g_measure.buf, (const char *)text, (int)text_len, at, (int)(end - at));
    hb_buffer_guess_segment_properties(g_measure.buf);
    hb_shape(f->hb, g_measure.buf, NULL, 0);
    unsigned int count = 0;
    const hb_glyph_info_t *info = hb_buffer_get_glyph_infos(g_measure.buf, &count);
    const hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(g_measure.buf, &count);
    double w_px = 0.0;
    for (unsigned int i = 0; i < count; i++) {
        if (info[i].codepoint == 0u && fb && fb->used) {
            FT_UInt fg = FT_Get_Char_Index(fb->ft, ui_utf8_scalar_at(text, (uint32_t)text_len, info[i].cluster));
            if (fg != 0u && FT_Load_Glyph(fb->ft, fg, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT) == 0) {
                w_px += (double)fb->ft->glyph->advance.x / 64.0;
                continue;
            }
        }
        w_px += (double)pos[i].x_advance / 64.0;
    }
    return w_px;
}

// Single-pass non-rasterizing HarfBuzz width measurement: never calls ui_text_shape or
// ui_text_begin_frame, so it never writes to or wipes the live glyph atlas.
float ui_text_measure(
    UiText *t, float scale, const uint8_t *text, uint64_t text_len,
    float size_pt, uint32_t weight, const uint8_t *family, uint64_t family_len
) {
    if (!t || !text || text_len == 0 || text_len > 1048576u || !isfinite(size_pt) || !(size_pt > 0.0f)) {
        return 0.0f;
    }
    float sc = (isfinite(scale) && scale >= 0.25f) ? scale : 1.0f;
    uint16_t size_milli = ui_linux_size_milli(size_pt);
    if (size_milli == 0u) return 0.0f;
    uint32_t px_q4 = ui_linux_px_q4(size_milli, sc);
    uint8_t face = (uint8_t)(weight < UI_FACE_SLOTS ? weight : 0u);
    bool custom_family = family != NULL && family_len > 0 && family_len < MEASURE_PATH_CAP &&
                         memchr(family, 0, (size_t)family_len) == NULL;

    uint64_t wh = 0uLL;
    uint32_t wslot = 0u;
    bool cacheable = !custom_family && text_len <= MEASURE_WIDTH_MAX_BYTES;
    if (cacheable) {
        wh = ui_measure_fnv1a(text, (size_t)text_len);
        wh = (wh ^ (uint64_t)(uintptr_t)t) * 1099511628211uLL;
        wh = (wh ^ px_q4) * 1099511628211uLL;
        wh = (wh ^ size_milli) * 1099511628211uLL;
        wh = (wh ^ face) * 1099511628211uLL;
        if (wh == 0uLL) wh = 1uLL;
        wslot = (uint32_t)(wh ^ (wh >> 32)) & (MEASURE_WIDTH_CAP - 1u);
    }

    pthread_mutex_lock(&g_measure_mu);
    if (cacheable) {
        const MeasureWidthEntry *we = &g_measure.widths[wslot];
        if (we->used && we->owner == t && we->hash == wh && we->px_q4 == px_q4 &&
            we->size_milli == size_milli && we->face == face && we->len == (uint8_t)text_len &&
            memcmp(we->bytes, text, (size_t)text_len) == 0) {
            float cached = we->width_pt;
            pthread_mutex_unlock(&g_measure_mu);
            return cached;
        }
    }
    if (!ui_measure_ensure_init_locked()) {
        pthread_mutex_unlock(&g_measure_mu);
        return 0.0f;
    }

    MeasureFaceFile custom_ff;
    const MeasureFaceFile *ff = NULL;
    if (custom_family) {
        char fname[MEASURE_PATH_CAP];
        memcpy(fname, family, (size_t)family_len);
        fname[family_len] = '\0';
        uint32_t cw = weight == UI_FACE_LIGHT ? UI_FACE_LIGHT : (weight <= 3u ? weight : 0u);
        bool is_generic = strcasecmp(fname, "monospace") == 0 || strcasecmp(fname, "sans-serif") == 0 ||
                          strcasecmp(fname, "serif") == 0 || strcasecmp(fname, "system-ui") == 0;
        if (ui_measure_resolve_spec(g_measure.ft, fname, (size_t)family_len, cw, is_generic, &custom_ff)) {
            ff = &custom_ff;
        }
    }
    if (!ff) {
        if (face >= UI_FACE_USER) {
            for (uint32_t i = 0; i < MEASURE_REG_CAP; i++) {
                if (g_measure.reg_faces[i].used && g_measure.reg_faces[i].owner == t && g_measure.reg_faces[i].face == face) {
                    ff = &g_measure.reg_faces[i].file;
                    break;
                }
            }
        } else if (g_measure.sys_faces[face].set) {
            ff = &g_measure.sys_faces[face];
        }
        if (!ff) ff = &g_measure.sys_faces[0];
    }

    MeasureSizedFont *fb = ui_measure_get_sized_locked(&g_measure.fallback, px_q4);
    MeasureSizedFont *f = ui_measure_get_sized_locked(ff, px_q4);
    if (!f) {
        pthread_mutex_unlock(&g_measure_mu);
        return 0.0f;
    }
    if (fb && (!fb->used || fb->px_q4 != px_q4 || fb->path_hash != g_measure.fallback.path_hash ||
               fb->face_ix != g_measure.fallback.face_ix || strcmp(fb->path, g_measure.fallback.path) != 0)) {
        fb = NULL;
    }
    if (fb == f) fb = NULL;

    double w_px = 0.0;
    uint32_t done = 0, at = 0, size = 0;
    while (ui_emoji_next(&g_measure.emoji, g_measure.buf, text, (uint32_t)text_len, &at, &size)) {
        unsigned int count = 0;
        const hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(g_measure.buf, &count);
        for (unsigned int i = 0; i < count; i++) w_px += (double)pos[i].x_advance * (double)px_q4 * 0.25 / (double)g_measure.emoji.upem;
        w_px += ui_measure_plain_locked(f, fb, text, text_len, done, at);
        done = at += size;
    }
    w_px += ui_measure_plain_locked(f, fb, text, text_len, done, (uint32_t)text_len);
    float out_pt = w_px > 0.0 ? (float)(w_px / (double)sc) : 0.0f;
    if (cacheable) {
        MeasureWidthEntry *we = &g_measure.widths[wslot];
        we->owner = t;
        we->hash = wh;
        we->width_pt = out_pt;
        we->px_q4 = px_q4;
        we->size_milli = size_milli;
        we->face = face;
        we->len = (uint8_t)text_len;
        memcpy(we->bytes, text, (size_t)text_len);
        we->used = true;
    }
    pthread_mutex_unlock(&g_measure_mu);
    return out_pt;
}

#else
// Headerless fallback compiled only when -DUI_LINUX_HAS_TEXT=1 is forced without HarfBuzz/FreeType/
// Fontconfig headers (e.g. mock ui_text_shape outside-judge tests). Real desktop builds always use
// the direct single-pass HarfBuzz measurer above.
static MeasureWidthEntry g_mock_widths[MEASURE_WIDTH_CAP] = { 0 };

static uint32_t ui_linux_utf8_scalars(const uint8_t *s, uint64_t len) {
    uint32_t n = 0;
    for (uint64_t i = 0; i < len; i++) {
        if ((s[i] & 0xC0u) != 0x80u) n++;
    }
    return n;
}

static bool ui_linux_measure_visible(
    UiText *t, float sc, uint8_t face, uint16_t size_milli,
    const uint8_t *s, uint32_t len, float *out_pt
) {
    // Clamp size_milli >= 96 (6.0 pt, matching text_linux.c's get_font floor) so box_h = 1.5 * real_pt
    // stays strictly below (size_milli / 16.0) * 2.2 even when caller passes size_pt <= 4.09 pt.
    uint16_t eff_sm = size_milli < 96u ? 96u : size_milli;
    float real_pt = (float)eff_sm / 16.0f;
    double need_w = (double)len * (double)real_pt * 2.0 + 512.0;
    float box_w = need_w > 1048576.0 ? 1048576.0f : (float)need_w;
    float box_h = real_pt * 1.5f;
    float q_pt = 0.25f / sc;
    double sum_lead = 0.0;
    double sum_trail = 0.0;
    for (uint32_t k = 0; k < 4u; k++) {
        TextRun tr;
        memset(&tr, 0, sizeof(tr));
        tr.rect = (blood_f32x4){ (float)k * q_pt, 0.0f, box_w, box_h };
        tr.byte_off = 0u;
        tr.byte_len = len;
        tr.size_milli = eff_sm;
        tr.rgba[3] = 255u;
        tr.face = face;
        tr.align = 0u;
        tr.loose = 1.0f;
        GlyphInst gi;
        memset(&gi, 0, sizeof(gi));
        ClipRect dummy_clip;
        uint32_t dummy_cn = 0u;
        uint32_t wrote = ui_text_shape(t, &tr, 1u, s, len, false, &gi, 0u, 1u, &dummy_clip, &dummy_cn, 1u, 0u);
        if (wrote == 0u && k == 0u) {
            ui_text_begin_frame(t);
            dummy_cn = 0u;
            wrote = ui_text_shape(t, &tr, 1u, s, len, false, &gi, 0u, 1u, &dummy_clip, &dummy_cn, 1u, 0u);
        }
        if (wrote == 0u) return false;
        sum_lead += (double)gi.pos[0];

        tr.align = 2u;
        GlyphInst gi_r;
        memset(&gi_r, 0, sizeof(gi_r));
        dummy_cn = 0u;
        if (ui_text_shape(t, &tr, 1u, s, len, false, &gi_r, 0u, 1u, &dummy_clip, &dummy_cn, 1u, 0u) == 0u) return false;
        sum_trail += (double)gi_r.pos[0];
    }
    double tw_px = (double)box_w * (double)sc - 0.25 * (sum_trail - sum_lead);
    double w_pt = tw_px / (double)sc;
    *out_pt = w_pt > 0.0 ? (float)w_pt : 0.0f;
    return true;
}

float ui_text_measure(
    UiText *t, float scale, const uint8_t *text, uint64_t text_len,
    float size_pt, uint32_t weight, const uint8_t *family, uint64_t family_len
) {
    if (!t || !text || text_len == 0 || text_len > 1048576u || !isfinite(size_pt) || !(size_pt > 0.0f)) {
        return 0.0f;
    }
    float sc = (isfinite(scale) && scale >= 0.25f) ? scale : 1.0f;
    uint16_t size_milli = ui_linux_size_milli(size_pt);
    if (size_milli == 0u) return 0.0f;
    if (size_milli < 96u) size_milli = 96u;
    uint8_t face = (uint8_t)(weight < UI_FACE_SLOTS ? weight : 0u);
    if (family && family_len == 9u && memcmp(family, "monospace", 9u) == 0) {
        face = UI_FACE_MONO;
    }
    uint32_t px_q4 = ui_linux_px_q4(size_milli, sc);
    uint64_t wh = 0uLL;
    uint32_t wslot = 0u;
    if (text_len <= MEASURE_WIDTH_MAX_BYTES) {
        wh = ui_measure_fnv1a(text, (size_t)text_len);
        wh = (wh ^ (uint64_t)(uintptr_t)t) * 1099511628211uLL;
        wh = (wh ^ px_q4) * 1099511628211uLL;
        wh = (wh ^ size_milli) * 1099511628211uLL;
        wh = (wh ^ face) * 1099511628211uLL;
        if (wh == 0uLL) wh = 1uLL;
        wslot = (uint32_t)(wh ^ (wh >> 32)) & (MEASURE_WIDTH_CAP - 1u);
        const MeasureWidthEntry *we = &g_mock_widths[wslot];
        if (we->used && we->owner == t && we->hash == wh && we->px_q4 == px_q4 &&
            we->size_milli == size_milli && we->face == face && we->len == (uint8_t)text_len &&
            memcmp(we->bytes, text, (size_t)text_len) == 0) {
            return we->width_pt;
        }
    }
    float out_pt = 0.0f;
    if (!ui_linux_measure_visible(t, sc, face, size_milli, text, (uint32_t)text_len, &out_pt)) {
        static const uint8_t ii[2] = { 'I', 'I' };
        float w_ii = 0.0f;
        if (!ui_linux_measure_visible(t, sc, face, size_milli, ii, 2u, &w_ii)) return 0.0f;
        if (text_len <= 256u) {
            uint8_t bracket[260];
            bracket[0] = 'I';
            memcpy(bracket + 1, text, (size_t)text_len);
            bracket[text_len + 1] = 'I';
            float w_br = 0.0f;
            if (!ui_linux_measure_visible(t, sc, face, size_milli, bracket, (uint32_t)text_len + 2u, &w_br)) return 0.0f;
            out_pt = w_br > w_ii ? (w_br - w_ii) : 0.0f;
        } else {
            static const uint8_t isi[3] = { 'I', ' ', 'I' };
            float w_isi = 0.0f;
            if (!ui_linux_measure_visible(t, sc, face, size_milli, isi, 3u, &w_isi) || !(w_isi > w_ii)) return 0.0f;
            out_pt = (w_isi - w_ii) * (float)ui_linux_utf8_scalars(text, text_len);
        }
    }
    if (text_len <= MEASURE_WIDTH_MAX_BYTES) {
        MeasureWidthEntry *we = &g_mock_widths[wslot];
        we->owner = t;
        we->hash = wh;
        we->width_pt = out_pt;
        we->px_q4 = px_q4;
        we->size_milli = size_milli;
        we->face = face;
        we->len = (uint8_t)text_len;
        memcpy(we->bytes, text, (size_t)text_len);
        we->used = true;
    }
    return out_pt;
}
#endif
#else
#include <errno.h>

float ui_text_measure(
    UiText *t, float scale, const uint8_t *text, uint64_t text_len,
    float size_pt, uint32_t weight, const uint8_t *family, uint64_t family_len
) {
    (void)t; (void)scale; (void)text; (void)text_len;
    (void)size_pt; (void)weight; (void)family; (void)family_len;
    errno = ENOSYS;
    return 0.0f;
}
#endif

uint64_t ui_gpu_render(
    UiGpu *g,
    const QuadInst *quads, uint32_t quad_count,
    const TextRun *runs, uint32_t run_count,
    const uint8_t *text_bytes, uint64_t text_len,
    const StrokeInst *strokes, uint32_t stroke_count,
    const ImageInst *images, uint32_t image_count,
    const ClipRect *clips, uint32_t clip_count,
    float sidebar_w_pt
) {
    return ui_gpu_render_scene(g, NULL, 0, quads, quad_count, runs, run_count, text_bytes, text_len,
                               strokes, stroke_count, images, image_count, clips, clip_count, sidebar_w_pt);
}
