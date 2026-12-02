// SPDX-License-Identifier: AGPL-3.0-only
#include "platform.hpp"

#include <cerrno>
#include <cinttypes>
#include <cmath>
#include <memory>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "def.h"
#include "scene.hpp"
#include "display.hpp"
#include "usb_input.hpp"

#include "bsp/m5stack_tab5.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/semphr.h"

namespace {
tab5tris::Display* display;
uint32_t down, hit, released;
bool running = true;
bool rendering = true;
bool storage;
int64_t startTime;
int64_t frameNumber;
SemaphoreHandle_t tickReady;
esp_timer_handle_t tickTimer;
constexpr char savePath[] = BSP_SD_MOUNT_POINT "/Apotris.sav";
constexpr char temporarySave[] = BSP_SD_MOUNT_POINT "/Apotris.tmp";
constexpr char backupSave[] = BSP_SD_MOUNT_POINT "/Apotris.bak";

uint32_t nativeKeys(uint16_t mask)
{
    using namespace tab5tris;
    uint32_t keys = 0;
    if (mask & Left) keys |= KEY_LEFT;
    if (mask & Right) keys |= KEY_RIGHT;
    if (mask & Down) keys |= KEY_DOWN;
    if (mask & (Up | Drop)) keys |= KEY_UP;
    if (mask & RotateClockwise) keys |= KEY_A;
    if (mask & RotateAnticlockwise) keys |= KEY_B;
    if (mask & Hold) keys |= KEY_R;
    if (mask & Play) keys |= KEY_CONFIRM;
    if (mask & Pause) keys |= KEY_START;
    if (mask & Reset) keys |= KEY_RESET;
    if (mask & Select) keys |= KEY_SELECT;
    if (mask & Zone) keys |= KEY_L;
    if (mask & Rotate180) keys |= KEY_180;
    return keys;
}
}

float fps = 0;
int batteryPercentage = -1;
bool charging = false;
int rowStart = 0;
int rowEnd = SCREEN_HEIGHT;
ShaderStatus shaderStatus = ShaderStatus::NO_GL;

std::map<int, std::string> keyToString{
    {KEY_LEFT, "Left"}, {KEY_RIGHT, "Right"}, {KEY_DOWN, "Down"}, {KEY_UP, "Up"},
    {KEY_A, "Confirm"}, {KEY_B, "Back"}, {KEY_L, "L"}, {KEY_R, "Hold"},
    {KEY_START, "Pause"}, {KEY_SELECT, "Select"}, {KEY_CONFIRM, "Enter"},
    {KEY_RESET, "R"}, {KEY_180, "180"}, {UNBOUND, "Unbound"},
};

namespace tab5tris {
esp_err_t runApotris(Display& panel)
{
    display = &panel;
    storage = bsp_sdcard_mount() == ESP_OK;
    tickReady = xSemaphoreCreateBinary();
    if (!tickReady) return ESP_ERR_NO_MEM;
    esp_timer_create_args_t clock{};
    clock.callback = [](void*) { xSemaphoreGive(tickReady); };
    clock.name = "apotris_tick";
    ESP_ERROR_CHECK(esp_timer_create(&clock, &tickTimer));
    display->clear(0);
    ESP_ERROR_CHECK(display->present());
    display->clear(0);
    ESP_ERROR_CHECK(display->present());
    ESP_LOGI("apotris", "Starting Apotris %s", APOTRIS_VERSION);
    return apotrisMain() == 0 ? ESP_OK : ESP_FAIL;
}
}

