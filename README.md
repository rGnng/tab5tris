# tab5tris

An ESP32-P4 build of Apotris 4.2.0 for the M5Stack Tab5. It compiles the upstream game loop, modes and menus, and uses Tilengine with a 1280×720 panel output and selectable scene resolution. The Tab5 backend supplies USB input, frame timing, RGB565 MIPI-DSI output, and microSD saves.

## Screenshots

These 1280×720 captures use the Tab5 render paths with sample status readings and the attract-mode bot.

| Main menu | Attract-mode gameplay |
| --- | --- |
| ![Apotris main menu with dot-matrix status indicators](docs/screenshots/apotris-menu.png) | ![Attract mode with an active piece, hold slot, and next queue](docs/screenshots/attract-mode.png) |

| Power-on self-test | Soft DIP |
| --- | --- |
| ![Power-on self-test with DSI and USB diagnostics](docs/screenshots/power-on-self-test.png) | ![Soft DIP settings with demo, rotation, USB, FPS, and charging options](docs/screenshots/soft-dip.png) |

## Display performance

**57.24 Hz at 1280×720 with zero missed scans across 105,903 refresh intervals.** The Tab5 ran Apotris attract mode for 30 minutes and 50 seconds. The slowest frame took 13.62 ms against the panel's 17.47 ms frame budget.

The runs below used the same Tab5 with an ST7121 panel, default Fast rendering, and the FPS overlay enabled. Frame times measure rendering through submission, and missed scans come from the DSI framebuffer completion counter.

