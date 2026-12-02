"""Generate the Tab5 build inputs from the pinned Apotris source."""
import array
import re
import wave
import sys
from pathlib import Path

upstream, output, font = map(Path, sys.argv[1:])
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


overlays = {"Tilengine.h", "platform.hpp", "liba_pc.h", "LinkWebRTC.hpp", "sceneAudio.hpp"}
for header in (upstream / "include").iterdir():
    if header.suffix in {".h", ".hpp"} and header.name not in overlays:
        write(header.name, header.read_text(encoding="utf-8", errors="surrogateescape"))

write("platform.hpp", (upstream / "include/platform.hpp").read_text().replace(
    "#define PLATFORM_N3DS 6", '#define PLATFORM_N3DS 6\n#include "tab5_platform.hpp"'
))
write("liba_pc.h", (upstream / "include/liba_pc.h").read_text().replace(
    "#elif defined(MM)", "#elif defined(MM) || defined(TAB5)"
))
write("LinkWebRTC.hpp", (upstream / "include/LinkWebRTC.hpp").read_text().replace(
    "#ifndef SWITCH", "#if !defined(SWITCH) && !defined(TAB5)"
))
write("version.h", (upstream / "include/version.h.in").read_text().replace("@version@", "4.2.0"))

# The original PC platform drives Tilengine. Keep those drawing operations and
# use the Tab5's display, input and timing hooks in place of the SDL window.
renderer = (upstream / "source/liba_pc.cpp").read_text()
renderer = replace_once(renderer, "#if !defined(WEB) && !defined(SWITCH)",
                        "#if !defined(WEB) && !defined(SWITCH) && !defined(TAB5)")
renderer = replace_once(renderer, "framebuffer = (uint8_t*)malloc(4 * SCREEN_WIDTH * SCREEN_HEIGHT);",
                        "framebuffer = tab5RenderTarget();")
renderer = replace_once(renderer, "Tile tiles[TILEMAP_SIZE * TILEMAP_SIZE];",
                        "static Tile tiles[TILEMAP_SIZE * TILEMAP_SIZE];")
renderer = replace_once(renderer, "    onVBlank();\n\n    showFPS();\n\n    TLN_UpdateFrame(0);\n\n    updateWindow(framebuffer);",
                        "    tab5WaitTick();\n    onVBlank();\n    if (tab5BeginFrame()) {\n        TLN_UpdateFrame(0);\n        updateWindow(framebuffer);\n    }")
write("renderer.cpp", renderer)

# Create regular 8x8 glyphs and a compact 3x5 variant from the same face.
glyphs = re.findall(r"\{((?:\s*0x[0-9a-fA-F]+\s*,?){8})\}", font.read_text())
glyphs = [[int(n, 16) for n in re.findall(r"0x[0-9a-fA-F]+", row)] for row in glyphs]
assert len(glyphs) == 128
replacement = bytearray()
widths = []
small = []
for code in range(32, 149):
    rows = glyphs[code if code < 127 else ord("?")]
    columns = [x for x in range(8) if any(row & (1 << x) for row in rows)]
    start = min(columns, default=0)
    width = max(columns, default=2) - start + 1
    widths.append("{" + f"{start},{width}" + "}")
    if code == 32:
        small.append("0")
        continue
    for row in rows:
        for x in range(0, 8, 2):
            replacement.append(((row >> x) & 1) | (((row >> (x + 1)) & 1) << 4))
    occupied = [y for y, row in enumerate(rows) if row]
    pixels = 0
    for y in range(5):
        for x in range(3):
            sx = start + x * (width - 1) // 2
            sy = min(occupied, default=0) + y * (max(occupied, default=0) - min(occupied, default=0)) // 4
            pixels |= ((rows[sy] >> sx) & 1) << (15 - y * 3 - x)
    small.append(hex(pixels))


def asset(name, contents):
    body = "\n".join(",".join(map(str, contents[i:i+32])) + ","
                     for i in range(0, len(contents), 32))
    write(f"{name}_bin.h", f"#pragma once\n#include <stdint.h>\nextern const unsigned char {name}_bin[{len(contents)}];\n"
          f"#define {name}_bin_size {len(contents)}\n")
    return f"alignas(4) extern const unsigned char {name}_bin[] = {{\n{body}\n}};\n"


