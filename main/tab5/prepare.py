"""Generate the Tab5 build inputs from the pinned Apotris source."""
import array
import math
import re
from textwrap import indent
import wave
import sys
from pathlib import Path

upstream, output, font, tilengine = map(Path, sys.argv[1:])
output.mkdir(exist_ok=True, parents=True)


def write(name, data):
    path = output / name
    if isinstance(data, str):
        data = data.encode("utf-8", errors="surrogateescape")
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Upstream changed around {old!r}")
    return text.replace(old, new, 1)


overlays = {"Tilengine.h", "platform.hpp", "liba_pc.h", "LinkWebRTC.hpp",
            "sceneAudio.hpp", "sceneColorEditor.hpp", "sceneControls.hpp", "scene.hpp"}
for header in (upstream / "include").iterdir():
    if header.suffix in {".h", ".hpp"} and header.name not in overlays:
        write(header.name, header.read_text(encoding="utf-8", errors="surrogateescape"))

write("platform.hpp", (upstream / "include/platform.hpp").read_text().replace(
    "#define PLATFORM_N3DS 6", '#define PLATFORM_N3DS 6\n#include "tab5_platform.hpp"'
))
header = (upstream / "include/liba_pc.h").read_text()
header = header.replace("#elif defined(MM)", "#elif defined(MM) || defined(TAB5)")
header = replace_once(header, '#include "Tilengine.h"', '#include "Tilengine.h"\n#include "hd_assets.hpp"')
a = header.index("INLINE void setSpriteTile(")
b = header.index("INLINE u32 bf_clamp(", a)
header = header[:a] + """INLINE void setSpriteTile(int index, u8 tx, u8 ty, u8 width, const void* src) {
    auto* tile = TLN_GetBitmapPtr(spriteBitmap, 0, 0) +
        (index + ty * width + tx) * tab5hd::tileBytes;
    tab5hd::rasterTile(tile, static_cast<const u8*>(src), true, false);
}

INLINE void setSpritePixel(int index, u8 tx, u8 ty, u8 width, u8 x, u8 y, u8 color) {
    auto* tile = TLN_GetBitmapPtr(spriteBitmap, 0, 0) +
        (index + ty * width + tx) * tab5hd::tileBytes;
    tab5hd::writePixels(tile + (y * tab5hd::tile + x) * tab5hd::scale, color);
}

INLINE void setSpriteTileRow(int index, int row, int pattern) {
    auto* tile = TLN_GetBitmapPtr(spriteBitmap, 0, 0) + index * tab5hd::tileBytes;
    for (int x = 0; x < 8; ++x)
        tab5hd::writePixels(tile + (row * tab5hd::tile + x) * tab5hd::scale,
                           (pattern >> (x * 4)) & 15, true);
}

INLINE void setTilesetPixel(int cbb, int index, int x, int y, u8 color) {
    tab5hd::writePixels(TLN_GetTilesetPtr(tilesets[cbb], index, x * tab5hd::scale, y * tab5hd::scale), color);
}

INLINE void setTileRow(int tileset, int index, int row, u32 pattern) {
    for (int x = 0; x < 8; ++x)
        setTilesetPixel(tileset, index, x, row, (pattern >> (4 * x)) & 15);
}

""" + header[b:]
header = header.replace("TLN_Tile t = new Tile();", "Tile t{};").replace("t->", "t.")
header = header.replace("TLN_SetTilemapTile(tilemaps[sbb], y, x, t);",
                        "TLN_SetTilemapTile(tilemaps[sbb], y, x, &t);")
header = header.replace("    delete t;\n", "")
write("liba_pc.h", header)
write("LinkWebRTC.hpp", (upstream / "include/LinkWebRTC.hpp").read_text().replace(
    "#ifndef SWITCH", "#if !defined(SWITCH) && !defined(TAB5)"
))
write("version.h", (upstream / "include/version.h.in").read_text().replace("@version@", "4.2.0"))

# The original PC platform drives Tilengine. Keep those drawing operations and
# use the Tab5's display, input and timing hooks in place of the SDL window.
renderer = (upstream / "source/liba_pc.cpp").read_text()
renderer = replace_once(renderer, "#if !defined(WEB) && !defined(SWITCH)",
                        "#if !defined(WEB) && !defined(SWITCH) && !defined(TAB5)")
renderer = replace_once(renderer, "u8* framebuffer;\n", "")
renderer = replace_once(renderer, "    framebuffer = (uint8_t*)malloc(4 * SCREEN_WIDTH * SCREEN_HEIGHT);\n", "")
renderer = replace_once(renderer, "    free(framebuffer);\n", "")
renderer = replace_once(renderer, "Tile tiles[TILEMAP_SIZE * TILEMAP_SIZE];",
                        "static Tile tiles[TILEMAP_SIZE * TILEMAP_SIZE];")
renderer = replace_once(renderer, "    onVBlank();\n\n    showFPS();\n\n    TLN_UpdateFrame(0);\n\n    updateWindow(framebuffer);",
                        "    onVBlank();\n    rumblePatternLoop();\n    tab5WaitTick();")
renderer = replace_once(renderer, "TLN_Init(SCREEN_WIDTH, SCREEN_HEIGHT, 4, 128, 0);",
                        "if (!TLN_Init(tab5hd::width, tab5hd::height, 4, 128, 0)) std::abort();\n"
                        "    tab5InitBlend565();\n    tab5ActiveSprites = 0;")
renderer = 'extern "C" void tab5InitBlend565();\nstatic int tab5ActiveSprites;\n' + renderer
renderer = '#include "Object.h"\n#include "rumblePatterns.hpp"\n' + renderer
start = renderer.index("void deinitialize() {")
end = renderer.index("\nvoid toggleBG", start)
renderer = renderer[:start] + """void deinitialize() {
    shutdownMultiplayer();
    TLN_Deinit();

    // The Tab5 renderer owns these assets. Tilemaps, tilesets and sprites
    // share the objects they reference.
    for (auto& tilemap : tilemaps) {
        ObjectOwner(tilemap) = false;
        TLN_DeleteTilemap(tilemap);
    }
    for (auto& tileset : tilesets) {
        ObjectOwner(tileset) = false;
        TLN_DeleteTileset(tileset);
    }
    ObjectOwner(spriteset) = false;
    TLN_DeleteSpriteset(spriteset);
    ObjectOwner(spriteBitmap) = false;
    TLN_DeleteBitmap(spriteBitmap);
    for (auto& palette : palettes)
        TLN_DeletePalette(palette);
}

""" + renderer[end:]
renderer = replace_once(renderer, "    TLN_SetRenderTarget(framebuffer, 4 * SCREEN_WIDTH);\n", "")
renderer = replace_once(renderer, "TLN_CreateTileset(512, 8, 8,",
                        "TLN_CreateTileset(512, tab5hd::tile, tab5hd::tile,")
renderer = replace_once(renderer, "TLN_CreateBitmap(1024 * 8, 8, 8)",
                        "TLN_CreateBitmap(1024 * tab5hd::tile, tab5hd::tile, 8)")
renderer = renderer.replace("sprite->tile_start * 64", "sprite->tile_start * tab5hd::tileBytes")
for component in ("sx", "sy"):
    data = "w" if component == "sx" else "h"
    renderer = replace_once(renderer, f"spriteData[counter].{data} = sprite->{component};",
                            f"spriteData[counter].{data} = sprite->{component} * tab5hd::scale;")
