# Automated testing

Use the host suite for fast feedback on every change. Run the serial audit on the physical Tab5 after renderer, audio, or driver changes. A hardware fixture can drive the remaining physical acceptance checks with repeatable inputs and independent measurements.

## Test the game and firmware logic

Install CMake, a C++17 compiler, and Python 3. From the repository root, run the following commands. The first configure fetches the same pinned Apotris, Tilengine, and font sources as the ESP-IDF build.

```sh
cmake -S tests -B build/host-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build/host-tests --parallel
ctest --test-dir build/host-tests --output-on-failure
```

| Area | Automated checks |
| --- | --- |
| Game rules | Seeded spawn and seven-bag, left press and release, DAS/ARR, both quarter-turns, hold lockout, hard drop, line clear, score, Sprint victory, timed-mode expiry, and Zone activation. |
| Offline modes | Navigate the main and Play menus into Marathon, Sprint, Dig, Ultra, Blitz, Combo, Survival, Classic, Master, Death, Zen, CPU Battle, and Training. Verify the selected ruleset advances and places pieces. |
| Menus and game lifecycle | Open the settings pages, editors, stats, and Credits, and check that all four links scroll with Credits. Exercise pause and resume, main-menu brightness and volume levels and autosave, font switching, and the inactive Quit item. |
| Game settings storage | Save and discard changes without microSD, retry an NVS write failure, reload settings, and verify that legacy migration leaves score and statistics data on the card. |
| Rendering and attract mode | Check reference RGB565 pixels for the main menu, attract mode, and Zone flashes. Verify direct menu startup, demo-off behavior, and the return from attract mode. |
| Keyboard and controller | Decode keyboard and controller reports, hats, extra buttons, battery telemetry, and malformed reports. Check Switch-compatible and XInput rumble packets and the playback and stop of an Apotris test pattern. |
| Compact text | Check the designed small glyphs in Dot Matrix mode, clipping at the text-area edges, and clearing the last row. |
| Tab5 settings | Navigate the actual options page, adjust the device settings, and verify the values and save request when leaving. Load legacy NVS values, round-trip settings, and retry a failed commit. |
| Button Test | Check keyboard and gamepad input, hold Esc and release, and tap Back in both rotations. Verify that dragging outside Back cancels the tap. |
| High scores | Save score-based, timed, graded, and Death rankings without names. Check that the scoreboard hides names while preserving scores and shows existing names when the switch is off. |
| Tablet battery | Feed the actual monitor emulated INA226 reads for absent, charging, idle, discharging, and stale ADC states. Check qualification and percentage. |

Add deterministic cases as regressions are found. Good next cases include rotation kicks and T-spins, top-out and restart, alternate mode rules, remapping, replay playback, and save migrations. A seeded input run should report its seed and the first failing tick. Keep pixel checks tied to known fixtures so an art change can be reviewed independently of a rule change.

## Audit a real Tab5 run

Capture the serial log through ESP-IDF Monitor or the Mac mini's soak logger, then run the audit. The example uses the measured ST7121 refresh rate and requires 30 minutes of gameplay samples.

```sh
python3 tests/audit_scanout.py tab5-frames.log --minimum-seconds 1800 --panel-hz 57.24
```

To audit a capture from the Mac mini, set `TAB5_LOG_HOST` to its SSH destination and stream the log to the same command.

```sh
ssh "$TAB5_LOG_HOST" 'cat ~/tab5-migration/logs/latest-tab5-soak.log' |
  python3 tests/audit_scanout.py - --minimum-seconds 28800 --panel-hz 57.24
```

The command returns a JSON report and exits with an error for missed scans, refresh changes, frame overruns, gaps within a scene, firmware resets, crashes, underruns, or too little gameplay. Normal transitions between the main menu and attract mode are accepted.

## Extend automation to the physical controls and outputs

Start with the Tab5 on the Mac mini and a programmable USB peripheral that can present a keyboard or gamepad. Replay the same press, hold, release, and simultaneous-button cases used on the host. Use a controllable USB switch for hot-plug. A test run should record the firmware revision, board and panel revision, render mode, and input tape. Keep the normal build's timing run in the matrix alongside any instrumented build.

| Fixture | Automated acceptance |
| --- | --- |
| USB peripheral and switch | Boot with and without a device, exercise both USB modes, submit reports at known intervals, and disconnect during play. Verify report rate, battery updates, and release of held controls. |
| Fixed camera and touch actuator | Verify direct startup into the main menu, Button Test, menu changes, and both rotations. Compare screen regions for layout, overlays, gameplay, and charger state. |
| Optical sensor and input trigger | Timestamp the input edge and display response on the same clock. Repeat across the panel refresh cycle to measure button-to-photon latency and check for displayed repeats. |
| Audio capture and jack actuator | Compare input-triggered sound timing, volume, and demo attenuation. Confirm speaker output stops when the jack is inserted and comes back on removal. |
| Battery simulator and microSD fixture | Exercise pack absence, stable charge and discharge current, and power transitions. Verify saves survive a reboot and recover from interrupted writes. |

The host suite and serial audit run today. USB switching, optical and touch measurement, audio routing, physical battery behavior, and microSD fault injection require fixture hardware.