assets = []
for path in sorted((upstream / "data").glob("*.bin")):
    if path.stem in {"font1tiles", "font2tiles", "soundbank"}:
        continue
    assets.append(asset(path.stem, path.read_bytes()))
assets.append(asset("font1tiles", replacement))
write("font2tiles_bin.h", "#pragma once\n")  # Included by the game entry point, never read.
write("assets.cpp", "".join(assets))

text = (upstream / "source/text.cpp").read_text()
text, count = re.subn(r"const u8 fontWidths\[97\]\[2\] = \{.*?\};",
                      "const u8 fontWidths[97][2] = {" + ",".join(widths[:97]) + "};", text, flags=re.S)
assert count == 1
text, count = re.subn(r"const u16 font3x5\[96\] = \{.*?\};",
                      "const u16 font3x5[96] = {" + ",".join(small[:96]) + "};", text, flags=re.S)
assert count == 1
write("text.cpp", text)

entry = (upstream / "source/main.cpp").read_text()
entry = replace_once(entry, "int main(int argc, char* argv[]) {", "int apotrisMain() {")
entry = replace_once(entry, "#elif defined(SWITCH) || defined(MM) || defined(PORTMASTER)",
                     "#elif defined(SWITCH) || defined(MM) || defined(PORTMASTER) || defined(TAB5)")
write("entry.cpp", entry)

saving = (upstream / "source/saving.cpp").read_text()
saving = replace_once(saving, ".rotate180 = UNBOUND,", ".rotate180 = KEY_180,")
saving = replace_once(saving, ".zone = KEY_SELECT,", ".zone = KEY_L,")
start = saving.index("MenuKeys getDefaultMenuKeys() {")
end = saving.index("\n}", start)
menu = saving[start:end]
menu = replace_once(menu, ".confirm = KEY_A,", ".confirm = KEY_A | KEY_CONFIRM,")
menu = replace_once(menu, ".cancel = KEY_B,", ".cancel = KEY_B | KEY_START,")
menu = replace_once(menu, ".reset = UNBOUND,", ".reset = KEY_RESET,")
write("saving.cpp", saving[:start] + menu + saving[end:])
qr = (upstream / "source/qrcodegen.c").read_text()
write("qrcodegen.c", replace_once(qr, "void assert(bool success) {}", "#include <assert.h>"))

# Retain the upstream sound effects. Convert them to a single PCM format for
# the P4 I2S mixer, with offsets in the original SFX enum order.
audio = (upstream / "source/audio_files.cpp").read_text()
paths = re.findall(r'"(assets/[^"]+\.wav)"', audio)
assert len(paths) == 43
package = bytearray()
ranges = []
for name in paths:
    with wave.open(str(upstream / name)) as source:
        rate, channels = source.getframerate(), source.getnchannels()
        assert source.getsampwidth() == 2
        pcm = array.array("h")
        pcm.frombytes(source.readframes(source.getnframes()))
        if sys.byteorder != "little":
            pcm.byteswap()
    mono = [sum(pcm[i:i+channels]) // channels for i in range(0, len(pcm), channels)]
    track = array.array("h", (mono[i * rate // 22050] for i in range(len(mono) * 22050 // rate)))
    if sys.byteorder != "little":
        track.byteswap()
    ranges.append(f"    {{{len(package) // 2}, {len(track)}}},")
    package.extend(track.tobytes())
write("effects.pcm", package)
write("effects.hpp", "#pragma once\nstruct EffectRange { unsigned offset, samples; };\n"
      + "constexpr EffectRange effectRanges[] = {\n" + "\n".join(ranges) + "\n};\n")

audio_menu = (upstream / "include/sceneAudio.hpp").read_text()
write("sceneAudio.hpp", replace_once(
    audio_menu,
    "            new MusicVolumeElement(), new SFXVolumeElement(),\n"
    "            new AnnouncerElement(),   new PlaybackElement(),\n"
    "            new MoveSfxElement(),     new TrackListElement(),",
    "            new SFXVolumeElement(), new AnnouncerElement(), new MoveSfxElement(),",
))