for axis, origin in (("x", " + tab5hd::originX"), ("y", "")):
    coord = f"sprite->{axis} + offset{axis}"
    for expr in (f"{coord} + sprite->s{axis} * scaleOffset",
                 f"{coord} - sprite->s{axis} * scaleOffset"):
        renderer = replace_once(renderer, expr, f"({expr}) * tab5hd::scale{origin}")
    delimiter = "," if axis == "x" else ");"
    renderer = replace_once(renderer, coord + delimiter, f"({coord}) * tab5hd::scale{origin}" + delimiter)
renderer = replace_once(renderer, "x - offsetx, y - offsety",
                        "(x - offsetx) * tab5hd::scale - tab5hd::originX, (y - offsety) * tab5hd::scale")
renderer = replace_once(renderer, "TLN_SetLayerWindow(layerInfo[layer].id, x1 + offsetx, y1 + offsety,\n                       x2 + offsetx, y2 + offsety, invert);",
                        "TLN_SetLayerWindow(layerInfo[layer].id,\n"
                        "                       (x1 + offsetx) * tab5hd::scale + tab5hd::originX, (y1 + offsety) * tab5hd::scale,\n"
                        "                       (x2 + offsetx) * tab5hd::scale + tab5hd::originX, (y2 + offsety) * tab5hd::scale, invert);")
renderer = replace_once(renderer, "TLN_SetLayerMosaic(i, sx, sy)", "TLN_SetLayerMosaic(i, sx * tab5hd::scale, sy * tab5hd::scale)")
renderer = replace_once(renderer, "const int top = offsety + 164 + shift;", "const int top = (offsety + 164 + shift) * tab5hd::scale;")
renderer = replace_once(renderer, "gradientTable[line]", "gradientTable[line / tab5hd::scale]")

# Slots are sorted by the same priority and reverse OBJ order every draw.
# Keep existing slots enabled and update only changed transforms. Palette and
# atlas contents are mutable in place and require no slot reconfiguration.
a = renderer.index("void showSprites(int n) {")
b = renderer.index("        spriteData[counter].x =", a)
renderer = renderer[:a] + """void showSprites(int n) {
    uint8_t spriteList[128];
    int count = 0;
    for (int priority = 4; priority >= 1; --priority) {
        for (int i = 127; i >= 0; --i) {
            const auto& sprite = obj_buffer[i];
            if (sprite.enabled && sprite.priority == priority && sprite.id >= 0 &&
                sprite.id < 128 && obj_buffer[sprite.id].enabled)
                spriteList[count++] = sprite.id;
        }
    }

    static unsigned char previous[128][sizeof(OBJ_ATTR)];
    static int previousX, previousY;
    static bool previousBlend;
    const bool globalsChanged = previousX != offsetx || previousY != offsety || previousBlend != blendSprites;
    previousX = offsetx;
    previousY = offsety;
    previousBlend = blendSprites;
    int counter = 0;
    for (; counter < count; ++counter) {
        const auto* sprite = &obj_buffer[spriteList[counter]];
        if (counter < tab5ActiveSprites && !globalsChanged &&
            std::memcmp(previous[counter], sprite, sizeof(*sprite)) == 0)
            continue;
        std::memcpy(previous[counter], sprite, sizeof(*sprite));

""" + renderer[b:]
renderer = replace_once(renderer, "        counter++;\n    }\n}\n\nvoid loadPalette(",
                        "    }\n    for (int i = count; i < tab5ActiveSprites; ++i) TLN_DisableSprite(i);\n"
                        "    tab5ActiveSprites = count;\n}\n\nvoid loadPalette(")

# RGB15 stores red in the low bits. Tilengine stores ARGB8888. Give both
# conversions an explicit channel order and avoid the SDL backend's swaps.
a = renderer.index("    // Red and Blue are swapped")
b = renderer.index("class LayerInfo", a)
renderer = renderer[:a] + """    ColorSplit(int red, int green, int blue) : r(red), g(green), b(blue) {}

    explicit ColorSplit(u16 color) {
        auto expand = [](int channel) { return (channel << 3) | (channel >> 2); };
        r = expand(color & 31);
        g = expand((color >> 5) & 31);
        b = expand((color >> 10) & 31);
    }

    explicit ColorSplit(const u32* color)
        : r((*color >> 19) & 31), g((*color >> 11) & 31), b((*color >> 3) & 31) {}
};

""" + renderer[b:]
renderer = replace_once(renderer, "int b = (*c >> (16 + 3)) & 0x1f;", "int r = (*c >> (16 + 3)) & 0x1f;")
renderer = replace_once(renderer, "int r = (*c >> (0 + 3)) & 0x1f;", "int b = (*c >> (0 + 3)) & 0x1f;")

a = renderer.index("void loadPalette(")
b = renderer.index("void loadTilemap(", a)
renderer = renderer[:a] + """void loadPalette(int palette, int index, const void* src, int count) {
    const auto* colors = static_cast<const u16*>(src);
    for (int i = 0; i < count; ++i) {
        const int slot = palette * 16 + index + i;
        if (slot < 0 || slot >= 32 * 16) continue;
        const ColorSplit color(colors[i]);
        TLN_SetPaletteColor(palettes[slot / 16], slot % 16, color.r, color.g, color.b);
        if (slot == 0 && !gradientEnabled) TLN_SetBGColor(color.r, color.g, color.b);
    }
}

void loadTiles(int tileset, int index, const void* src, int count) {
    uint8_t pixels[tab5hd::tileBytes];
    const auto* source = static_cast<const uint8_t*>(src);
    for (int i = 0; i < count; ++i) {
        tab5hd::rasterTile(pixels, source + 32 * i, true, false);
        TLN_SetTilesetPixels(tilesets[tileset], index + i, pixels, tab5hd::tile);
    }
}

void loadTiles8(int tileset, int index, const void* src, int count) {
    uint8_t pixels[tab5hd::tileBytes];
    const auto* source = static_cast<const uint8_t*>(src);
    for (int i = 0; i < count; ++i) {
        tab5hd::rasterTile(pixels, source + 64 * i, false, false);
        TLN_SetTilesetPixels(tilesets[tileset], index + i, pixels, tab5hd::tile);
    }
}

""" + renderer[b:]
a = renderer.index("void loadSpriteTiles(")
b = renderer.index("void enableBlend(", a)
renderer = renderer[:a] + """void loadSpriteTiles(int index, const void* src, int lengthX, int lengthY) {
    const auto* source = static_cast<const uint8_t*>(src);
    auto* dest = TLN_GetBitmapPtr(spriteBitmap, 0, 0) + index * tab5hd::tileBytes;
    for (int i = 0; i < lengthX * lengthY; ++i)
        tab5hd::rasterTile(dest + i * tab5hd::tileBytes, source + 32 * i, true, false);
}

void loadSpriteTilesPartial(int index, const void* src, int tx, int ty,
                            int lengthX, int lengthY, int rowLength) {
    loadSpriteTiles(index + ty * rowLength + tx, src, lengthX, lengthY);
}

""" + renderer[b:]
renderer = replace_once(renderer, "lengthX * lengthY * 64", "lengthX * lengthY * tab5hd::tileBytes")
renderer = replace_once(renderer, "base + index * 64", "base + index * tab5hd::tileBytes")
renderer = replace_once(renderer, "(index + ty * width + tx) * 64, 0, 64",
                        "(index + ty * width + tx) * tab5hd::tileBytes, 0, tab5hd::tileBytes")
