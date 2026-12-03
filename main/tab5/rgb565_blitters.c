/* SPDX-License-Identifier: AGPL-3.0-only */
#include "Tilengine.h"
#include "Blitters.h"
#include "Engine.h"
#include "Tables.h"
#include "rgb565.h"

static inline unsigned expand5(unsigned value) { return (value << 3) | (value >> 2); }
static inline unsigned expand6(unsigned value) { return (value << 2) | (value >> 4); }

/* Apotris uses this mix for translucent tile layers and sprites. Cache the
 * quantized channel results so the hot path avoids three RGB888 lookups. */
static uint8_t mix75_5[32][32];
static uint8_t mix75_6[64][64];
static const uint8_t* mix75;

void tab5InitBlend565(void)
{
    mix75 = SelectBlendTable(BLEND_MIX75);
    for (unsigned fg = 0; fg < 64; ++fg) {
        for (unsigned bg = 0; bg < 64; ++bg) {
            mix75_6[fg][bg] = blendfunc(mix75, expand6(fg), expand6(bg)) >> 2;
            if (fg < 32 && bg < 32)
                mix75_5[fg][bg] = blendfunc(mix75, expand5(fg), expand5(bg)) >> 3;
        }
    }
}

static inline uint32_t blendMix75(uint32_t fg, uint32_t bg)
{
    return (bg & 0x10000) |
           ((uint32_t)mix75_5[(fg >> 11) & 31][(bg >> 11) & 31] << 11) |
           ((uint32_t)mix75_6[(fg >> 5) & 63][(bg >> 5) & 63] << 5) |
           mix75_5[fg & 31][bg & 31];
}

static inline uint32_t blend565(uint32_t fg, uint32_t bg, const uint8_t* table)
{
    const unsigned red = blendfunc(table, expand5((fg >> 11) & 31), expand5((bg >> 11) & 31));
    const unsigned green = blendfunc(table, expand6((fg >> 5) & 63), expand6((bg >> 5) & 63));
    const unsigned blue = blendfunc(table, expand5(fg & 31), expand5(bg & 31));
    return (bg & 0x10000) | ((red & 248) << 8) | ((green & 252) << 3) | (blue >> 3);
}

#define BLITTER(KEY, SCALE, BLEND, COVERED)                                                \
static void blit_##KEY##SCALE##BLEND##COVERED(uint8_t* src, TLN_Palette palette,            \
                                    void* target, int width, int step, int offset,        \
                                    uint8_t* table)                                       \
{                                                                                         \
    const uint32_t* colors = tab5Palette565(palette);                                      \
    uint32_t* dst = target;                                                               \
    const bool compact = BLEND && table == mix75;                                         \
    for (int x = 0; x < width; ++x) {                                                      \
        unsigned index = SCALE ? src[offset / (1 << FIXED_BITS)] : *src;                    \
        if (!KEY || index) {                                                              \
            uint32_t pixel = colors[index];                                               \
            if (!COVERED || (pixel & 0x10000))                                            \
                dst[x] = BLEND ? (compact ? blendMix75(pixel, dst[x])                      \
                                          : blend565(pixel, dst[x], table)) : pixel;      \
        }                                                                                 \
        if (SCALE) offset += step;                                                        \
        else src += step;                                                                 \
    }                                                                                     \
}

BLITTER(0, 0, 0, 0)
BLITTER(0, 0, 1, 0)
BLITTER(0, 1, 0, 0)
BLITTER(0, 1, 1, 0)
BLITTER(1, 0, 0, 0)
BLITTER(1, 0, 1, 0)
BLITTER(1, 1, 0, 0)
BLITTER(1, 1, 1, 0)
BLITTER(1, 0, 0, 1)
BLITTER(1, 0, 1, 1)

ScanBlitPtr SelectBlitter(bool key, bool scaling, bool blend)
{
    static const ScanBlitPtr blitters[] = {
        blit_0000, blit_0010, blit_0100, blit_0110,
        blit_1000, blit_1010, blit_1100, blit_1110,
    };
    return blitters[(key << 2) | (scaling << 1) | blend];
}

ScanBlitPtr tab5SelectCoveredBlitter(bool blend)
{
    return blend ? blit_1011 : blit_1001;
}

static inline void fillSpan(uint32_t* dst, uint32_t pixel, int width, const uint8_t* blend)
{
    if (!blend) {
        for (int x = 0; x < width; ++x) dst[x] = pixel;
    } else if (blend == mix75) {
        const uint8_t* red = mix75_5[(pixel >> 11) & 31];
        const uint8_t* green = mix75_6[(pixel >> 5) & 63];
        const uint8_t* blue = mix75_5[pixel & 31];
        for (int x = 0; x < width; ++x) {
            const uint32_t bg = dst[x];
            dst[x] = (bg & 0x10000) | ((uint32_t)red[(bg >> 11) & 31] << 11) |
                     ((uint32_t)green[(bg >> 5) & 63] << 5) | blue[bg & 31];
        }
    } else {
        for (int x = 0; x < width; ++x) dst[x] = blend565(pixel, dst[x], blend);
    }
}

void BlitColor(void* target, uint32_t color, int width, uint8_t* blend)
{
    fillSpan(target, tab5Pixel565(color), width, blend);
}

void tab5BlitSolid565(uint32_t* dst, uint32_t color, int width, const uint8_t* blend)
{
    if (blend != mix75 || width <= TAB5_TILE_SCALE) {
        fillSpan(dst, color, width, blend);
        return;
    }

    // The menu's checker pattern repeats these two colors across most of a row.
    // Blend falling blocks and other colors individually when they differ.
    const uint32_t first = dst[0];
    const uint32_t second = dst[TAB5_TILE_SCALE];
    const uint32_t mixedFirst = blendMix75(color, first);
    const uint32_t mixedSecond = blendMix75(color, second);
    for (int x = 0; x < width; ++x) {
        const uint32_t pixel = dst[x];
        dst[x] = pixel == first ? mixedFirst : pixel == second ? mixedSecond : blendMix75(color, pixel);
    }
}

static inline void blitMasked(const uint32_t* src, uint32_t* dst, int width, const uint8_t* blend)
{
    if (!blend) {
        for (int x = 0; x < width; ++x)
            if (src[x] & 0x10000) dst[x] = src[x];
    } else if (blend == mix75) {
        for (int x = 0; x < width; ++x)
            if (src[x] & 0x10000) dst[x] = blendMix75(src[x], dst[x]);
    } else {
        for (int x = 0; x < width; ++x)
            if (src[x] & 0x10000) dst[x] = blend565(src[x], dst[x], blend);
    }
}

void Blit32_32(uint32_t* src, uint32_t* dst, int width, uint8_t* blend)
{
    blitMasked(src, dst, width, blend);
}

void tab5BlitMosaic(const uint32_t* samples, uint32_t* dst, int first, int end,
                   int size, uint8_t* blend)
{
    if (size == 1) {
        blitMasked(samples + first, dst + first, end - first, blend);
        return;
    }
    const int block = first / size;
    const uint32_t* sample = samples + block;
    int next = (block + 1) * size;
    for (int x = first; x < end; next += size) {
        const int limit = next < end ? next : end;
        const uint32_t pixel = *sample++;
        if (pixel & 0x10000)
            fillSpan(dst + x, pixel, limit - x, blend);
        x = limit;
    }
}
