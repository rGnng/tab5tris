// SPDX-License-Identifier: AGPL-3.0-only
#include "soft_dip.hpp"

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

struct Button {
    int x, y, width, height;

    bool tapped(const BootInput& input) const
    {
        return input.x >= x && input.x < x + width && input.y >= y && input.y < y + height;
    }

    void draw(Canvas& canvas, std::string_view label, bool focused = false, bool outlined = false) const
    {
        canvas.rect(x, y, width, height, outlined ? muted : panel);
        if (outlined) canvas.rect(x + 2, y + 2, width - 4, height - 4, black);
        if (focused) canvas.rect(x, y + height - 3, width, 3, gold);
        const int textWidth = static_cast<int>(label.size()) * 18;
        canvas.text(x + (width - textWidth) / 2, y + (height - 21) / 2, 3,
                    focused ? gold : paper, label);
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

uint32_t encode(const SoftDipSettings& settings)
{
    return uint32_t(settings.demoDelaySeconds) | (uint32_t(settings.demoSoundLevel) << 10) |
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

void drawMenu(Display& display, const SoftDipSettings& settings, int focus, bool saveFailed)
{
    display.clear(0);
    auto& canvas = display.canvas();
    canvas.text(74, 59, 4, gold, "SOFT DIP");
    canvas.rect(74, 106, 1132, 2, muted);
    char seconds[16], volume[16];
    std::snprintf(seconds, sizeof(seconds), "%d SEC", settings.demoDelaySeconds);
    std::snprintf(volume, sizeof(volume), "%d%%", settings.demoSoundLevel);
    const std::string_view values[]{
        settings.demoDelaySeconds ? seconds : "OFF", settings.demoSoundLevel ? volume : "OFF",
        settings.rotateDisplay ? "180 DEG" : "0 DEG",
        settings.usbCompatibility ? "COMPATIBILITY" : "HIGH SPEED",
        settings.showFps ? "ON" : "OFF", settings.autoAdvance ? "ON" : "OFF",
        settings.chargeEnabled ? "ON" : "OFF", settings.skipHighScoreName ? "ON" : "OFF",
    };
    static_assert(std::size(values) == std::size(labels));
    for (int row = DemoDelay; row < Test; ++row) {
        canvas.text(74, rowTop(row) + 12, 3, focus == row ? gold : paper, labels[row]);
        valueButton(row).draw(canvas, values[row], focus == row);
        if (row <= DemoSound) {
            minusButton(row).draw(canvas, "-");
            plusButton(row).draw(canvas, "+");
        }
    }
    testButton.draw(canvas, "BUTTON TEST", focus == Test);
    saveButton.draw(canvas, "SAVE AND CONTINUE", focus == Save);
    cancelButton.draw(canvas, "CANCEL", focus == Cancel);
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
        key.draw(canvas, keys[i].label, (keys[i].mask & held) != 0);
    }
}

esp_err_t buttonTest(Display& display, BootControls& controls)
{
    constexpr Button back{74, 587, 210, 60};
    uint16_t oldKeyboard = 0, oldPad = 0;
    bool hadKeyboard = false, hadPad = false, first = true;
    int64_t holdStart = 0;
    for (;;) {
        const auto now = esp_timer_get_time();
        const auto input = controls.poll(now);
        if (back.tapped(input)) return ESP_OK;
        const auto exitKeys = (input.keyboard.keys.held | input.gamepad.keys.held) & Pause;
        if (!exitKeys) holdStart = 0;
        else if (holdStart == 0) holdStart = now;
        else if (now - holdStart >= 1'000'000) return ESP_OK;
        const auto keyboard = uint16_t(input.keyboard.keys.held | input.keyboard.keys.pressed);
        const auto pad = uint16_t(input.gamepad.keys.held | input.gamepad.keys.pressed);
        if (first || oldKeyboard != keyboard || oldPad != pad ||
            hadKeyboard != input.keyboard.connected || hadPad != input.gamepad.connected) {
            first = false;
            oldKeyboard = keyboard;
            oldPad = pad;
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
            back.draw(canvas, "BACK", true);
            canvas.text(318, 611, 2, muted, "HOLD ESC / START TO GO BACK");
            const auto result = display.present();
            if (result != ESP_OK) return result;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
}

bool BootInput::confirm() const
{
    return (keyboard.keys.pressed & Play) || (gamepad.keys.pressed & (Play | RotateClockwise));
}

bool BootInput::cancel() const
{
    return (keyboard.keys.pressed | gamepad.keys.pressed) & (Pause | RotateAnticlockwise);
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
    BootInput input{readGamepad(), takeKeyboard()};
    if (!touch_ || now < nextTouchPoll_) return input;
    nextTouchPoll_ = now + 25'000;
    if (esp_lcd_touch_read_data(touch_) != ESP_OK) return input;
    esp_lcd_touch_point_data_t point{};
    uint8_t count = 0;
    if (esp_lcd_touch_get_data(touch_, &point, &count, 1) != ESP_OK) return input;
    if (count && !touched_ && point.x < screenHeight && point.y < screenWidth) {
        input.x = displayRotation == 180 ? screenWidth - 1 - point.y : point.y;
        input.y = displayRotation == 180 ? point.x : screenHeight - 1 - point.x;
    }
    touched_ = count != 0;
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
        settings.demoSoundLevel = volume;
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

void drawSoftDipButton(Canvas& canvas)
{
    softDipButton.draw(canvas, "SOFT DIP", true, true);
    canvas.text(342, 615, 2, muted, "X / SELECT / TOUCH");
}

bool wantsSoftDip(const BootInput& input)
{
    return (input.keyboard.keys.pressed & RotateClockwise) || (input.gamepad.keys.pressed & Select) ||
           softDipButton.tapped(input);
}

void drawContinueButton(Canvas& canvas)
{
    continueButton.draw(canvas, "CONTINUE", false, true);
}

bool wantsContinue(const BootInput& input)
{
    return (input.keyboard.keys.pressed & ~RotateClockwise) || (input.gamepad.keys.pressed & ~Select) ||
           continueButton.tapped(input);
}

esp_err_t openSoftDip(Display& display, BootControls& controls, SoftDipSettings& settings)
{
    SoftDipSettings draft = settings;
    int lastDelay = settings.demoDelaySeconds ? settings.demoDelaySeconds : SoftDipSettings::defaultDelaySeconds;
    int lastVolume = settings.demoSoundLevel ? settings.demoSoundLevel : 100;
    int focus = DemoDelay;
    bool saveFailed = false;
    bool redraw = true;
    int heldDirection = 0;
    int64_t repeatAt = 0;
    ESP_LOGI(tag, "Soft DIP opened");
    for (;;) {
        if (redraw) {
            drawMenu(display, draft, focus, saveFailed);
            const auto result = display.present();
            if (result != ESP_OK) return result;
            redraw = false;
        }

        const auto now = esp_timer_get_time();
        const auto input = controls.poll(now);
        const unsigned pressed = input.keyboard.keys.pressed | input.gamepad.keys.pressed;
        const unsigned held = input.keyboard.keys.held | input.gamepad.keys.held;
        const int oldFocus = focus;
        const uint32_t oldDraft = encode(draft);
        if (input.cancel() || cancelButton.tapped(input) || (focus == Cancel && input.confirm()))
            return ESP_OK;
        if (testButton.tapped(input) || (focus == Test && input.confirm())) {
            const auto result = buttonTest(display, controls);
            if (result != ESP_OK) return result;
            focus = Test;
            redraw = true;
            continue;
        }
        if (saveButton.tapped(input) || (focus == Save && input.confirm())) {
            const auto result = oldDraft == encode(settings) ? ESP_OK : saveSoftDip(oldDraft);
            if (result == ESP_OK) {
                settings = draft;
                ESP_LOGI(tag, "Saved demo %d s, demo volume %d%%, rotation %d, USB %s, FPS %s, auto skip %s, charging %s, skip high score name %s",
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
        for (int row = DemoDelay; row < Test; ++row) {
            if (valueButton(row).tapped(input) ||
                (row <= DemoSound && (minusButton(row).tapped(input) || plusButton(row).tapped(input))))
                focus = row;
        }
        const int direction = !!(held & Right) - !!(held & Left);
        int step = !!(pressed & Right) - !!(pressed & Left);
        if (focus != oldFocus || heldDirection != direction) {
            heldDirection = direction;
            repeatAt = now + 350'000;
        } else if (focus <= DemoSound && direction && now >= repeatAt) {
            step = direction;
            repeatAt = now + 75'000;
        }
        if (focus <= DemoSound) step += plusButton(focus).tapped(input) - minusButton(focus).tapped(input);
        const bool toggle = input.confirm() || (focus < Test && valueButton(focus).tapped(input));
        switch (focus) {
        case DemoDelay: adjustNumber(draft.demoDelaySeconds, lastDelay, step, SoftDipSettings::maxDelaySeconds, toggle); break;
        case DemoSound: adjustNumber(draft.demoSoundLevel, lastVolume, step, 100, toggle); break;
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
        redraw = redraw || focus != oldFocus || encode(draft) != oldDraft;
        if (!redraw) vTaskDelay(pdMS_TO_TICKS(10));
    }
}

}