renderer = replace_once(renderer, "    u8 tmp[8 * 8];\n\n    memset(tmp, 0, 64);",
                        "    u8 tmp[tab5hd::tileBytes]{};")
renderer = replace_once(renderer, "index + ii, tmp, 8", "index + ii, tmp, tab5hd::tile")
write("renderer.cpp", renderer)

# Tilengine's 1D-mapped sprites read each atlas tile consecutively. Customize
# the tile stride and scanline scratch space for 32x32 textures.
draw = (tilengine / "src/Draw.c").read_text()
# Use a row pointer for ordinary tilemaps. Scrolling a layer without column
# offsets needs one vertical wrap per scanline. Advance the horizontal tile
# with a bounds check instead of dividing again at each tile.
a = draw.index("static bool DrawTiledScanline(")
b = draw.index("/* draw scanline of tiled background with scaling */", a)
tiled = draw[a:b]
tiled = replace_once(tiled, "    scan.srcx = xpos & tileset->hmask;", """    int srcx = xpos & tileset->hmask;
    const int ypos = (layer->vstart + nscan) % layer->height;
    const int source_row = ypos >> tileset->vshift;
    const int pixel_row = ypos & tileset->vmask;
    Tile* row = &tilemap->tiles[source_row * tilemap->cols];""")
a_row = tiled.index("        /* column offset: update ypos */")
b_row = tiled.index("        /* get effective tile width */", a_row)
tiled = tiled[:a_row] + """        scan.srcx = srcx;
        scan.srcy = pixel_row;
        TLN_Tile tile = &row[xtile];
        if (layer->column) {
            int shifted = (ypos + layer->column[column]) % layer->height;
            if (shifted < 0) shifted += layer->height;
            tile = &tilemap->tiles[(shifted >> tileset->vshift) * tilemap->cols + xtile];
            scan.srcy = shifted & tileset->vmask;
        }

""" + tiled[b_row:]
tiled = replace_once(tiled, "        xtile = (xtile + 1) % tilemap->cols;\n        scan.srcx = 0;",
                     "        if (++xtile == tilemap->cols) xtile = 0;\n        srcx = 0;")
tiled = replace_once(tiled, "            int line = GetTilesetLine(tileset, tile_index, scan.srcy);\n            bool color_key = *(tileset->color_key + line);\n", "")
tiled = replace_once(tiled, "static bool DrawTiledScanline(int nlayer, uint32_t* dstpixel, int nscan,\n"
                     "                              int tx1, int tx2) {",
                     """static bool drawTiledSpan(int nlayer, uint32_t* dstpixel, int nscan,
                          int tx1, int tx2, ScanBlitPtr covered) {""")
tiled = """/* The menu's translucent backdrop repeats a solid tile across the viewport.
 * Recognize the actual pixels and tile entries so fades, clipping and layers
 * using the same tilemap for other purposes still render normally. */
static bool drawSolidTileSpan(const Layer* layer, const Tile* row, int first_tile,
                              int source_x, int source_y, uint32_t* dst, int width) {
    const Tile tile = row[first_tile];
    if (!tile.index || tile.flags || width <= 0)
        return false;

    const TLN_Tilemap tilemap = layer->tilemap;
    const TLN_Tileset tileset = tilemap->tilesets[tile.tileset];
    const int tile_width = tileset->width;
    const uint8_t* pixels = &GetTilesetPixel(tileset, tileset->tiles[tile.index], 0, source_y);
    const uint8_t ink = pixels[0];
    if (!ink)
        return false;
    for (int x = 1; x < tile_width; ++x)
        if (pixels[x] != ink)
            return false;

    int column = first_tile;
    for (int x = tile_width - source_x; x < width; x += tile_width) {
        if (++column == tilemap->cols)
            column = 0;
        if (row[column].value != tile.value)
            return false;
    }

    TLN_Palette palette = layer->palette;
    if (!palette)
        palette = engine->palettes[tile.palette];
    if (!palette)
        palette = tileset->palette;
    tab5BlitSolid565(dst, tab5Palette565(palette)[ink], width, layer->blend);
    return true;
}

""" + tiled
tiled = replace_once(tiled, "    /* fill whole scanline */",
                     "    if (layer->blend && !covered && !layer->column &&\n"
                     "        drawSolidTileSpan(layer, row, xtile, srcx, pixel_row, dstpixel + tx1, tx2 - tx1))\n"
                     "        return false;\n\n    /* fill whole scanline */")
tiled = replace_once(tiled, "    const Layer* layer = (const Layer*)&engine->layers[nlayer];\n",
                     """    const Layer* layer = (const Layer*)&engine->layers[nlayer];
    const ScanBlitPtr layerBlit = layer->blitters[1];
    const ScanBlitPtr tileBlit = covered ? covered : layerBlit;
""")
tiled = replace_once(tiled, "            uint32_t* dst = dstpixel;\n",
                     "            uint32_t* dst = dstpixel;\n            ScanBlitPtr blit = tileBlit;\n")
tiled = replace_once(tiled, "                dst = engine->priority;\n",
                     "                dst = engine->priority;\n                blit = layerBlit;\n")
tiled = replace_once(tiled, "            layer->blitters[1](srcpixel, palette, dst + x, width, scan.dx, 0,\n"
                     "                               layer->blend);",
                     "            blit(srcpixel, palette, dst + x, width, scan.dx, 0, layer->blend);")
tiled += """static bool DrawTiledScanline(int nlayer, uint32_t* dstpixel, int nscan,
                              int tx1, int tx2) {
    return drawTiledSpan(nlayer, dstpixel, nscan, tx1, tx2, NULL);
}

"""
draw = draw[:a] + tiled + draw[b:]
a = draw.index("/* construct a raster row from sequential 8x8 tiles")
b = draw.index("/* draw sprite scanline */", a)
draw = draw[:a] + """/* Build a scanline from the sprite atlas' consecutively stored tiles. */
#ifndef TAB5_TILE_SCALE
#define TAB5_TILE_SCALE 4
#endif
enum { sprite_tile = 8 * TAB5_TILE_SCALE, sprite_tile_bytes = sprite_tile * sprite_tile };

static void get_sprite_row_1d(const uint8_t* pixels, int y, int width, uint8_t* row) {
    const int tiles_per_row = width / sprite_tile;
    const uint8_t* tile = pixels + (y / sprite_tile * tiles_per_row) * sprite_tile_bytes
                          + (y % sprite_tile) * sprite_tile;
    for (int x = 0; x < width; x += sprite_tile, tile += sprite_tile_bytes)
        memcpy(row + x, tile, sprite_tile);
}

static inline uint8_t get_sprite_pixel_1d(const uint8_t* pixels, int x, int y, int width) {
    return pixels[(y / sprite_tile * (width / sprite_tile) + x / sprite_tile) * sprite_tile_bytes
                  + (y % sprite_tile) * sprite_tile + x % sprite_tile];
}

""" + draw[b:]
draw = draw.replace("row_buffer[64]", "row_buffer[256]")
draw = replace_once(draw,
    """            int pixel_index =
                mapping_1d
                    ? (((pixel_y >> 3) * (sprite_w >> 3) + (pixel_x >> 3)) *
                           64 +
                       (pixel_y & 7) * 8 + (pixel_x & 7))
                    : (pixel_y * sprite_pitch + pixel_x);
            uint8_t color_index = sprite_pixels[pixel_index];""",
    """            uint8_t color_index = mapping_1d
                ? get_sprite_pixel_1d(sprite_pixels, pixel_x, pixel_y, sprite_w)
                : sprite_pixels[pixel_y * sprite_pitch + pixel_x];""")
