// SPDX-License-Identifier: AGPL-3.0-only
#include "soft_dip.hpp"
#include "setting_levels.hpp"

#include <algorithm>
#include <cstdio>
#include <string_view>

#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace tab5tris {
namespace {
constexpr auto tag = "soft_dip";
constexpr auto preferences = "apotris_tab5";
constexpr auto settingsKey = "soft_dip";
constexpr Pixel black = 0;
constexpr Pixel gold = rgb(251, 204, 104);
constexpr Pixel paper = rgb(236, 242, 232);
constexpr Pixel muted = rgb(105, 135, 130);
constexpr Pixel panel = rgb(20, 37, 40);
constexpr Pixel warning = rgb(255, 143, 95);
constexpr int64_t repeatDelayUs = 350'000;
constexpr int64_t repeatIntervalUs = 75'000;

struct Button {
    int x, y, width, height;

    bool contains(int px, int py) const
    {
        return px >= x && px < x + width && py >= y && py < y + height;
    }

    bool hasTouch(const BootTouch& touch) const
    {
        return contains(touch.startX, touch.startY) && contains(touch.x, touch.y);
    }

    bool clicked(const BootInput& input) const
    {
        return input.touch.released && hasTouch(input.touch);
    }

    void draw(Canvas& canvas, std::string_view label, bool focused = false, bool outlined = false,
              bool pressed = false) const
    {
        canvas.rect(x, y, width, height, pressed ? gold : outlined ? muted : panel);
        if (!pressed && outlined) canvas.rect(x + 2, y + 2, width - 4, height - 4, black);
        if (!pressed && focused) canvas.rect(x, y + height - 3, width, 3, gold);
        const int textWidth = static_cast<int>(label.size()) * 18;
        canvas.text(x + (width - textWidth) / 2, y + (height - 21) / 2 + (pressed ? 2 : 0), 3,
                    pressed ? black : focused ? gold : paper, label);
    }
};

constexpr Button softDipButton{74, 590, 244, 62};
constexpr Button continueButton{582, 590, 250, 62};
constexpr Button testButton{74, 552, 260, 60};
constexpr Button saveButton{620, 552, 360, 60};
constexpr Button cancelButton{996, 552, 210, 60};
enum Setting { DemoDelay, DemoSound, Rotation, UsbMode, Fps, AutoAdvance, Charging, SkipHighScoreName, Test, Save, Cancel };
constexpr std::string_view labels[]{
    "DEMO MODE", "DEMO SOUND", "SCREEN ROTATION", "USB MODE (NEXT BOOT)",
    "FPS DISPLAY", "AUTO SKIP SELF-TEST", "BATTERY CHARGING", "SKIP HIGH SCORE NAME",
};

constexpr int rowTop(int row) { return 125 + 52 * row; }
Button minusButton(int row) { return {620, rowTop(row), 90, 46}; }
Button valueButton(int row) { return {728, rowTop(row), 334, 46}; }
Button plusButton(int row) { return {1080, rowTop(row), 90, 46}; }

struct ButtonPress {
    int row = -1;
    int direction = 0;

    bool matches(int buttonRow, int buttonDirection = 0) const
    {
        return row == buttonRow && direction == buttonDirection;
    }