| Firmware | Attract mode | Missed scans | Slowest frame |
| --- | ---: | ---: | ---: |
| [Before the mosaic optimization](https://github.com/rGnng/tab5tris/commit/e3315fe) | First 65 s | 20 | 27.46 ms |
| [After the mosaic optimization](https://github.com/rGnng/tab5tris/commit/af33a2b) | First 65 s | **0** | **12.88 ms** |
| [Extended run](https://github.com/rGnng/tab5tris/commit/af33a2b) | 30 min 50 s | **0** | 13.62 ms |
| [Soft DIP and battery HUD build](https://github.com/rGnng/tab5tris/commit/97eef16) | 20 min 33 s before reset | **0** | 13.68 ms |
| Same firmware after reset | 3 min 30 s | **0** | 13.24 ms |

The LCD scans out at 1280×720 in every mode. In **Fast**, Tilengine composes a 320×180 RGB565 scene and each pixel becomes a crisp 4×4 block. The CPU expands pixels along each portrait scanline and the ESP32-P4's 2D DMA repeats the scanlines. One core rasterizes the next band while the other transfers only changed 8×8 blocks into the back buffer. MIPI DSI uses two panel-sized buffers, and the game waits for a scanout DMA completion before reusing the old front buffer.

The zone flash was the main source of missed deadlines. The Tab5 renderer now stores one sample per mosaic block, skips transparent runs, and draws the 1×1 step directly into the scanline. A 2,300-frame replay matched the original RGB565 output pixel for pixel.

To reproduce the benchmark, select **Tab5tris → Render resolution → Fast** and **Enable FPS overlay by default and profile raster stages** in `idf.py menuconfig`. Install the build, keep demo mode and **FPS Display** enabled in Soft DIP, and start the serial monitor before launching Apotris. Replace the example port with your Tab5's USB-C serial device.

```sh
idf.py -p /dev/cu.usbmodemXXXX monitor --no-reset | tee tab5-frames.log
```

Leave attract mode running for at least 30 minutes after `Presenting game` appears. The `Frame submission game` lines report game FPS, panel refresh, missed scans, and the slowest frame in each measurement window.

## Settings

Select **Brightness** or **Volume** in the main menu or in **Settings → Tab5**. Use Left or Right to change the shared level from 0 to 9. Level 0 sets the display to 1% brightness or mutes the volume. Level 9 is 100%, with roughly even steps in between. Changes save automatically.

The Tab5 build preserves Apotris's artwork. **Settings → Tab5** controls panel brightness, output volume, and the font. Choose Original or Dot Matrix, which is based on public-domain Font8x8. The original sound effects play through the internal speaker or the 3.5 mm jack. Inserting a plug mutes the speaker and removing it restores the speaker.

Under **Tab5tris → Render resolution** in `idf.py menuconfig`, Balanced uses a 640×360 scene with 2× expansion and Native composes a 1280×720 scene with 32×32 tiles.

The power-on self-test displays DSI refresh, frame pacing, and USB status before opening the Apotris main menu. Startup measurements are also available in the USB-C serial log. Quit is currently inactive.

Tap **Soft DIP**, press **X** on the keyboard, or press **Select** on the gamepad to open the startup settings. Use the arrow keys or D-pad to navigate and Enter or the gamepad's confirm button to select. **Save and Continue** saves the settings on the Tab5.

Self-test and Soft DIP buttons highlight while pressed and activate on release. Hold **−** or **+** to repeat an adjustment. The click, confirm, and back tones follow the Tab5 volume setting. [MPD Tab5 feedback cues](https://github.com/rGnng/mpdtab5/blob/cb70a7d1bbf4959a3517ad19098a34c19047c6bb/firmware/main/feedback.c)

- **Demo Mode** controls how long the main menu can sit idle before attract mode starts. The default is 10 seconds. Turn it off to keep the menu active.
- **Demo Sound** sets the attract-mode sound level from 0 to 9. Level 0 mutes the demo and is the default.
- **Screen Rotation** selects 0° or 180°. The default of 180° places the ¼-inch mounting thread at the bottom.
- **USB Mode** selects full/low-speed compatibility or high speed on the next boot.
- **FPS Display** toggles the overlay with presented game FPS and panel refresh.
- **Auto Skip Self-Test** advances automatically after the test. With it off, tap Continue or press any key or button other than X on the keyboard or Select on the gamepad.
- **Battery Charging** enables the Tab5 charger in 500 mA mode. Charging is on by default, and **Save and Continue** applies the setting.
- **Skip High Score Name** records scores without asking for a name and hides names on scoreboards. It’s off by default.
- **Button Test** displays live keyboard and gamepad inputs. Tap Back or hold Esc or Start for one second, then release to return.

The main menu shows an estimated percentage and a dot-matrix charging icon when a Tab5 battery is installed. During play the battery indicator appears at 20% or below. The estimate uses pack voltage, and the charging icon reflects measured current into the pack. [M5Stack Tab5 hardware](https://docs.m5stack.com/en/core/Tab5) · [mpdtab5 battery control and monitoring](https://github.com/rGnng/mpdtab5/blob/cb70a7d1bbf4959a3517ad19098a34c19047c6bb/firmware/README.md)

## Controls

On a USB keyboard, use the arrow keys to navigate, Enter to select, Z to go back, and Esc to pause. Default play controls are Left and Right to move, Down to soft drop, Up or Space to hard drop, X and Z to rotate, A to rotate 180°, C to hold, and S to activate Zone in modes that support it. Use Apotris's Controls menu to change bindings.

The firmware accepts hot-plugged USB HID devices and can use one keyboard and one gamepad together through a USB hub. Keep **USB Mode** on **Compatibility** when connecting full- or low-speed peripherals through a high-speed hub. The main menu shows an icon for each connected input device, and **Button Test** shows their inputs separately. [ESP32-P4 USB host and hub support](https://docs.espressif.com/projects/esp-usb/en/latest/esp32p4/usb_host.html)

The gamepad parser supports hats, directional buttons, axes, and face buttons. The 8BitDo Pro 3 also works through its included 2.4 GHz USB receiver. The firmware supports the receiver's XInput and Switch-compatible USB modes as well as standard HID gamepads. **Settings → Tab5** shows the controller report rate and battery level. When the controller reports its battery level, the main menu shows it beside the controller icon and gameplay shows an amber warning at 25% or below.

Use **Settings → Controls → Rumble** to set the strength and try **Test Rumble** on a supported XInput or Switch-compatible USB controller. Piece locks and clears use a firm two-tick pulse of about 33 ms.

## Build and install

Activate ESP-IDF 5.5.6, then run `idf.py build`. The first configure fetches the pinned upstream Apotris, Tilengine and font source revisions. The app image is `build/tab5tris.bin`. Install it as an app in M5Launcher. The default config targets early ESP32-P4 silicon, including the Tab5 with revision v1.3.

The Tab5 build includes the upstream offline modes. Network multiplayer and desktop shaders require platform support beyond this build. Settings, custom skins, and custom palettes are saved to the Tab5's internal NVS. The first boot with an existing `Apotris.sav` imports its settings if NVS has no saved game settings yet. Scores, statistics, and replays continue to use the microSD card.

## Testing

Run the host suite to exercise every offline mode, menus, gameplay rules, RGB565 rendering, HID reports, Soft DIP, and battery logic. The serial audit checks real Tab5 logs for timing failures, resets, and missed scans. [Test commands and hardware coverage](docs/testing.md)

## Sources and license

- Apotris 4.2.0 by akouzoukos and contributors is licensed under AGPLv3. The source pins and Tab5 adaptations are in [upstream.cmake](main/tab5/upstream.cmake) and [prepare.py](main/tab5/prepare.py). [Upstream source and notices](https://gitea.com/akouzoukos/apotris/src/commit/c0b7d1a5ca7475a429666632807d1e471b8d144b)
- Tilengine is built from the exact submodule revision used by this Apotris release. [Tilengine source and license](https://gitea.com/Apotris/Tilengine/src/commit/114c5e794c39cc8e8a3db36eec6eb3442cdd08ed)
- Font8x8 is public domain. [Font source and attribution](https://github.com/dhepper/font8x8/tree/8e279d2d864e79128e96188a6b9526cfa3fbfef9)
- The dot-matrix status icons are adapted from Bootstrap Icons 1.13.1 under the MIT license. [Bootstrap Icons](https://github.com/twbs/icons/tree/v1.13.1) · [MIT notice](main/tab5/bootstrap-icons.LICENSE)
- Tab5 integration source is available under [GNU AGPL v3.0](LICENSE.txt).