draw = '#include "rgb565.h"\n' + draw
draw = draw.replace("GetFramebufferLine(line)", "tab5VideoLine(line)")
draw = draw.replace("GetFramebufferLine(nscan)", "tab5VideoLine(nscan)")
draw = draw.replace("layer->palette->data[", "tab5Palette565(layer->palette)[")
draw = draw.replace("palette->data[", "tab5Palette565(palette)[")
draw = replace_once(draw, "const uint32_t* palette_data = palette->data;",
                    "const uint32_t* palette_data = tab5Palette565(palette);")
# Keep one sample per mosaic block. The same samples are reused over the
# block's height, including when a window cuts through a block.
draw = replace_once(draw, "/* private prototypes */", """/* private prototypes */
static bool DrawTiledScanline(int nlayer, uint32_t* dstpixel, int nscan, int tx1, int tx2);
static bool drawTiledSpan(int nlayer, uint32_t* dstpixel, int nscan, int tx1, int tx2,
                          ScanBlitPtr covered);""")
draw = replace_once(draw, "    bool build_mosaic = false;", """    bool build_mosaic = false;
    /* A 1x1 mosaic can paint tiles directly through a coverage-aware blitter. */
    const bool direct_mosaic = layer->mosaic.w == 1 && layer->mosaic.h == 1 &&
                               !window->invert && layer->draw == DrawTiledScanline;""")
draw = replace_once(draw, "    /* determine target buffer */\n    if (layer->mosaic.h != 0) {",
                     "    /* determine target buffer */\n    if (layer->mosaic.h != 0 && !direct_mosaic) {")
draw = replace_once(draw, "    if (scan != NULL) {\n        if (!window->invert) {\n",
                     """    if (scan != NULL) {
        if (direct_mosaic) {
            if (inside)
                priority |= drawTiledSpan(nlayer, scan, line, window->x1, window->x2,
                                          tab5SelectCoveredBlitter(layer->blend != NULL));
        } else if (!window->invert) {
""")
a = draw.index("    /* build mosaic to linebuffer */")
b = draw.index("    } else if (layer->mode >= MODE_TRANSFORM)", a)
draw = draw[:a] + """    if (build_mosaic) {
        const int size = layer->mosaic.w;
        if (size == 1) {
            memcpy(mosaic, engine->linebuffer, framewidth * sizeof(*mosaic));
        } else {
            uint32_t* sample = mosaic;
            for (int x = 0; x < framewidth; x += size)
                *sample++ = engine->linebuffer[x];
        }
    }

    if (layer->mosaic.h != 0 && !direct_mosaic) {
        const int size = layer->mosaic.w;
        if (!window->invert) {
            if (inside)
                tab5BlitMosaic(mosaic, scan, window->x1, window->x2, size, layer->blend);
        } else {
            if (inside) {
                tab5BlitMosaic(mosaic, scan, 0, windowwidth, size, layer->blend);
                tab5BlitMosaic(mosaic, scan, window->x2, framewidth, size, layer->blend);
            } else
                tab5BlitMosaic(mosaic, scan, 0, framewidth, size, layer->blend);
        }
""" + draw[b:]
draw = replace_once(draw, "    /* next scanline */\n    engine->dirty = false;",
                    "    tab5VideoLineReady(line);\n\n    /* next scanline */\n    engine->dirty = false;")
# Measure the worst frame's compositor work in debug builds. The hardware
# cycle counter also records stalls within each section.
draw = """#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
#include "esp_cpu.h"
uint32_t tab5RasterCycles[5];
int tab5MosaicHeight;
#define TAB5_RASTER_START() uint32_t checkpoint = esp_cpu_get_cycle_count()
#define TAB5_RASTER_END(section) do { \\
    const uint32_t now = esp_cpu_get_cycle_count(); \\
    tab5RasterCycles[section] += now - checkpoint; \\
    checkpoint = now; \\
} while (0)
#else
#define TAB5_RASTER_START() ((void)0)
#define TAB5_RASTER_END(section) ((void)0)
#endif
""" + draw
draw = replace_once(draw, "    /* determine target buffer */", """#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
    if (line == 0 && layer->mosaic.h > tab5MosaicHeight)
        tab5MosaicHeight = layer->mosaic.h;
#endif

    /* determine target buffer */""")
draw = replace_once(draw, "bool DrawScanline(void) {\n", "bool DrawScanline(void) {\n    TAB5_RASTER_START();\n")
for section, label in enumerate(("/* draw regular sprites */", "/* draw background layers with priority */",
                                 "/* draw sprites with priority */", "tab5VideoLineReady(line);", "/* next scanline */")):
    draw = replace_once(draw, "    " + label, f"    TAB5_RASTER_END({section});\n    " + label)
draw = ("#include <stdint.h>\nextern uint32_t* tab5VideoLine(int line);\n"
        "extern void tab5VideoLineReady(int line);\n" + draw)
write("tilengine_draw.c", draw)

palette = (tilengine / "src/Palette.c").read_bytes().decode("utf-8", errors="surrogateescape")
palette = replace_once(palette, '#include "Palette.h"', '#include "rgb565.h"')
palette = replace_once(palette, 'sizeof(struct Palette) + (4*entries)',
                       'sizeof(struct Palette) + 2 * sizeof(uint32_t) * entries')
palette = replace_once(palette, 'color->a = 255;\n\t\t}\n\t\tTLN_SetLastError',
                       'color->a = 255;\n\t\t}\n\t\ttab5UpdatePalette565(palette, index);\n\t\tTLN_SetLastError')
palette = replace_once(palette, 'dstptr  += sizeof(uint32_t);',
                       'tab5UpdatePalette565(dst, c);\n\t\tdstptr  += sizeof(uint32_t);')
palette = replace_once(palette, 'color_ptr += sizeof(uint32_t);',
                       'tab5UpdatePalette565(palette, c);\n\t\tcolor_ptr += sizeof(uint32_t);')
write("tilengine_palette.c", palette)


# Create regular 8x8 glyphs. Compact text uses Apotris's designed 3x5 face.
glyphs = re.findall(r"\{((?:\s*0x[0-9a-fA-F]+\s*,?){8})\}", font.read_text())
glyphs = [[int(n, 16) for n in re.findall(r"0x[0-9a-fA-F]+", row)] for row in glyphs]
assert len(glyphs) == 128
replacement = bytearray()
widths = []
for code in range(32, 149):
    rows = glyphs[code if code < 127 else ord("?")]
    columns = [x for x in range(8) if any(row & (1 << x) for row in rows)]
    start = min(columns, default=0)
    width = max(columns, default=2) - start + 1
    widths.append("{" + f"{start},{width}" + "}")
    if code == 32:
        continue
    for row in rows:
        for x in range(0, 8, 2):
            replacement.append((((row >> x) & 1) << 1) | (((row >> (x + 1)) & 1) << 5))


def asset(name, contents):
    body = "\n".join(",".join(map(str, contents[i:i+32])) + ","
                     for i in range(0, len(contents), 32))
    write(f"{name}_bin.h", f"#pragma once\n#include <stdint.h>\nextern const unsigned char {name}_bin[{len(contents)}];\n"
          f"#define {name}_bin_size {len(contents)}\n")
    return f"alignas(4) extern const unsigned char {name}_bin[] = {{\n{body}\n}};\n"


assets = []
for path in sorted((upstream / "data").glob("*.bin")):
    if path.stem == "soundbank":
        continue
    assets.append(asset(path.stem, path.read_bytes()))
