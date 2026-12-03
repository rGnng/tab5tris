// SPDX-License-Identifier: AGPL-3.0-only
#include "scene.hpp"

#include "discord_qr_bin.h"
#include "paypal_qr_bin.h"
#include "site_qr_bin.h"
#include "wiki_qr_bin.h"

#include <iterator>

namespace {
constexpr struct Link {
    const char* label;
    const u8* data;
    int size;
} links[]{
    {"Website", site_qr_bin, 29},
    {"Wiki", wiki_qr_bin, 29},
    {"Donate", paypal_qr_bin, 29},
    {"Discord", discord_qr_bin, 33},
};
constexpr int qrPalette = 9;
constexpr int white = 1;
constexpr int black = 2;
}

void CreditsScene::initLinks()
{
    previousLinkPalette[0] = getPaletteColor(qrPalette + 16, white);
    previousLinkPalette[1] = getPaletteColor(qrPalette + 16, black);
    constexpr u16 colors[]{0x7fff, 0};
    loadPalette(qrPalette + 16, white, colors, 2);

    constexpr int cardSize = 41;
    constexpr int linkCount = std::size(links);
    for (int i = 0; i < linkCount; ++i) {
        const auto& link = links[i];
        const int centerX = 42 + i * 52;
        const int tile = 512 + i * 64;
        constexpr int tilesWide = 8;
        const int quietZone = (cardSize - link.size) / 2;
        clearSpriteTiles(tile, tilesWide, tilesWide);
        for (int y = 0; y < cardSize; ++y) {
            for (int x = 0; x < cardSize; ++x) {
                const int row = y - quietZone;
                const int column = x - quietZone;
                const bool inside = row >= 0 && row < link.size && column >= 0 && column < link.size;
                const bool dark = inside && link.data[2 * (row * link.size + column)] == 0;
                setSpritePixel(tile, x / 8, y / 8, tilesWide, x % 8, y % 8, dark ? black : white);
            }
        }

        auto* sprite = &obj_buffer[i];
        sprite_unhide(sprite, 0);
        sprite_set_attr(sprite, ShapeSquare, 3, tile, qrPalette, 1);
        sprite_set_pos(sprite, centerX - cardSize / 2, 20);

        WordSprite label(i, 4 + i * 3, 768 + i * 12);
        label.setPriority(1);
        label.setText(link.label);
        label.show(centerX - label.width / 2, 66, 15);
    }
}

void CreditsScene::restoreLinkPalette()
{
    loadPalette(qrPalette + 16, white, previousLinkPalette, 2);
}