    bool operator!=(const ButtonPress& other) const { return !matches(other.row, other.direction); }
};

ButtonPress touchedButton(const BootTouch& touch)
{
    if (testButton.hasTouch(touch)) return {Test};
    if (saveButton.hasTouch(touch)) return {Save};
    if (cancelButton.hasTouch(touch)) return {Cancel};
    for (int row = DemoDelay; row < Test; ++row) {
        if (valueButton(row).hasTouch(touch)) return {row};
        if (row > DemoSound) continue;
        if (minusButton(row).hasTouch(touch)) return {row, -1};
        if (plusButton(row).hasTouch(touch)) return {row, 1};
    }
    return {};
}

uint32_t encode(const SoftDipSettings& settings)
{
    // Store the volume as 0–100 so the packed NVS record stays compatible.
    return uint32_t(settings.demoDelaySeconds) | (uint32_t(percentForLevel(settings.demoSoundLevel)) << 10) |
           (uint32_t(settings.rotateDisplay) << 17) | (uint32_t(settings.usbCompatibility) << 18) |
           (uint32_t(settings.showFps) << 19) | (uint32_t(settings.autoAdvance) << 20) |
           (uint32_t(!settings.chargeEnabled) << 21) | (uint32_t(settings.skipHighScoreName) << 22);
}

esp_err_t saveSoftDip(uint32_t packed)
{
    nvs_handle_t handle;
    auto result = nvs_open(preferences, NVS_READWRITE, &handle);
    if (result != ESP_OK) return result;
    result = nvs_set_u32(handle, settingsKey, packed);
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}

void drawMenu(Display& display, const SoftDipSettings& settings, int focus, bool saveFailed, ButtonPress pressed)
{
    display.clear(0);
    auto& canvas = display.canvas();
    canvas.text(74, 59, 4, gold, "SOFT DIP");
    canvas.rect(74, 106, 1132, 2, muted);
    char seconds[16], level[16];
    std::snprintf(seconds, sizeof(seconds), "%d SEC", settings.demoDelaySeconds);
    std::snprintf(level, sizeof(level), "%d", settings.demoSoundLevel);
    const std::string_view values[]{
        settings.demoDelaySeconds ? seconds : "OFF", level,
        settings.rotateDisplay ? "180 DEG" : "0 DEG",
        settings.usbCompatibility ? "COMPATIBILITY" : "HIGH SPEED",
        settings.showFps ? "ON" : "OFF", settings.autoAdvance ? "ON" : "OFF",
        settings.chargeEnabled ? "ON" : "OFF", settings.skipHighScoreName ? "ON" : "OFF",
    };
    static_assert(std::size(values) == std::size(labels));
    for (int row = DemoDelay; row < Test; ++row) {
        canvas.text(74, rowTop(row) + 12, 3, focus == row ? gold : paper, labels[row]);
        valueButton(row).draw(canvas, values[row], focus == row, false, pressed.matches(row));
        if (row <= DemoSound) {
            minusButton(row).draw(canvas, "-", false, false, pressed.matches(row, -1));
            plusButton(row).draw(canvas, "+", false, false, pressed.matches(row, 1));
        }
    }
    testButton.draw(canvas, "BUTTON TEST", focus == Test, false, pressed.matches(Test));
    saveButton.draw(canvas, "SAVE AND CONTINUE", focus == Save, false, pressed.matches(Save));
    cancelButton.draw(canvas, "CANCEL", focus == Cancel, false, pressed.matches(Cancel));
    if (saveFailed) canvas.text(350, 573, 2, warning, "COULD NOT SAVE");
    canvas.text(74, 650, 2, muted, "ARROWS / D-PAD TO ADJUST   ENTER / A TO SELECT");
}

void adjustNumber(int& value, int& lastNonzero, int step, int maximum, bool toggle)
{
    value = toggle ? (value ? 0 : lastNonzero) : std::clamp(value + step, 0, maximum);
    if (value) lastNonzero = value;
}

struct TestKey {
    uint16_t mask;
    std::string_view label;
};

constexpr TestKey keyboardTestKeys[]{
    {Left, "LEFT"}, {Right, "RIGHT"}, {Up, "UP"}, {Down, "DOWN"}, {Play, "ENTER"},
    {RotateClockwise, "X"}, {RotateAnticlockwise, "Z"}, {Drop, "SPACE"}, {Hold, "C"}, {Pause, "ESC"},
    {Reset, "R"}, {Rotate180, "A"}, {Zone, "S"}, {Select, "TAB"}, {Other, "OTHER"},
};
constexpr TestKey gamepadTestKeys[]{
    {Left, "LEFT"}, {Right, "RIGHT"}, {Up, "UP"}, {Down, "DOWN"}, {RotateClockwise, "A"},
    {RotateAnticlockwise, "B"}, {Play, "X"}, {Rotate180, "Y"}, {Zone, "L"}, {Hold, "R"},
    {Select, "SELECT"}, {Pause, "START"}, {Other, "OTHER"},
};

template<size_t Count>
void drawTestKeys(Canvas& canvas, int top, uint16_t held, const TestKey (&keys)[Count])
{
    for (size_t i = 0; i < Count; ++i) {
        const Button key{74 + 142 * int(i % 8), top + 55 * int(i / 8), 130, 45};
        key.draw(canvas, keys[i].label, false, false, (keys[i].mask & held) != 0);
    }
}

esp_err_t buttonTest(Display& display, BootControls& controls)
{
    constexpr Button back{74, 587, 210, 60};
    uint16_t oldKeyboard = 0, oldPad = 0;
    bool hadKeyboard = false, hadPad = false, first = true, backWasPressed = false;
    int64_t holdStart = 0;
    for (;;) {
        const auto now = esp_timer_get_time();
        const auto input = controls.poll(now);
        const auto exitKeys = (input.keyboard.keys.held | input.gamepad.keys.held) & Pause;
        if (exitKeys && holdStart == 0) holdStart = now;
        const bool heldToExit = holdStart && now - holdStart >= 1'000'000;
        if (!exitKeys) holdStart = 0;
        const bool backPressed = (exitKeys && heldToExit) || (input.touch.held && back.hasTouch(input.touch));
        const bool goingBack = back.clicked(input) ||
                               (heldToExit && ((input.keyboardReleased | input.gamepadReleased) & Pause));
        if (!goingBack && (input.keyboard.keys.pressed || input.gamepad.keys.pressed))
            playBootCue(BootCue::Click);
        const auto keyboard = uint16_t(input.keyboard.keys.held | input.keyboard.keys.pressed);
        const auto pad = uint16_t(input.gamepad.keys.held | input.gamepad.keys.pressed);
        if (first || goingBack || backPressed != backWasPressed || oldKeyboard != keyboard || oldPad != pad ||
            hadKeyboard != input.keyboard.connected || hadPad != input.gamepad.connected) {
            first = false;
            oldKeyboard = keyboard;
            oldPad = pad;
            backWasPressed = backPressed;
            hadKeyboard = input.keyboard.connected;
            hadPad = input.gamepad.connected;
            display.clear(0);
            auto& canvas = display.canvas();
            canvas.text(74, 59, 4, gold, "BUTTON TEST");
            canvas.rect(74, 106, 1132, 2, muted);
            canvas.text(74, 137, 3, paper, hadKeyboard ? "KEYBOARD" : "KEYBOARD / DISCONNECTED");
            drawTestKeys(canvas, 173, keyboard, keyboardTestKeys);
            canvas.text(74, 321, 3, paper, hadPad ? "GAMEPAD" : "GAMEPAD / DISCONNECTED");
            drawTestKeys(canvas, 357, pad, gamepadTestKeys);
            back.draw(canvas, "BACK", true, false, goingBack || backPressed);
            canvas.text(318, 611, 2, muted, "HOLD ESC / START TO GO BACK");
            if (goingBack) return presentBootPress(display, BootCue::Back);
            const auto result = display.present();
            if (result != ESP_OK) return result;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
}

bool BootInput::confirm() const
{
    return (keyboardReleased & Play) || (gamepadReleased & (Play | RotateClockwise));
}

bool BootInput::cancel() const
{
    return (keyboardReleased | gamepadReleased) & (Pause | RotateAnticlockwise);
}

bool BootInput::confirmHeld() const
{
    return (keyboard.keys.held & Play) || (gamepad.keys.held & (Play | RotateClockwise));
}

bool BootInput::cancelHeld() const
{
    return (keyboard.keys.held | gamepad.keys.held) & (Pause | RotateAnticlockwise);
}

BootControls::BootControls()
{
    const auto result = bsp_touch_new(nullptr, &touch_);
    if (result != ESP_OK) ESP_LOGW(tag, "Touch init failed (%s)", esp_err_to_name(result));
}

BootControls::~BootControls()
{
    if (touch_) {
        const auto io = touch_->io;
        esp_lcd_touch_del(touch_);
        esp_lcd_panel_io_del(io);
    }
}

BootInput BootControls::poll(int64_t now)
{
    BootInput input{readGamepad(), takeKeyboard(), contact_};
    const auto released = [](const auto& device, uint16_t& previous) {
        const uint16_t held = device.connected ? device.keys.held : 0;
        const uint16_t up = device.connected ? (previous | device.keys.pressed) & ~held : 0;
        previous = held;
        return up;
    };
    input.keyboardReleased = released(input.keyboard, previousKeyboard_);
    input.gamepadReleased = released(input.gamepad, previousGamepad_);
    if (!touch_ || now < nextTouchPoll_) return input;
    nextTouchPoll_ = now + 25'000;
    if (esp_lcd_touch_read_data(touch_) != ESP_OK) return input;
    esp_lcd_touch_point_data_t point{};
    uint8_t count = 0;
    if (esp_lcd_touch_get_data(touch_, &point, &count, 1) != ESP_OK) return input;
    if (count) {
        const bool valid = point.x < screenHeight && point.y < screenWidth;
        const int x = !valid ? -1 : displayRotation == 180 ? screenWidth - 1 - point.y : point.y;
        const int y = !valid ? -1 : displayRotation == 180 ? point.x : screenHeight - 1 - point.x;
        if (!contact_.held) contact_ = {x, y, x, y, now, true};
        contact_.x = x;
        contact_.y = y;
        input.touch = contact_;
    } else if (contact_.held) {
        input.touch.held = false;
        input.touch.released = true;
        contact_ = {};
    }
    return input;
}

SoftDipSettings loadSoftDip()
{
    SoftDipSettings settings;
    if (nvs_flash_init() != ESP_OK) return settings;
    nvs_handle_t handle;
    if (nvs_open(preferences, NVS_READONLY, &handle) != ESP_OK) return settings;
    uint32_t packed = 0;
    const auto err = nvs_get_u32(handle, settingsKey, &packed);
    nvs_close(handle);
    const int seconds = packed & 1023;
    const int volume = (packed >> 10) & 127;
    if (err == ESP_OK && !(packed >> 23) && seconds <= SoftDipSettings::maxDelaySeconds && volume <= 100) {
        settings.demoDelaySeconds = seconds;
        settings.demoSoundLevel = levelForPercent(volume);
        settings.rotateDisplay = packed & (1u << 17);
        settings.usbCompatibility = packed & (1u << 18);
        settings.showFps = packed & (1u << 19);
        settings.autoAdvance = packed & (1u << 20);
        // Older records have this bit clear and use the enabled default.
        settings.chargeEnabled = !(packed & (1u << 21));
        settings.skipHighScoreName = packed & (1u << 22);
    }
    return settings;
}

esp_err_t presentBootPress(Display& display, BootCue cue)
{
    playBootCue(cue);
    return display.present();
}

void drawSoftDipButton(Canvas& canvas, bool pressed)
{
    softDipButton.draw(canvas, "SOFT DIP", true, true, pressed);
    canvas.text(342, 615, 2, muted, "X / SELECT / TOUCH");
}

bool wantsSoftDip(const BootInput& input)
{
    return (input.keyboardReleased & RotateClockwise) || (input.gamepadReleased & Select) ||
           softDipButton.clicked(input);
}

bool softDipPressed(const BootInput& input)
{
    return (input.keyboard.keys.held & RotateClockwise) || (input.gamepad.keys.held & Select) ||
           (input.touch.held && softDipButton.hasTouch(input.touch));
}

void drawContinueButton(Canvas& canvas, bool pressed)
{
    continueButton.draw(canvas, "CONTINUE", false, true, pressed);
}

bool wantsContinue(const BootInput& input)
{
    return (input.keyboardReleased & ~RotateClockwise) || (input.gamepadReleased & ~Select) ||
           continueButton.clicked(input);
}

bool continuePressed(const BootInput& input)
{
    return (input.keyboard.keys.held & ~RotateClockwise) || (input.gamepad.keys.held & ~Select) ||
           (input.touch.held && continueButton.hasTouch(input.touch));
}

esp_err_t openSoftDip(Display& display, BootControls& controls, SoftDipSettings& settings)
{
    SoftDipSettings draft = settings;
    int lastDelay = settings.demoDelaySeconds ? settings.demoDelaySeconds : SoftDipSettings::defaultDelaySeconds;
    int lastVolume = settings.demoSoundLevel ? settings.demoSoundLevel : maximumSettingLevel;
    int focus = DemoDelay;
    bool saveFailed = false;
    bool redraw = true;
    int heldDirection = 0;
    int64_t repeatAt = 0;
    int64_t touchStartedAt = 0;
    int64_t touchRepeatAt = 0;
    bool touchRepeated = false;
    ButtonPress buttonPress;
    ButtonPress displayedPress;
    int64_t pressedUntil = 0;
    const auto showAction = [&](Setting action, BootCue cue) {
        drawMenu(display, draft, action, saveFailed, {action});
        return presentBootPress(display, cue);
    };
    ESP_LOGI(tag, "Soft DIP opened");
    for (;;) {
        const auto now = esp_timer_get_time();
        const auto input = controls.poll(now);
        const auto touched = touchedButton(input.touch);
        if (buttonPress.row >= 0 && now >= pressedUntil) {
            buttonPress = {};
        }
        ButtonPress visiblePress = buttonPress;
        if (input.touch.held) visiblePress = touched;
        else if (input.cancelHeld()) visiblePress = {Cancel};
        else if (input.confirmHeld()) visiblePress = {focus};
        redraw = redraw || visiblePress != displayedPress;
        if (redraw) {
            drawMenu(display, draft, focus, saveFailed, visiblePress);
            const auto result = display.present();
            if (result != ESP_OK) return result;
            displayedPress = visiblePress;
            redraw = false;
        }

        const unsigned pressed = input.keyboard.keys.pressed | input.gamepad.keys.pressed;
        const unsigned held = input.keyboard.keys.held | input.gamepad.keys.held;
        const int oldFocus = focus;
        const uint32_t oldDraft = encode(draft);
        if (input.cancel() || cancelButton.clicked(input) || (focus == Cancel && input.confirm()))
            return showAction(Cancel, BootCue::Back);
        if (testButton.clicked(input) || (focus == Test && input.confirm())) {
            auto result = showAction(Test, BootCue::Confirm);
            if (result != ESP_OK) return result;
            result = buttonTest(display, controls);
            if (result != ESP_OK) return result;
            focus = Test;
            redraw = true;
            continue;
        }
        if (saveButton.clicked(input) || (focus == Save && input.confirm())) {
            const auto shown = showAction(Save, BootCue::Confirm);
            if (shown != ESP_OK) return shown;
            const auto result = oldDraft == encode(settings) ? ESP_OK : saveSoftDip(oldDraft);
            if (result == ESP_OK) {
                settings = draft;
                ESP_LOGI(tag, "Saved demo %d s, demo sound level %d, rotation %d, USB %s, FPS %s, "
                         "auto skip %s, charging %s, skip high score name %s",
                         settings.demoDelaySeconds, settings.demoSoundLevel, settings.rotateDisplay ? 180 : 0,
                         settings.usbCompatibility ? "compatibility" : "high speed",
                         settings.showFps ? "on" : "off", settings.autoAdvance ? "on" : "off",
                         settings.chargeEnabled ? "on" : "off", settings.skipHighScoreName ? "on" : "off");
                return ESP_OK;
            }
            ESP_LOGW(tag, "Save failed (%s)", esp_err_to_name(result));
            saveFailed = redraw = true;
        }

        focus = std::clamp(focus + !!(pressed & Down) - !!(pressed & Up), int{DemoDelay}, int{Cancel});
        if (input.touch.held && input.touch.startedAt != touchStartedAt) {
            touchStartedAt = input.touch.startedAt;
            touchRepeatAt = touchStartedAt + repeatDelayUs;
            touchRepeated = false;
        }
        const bool adjustHeld = input.touch.held && touched.direction && now >= touchRepeatAt;
        const bool touchedSetting = input.touch.released && touched.row >= DemoDelay && touched.row < Test;
        if (adjustHeld || touchedSetting) focus = touched.row;

        const int direction = !!(held & Right) - !!(held & Left);
        int step = !!(pressed & Right) - !!(pressed & Left);
        if (focus != oldFocus || heldDirection != direction) {
            heldDirection = direction;
            repeatAt = now + repeatDelayUs;
        } else if (focus <= DemoSound && direction && now >= repeatAt) {
            step = direction;
            repeatAt = now + repeatIntervalUs;
        }
        if (adjustHeld) {
            step += touched.direction;
            touchRepeatAt = now + repeatIntervalUs;
            touchRepeated = true;
        } else if (touchedSetting && !touchRepeated) {
            step += touched.direction;
        }
        const bool toggle = input.confirm() || (touchedSetting && !touched.direction);
        switch (focus) {
        case DemoDelay: adjustNumber(draft.demoDelaySeconds, lastDelay, step, SoftDipSettings::maxDelaySeconds, toggle); break;
        case DemoSound: adjustNumber(draft.demoSoundLevel, lastVolume, step, maximumSettingLevel, toggle); break;
        case Rotation: if (step || toggle) draft.rotateDisplay = !draft.rotateDisplay; break;
        case UsbMode: if (step || toggle) draft.usbCompatibility = !draft.usbCompatibility; break;
        case Fps: if (step || toggle) draft.showFps = !draft.showFps; break;
        case AutoAdvance: if (step || toggle) draft.autoAdvance = !draft.autoAdvance; break;
        case Charging: if (step || toggle) draft.chargeEnabled = !draft.chargeEnabled; break;
        case SkipHighScoreName: if (step || toggle) draft.skipHighScoreName = !draft.skipHighScoreName; break;
        case Test: if (step > 0) focus = Save; break;
        case Save: if (step) focus += step; break;
        case Cancel: if (step < 0) focus = Save; break;
        }
        if (focus < Test && (step || toggle)) {
            buttonPress = {focus, focus <= DemoSound && !toggle ? (step > 0 ? 1 : -1) : 0};
            pressedUntil = now + 100'000;
            playBootCue(toggle ? BootCue::Confirm : BootCue::Click);
            redraw = true;
        } else if (focus != oldFocus) {
            playBootCue(BootCue::Click);
        }
        redraw = redraw || focus != oldFocus || encode(draft) != oldDraft;
        if (!redraw) vTaskDelay(pdMS_TO_TICKS(10));
    }
}

}
