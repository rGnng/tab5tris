# tab5tris

Tab5tris is a low-latency block-stacking project for the M5Stack Tab5. The firmware compiles the Marathon gameplay engine from Apotris v4.2.0 by akouzoukos and contributors directly for the ESP32-P4. The Tab5 frontend uses native RGB565 MIPI-DSI framebuffers, PPA fills, USB HID and its own font.

The Japanese arcade-style power-on self-test shows DSI refresh events and framebuffer swaps, then starts the autoplay demo. The demo also shows USB HID gamepad report rate and wired DualSense battery level when available. Optical validation of display timing is future work.

Connect a USB HID keyboard to USB-A and press Enter to play. The firmware supports boot keyboard reports and report-mode arrays or key bitmaps. Use Left and Right to move, Down to soft drop, Up or X to rotate clockwise, Z to rotate counterclockwise, Space to hard drop, and C to hold. Esc pauses, R resets the game, and Enter starts a fresh game. A wired DualSense uses Options to start, the D-pad to move or drop, Cross and Square to rotate, and the shoulder buttons to hold.

USB-A defaults to full/low-speed compatibility mode. To let a device negotiate high speed, disable **Tab5tris → Run USB-A in full/low-speed compatibility mode** in `idf.py menuconfig`.

## Build the firmware

With ESP-IDF 5.5.6 installed and its environment activated, run `idf.py build` from the repository root. The default configuration targets early ESP32-P4 silicon, including the Tab5 with revision v1.3.

The landscape orientation defaults to 180°. Choose 0° or 180° under **Tab5tris → Landscape display rotation** in `idf.py menuconfig`, then rebuild.

The app image is `build/tab5tris.bin`. With M5Launcher already installed, copy that file to the Tab5 microSD and select it from **SD** in Launcher. For a standalone installation, ESP-IDF's `idf.py -p <port> flash monitor` installs the project's bootloader, partition table, and app.

- [Implementation plan and hardware acceptance tests](PLAN.md)
- [Japanese arcade-style power-on self-test screen](PLAN.md#3-japanese-arcade-style-power-on-self-test-screen)
- [Apotris upstream](https://gitea.com/akouzoukos/apotris)
- [M5Stack Tab5 hardware documentation](https://docs.m5stack.com/en/core/Tab5)

Project material is licensed under [GNU AGPL v3.0](LICENSE.txt), matching the upstream license version. See the plan for attribution, dependencies, and firmware source distribution.
