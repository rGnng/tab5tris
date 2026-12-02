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

#define BLITTER(KEY, SCALE, BLEND)                                                         \
static void blit_##KEY##SCALE##BLEND(uint8_t* src, TLN_Palette palette,                     \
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
            dst[x] = BLEND ? (compact ? blendMix75(pixel, dst[x])                          \
                                      : blend565(pixel, dst[x], table)) : pixel;           \
        }                                                                                 \
        if (SCALE) offset += step;                                                        \
        else src += step;                                                                 \
    }                                                                                     \
}

BLITTER(0, 0, 0)
BLITTER(0, 0, 1)
BLITTER(0, 1, 0)
BLITTER(0, 1, 1)
BLITTER(1, 0, 0)
BLITTER(1, 0, 1)
BLITTER(1, 1, 0)
BLITTER(1, 1, 1)

ScanBlitPtr SelectBlitter(bool key, bool scaling, bool blend)
{
    static const ScanBlitPtr blitters[] = {
        blit_000, blit_001, blit_010, blit_011,
        blit_100, blit_101, blit_110, blit_111,
    };
    return blitters[(key << 2) | (scaling << 1) | blend];
}

void BlitColor(void* target, uint32_t color, int width, uint8_t* blend)
{
    uint32_t* dst = target;
    const uint32_t pixel = tab5Pixel565(color);
    if (blend) {
        for (int x = 0; x < width; ++x) dst[x] = blend565(pixel, dst[x], blend);
    } else {
        for (int x = 0; x < width; ++x) dst[x] = pixel;
    }
}

void Blit32_32(uint32_t* src, uint32_t* dst, int width, uint8_t* blend)
{
    for (int x = 0; x < width; ++x)
        if (src[x] & 0x10000)
            dst[x] = blend ? blend565(src[x], dst[x], blend) : src[x];
}

void BlitMosaic(uint32_t* src, uint32_t* dst, int width, int size, uint8_t* blend)
{
    for (int x = 0; x < width; x += size) {
        const uint32_t pixel = src[x];
        if (!(pixel & 0x10000)) continue;
        for (int j = x; j < width && j - x < size; ++j)
            dst[j] = blend ? blend565(pixel, dst[j], blend) : pixel;
    }
}