assets.append(asset("tab5_dot_font", replacement))
write("assets.cpp", "".join(assets))

text = (upstream / "source/text.cpp").read_text()
text = text.replace("&font1tiles_bin[", "&tab5FontTiles()[")
text = replace_once(text, "static int allocatedTiles = 0;", """
static u16 tab5SmallGlyph(unsigned char character) {
    if (character < 32 || character >= 128) return 0;
    return font3x5[character - 32];
}

static int allocatedTiles = 0;""")
text = text.replace("font3x5[str[i] - 32]", "tab5SmallGlyph(str[i])")
text = text.replace("(textArea->endY - textArea->startY));", "(textArea->endY - textArea->startY + 1));")
text = replace_once(text, "    textArea = new TextArea(tid, startX, startY, endX, endY);",
                    "    textArea = new TextArea(tid, startX, startY, endX, endY);\n"
                    "    clearSmallText();")
text = replace_once(text, "    const bool shadow = (colorIndex == 2);",
                    "    const bool shadow = (colorIndex == 2);\n"
                    "    const int columns = textArea->endX - textArea->startX + 1;\n"
                    "    const int rows = textArea->endY - textArea->startY + 1;")
text = replace_once(text, """        const int rowSize = (textArea->endX - textArea->startX + 1);

        int counter = 0;
        for (int j = 0; j < 5; j++) {
            for (int k = 0; k < 3; k++) {
                if ((character >> (15 - counter)) & 1)
                    setTilesetPixel(2,
                                    textArea->tileId +
                                        ((y + j + drop) / 8) * rowSize +
                                        (x + w + k) / 8,
                                    (x + w + k) % 8, (y + j + drop) % 8,
                                    colorIndex + 2 * (j > 2) * shadow);

                counter++;
            }
        }""", """        for (int row = 0; row < 5; ++row) {
            const int py = y + row + drop;
            if (py < 0 || py >= rows * 8) continue;
            for (int column = 0; column < 3; ++column) {
                const int px = x + w + column;
                if (px < 0 || px >= columns * 8) continue;
                const int bit = 15 - row * 3 - column;
                if ((character >> bit) & 1)
                    setTilesetPixel(2, textArea->tileId + (py / 8) * columns + px / 8,
                                    px % 8, py % 8, colorIndex + 2 * (row > 2) * shadow);
            }
        }""")
a = text.index("const u8 fontWidths[97][2]")
b = text.index("const u16 font3x5", a)
dot_widths = "static constexpr u8 tab5DotWidths[97][2] = {" + ",".join(widths[:97]) + "};\n"
text = text[:b] + dot_widths + text[b:]
text = re.sub(r"fontWidths\[(character|str\[i\] - 32)\]", r"(tab5DotFont() ? tab5DotWidths : fontWidths)[\1]", text)
text = '#include "controller_battery.hpp"\n' + text
text = replace_once(text, "int getVariableWidth(std::string str) {", """static constexpr int batterySegmentAdvance = 7;
static constexpr u32 filledBatteryRows[]{0, 0x222222, 0x222222, 0x222222, 0x222222, 0x222222, 0x222222, 0};
static constexpr u32 emptyBatteryRows[]{0, 0x222222, 0x200002, 0x200002, 0x200002, 0x200002, 0x222222, 0};

static bool isBatterySegment(char glyph) {
    return glyph == tab5tris::filledBatterySegment || glyph == tab5tris::emptyBatterySegment;
}

int getVariableWidth(std::string str) {""")
text = replace_once(text, "        if (str[i] - 32) {", """        if (isBatterySegment(str[i])) {
            widthCount += batterySegmentAdvance;
        } else if (str[i] - 32) {""")
a = text.index("IWRAM_CODE void naprintSpriteOffset(")
sprite_text = text[a:]
sprite_text = replace_once(sprite_text, "        const int character = str[i] - 32;",
                           "        const bool segment = isBatterySegment(str[i]);\n        const int character = str[i] - 32;")
sprite_text = replace_once(sprite_text, """        TILE* src = (TILE*)&tab5FontTiles()[(character - 1) * 32];
        const int start = (tab5DotFont() ? tab5DotWidths : fontWidths)[character][0];""", """        const auto* rows = segment
            ? (str[i] == tab5tris::filledBatterySegment ? filledBatteryRows : emptyBatteryRows)
            : reinterpret_cast<const TILE*>(&tab5FontTiles()[(character - 1) * 32])->data;
        const int start = segment ? 0 : (tab5DotFont() ? tab5DotWidths : fontWidths)[character][0];""")
sprite_text = replace_once(sprite_text, "            const int row = src->data[py];",
                           "            const uint32_t row = rows[py];")
sprite_text = replace_once(sprite_text, "        cursor += (tab5DotFont() ? tab5DotWidths : fontWidths)[character][1] + fontGap;",
                           "        cursor += segment ? batterySegmentAdvance : (tab5DotFont() ? tab5DotWidths : fontWidths)[character][1] + fontGap;")
text = text[:a] + sprite_text
write("text.cpp", text)

entry = (upstream / "source/main.cpp").read_text()
entry = replace_once(entry, "int main(int argc, char* argv[]) {", "int apotrisMain() {")
entry = replace_once(entry, "new TitleScene()", "new MainMenuScene()")
entry = replace_once(entry,
    '    std::string result = place == -1 ? "         " : savefile->latestName;',
    """    // The editor uses a cursor from 0 to 7. Older saves can contain a shorter name.
    constexpr size_t nameSlots = sizeof(savefile->latestName) - 1;
    std::string result(place == -1 ? nameSlots + 1 : nameSlots, ' ');
    if (place != -1) {
        for (size_t i = 0; i < nameSlots && savefile->latestName[i] != '\\0'; ++i) {
            const unsigned char letter = savefile->latestName[i];
            if (letter >= ' ' && letter <= '~')
                result[i] = letter;
        }
    }""")
entry = replace_once(entry, "#elif defined(SWITCH) || defined(MM) || defined(PORTMASTER)",
                     "#elif defined(SWITCH) || defined(MM) || defined(PORTMASTER) || defined(TAB5)")
entry = entry.replace("loadTiles(2, 1, font1tiles_bin, font1tiles_bin_size / 32);",
                      "loadTiles(2, 1, tab5FontTiles(), font1tiles_bin_size / 32);")
write("entry.cpp", entry)

menu_screen = (upstream / "source/screenTitle.cpp").read_text()
menu_screen = replace_once(menu_screen, "#include <list>\n",
                           '#include "game_settings.hpp"\n#include "levels.hpp"\n#include <iterator>\n#include <list>\n')
