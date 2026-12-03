// SPDX-License-Identifier: AGPL-3.0-only
#undef NDEBUG
#include "soft_dip.hpp"
#include <cassert>
#include <cstdio>
#include <deque>
#include <string>

using namespace tab5tris;
struct Event { Keys keyboard{}, gamepad{}; int x=-1, y=-1; };
std::deque<Event> events;
Event event;
StubTouch touch{};
uint32_t stored;
int commits;
bool testerRendered;
std::string demoSoundText;
int clicks, confirms, backs;
bool pressedSoftDip, pressedContinue, pressedAdjustment;
int64_t clockUs;

int tab5tris::displayRotation = defaultDisplayRotation;
void Canvas::rect(int x, int y, int, int height, Pixel color) {
    if (height < 45 || color != rgb(251, 204, 104)) return;
    if (x == 74 && y == 590) pressedSoftDip = true;
    if (x == 582 && y == 590) pressedContinue = true;
    if ((x == 620 || x == 1080) && y == 177) pressedAdjustment = true;
}
void Display::clear(Pixel) {}
esp_err_t Display::present() { return ESP_OK; }
void vTaskDelay(int) {}
void tab5tris::playBootCue(BootCue cue) {
    switch (cue) {
    case BootCue::Click: ++clicks; break;
    case BootCue::Confirm: ++confirms; break;
    case BootCue::Back: ++backs; break;
    }
}

void Canvas::text(int x, int y, int, Pixel, std::string_view label) {
    if (label == "GAMEPAD / DISCONNECTED" || label == "GAMEPAD") testerRendered = true;
    if (x >= 728 && x < 1062 && y == 189) demoSoundText = label;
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

void press(Key key) { events.push_back({{key,key}}); events.push_back({}); }
void touchAt(int x,int y) { events.push_back({{}, {}, x, y}); }
void tap(int x,int y) { touchAt(x, y); events.push_back({}); }
int main() {
    BootControls controls;
    Display display;
    auto settings = loadSoftDip();
    assert(settings.demoDelaySeconds == 10 && settings.autoAdvance && settings.rotateDisplay && settings.chargeEnabled);
    assert(!settings.skipHighScoreName && settings.demoSoundLevel == 0);
    drawSoftDipButton(display.canvas(), true);
    drawContinueButton(display.canvas(), true);
    assert(pressedSoftDip && pressedContinue && presentBootPress(display, BootCue::Confirm) == ESP_OK);
    press(RotateClockwise);
    auto input=controls.poll(esp_timer_get_time());
    assert(softDipPressed(input) && !wantsSoftDip(input));
    input=controls.poll(esp_timer_get_time());
    assert(wantsSoftDip(input) && !wantsContinue(input));
    events.push_back({{}, {Select,Select}});
    events.push_back({});
    input=controls.poll(esp_timer_get_time());
    assert(softDipPressed(input) && !wantsSoftDip(input));
    input=controls.poll(esp_timer_get_time());
    assert(wantsSoftDip(input) && !wantsContinue(input));
    press(Other);
    input=controls.poll(esp_timer_get_time());
    assert(continuePressed(input) && !wantsContinue(input));
    input=controls.poll(esp_timer_get_time());
    assert(!wantsSoftDip(input) && wantsContinue(input));
    tap(100,610);
    input=controls.poll(esp_timer_get_time());
    assert(softDipPressed(input) && !wantsSoftDip(input));
    input=controls.poll(esp_timer_get_time());
    assert(wantsSoftDip(input));
    events.push_back({});

    press(Play);
    press(Down);
    press(Right);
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
    press(Down);
    press(Play);
    events.push_back({{}, {RotateClockwise,RotateClockwise}});
    for(int i=0; i<35; ++i) events.push_back({{Pause,0}});
    events.push_back({});
    press(Down);
    press(Play);
    assert(openSoftDip(display, controls, settings)==ESP_OK);
    assert(events.empty() && testerRendered && commits==1);
    assert(settings.demoDelaySeconds==0 && settings.demoSoundLevel==1);
    assert(((stored >> 10) & 127) == 11);
    assert(!settings.rotateDisplay && !settings.usbCompatibility && settings.showFps && !settings.autoAdvance);
    assert(!settings.chargeEnabled && settings.skipHighScoreName);
    const auto saved=loadSoftDip();
    assert(saved.demoDelaySeconds==0 && saved.demoSoundLevel==1);
    assert(!saved.rotateDisplay && !saved.usbCompatibility && saved.showFps && !saved.autoAdvance);
    assert(!saved.chargeEnabled && saved.skipHighScoreName);
    // Older records have neither the charging opt-out nor the anonymous score bit.
    const auto newRecord = stored;
    stored = (stored & ~((1u << 21) | (1u << 22) | (127u << 10))) | (20u << 10);
    const auto legacy = loadSoftDip();
    assert(legacy.chargeEnabled && !legacy.skipHighScoreName && legacy.demoDelaySeconds == 0 && legacy.showFps);
    assert(legacy.demoSoundLevel == 2);
    stored = newRecord;

    displayRotation=0;
    tap(100,610);
    input=controls.poll(esp_timer_get_time());
    assert(softDipPressed(input) && !wantsSoftDip(input));
    input=controls.poll(esp_timer_get_time());
    assert(wantsSoftDip(input));
    events.push_back({});
    tap(1100,150);
    press(Pause);
    assert(openSoftDip(display, controls, settings)==ESP_OK);
    assert(settings.demoDelaySeconds==0 && commits==1);
    tap(900, 455);
    events.push_back({});
    tap(900, 510);
    events.push_back({});
    tap(820, 580);
    assert(openSoftDip(display, controls, settings)==ESP_OK);
    assert(settings.chargeEnabled && loadSoftDip().chargeEnabled && commits==2);
    assert(!settings.skipHighScoreName && !loadSoftDip().skipHighScoreName);

    press(Down);
    for (int step = 0; step < 10; ++step) press(Right);
    tap(820, 580);
    assert(openSoftDip(display, controls, settings) == ESP_OK);
    assert(demoSoundText == "9" && settings.demoSoundLevel == 9 && loadSoftDip().demoSoundLevel == 9);
    assert(((stored >> 10) & 127) == 100);

    press(Down);
    for (int step = 0; step < 10; ++step) press(Left);
    tap(820, 580);
    assert(openSoftDip(display, controls, settings) == ESP_OK);
    assert(demoSoundText == "0" && settings.demoSoundLevel == 0 && loadSoftDip().demoSoundLevel == 0);
    assert(pressedAdjustment && clicks > 0 && confirms > 0 && backs > 0);

    for (int frame = 0; frame < 16; ++frame) touchAt(1100, 200);
    events.push_back({});
    touchAt(1100, 200);
    touchAt(1100, 250);
    events.push_back({});
    tap(820, 580);
    assert(openSoftDip(display, controls, settings) == ESP_OK);
    assert(settings.demoSoundLevel == 2 && loadSoftDip().demoSoundLevel == 2);

    for (int frame = 0; frame < 16; ++frame) touchAt(650, 200);
    events.push_back({});
    tap(820, 580);
    assert(openSoftDip(display, controls, settings) == ESP_OK);
    assert(settings.demoSoundLevel == 0 && events.empty());
    puts("Soft DIP input, touch at both rotations, save/reload, Button Test, and cancel passed");
}