uint8_t* tab5RenderTarget()
{
    auto* pixels = static_cast<uint8_t*>(heap_caps_calloc(
        SCREEN_WIDTH * SCREEN_HEIGHT, 4, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!pixels) std::abort();
    return pixels;
}

void tab5WaitTick()
{
    if (startTime == 0) startTime = esp_timer_get_time();
    const int64_t deadline = startTime + frameNumber++ * 1000000 / 60;
    const int64_t wait = deadline - esp_timer_get_time();
    if (wait > 0) {
        ESP_ERROR_CHECK(esp_timer_start_once(tickTimer, wait));
        xSemaphoreTake(tickReady, portMAX_DELAY);
    }
}

bool tab5BeginFrame()
{
    const auto scanout = display->scanout();
    fps = scanout.refreshHz();
    return rendering &&
        esp_timer_get_time() - (startTime + (frameNumber - 1) * 1000000 / 60) < 15000;
}

void updateWindow(uint8_t* pixels)
{
    display->canvas().blitArgb(reinterpret_cast<const uint32_t*>(pixels), SCREEN_WIDTH, SCREEN_HEIGHT);
    ESP_ERROR_CHECK(display->present());
    static bool titlePresented = false;
    if (!titlePresented && scene && dynamic_cast<TitleScene*>(scene)) {
        ESP_LOGI("apotris", "Presented upstream Apotris title screen (%dx%d)", SCREEN_WIDTH, SCREEN_HEIGHT);
        titlePresented = true;
    }
}

void key_poll()
{
    const auto keyboard = tab5tris::takeKeyboard();
    const auto pad = tab5tris::readGamepad();
    static uint32_t previousReports = 0;
    static int64_t reportTime = 0;
    const int64_t now = esp_timer_get_time();
    if (!pad.connected || reportTime == 0 || pad.reports < previousReports) {
        previousReports = pad.reports;
        reportTime = now;
    } else if (now - reportTime >= 2000000) {
        const auto rate = (pad.reports - previousReports) * 1000000LL / (now - reportTime);
        ESP_LOGI("apotris", "USB gamepad %04x:%04x, %lld reports/s, battery %d%% (-1 is unavailable)",
                 pad.vendor, pad.product, rate, pad.battery);
        reportTime = now;
        previousReports = pad.reports;
    }
    const uint32_t next = nativeKeys(keyboard.keys.held | pad.keys.held);
    hit = (next & ~down) | nativeKeys(keyboard.keys.pressed | pad.keys.pressed);
    released = (down | hit) & ~next;
    down = next;
}

uint32_t keys_raw() { return down; }
uint32_t key_is_down(uint32_t mask) { return down & mask; }
uint32_t key_hit(uint32_t mask) { return hit & mask; }
uint32_t key_released(uint32_t mask) { return released & mask; }
uint32_t key_first() { return hit ? (1U << __builtin_ctz(hit)) : static_cast<uint32_t>(UNBOUND); }

void windowInit() { tab5StartAudio(); }
bool closed() { return running; }
void quit() { running = false; }
void refreshWindowSize() {}
void toggleRendering(bool enabled) { rendering = enabled; }
void initRumble() {}
void rumbleOutput(uint16_t) {}
void rumbleStop() {}

std::string getSavefilePath() { return savePath; }

void loadSavefile()
{
    auto loaded = std::make_unique<Save>();
    if (storage) {
        for (const char* path : {savePath, backupSave}) {
            FILE* file = fopen(path, "rb");
            if (!file) continue;
            const auto count = fread(loaded.get(), 1, sizeof(Save), file);
            fclose(file);
            if (count == sizeof(Save)) {
                savefile = loaded.release();
                return;
            }
        }
    }
    savefile = new Save{};
}

void saveSavefile()
{
    if (!storage || !savefile) return;
    FILE* file = fopen(temporarySave, "wb");
    if (!file) return;
    const bool written = fwrite(savefile, 1, sizeof(Save), file) == sizeof(Save) &&
                         fflush(file) == 0 && fsync(fileno(file)) == 0;
    const bool closedOk = fclose(file) == 0;
    if (written && closedOk) {
        // FatFs rename requires an empty destination. Keep the last valid
        // save under a second name until the replacement has landed.
        if (access(savePath, F_OK) == 0) {
            if ((unlink(backupSave) != 0 && errno != ENOENT) ||
                rename(savePath, backupSave) != 0) {
                ESP_LOGW("apotris", "Couldn't back up the previous save");
                unlink(temporarySave);
                return;
            }
        }
        if (rename(temporarySave, savePath) == 0) {
            unlink(backupSave);
            return;
        }
    }
    ESP_LOGW("apotris", "Couldn't save to microSD");
    unlink(temporarySave);
}