menu_screen = replace_once(menu_screen, '"Stats",  "Links",', '"Stats",')
menu_screen = replace_once(menu_screen, "new DonateLinkScene(true)", "new CreditsScene()")
menu_screen = replace_once(menu_screen, "int titleFloat = 0;\nOBJ_ATTR* titleSprites[2];\n\n", "")
a = menu_screen.index("#ifndef MULTIBOOT\n\nvoid showTitleSprites()")
b = menu_screen.index("void fallingBlocks()", a)
menu_screen = menu_screen[:a] + menu_screen[b:]
a = menu_screen.index("void TitleScene::init()")
b = menu_screen.index("void ConfirmSaveScene::init()", a)
menu_screen = menu_screen[:a] + """std::function<Scene*()> MainMenuScene::previousScene() {
    return nullptr;
}

""" + menu_screen[b:]
menu_screen = replace_once(menu_screen, "bool MainMenuScene::control() {", """void MainMenuScene::refreshLevels() {
    using tab5tris::LevelSetting;
    brightnessLabel = "Brightness <" + std::to_string(tab5tris::settingLevel(LevelSetting::Brightness)) + ">";
    volumeLabel = "Volume <" + std::to_string(tab5tris::settingLevel(LevelSetting::Volume)) + ">";
    refreshText = true;
}

const std::string& MainMenuScene::optionLabel(const std::string& option) const {
    if (option == "Brightness") return brightnessLabel;
    if (option == "Volume") return volumeLabel;
    return option;
}

bool MainMenuScene::control() {
    const auto& keys = savefile->settings.menuKeys;
    if (key_hit(keys.cancel))
        return true;

    const auto& option = *std::next(optionList.begin(), selection);
    const bool brightness = option == "Brightness";
    if (brightness || option == "Volume") {
        const int direction = bool(key_hit(keys.right)) - bool(key_hit(keys.left));
        if (direction) {
            using tab5tris::LevelSetting;
            if (tab5tris::adjustSettingLevel(brightness ? LevelSetting::Brightness : LevelSetting::Volume, direction)) {
                refreshLevels();
                saveLevelsIn = 30;
                sfx(SFX_MENUMOVE);
            }
            return true;
        }
        if (key_hit(keys.confirm))
            return true;
    }""")
menu_screen = replace_once(menu_screen, "    SimpleListScene::update();\n\n    if (donationVisible)", """    SimpleListScene::update();

    if (saveLevelsIn > 0 && --saveLevelsIn == 0)
        tab5SavePreferences();

    const int delay = tab5DemoDelayFrames();
    if (keys_raw() || key_hit(KEY_FULL)) {
        demoTimer = 0;
    } else if (delay > 0 && ++demoTimer >= delay) {
        enableBot = true;
        demo = true;
        botThinkingSpeed = 6;
        botSleepDuration = 5;
        botStepMax = 1;
        startGame(BlockEngine::Options(), (int)randNext());
        changeScene([] { return new GameScene(); }, Transitions::FADE);
    }

    if (donationVisible)""")
menu_screen = replace_once(menu_screen, "void MainMenuScene::init() {", """void MainMenuScene::init() {
    refreshLevels();
    if (demo) {
        demo = false;
        enableBot = false;
    }""")
menu_screen = replace_once(menu_screen, """            savefile->settings.menuKeys = menuKeys;

            checkCustomSkins();

            if (type == 1)
                exportAllSkinFiles();

            saveSavefile();""", """            const auto activeKeys = savefile->settings.menuKeys;
            savefile->settings.menuKeys = menuKeys;
            checkCustomSkins();

            if (!tab5tris::saveGameSettings(*savefile)) {
                savefile->settings.menuKeys = activeKeys;
                aprint("Could not save", 8, 10);
                return true;
            }

            if (type == 1)
                exportAllSkinFiles();""")
menu_screen = replace_once(menu_screen, "MainMenuScene::~MainMenuScene() {", """MainMenuScene::~MainMenuScene() {
    if (saveLevelsIn > 0)
        tab5SavePreferences();""")
write("screen_menu.cpp", menu_screen)

credits = (upstream / "source/screenCredits.cpp").read_text()
credits = replace_once(credits, '    "",\n' * 4 + '    "Menu Music:",', '''    "",
    "Apotris Links",
    "apotris.com",
    "apotris.com/wiki",
    "apotris.com/donate",
    "apotris.com/discord",
    "",
    "",
    "Menu Music:",''')
write("screen_credits.cpp", credits)

list_scene = (upstream / "source/scene.cpp").read_text()
a = list_scene.index("void SimpleListScene::draw()")
b = list_scene.index("bool SimpleListScene::control()", a)
layout = list_scene[a:b]
layout = replace_once(layout, "    const int space = 1;\n\n", "")
layout = replace_once(layout, "(movingDirection) * (space + 1) * 8", "movingDirection * rowPitch")
layout = replace_once(layout, "startY + 8 * (space + 1) * i", "startY + rowPitch * i")
layout = replace_once(layout, "(elementMax + 2) * (1 + space) * 8", "(elementMax + 2) * rowPitch")
list_scene = list_scene[:a] + layout + list_scene[b:]
list_scene = replace_once(list_scene,
    "        if (refreshText)\n            wordSprites[index]->setText(option);\n\n        int len = getVariableWidth(option);",
    "        const auto& label = optionLabel(option);\n"
    "        if (refreshText)\n            wordSprites[index]->setText(label);\n\n"
    "        int len = getVariableWidth(label);")
a = list_scene.index("void OptionListScene::init()")
b = list_scene.index("bool OptionListScene::control()", a)
layout = list_scene[a:b]
layout = replace_once(layout,
    """    for (int i = 0; i < 7; i++)
        labels[i] = new WordSprite(MAX_WORD_SPRITES + i,
                                   32 + 3 * MAX_WORD_SPRITES + i * 5,
                                   512 + i * 20, true);""",
    """    const int labelCount = elementMax + 2;
    // The compact page needs more label tiles. They fit between the value
    // tiles (256–399) and the scrolling description (672 onwards).
    const int labelTiles = labelCount > 7 ? 400 : 512;
    for (int i = 0; i < labelCount; i++)
        labels[i] = new WordSprite(MAX_WORD_SPRITES + i,
                                   32 + 3 * MAX_WORD_SPRITES + i * 5,
                                   labelTiles + i * 20, true);""")
layout = replace_once(layout, "    const int space = 1;\n", "")
layout = replace_once(layout, "(movingDirection) * (space + 1) * 8", "movingDirection * rowPitch")
layout = replace_once(layout, "startY + 8 * (space + 1) * i", "startY + rowPitch * i")
layout = replace_once(layout, "(elementMax + 2) * (1 + space) * 8", "(elementMax + 2) * rowPitch")
list_scene = list_scene[:a] + layout + list_scene[b:]
a = list_scene.index("void OptionListScene::showPath()")
list_scene = list_scene[:a] + replace_once(list_scene[a:],
    """    int wordIndex = MAX_WORD_SPRITES - count - 1;

    wordSprites[wordIndex]->setText(p);""",
    """    // The compact page uses rows 0–9 and leaves the last two word
    // sprites for the Settings > Tab5 breadcrumb.
    const int wordIndex = MAX_WORD_SPRITES - count - (elementMax + 2 > 7 ? 0 : 1);

    wordSprites[wordIndex]->setText(p);""")
write("scene.cpp", list_scene)

game = (upstream / "source/game.cpp").read_text()
assert game.count("new TitleScene()") == 2
# The Tab5 renderer draws the label using the same clock as its device warnings.
game = replace_once(game, """
    if (demo) {
        const int x = (savefile->settings.aspectRatio == 0) ? 1 : 3;
        if (frameCounter % 60 < 30)
            aprint("DEMO", x, 1);
        else
            aprint("    ", x, 1);
    }
""", "")
write("game.cpp", game.replace("new TitleScene()", "new MainMenuScene()"))

saving = (upstream / "source/saving.cpp").read_text()
saving = '#include <memory>\n#include "game_settings.hpp"\n' + saving
saving = replace_once(saving, "    savefile = new Save();\n    loadSavefile();",
                      "    loadSavefile();\n    const auto legacyTag = savefile->newGame;")
