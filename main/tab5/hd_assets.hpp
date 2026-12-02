// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace tab5hd {
#ifndef TAB5_TILE_SCALE
#define TAB5_TILE_SCALE 4
#endif
inline constexpr int scale = TAB5_TILE_SCALE;
inline constexpr int width = (scale == 4 ? 320 : 240) * scale;
inline constexpr int height = 180 * scale;
inline constexpr int tile = 8 * scale;
inline constexpr int tileBytes = tile * tile;
inline constexpr int originX = (width - 240 * scale) / 2;

inline void rasterTile(uint8_t* out, const uint8_t* in, bool packed, bool smooth = true)
{
    auto inkAt = [=](int x, int y) {
        auto sample = in[(y * 8 + x) / (packed ? 2 : 1)];
        return packed ? uint8_t((sample >> ((x & 1) * 4)) & 15) : sample;
    };
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const auto ink = inkAt(x, y);
            for (int dy = 0; dy < scale; ++dy) {
                for (int dx = 0; dx < scale; ++dx) {
                    auto pixel = ink;
                    if (smooth && ink && (dx == 0 || dx == scale - 1) && (dy == 0 || dy == scale - 1)) {
                        const int nx = x + (dx == 0 ? -1 : 1);
                        const int ny = y + (dy == 0 ? -1 : 1);
                        if (nx >= 0 && nx < 8 && ny >= 0 && ny < 8 && !inkAt(nx, y) && !inkAt(x, ny))
                            pixel = 0;
                    }
                    out[(y * scale + dy) * tile + x * scale + dx] = pixel;
                }
            }
        }
    }
}

inline void writePixels(uint8_t* start, uint8_t color, bool overlay = false)
{
    for (int dy = 0; dy < scale; ++dy)
        for (int dx = 0; dx < scale; ++dx) {
            auto& pixel = start[dy * tile + dx];
            if (overlay) pixel |= color;
            else pixel = color;
        }
}
}
