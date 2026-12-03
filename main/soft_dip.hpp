// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "bsp/touch.h"
#include "display.hpp"
#include "tab5_audio.hpp"
#include "usb_input.hpp"

namespace tab5tris {

struct SoftDipSettings {
    static constexpr int defaultDelaySeconds = 10;
    static constexpr int maxDelaySeconds = 999;

    int demoDelaySeconds = defaultDelaySeconds;
    int demoSoundLevel = 0;
    bool rotateDisplay = defaultDisplayRotation == 180;
#ifdef CONFIG_TAB5TRIS_USB_FULL_LOW_SPEED
    bool usbCompatibility = true;
#else
    bool usbCompatibility = false;
#endif
#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
    bool showFps = true;
#else
    bool showFps = false;
#endif
    bool autoAdvance = true;
    bool chargeEnabled = true;
    bool skipHighScoreName = false;
};

struct BootTouch {
    int startX = -1, startY = -1;
    int x = -1, y = -1;
    int64_t startedAt = 0;
    bool held = false;
    bool released = false;
};

struct BootInput {
    GamepadReading gamepad;
    KeyboardReading keyboard;
    BootTouch touch;
    uint16_t keyboardReleased = 0, gamepadReleased = 0;

    bool confirm() const;
    bool cancel() const;
    bool confirmHeld() const;
    bool cancelHeld() const;
};

class BootControls {
public:
    BootControls();
    ~BootControls();
    BootControls(const BootControls&) = delete;
    BootControls& operator=(const BootControls&) = delete;
    BootInput poll(int64_t now);

private:
    esp_lcd_touch_handle_t touch_ = nullptr;
    int64_t nextTouchPoll_ = 0;
    BootTouch contact_;
    uint16_t previousKeyboard_ = 0, previousGamepad_ = 0;
};

SoftDipSettings loadSoftDip();
void drawSoftDipButton(Canvas& canvas, bool pressed = false);
bool wantsSoftDip(const BootInput& input);
bool softDipPressed(const BootInput& input);
void drawContinueButton(Canvas& canvas, bool pressed = false);
bool wantsContinue(const BootInput& input);
bool continuePressed(const BootInput& input);
esp_err_t presentBootPress(Display& display, BootCue cue);
esp_err_t openSoftDip(Display& display, BootControls& controls, SoftDipSettings& settings);

}
