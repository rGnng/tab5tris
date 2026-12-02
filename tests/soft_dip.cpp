// SPDX-License-Identifier: AGPL-3.0-only
#undef NDEBUG
#include "soft_dip.hpp"
#include <cassert>
#include <cstdio>
#include <deque>

using namespace tab5tris;
struct Event { Keys keyboard{}, gamepad{}; int x=-1, y=-1; };
std::deque<Event> events;
Event event;
StubTouch touch{};
uint32_t stored;
int commits;
bool testerRendered;
int64_t clockUs;

int tab5tris::displayRotation = defaultDisplayRotation;
void Canvas::rect(int, int, int, int, Pixel) {}
void Display::clear(Pixel) {}
esp_err_t Display::present() { return ESP_OK; }
void vTaskDelay(int) {}

void Canvas::text(int,int,int,Pixel,std::string_view label) {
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
esp_err_t nvs_open(const char*, int, int* handle) { *handle = 1; return ESP_OK; }
esp_err_t nvs_set_u32(int, const char*, uint32_t value) { stored=value; return ESP_OK; }
esp_err_t nvs_commit(int) { ++commits; return ESP_OK; }
esp_err_t nvs_get_u32(int, const char*, uint32_t* value) { *value=stored; return commits ? ESP_OK : -1; }
void nvs_close(int) {}

void press(Key key) { events.push_back({{key,key}}); }
void tap(int x,int y) { events.push_back({{}, {}, x, y}); }
int main() {
    BootControls controls;
    Display display;
    auto settings = loadSoftDip();
    assert(settings.demoDelaySeconds == 10 && settings.autoAdvance && settings.rotateDisplay && settings.chargeEnabled);
    press(RotateClockwise);
    auto input=controls.poll(esp_timer_get_time());
    assert(wantsSoftDip(input) && !wantsContinue(input));
    events.push_back({{}, {Select,Select}});
    input=controls.poll(esp_timer_get_time());
    assert(wantsSoftDip(input) && !wantsContinue(input));
    press(Other);
    input=controls.poll(esp_timer_get_time());
    assert(!wantsSoftDip(input) && wantsContinue(input));
    tap(100,610);
    input=controls.poll(esp_timer_get_time());
    assert(wantsSoftDip(input));
    events.push_back({});

    press(Play);
    press(Down);
    press(Left);
    press(Down);
    press(Right);
    press(Down);
    press(Right);
    press(Down);
    press(Play);
    press(Down);
    press(Play);
    press(Down);
    press(Play);
    press(Down);
    press(Play);
    events.push_back({{}, {RotateClockwise,RotateClockwise}});
    for(int i=0; i<35; ++i) events.push_back({{Pause,0}});
    press(Down);
    press(Play);
    assert(openSoftDip(display, controls, settings)==ESP_OK);
    assert(events.empty() && testerRendered && commits==1);
    assert(settings.demoDelaySeconds==0 && settings.demoSoundLevel==99);
    assert(!settings.rotateDisplay && !settings.usbCompatibility && settings.showFps && !settings.autoAdvance);
    assert(!settings.chargeEnabled);
    const auto saved=loadSoftDip();
    assert(saved.demoDelaySeconds==0 && saved.demoSoundLevel==99);
    assert(!saved.rotateDisplay && !saved.usbCompatibility && saved.showFps && !saved.autoAdvance);
    assert(!saved.chargeEnabled);
    // The same settings encoded by a prior release default to charging on.
    const auto newRecord = stored;
    stored &= ~(1u << 21);
    const auto legacy = loadSoftDip();
    assert(legacy.chargeEnabled && legacy.demoDelaySeconds == 0 && legacy.showFps);
    stored = newRecord;

    displayRotation=0;
    tap(100,610);
    input=controls.poll(esp_timer_get_time());
    assert(wantsSoftDip(input));
    events.push_back({});
    tap(1100,150);
    press(Pause);
    assert(openSoftDip(display, controls, settings)==ESP_OK);
    assert(settings.demoDelaySeconds==0 && commits==1);
    tap(900, 480);
    events.push_back({});
    tap(820, 580);
    assert(openSoftDip(display, controls, settings)==ESP_OK);
    assert(settings.chargeEnabled && loadSoftDip().chargeEnabled && commits==2);
    puts("Soft DIP input, touch at both rotations, save/reload, Button Test, and cancel passed");
}
