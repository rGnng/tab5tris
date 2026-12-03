// SPDX-License-Identifier: AGPL-3.0-only
#undef NDEBUG
#include "button_test.hpp"
#include "display.hpp"
#include "tab5_audio.hpp"
#include "usb_input.hpp"
#include "bsp/touch.h"
#include <cassert>
#include <cstdio>
#include <deque>

using namespace tab5tris;
struct Event { Keys keyboard{}, gamepad{}; int x=-1, y=-1; };
std::deque<Event> events;
Event event;
StubTouch touch{};
bool testerRendered;
int clicks, backs;
int overlayPolls;
bool overlayRedrewDuringHold;
bool pressedBack;
int64_t clockUs;

int tab5tris::displayRotation = defaultDisplayRotation;
void Canvas::rect(int x, int y, int, int height, Pixel color) {
    if (x == 74 && y == 587 && height == 60 && color == rgb(251, 204, 104)) pressedBack = true;
}
void Display::clear(Pixel) {}
esp_err_t Display::present() { return ESP_OK; }
void vTaskDelay(int) {}
void tab5tris::playBootCue(BootCue cue) {
    switch (cue) {
    case BootCue::Click: ++clicks; break;
    case BootCue::Confirm: break;
    case BootCue::Back: ++backs; break;
    }
}

void Canvas::text(int, int, int, Pixel, std::string_view label) {
    if (label == "GAMEPAD / DISCONNECTED" || label == "GAMEPAD") testerRendered = true;
}
GamepadReading tab5tris::readGamepad() {
    assert(!events.empty());
    event = events.front();
    events.pop_front();
    GamepadReading gamepad{};
    gamepad.keys = event.gamepad;
    gamepad.connected = true;
    return gamepad;
}
KeyboardReading tab5tris::takeKeyboard() {
    return {0,event.keyboard,true};
}
int64_t esp_timer_get_time() { return clockUs += 30000; }
esp_err_t bsp_touch_new(const void*, esp_lcd_touch_handle_t* output) { *output=&touch; return ESP_OK; }
esp_err_t esp_lcd_touch_del(esp_lcd_touch_handle_t) { return ESP_OK; }
esp_err_t esp_lcd_panel_io_del(int) { return ESP_OK; }
esp_err_t esp_lcd_touch_read_data(esp_lcd_touch_handle_t) { return ESP_OK; }
esp_err_t esp_lcd_touch_get_data(esp_lcd_touch_handle_t, esp_lcd_touch_point_data_t* point, uint8_t* count, uint8_t) {
    *count = event.x >= 0;
    if (*count) {
        point->x = displayRotation == 180 ? event.y : screenHeight-1-event.y;
        point->y = displayRotation == 180 ? screenWidth-1-event.x : event.x;
    }
    return ESP_OK;
}

int main() {
    Display display;
    const ButtonTestOverlay overlay{
        [](int64_t, int) { return ++overlayPolls == 20; },
        [] { if (overlayPolls == 20) overlayRedrewDuringHold = true; },
    };
    events.push_back({{Left, Left}, {RotateClockwise, RotateClockwise}});
    events.push_back({});
    events.push_back({{}, {}, 100, 610});
    events.push_back({{}, {}, 500, 610});
    events.push_back({});
    for (int i = 0; i < 36; ++i) events.push_back({{Pause, 0}});
    events.push_back({});
    assert(runButtonTest(display, overlay) == ESP_OK);
    assert(events.empty() && testerRendered && pressedBack && clicks == 1 && backs == 1 && overlayRedrewDuringHold);

    for (const int rotation : {0, 180}) {
        displayRotation = rotation;
        pressedBack = false;
        events.push_back({{}, {}, 100, 610});
        events.push_back({});
        assert(runButtonTest(display, overlay) == ESP_OK);
        assert(events.empty() && pressedBack);
    }
    assert(backs == 3);
    puts("Button Test input, hold-and-release, and touch Back in both rotations passed");
}
