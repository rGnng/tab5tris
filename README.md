# tab5tris

An ESP32-P4 build of Apotris 4.2.0 for the M5Stack Tab5. It compiles the upstream game loop, title screen, modes and menus, and uses Tilengine with a 1280×720 panel output and selectable scene resolution. The Tab5 backend supplies USB input, frame timing, RGB565 MIPI-DSI output, and microSD saves.

The Tab5 build preserves Apotris's artwork. **Settings → Tab5** controls panel brightness, output volume, and the font. Choose Original or Dot Matrix, which is based on public-domain Font8x8. The original sound effects play through the internal speaker or the 3.5 mm jack. Inserting a plug mutes the speaker and removing it restores the speaker.

The LCD scans out at 1280×720 in every mode. The default Fast mode builds a 320×180 RGB565 scene and expands each pixel to a sharp 4×4 block. The ESP32-P4's 2D DMA repeats portrait scanlines and copies changed regions into the display buffers while the second core rasterizes the next band. Under **Tab5tris → Render resolution** in `idf.py menuconfig`, Balanced uses a 640×360 scene with 2× expansion and Native composes a 1280×720 scene with 32×32 tiles.

The power-on self-test displays DSI refresh, frame pacing, and USB status before opening the Apotris title screen. Startup measurements are also available in the USB-C serial log. Landscape defaults to 180°. Use **Tab5tris → Landscape display rotation** in `idf.py menuconfig` to change it.

Enable **Tab5tris → Show live display FPS** in `idf.py menuconfig` for an upper-right overlay with displayed game FPS and measured panel refresh.

## Controls

On a USB keyboard, use the arrow keys to navigate, Enter to select, Z to go back, and Esc to pause. Default play controls are Left and Right to move, Down to soft drop, Up or Space to hard drop, X and Z to rotate, A to rotate 180°, C to hold, and S to activate Zone in modes that support it. Use Apotris's Controls menu to change bindings.

The firmware accepts USB HID keyboard and gamepad connections while the game is running. The gamepad parser supports hats, directional buttons, axes, and face buttons. Use an 8BitDo controller's wired USB HID mode when available. Button numbering and battery reporting depend on the controller's mode and descriptor. **Settings → Tab5** shows the measured USB input-report rate and any battery level exposed by the controller.

## Build and install

Activate ESP-IDF 5.5.6, then run `idf.py build`. The first configure fetches the pinned upstream Apotris, Tilengine and font source revisions. The app image is `build/tab5tris.bin`. Install it as an app in M5Launcher. The default config targets early ESP32-P4 silicon, including the Tab5 with revision v1.3.

The Tab5 build includes the upstream offline modes. Network multiplayer, rumble, and desktop shaders require platform support beyond this build. The native save is stored as `Apotris.sav` on the microSD.

## Sources and license

- Apotris 4.2.0 by akouzoukos and contributors is licensed under AGPLv3. The source pins and Tab5 adaptations are in [upstream.cmake](main/tab5/upstream.cmake) and [prepare.py](main/tab5/prepare.py). [Upstream source and notices](https://gitea.com/akouzoukos/apotris/src/commit/c0b7d1a5ca7475a429666632807d1e471b8d144b)
- Tilengine is built from the exact submodule revision used by this Apotris release. [Tilengine source and license](https://gitea.com/Apotris/Tilengine/src/commit/114c5e794c39cc8e8a3db36eec6eb3442cdd08ed)
- Font8x8 is public domain. [Font source and attribution](https://github.com/dhepper/font8x8/tree/8e279d2d864e79128e96188a6b9526cfa3fbfef9)
- Tab5 integration source is available under [GNU AGPL v3.0](LICENSE.txt).