saving = replace_once(saving, "        savefile = new Save();\n\n        setDefaults(savefile, 0);",
                      "        delete savefile;\n        savefile = new Save();\n\n        setDefaults(savefile, 0);")
saving = replace_once(saving, "        resetSkins(savefile);\n\n        savefile->newGame",
                      "        resetSkins(savefile);\n"
                      "        tab5tris::applyTab5GameDefaults(savefile->settings);\n\n"
                      "        savefile->newGame")
# Upstream conversion uses the active save even when given another Save.
# Make the default initializer work on a scratch save so a preset can't touch scores.
a = saving.index("void setDefaults(Save* save, int depth) {")
b = saving.index("bool compareVersion", a)
defaults = saving[a:b].replace("savefile->", "save->").replace("convertScores(savefile)", "convertScores(save)")
defaults = replace_once(defaults, "            loadPalette(i + 16, 0, palette, 3);",
                        "            if (save == savefile) loadPalette(i + 16, 0, palette, 3);")
saving = saving[:a] + defaults + """Settings upstreamGameDefaults() {
    auto scratch = std::make_unique<Save>();
    setDefaults(scratch.get(), 0);
    scratch->settings.keys = getDefaultGameKeys();
    scratch->settings.menuKeys = getDefaultMenuKeys();
    return scratch->settings;
}

""" + saving[b:]
saving = replace_once(saving, "    saveSavefile();\n}",
                      "    tab5tris::loadGameSettings(*savefile, legacyTag >= 0x4b && legacyTag <= SAVE_TAG);\n"
                      "    saveSavefile();\n}")
saving = replace_once(saving, ".rotate180 = UNBOUND,", ".rotate180 = KEY_180,")
saving = replace_once(saving, ".zone = KEY_SELECT,", ".zone = KEY_L,")
start = saving.index("MenuKeys getDefaultMenuKeys() {")
end = saving.index("\n}", start)
menu = saving[start:end]
menu = replace_once(menu, ".confirm = KEY_A,", ".confirm = KEY_A | KEY_CONFIRM,")
menu = replace_once(menu, ".cancel = KEY_B,", ".cancel = KEY_B | KEY_START,")
menu = replace_once(menu, ".reset = UNBOUND,", ".reset = KEY_RESET,")
write("saving.cpp", saving[:start] + menu + saving[end:])

game_menus = (upstream / "source/menus.cpp").read_text()
game_menus = '#include "game_settings.hpp"\n' + game_menus
old_name_input = """std::string name = nameInput(i);

for (int j = 0; j < 8; j++)
    savefile->latestName[j] = ' ';

for (int j = 0; j < name.size(); j++)
    savefile->latestName[j] = name.at(j);
"""
for spaces, expected in ((8, 1), (12, 2)):
    padding = " " * spaces
    old = "\n" + indent(old_name_input, padding)
    copy_name = '\n' + padding + 'strncpy(board.entries[i].name, name.c_str(), 9);\n'
    if game_menus.count(old) != expected or game_menus.count(copy_name) != expected:
        raise ValueError("Upstream changed high score name entry")
    game_menus = game_menus.replace(old, "\n" + padding + "enterRecordName(board.entries[i], i);\n")
    game_menus = game_menus.replace(copy_name, "")
game_menus = replace_once(game_menus, "// dir 1 is ascending, -1 is descending", """static void enterRecordName(SaveEntry& entry, int place) {
    std::memset(entry.name, 0, sizeof(entry.name));
    if (tab5SkipHighScoreName())
        return;

    const auto name = nameInput(place);
    const size_t length = std::min(name.size(), sizeof(entry.name) - 1);
    std::memcpy(entry.name, name.data(), length);
    std::memset(savefile->latestName, ' ', sizeof(savefile->latestName) - 1);
    std::memcpy(savefile->latestName, name.data(), length);
    savefile->latestName[sizeof(savefile->latestName) - 1] = 0;
}

// dir 1 is ascending, -1 is descending""")
game_menus = replace_once(game_menus, """                    if (previousSettings != nullptr)
                        *previousSettings = savefile->settings;
                    saveSavefile();
                    naprint(
                        "Graphics Saved!",""", """                    const bool saved = tab5tris::saveGameSettings(*savefile);
                    if (saved) {
                        if (previousSettings != nullptr)
                            *previousSettings = savefile->settings;
                        saveSavefile();
                    } else {
                        savefile->settings.journey = true;
                    }
                    naprint(
                        saved ? "Graphics Saved!" : "Could not save",""")
write("game_menus.cpp", game_menus)

play_options = (upstream / "source/screenPlayOptions.cpp").read_text()
play_options = replace_once(play_options, '                posprintf(buff, "%d. %.8s", i + 1, board->entries[i].name);',
                            '                if (tab5SkipHighScoreName())\n'
                            '                    posprintf(buff, "%d.", i + 1);\n'
                            '                else\n'
                            '                    posprintf(buff, "%d. %.8s", i + 1, board->entries[i].name);')
write("screen_play_options.cpp", play_options)
qr = (upstream / "source/qrcodegen.c").read_text()
write("qrcodegen.c", replace_once(qr, "void assert(bool success) {}", "#include <assert.h>"))

rumble = (upstream / "source/rumblePatterns.cpp").read_text()
rumble = replace_once(rumble,
    "#if defined(SWITCH) || defined(PORTMASTER) || defined(WEB) || defined(PC) || defined(ANDROID)",
    "#if defined(SWITCH) || defined(PORTMASTER) || defined(WEB) || defined(PC) || defined(ANDROID) || defined(TAB5)")
# Two ticks give the motors a firm hit while allowing Switch USB writes to
# stay 30 ms apart. Apply full amplitude on the first tick, then stop cleanly.
impact_strengths = {
    "PLACE": 7,
    "ZONE_RIPPLE": 5,
    "CLASSIC_CLEAR": 8,
    "SINGLE": 8,
    "DOUBLE": 8,
    "TRIPLE": 8,
    "QUAD": 8,
    "QUAD_B2B": 8,
    "PERFECT_CLEAR": 8,
    "TSPIN": 8,
    "TSPIN_B2B": 8,
    "TSPIN_MINI": 6,
    "LEVEL_UP": 7,
    "REGRET": 5,
    "COOL": 7,
    "OCTORIS": 8,
    "DODECATRIS": 8,
    "DECAHEXATRIS": 8,
    "PERFECTRIS": 8,
    "ULTIMATRIS": 8,
    "YOUWIN": 8,
    "YOULOSE": 5,
    "SECRET": 8,
}
for event, strength in impact_strengths.items():
    start = rumble.index(f"DEFINE_RUMBLE_SEQUENCE_DATA(RUMBLE_{event},")
    end = rumble.index("\n);", start) + len("\n);")
    rumble = rumble[:start] + f"DEFINE_RUMBLE_SEQUENCE_DATA(RUMBLE_{event}, RumbleSequencePart{{2, {strength}}},);" + rumble[end:]

# Track elapsed ticks locally since the game's statistics can reset frameCounter.
rumble = replace_once(rumble, "    int partEndFrame;\n", "")
rumble = replace_once(rumble, "    .partEndFrame = 0,\n", "")
rumble = replace_once(rumble, "            .partEndFrame = frameCounter + newSequenceData->data[0].frames,\n", "")
rumble = replace_once(rumble, "            s_state.partEndFrame = frameCounter + s_state.sequenceData[s_state.partIndex].frames;\n", "")
rumble = replace_once(rumble, "    if (frameCounter > s_state.partEndFrame)",
                      "    if (s_state.partTick >= static_cast<u32>(s_state.sequenceData[s_state.partIndex].frames))")
