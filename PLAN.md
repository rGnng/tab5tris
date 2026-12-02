# Tab5tris implementation plan

## 1. Establish the Apotris reference

Use Apotris v4.2.0 at commit `c0b7d1a5ca7475a429666632807d1e471b8d144b` as the stable reference. Upstream is C++17 and uses Meson. The native PC backend targets 60 Hz and separates SDL window and input handling from the Tilengine tile and sprite renderer. The game calls platform functions through `include/platform.hpp`. These are the seams to evaluate for a native ESP-IDF adapter. [Pinned upstream tree](https://gitea.com/akouzoukos/apotris/src/commit/c0b7d1a5ca7475a429666632807d1e471b8d144b)

- Use `source/game.cpp` for input dispatch order, pressed/held/released semantics, and diagonal filtering. Use `source/blockEngine.cpp` for delayed auto shift (DAS), auto-repeat rate (ARR), opposite-direction handling, gravity, soft and hard drop, lock timing, rotation and kicks, and initial hold and rotation. Preserve settings-dependent behavior, including chords, simultaneous inputs, and action order within a tick.
- Record PC controller scenarios using upstream's scenario tooling. Use seeded input traces with a matching starting state to compare board, active piece, hold, queue, and tick counts. Exercise two buttons in the same tick, very short taps, opposing directions, zero and instant repeat settings, and inputs during spawn, line clear, and lock delays. Check the PC backend's frame-boundary behavior before defining what a sub-tick tap should do on Tab5.
- Keep a direct adapter conditional on an offline build and timing spike. If the game code fits, use the existing behavior at its input and platform boundaries. Otherwise use the traces as behavioral acceptance tests for an original implementation. The Tab5 version will have its own font and visuals, native landscape layout, controller diagnostics, and remapping.

## 2. Bring up USB-A, the panel, and board power

Start with ESP-IDF on the ESP32-P4 and Espressif's Tab5 BSP. Pin ESP-IDF, the BSP, and managed USB dependencies after reproducing the display and USB HID examples. Use USB-C for flashing and serial logging, USB-A as host, and the removable NP-F550 pack for untethered tests. Validate USB-A VBUS and controller enumeration both on battery and during USB-C charging. Log battery voltage, current, and charging state through the board's power monitor and charging-status signal. Check M5Unified's Tab5 implementation for the board-specific reading and percentage estimate. [Tab5 BSP](https://components.espressif.com/components/espressif/m5stack_tab5) · [USB HID example](https://github.com/espressif/esp-bsp/tree/master/examples/display_usb_hid) · [M5Stack power documentation](https://docs.m5stack.com/en/arduino/m5tab5/power)

Use a standard USB HID gamepad for mapping and a wired DualSense as the first battery-capable candidate. The Linux driver documents battery and charging data in its USB input report. Confirm the specific controller firmware and report layout from real captures. Parse the gamepad interface and support the D-pad or hat, face and shoulder buttons, triggers, and Start/Select. Add remapping and analog dead zones where applicable. Clear held controls and reset report statistics on disconnect. Pause active play and make reconnect behavior deterministic. Track support by controller model, firmware, USB mode, and VID/PID. Non-HID protocols such as XInput and receivers that expose proprietary reports need their own compatibility work. [Espressif USB Host](https://docs.espressif.com/projects/esp-usb/en/latest/esp32p4/usb_host.html) · [Linux DualSense driver](https://github.com/torvalds/linux/blob/master/drivers/hid/hid-playstation.c)

| Diagnostics field | What to measure |
| --- | --- |
| Controller battery | Decode supported reports as a percent or coarse level, with charging state when exposed. Show unavailable for a generic pad or receiver without battery telemetry. Discard old values on disconnect and flag stale readings when an expected update fails. |
| Observed input reports/s | Timestamp each valid gameplay input report at USB transfer completion using a monotonic microsecond clock. Count repeated states as reports. Show a one-second rate, median and p99 inter-report gaps, and last-report age. Measure idle and active separately because some devices send only on change. |
| USB endpoint interval | Decode interrupt IN `bInterval` using the negotiated speed. Show it as the advertised polling interval. An external bus analyzer is needed to verify actual wire-level polling when transfers return no data. |
| Tab5 battery | Show the tablet battery and charging state with a separate label. Use the measured voltage and current to characterize power draw. |

[USB 2.0 specification](https://www.usb.org/document-library/usb-20-specification)

Evaluate wireless after wired acceptance. The Tab5's ESP32-C6 supports BLE. Verify HCI over ESP-Hosted on the actual board and coprocessor firmware, then test a BLE HID-over-GATT pad. Read or subscribe to Battery Service when available and timestamp HID notifications for report rate. Bluetooth Classic controllers need a compatible USB receiver or separate radio. [ESP32-C6 Bluetooth support](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c6/api-guides/bt-architecture/overview.html) · [ESP-Hosted](https://github.com/espressif/esp-hosted-mcu) · [Bluetooth Battery Service](https://www.bluetooth.com/specifications/specs/battery-service/)

## 3. Power-on self-test

Show the power-on self-test while measuring display refresh and framebuffer swaps. Include USB-A initialization status, any detected controller, and the Tab5 battery reading. Advance to the Apotris title screen after a three-second measurement window. Log the startup results over USB-C and use the debug FPS overlay and serial counters to track frame pacing during play.

- **Panel refresh.** Timestamp a DSI event verified to occur once per refresh on the selected driver and panel. Report measured refresh Hz and the longest interval.
- **Frame pacing.** Track presented game FPS and missed deadlines during play and attract mode. Keep the gamepad input-report rate independent of display timing.
- **Hardware cross-check.** Compare the DSI timing with GPIO traces and a photodiode in dedicated measurements. Use a high-speed camera to confirm visible repeats or skips.

## 4. Build the low-latency path

| Stage | Design |
| --- | --- |
| Receive | Use asynchronous interrupt IN transfers. Timestamp on completion, re-arm promptly, and publish a compact button snapshot with bounded transition bookkeeping. Keep hot state and traces in preallocated internal RAM. Keep printing, I²C battery reads, storage, and wireless work out of this path. Log input overflow and recover to the current state. |
| Simulate | Use a phase-stable 60 Hz gameplay clock to match the PC reference. Latch input at the latest safe point before the tick. Keep action order and consumed states reproducible. Use panel timing to schedule rendering and presentation once its relationship to the gameplay clock is characterized. |
| Render | Drive MIPI-DSI directly from two RGB565 scanout buffers, one displayed and one writable. Compose the game at panel-native coordinates with pre-rasterized original glyphs and tiles. Benchmark PPA fill and blending for larger regions, PPA rotation for landscape where needed, and DMA2D for unavoidable copies. PPA scaling uses bilinear filtering, so generate crisp glyphs and tiles at target sizes. Measure each offload with concurrent scanout before enabling it. |
| Present | Submit the ready buffer at the earliest verified safe refresh boundary. Use the pinned driver's framebuffer completion or refresh callbacks to control reuse, and validate actual scanout with a photodiode. Keep zero extra queued frames and avoid a full-screen staging copy in the steady-state path. |
| Isolate | Profile CPU and DMA contention. Keep rendering and timing work isolated from controller housekeeping and use an appropriate power-management lock during active play if clock changes add jitter. Use I²S DMA for audio. Prefer preloaded assets and defer flash writes until menus or pause. |

At 1280 × 720, two RGB565 scanout buffers consume about 3.52 MiB. At 60 Hz the active scanout alone reads about 111 MB/s before drawing or any copies. This makes PSRAM traffic and worst-case frame time part of every renderer benchmark. [ESP32-P4 PPA](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32p4/api-reference/peripherals/ppa.html) · [ESP32-P4 DSI](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32p4/api-reference/peripherals/lcd/dsi_lcd.html)

Measure refresh first. From the BSP's requested pixel clocks and porch totals, the nominal calculation gives about 48 Hz for ILI9881C and 57–58 Hz for ST7121/ST7123. Those are estimates from source, and effective clocks and shipped panel revisions need verification. For one displayed game frame per tick, qualify a stable 60 Hz mode within the actual panel's supported timings. If that mode is unavailable, preserve 60 Hz control logic, measure cadence mismatch, and report it as a limitation of that panel path. [Tab5 BSP display timings](https://github.com/espressif/esp-bsp/blob/master/bsp/m5stack_tab5/src/bsp_display.c)

## 5. Hardware acceptance

1. Flash the diagnostics build first. Verify the power-on self-test and the handoff to the title screen on a cold boot with and without a controller. Compare reported panel refresh and presented FPS against an optical measurement. Delay one test frame and confirm that the frame pacing check flags it. Record board and panel revision, actual refresh period, gamepad model and firmware, USB speed, idle and active report rates, charging and battery readings, and board current. Check hot-plug during play, a low battery controller, and battery-only and USB-C-powered operation.
2. Instrument USB receive, input latch, simulation, render completion, and presentation with a bounded timestamp trace and GPIO markers. Use a repeatable controller button stimulus and a photodiode on a visible test patch to measure button-to-photon at fixed scan positions. Sweep the stimulus across the refresh cycle and report p50, p95, p99, and worst case for report-to-photon and button-to-photon. LCD scanout, pixel response, and the controller's own report cadence are physical parts of that measurement.
3. Target zero missed presentation deadlines, zero unexpected repeats or skipped frame IDs, zero input overflows, and zero additional queued frames in a 30-minute stress run at a qualified refresh rate. Aim for no measurable frame phase jitter against the observed panel cadence. Report the instrument resolution, p99 phase error, and worst-case jitter even if the target is met. Every input eligible at the latch should affect the first frame it can safely reach. Test with rapid play, effects, audio, diagnostics enabled, and battery operation. Repeat with diagnostics disabled to quantify their overhead.
4. Compare frame traces against Apotris for default and custom handling. Verify battery estimates and charging transitions independently of the input rate display. Publish the hardware results and distinguish measured controller and panel limits from firmware-added delay.

## 6. License and source distribution

Keep the upstream AGPLv3 text verbatim. Retain applicable upstream copyright and license notices, credit akouzoukos and contributors, and identify changed files and dates if adapting upstream code. Preserve applicable dependency notices and track provenance and license for each bundled font, graphic, and sound. Cite the relevant upstream commit in the build and release notes. [Upstream license](https://gitea.com/akouzoukos/apotris/src/commit/c0b7d1a5ca7475a429666632807d1e471b8d144b/LICENSE.txt)

Provide matching Corresponding Source with distributed firmware under the AGPLv3 terms, including the build and flash scripts, board configuration, and required source dependencies. If a modified AGPL program supports remote interaction over a network, provide those users a prominent source offer as required by section 13. [GNU AGPLv3](https://www.gnu.org/licenses/agpl-3.0.html)
