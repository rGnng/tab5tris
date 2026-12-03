/* SPDX-License-Identifier: AGPL-3.0-only */
#pragma once

#include <stdint.h>
#include "Blitters.h"
#include "Palette.h"

ScanBlitPtr tab5SelectCoveredBlitter(bool blend);
void tab5BlitSolid565(uint32_t* dst, uint32_t color, int width, const uint8_t* blend);
void tab5BlitMosaic(const uint32_t* samples, uint32_t* dst, int first, int end,
                   int size, uint8_t* blend);

/* The compositor's scratch pixels keep one coverage bit. This distinguishes
 * opaque black from a transparent entry in the priority and mosaic buffers. */
static inline uint32_t tab5Pixel565(uint32_t argb)
{
    return ((argb & 0x00f80000) >> 8) |
           ((argb & 0x0000fc00) >> 5) |
           ((argb & 0x000000f8) >> 3) |
           (argb >> 24 ? 0x10000 : 0);
}

static inline uint32_t* tab5Palette565(TLN_Palette palette)
{
    return palette->data + palette->entries;
}

static inline void tab5UpdatePalette565(TLN_Palette palette, int index)
{
    tab5Palette565(palette)[index] = tab5Pixel565(palette->data[index]);
}