write("rumble_patterns.cpp", rumble)

controls = (upstream / "include/sceneControls.hpp").read_text()
write("sceneControls.hpp", replace_once(controls,
    "|| defined(ANDROID)\n        list.push_back(new RumbleMenuElement());",
    "|| defined(ANDROID) || defined(TAB5)\n        list.push_back(new RumbleMenuElement());"))
controls = (upstream / "source/screenControls.cpp").read_text()
write("screen_controls.cpp", replace_once(controls,
    "        RebindElement* el = (RebindElement*)*it;\n\n        el->reset();\n\n        refreshOption = true;",
    "        if (auto* binding = dynamic_cast<RebindElement*>(*it)) {\n"
    "            binding->reset();\n"
    "            refreshOption = true;\n"
    "        }"))

# Retain the upstream sound effects. Convert them to a single PCM format for
# the P4 I2S mixer, with offsets in the original SFX enum order.
audio = (upstream / "source/audio_files.cpp").read_text()
paths = re.findall(r'"(assets/[^"]+\.wav)"', audio)
assert len(paths) == 43
package = bytearray()
ranges = []
sample_rate = 22050
for name in paths:
    with wave.open(str(upstream / name)) as source:
        rate, channels = source.getframerate(), source.getnchannels()
        assert source.getsampwidth() == 2
        pcm = array.array("h")
        pcm.frombytes(source.readframes(source.getnframes()))
        if sys.byteorder != "little":
            pcm.byteswap()
    mono = [sum(pcm[i:i+channels]) // channels for i in range(0, len(pcm), channels)]
    track = array.array("h", (mono[i * rate // sample_rate] for i in range(len(mono) * sample_rate // rate)))
    if sys.byteorder != "little":
        track.byteswap()
    ranges.append(f"    {{{len(package) // 2}, {len(track)}}},")
    package.extend(track.tobytes())

# Use MPD Tab5's short click, confirm and back cues for startup controls.
boot_ranges = []
for frequency, duration_ms in ((1200, 22), (880, 45), (880, 65)):
    count = sample_rate * duration_ms // 1000
    fade = count // 8
    tone = array.array("h", (round(5900 * math.sin(math.tau * frequency * i / sample_rate) *
                                   min(i, fade, count - 1 - i) / fade) for i in range(count)))
    if sys.byteorder != "little":
        tone.byteswap()
    boot_ranges.append(f"    {{{len(package) // 2}, {count}}},")
    package.extend(tone.tobytes())
write("effects.pcm", package)
write("effects.hpp", "#pragma once\nstruct EffectRange { unsigned offset, samples; };\n"
      + f"constexpr unsigned effectSampleRate = {sample_rate};\n"
      + "constexpr EffectRange effectRanges[] = {\n" + "\n".join(ranges) + "\n};\n"
      + "constexpr EffectRange bootCueRanges[] = {\n" + "\n".join(boot_ranges) + "\n};\n")

audio_menu = (upstream / "include/sceneAudio.hpp").read_text()
write("sceneAudio.hpp", replace_once(
    audio_menu,
    "            new MusicVolumeElement(), new SFXVolumeElement(),\n"
    "            new AnnouncerElement(),   new PlaybackElement(),\n"
    "            new MoveSfxElement(),     new TrackListElement(),",
    "            new SFXVolumeElement(), new AnnouncerElement(), new MoveSfxElement(),",
))

menu = (upstream / "source/menuSystem.cpp").read_text()
menu = replace_once(menu, '#include "sceneWindow.hpp"', '#include "sceneWindow.hpp"\n#include "options.hpp"')
menu = replace_once(menu, 'str == "Video"', 'str == "Tab5"')
menu = replace_once(menu, 'new WindowOptionScene();', 'new Tab5OptionsScene();')
menu = replace_once(menu, '    } else if (str == "Saving") {',
                    '    } else if (str == "Defaults") {\n'
                    '        changeScene([] { return new SettingsDefaultsScene(); }, Transitions::FADE);\n'
                    '    } else if (str == "Saving") {')
menu = replace_once(menu, '    } else if (str == "Links") {\n'
                    '        changeScene([]() { return new LinksScene(); }, Transitions::FADE);\n', '')
a = menu.index('    } else if (str == "Website") {')
b = menu.index('    } else if (str == "Quit") {', a)
menu = menu[:a] + menu[b:]
menu = replace_once(menu, '    } else if (str == "Quit") {\n        quit();',
                    '    } else if (str == "Quit") {\n        return;')
write("menu_system.cpp", menu)

color_editor = (upstream / "include/sceneColorEditor.hpp").read_text()
write("sceneColorEditor.hpp", replace_once(color_editor, "new TitleScene()", "new MainMenuScene()"))

scene = (upstream / "include/scene.hpp").read_text()
scene = replace_once(scene, 'result.push_front("Video");',
                     'result.push_front("Tab5");\n        result.push_back("Defaults");')
a = scene.index('class LinksScene')
b = scene.index('#endif', a)
scene = scene[:a] + scene[b:]
a = scene.index('#ifndef MULTIBOOT\n\nclass QRScene')
b = scene.index('#ifdef GBA\nclass MultiplayerProtocolScene', a)
scene = scene[:a] + scene[b:]
a = scene.index("#ifndef MULTIBOOT\nclass TitleScene")
b = scene.index("class SimpleListScene", a)
scene = scene[:a] + scene[b:]
scene = replace_once(scene, "    std::list<std::string> optionList;\n\n    virtual std::string name()",
                     "    std::list<std::string> optionList;\n"
                     "    virtual const std::string& optionLabel(const std::string& option) const { return option; }"
                     "\n\n    virtual std::string name()")
scene = replace_once(scene, "class MainMenuScene : public SimpleListScene {", """class MainMenuScene : public SimpleListScene {
    int demoTimer = 0;
    int saveLevelsIn = 0;
    std::string brightnessLabel;
    std::string volumeLabel;
    void refreshLevels();""")
scene = replace_once(scene, "        std::list<std::string> result = menuOptions;",
                     "        std::list<std::string> result = menuOptions;\n"
                     "        auto afterPlay = result.begin();\n"
                     "        result.insert(++afterPlay, {\"Brightness\", \"Volume\"});")
scene = replace_once(scene, "    ~MainMenuScene();",
                     "    ~MainMenuScene();\n    const std::string& optionLabel(const std::string& option) const override;")
scene = replace_once(scene, "    const int elementMax = 4;",
                     """    const int elementMax;
    const int rowPitch;

    explicit SimpleListScene(bool compact = false)
        : elementMax(compact ? 8 : 4), rowPitch(compact ? 12 : 16) {}""")
scene = replace_once(scene, "    ~MainMenuScene();",
                     "    MainMenuScene() : SimpleListScene(true) {}\n    ~MainMenuScene();")
scene = replace_once(scene, "class SettingsScene : public SimpleListScene {\npublic:",
                     "class SettingsScene : public SimpleListScene {\npublic:\n"
                     "    SettingsScene() : SimpleListScene(true) {}")
scene = replace_once(scene, "    WordSprite* labels[7];", "    WordSprite* labels[10]{};")
scene = replace_once(scene, "    const int elementMax = 5;",
                     """    const int elementMax;
    const int rowPitch;

    explicit OptionListScene(bool compact = false)
        : elementMax(compact ? 8 : 5), rowPitch(compact ? 12 : 16) {}""")
write("scene.hpp", scene)
