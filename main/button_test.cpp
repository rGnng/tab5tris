// SPDX-License-Identifier: AGPL-3.0-only
#include "button_test.hpp"

#include "bsp/touch.h"
#include "display.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "tab5_audio.hpp"
#include "usb_input.hpp"

namespace tab5tris {
namespace {
constexpr auto tag = "button_test";
constexpr Pixel black = 0;
constexpr Pixel gold = rgb(251, 204, 104);
constexpr Pixel paper = rgb(236, 242, 232);
constexpr Pixel muted = rgb(105, 135, 130);
constexpr Pixel panel = rgb(20, 37, 40);

struct TestTouch {
    int startX = -1, startY = -1;
    int x = -1, y = -1;
    bool held = false;
    bool released = false;
};

struct TestInput {
    GamepadReading gamepad;
    KeyboardReading keyboard;
    TestTouch touch;
    uint16_t keyboardReleased = 0, gamepadReleased = 0;
};

class TestControls {
public:
    TestControls();
    ~TestControls();
    TestControls(const TestControls&) = delete;
    TestControls& operator=(const TestControls&) = delete;
    TestInput poll(int64_t now);

private:
    esp_lcd_touch_handle_t touch_ = nullptr;
    int64_t nextTouchPoll_ = 0;
    TestTouch contact_;
    uint16_t previousKeyboard_ = 0, previousGamepad_ = 0;
};

TestControls::TestControls()
{
    const auto result = bsp_touch_new(nullptr, &touch_);
    if (result != ESP_OK) ESP_LOGW(tag, "Touch init failed (%s)", esp_err_to_name(result));
}

TestControls::~TestControls()
{
    if (touch_) {
        const auto io = touch_->io;
        esp_lcd_touch_del(touch_);
        esp_lcd_panel_io_del(io);
    }
}

TestInput TestControls::poll(int64_t now)
{
    TestInput input{readGamepad(), takeKeyboard(), contact_};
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
        if (!contact_.held) contact_ = {x, y, x, y, true};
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

struct Button {
    int x, y, width, height;

    bool contains(int px, int py) const
    {
        return px >= x && px < x + width && py >= y && py < y + height;
    }

    bool hasTouch(const TestTouch& touch) const
    {
        return contains(touch.startX, touch.startY) && contains(touch.x, touch.y);
    }

    bool clicked(const TestInput& input) const
    {
        return input.touch.released && hasTouch(input.touch);
    }

    void draw(Canvas& canvas, std::string_view label, bool pressed) const
    {
        canvas.rect(x, y, width, height, pressed ? gold : panel);
        const int textWidth = static_cast<int>(label.size()) * 18;
        canvas.text(x + (width - textWidth) / 2, y + (height - 21) / 2 + (pressed ? 2 : 0), 3,
                    pressed ? black : paper, label);
    }
};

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

esp_err_t buttonTest(Display& display, TestControls& controls, const ButtonTestOverlay& overlay)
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
        const bool overlayChanged = overlay.update(now, input.gamepad.connected ? input.gamepad.battery : -1);
        if (first || goingBack || backPressed != backWasPressed || oldKeyboard != keyboard || oldPad != pad ||
            hadKeyboard != input.keyboard.connected || hadPad != input.gamepad.connected || overlayChanged) {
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
            back.draw(canvas, "BACK", goingBack || backPressed);
            canvas.text(318, 611, 2, muted, "HOLD ESC / START TO GO BACK");
            overlay.draw();
            if (goingBack) playBootCue(BootCue::Back);
            const auto result = display.present();
            if (goingBack || result != ESP_OK) return result;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
}

esp_err_t runButtonTest(Display& display, const ButtonTestOverlay& overlay)
{
    TestControls controls;
    return buttonTest(display, controls, overlay);
}

}
