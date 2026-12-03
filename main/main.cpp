// SPDX-License-Identifier: AGPL-3.0-only
#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <string_view>

#include "battery.hpp"
#include "board_power.hpp"
#include "display.hpp"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "soft_dip.hpp"
#include "tab5_audio.hpp"
#include "usb_input.hpp"

namespace tab5tris {
void loadApotrisPreferences();
esp_err_t runApotris(Display& display, const SoftDipSettings& settings);
}

namespace tab5tris {
namespace {
constexpr auto tag = "tab5tris";
constexpr Pixel black = 0;
constexpr Pixel paper = rgb(236, 242, 232);
constexpr Pixel muted = rgb(105, 135, 130);
constexpr Pixel mint = rgb(105, 244, 186);
constexpr Pixel gold = rgb(251, 204, 104);
constexpr Pixel warning = rgb(255, 143, 95);
constexpr int64_t postUs = 3'000'000;
struct Post {
    int64_t start = 0;
    uint32_t firstBoundary = 0;
    uint32_t swaps = 0;
    esp_err_t usb = ESP_ERR_NOT_FINISHED;
};

void row(Canvas& canvas, int y, std::string_view label, std::string_view value, Pixel color = paper)
{
    canvas.rect(525, y - 3, 620, 28, black);
    canvas.text(74, y, 3, muted, label);
    canvas.text(525, y, 3, color, value);
}

void drawPost(Display& display, const Post& post, const Scanout& stats, int64_t now,
              const GamepadReading& gamepad, bool firstPaint, bool complete,
              bool waiting, bool opening)
{
    auto& canvas = display.canvas();
    if (firstPaint) {
        display.clear(black);
        canvas.text(74, 59, 4, gold, "TAB5TRIS POWER-ON SELF-TEST");
        canvas.rect(74, 106, 1132, 2, muted);
        canvas.text(902, 615, 2, muted, "ESP32-P4 / RGB565 MIPI DSI");
    }
    char value[64];
    row(canvas, 145, "FRAMEBUFFERS", "OK / DSI DOUBLE BUFFER", mint);
    row(canvas, 190, "PPA CLEAR", display.usingPpa() ? "OK" : "CPU FALLBACK",
        display.usingPpa() ? mint : warning);
    if (stats.refreshes < 8) {
        row(canvas, 235, "DSI REFRESH", complete ? "UNVERIFIED" : "CHECKING", warning);
    } else {
        std::snprintf(value, sizeof(value), "%.2F HZ / MAX %.2F MS",
                      stats.refreshHz(), stats.longestUs / 1000.0);
        row(canvas, 235, "DSI REFRESH", value, mint);
    }
    if (post.swaps > 0 && now > post.start) {
        const double swapsPerSecond = post.swaps * 1'000'000.0 / (now - post.start);
        const uint32_t intervals = stats.boundaries - post.firstBoundary;
        const uint32_t repeated = intervals > post.swaps ? intervals - post.swaps : 0;
        std::snprintf(value, sizeof(value), "%.2F / EXTRA DMA %" PRIu32,
                      swapsPerSecond, repeated);
        row(canvas, 280, "SWAPS/S (DMA)", value);
    } else {
        row(canvas, 280, "SWAPS/S (DMA)", "CHECKING", gold);
    }
    std::string_view usb = "CHECKING";
    Pixel usbColor = gold;
    if (post.usb == ESP_OK) {
        usb = "OK";
        usbColor = mint;
    } else if (post.usb != ESP_ERR_NOT_FINISHED) {
        usb = "FAIL";
        usbColor = warning;
    }
    row(canvas, 325, "USB-A HOST", usb, usbColor);
    if (gamepad.connected) {
        std::snprintf(value, sizeof(value), "%04X:%04X / %" PRIu32 " REPORTS",
                      gamepad.vendor, gamepad.product, gamepad.reports);
        row(canvas, 370, "GAMEPAD", value, mint);
    } else {
        row(canvas, 370, "GAMEPAD", "WAITING FOR USB PAD", muted);
    }
    const auto battery = tabletBattery();
    if (battery.percent >= 0) {
        std::snprintf(value, sizeof(value), "%d MV", battery.millivolts);
        row(canvas, 415, "TAB5 BATTERY MONITOR", value, mint);
    } else {
        row(canvas, 415, "TAB5 BATTERY MONITOR", "UNAVAILABLE", muted);
    }

    canvas.rect(74, 502, 1132, 6, black);
    const auto elapsed = std::clamp(now - post.start, int64_t{0}, postUs);
    canvas.rect(74, 502, 1132 * elapsed / postUs, 6, gold);
    canvas.rect(74, 536, 640, 34, black);
    std::string_view status = "MEASURING FRAME PACING";
    if (opening) status = "OPENING SOFT DIP";
    else if (waiting) status = "PRESS ANY KEY TO CONTINUE";
    else if (complete) status = "STARTING APOTRIS";
    canvas.text(74, 539, 3, paper, status);
    if (waiting) drawContinueButton(canvas);
    canvas.rect(1000, 575, 160, 26, black);
    std::snprintf(value, sizeof(value), "ID %04" PRIu32, post.swaps + 1);
    canvas.text(1000, 577, 2, paper, value);
    canvas.rect(1180, 576, 24, 24, post.swaps % 2 ? paper : black);
}

esp_err_t powerOnSelfTest(Display& display, SoftDipSettings& settings)
{
    Post post{};
    post.start = esp_timer_get_time();
    drawPost(display, post, display.scanout(), post.start, {}, true, false, false, false);
    auto result = display.present();
    if (result != ESP_OK) {
        return result;
    }
    post.usb = startUsbInput(settings.usbCompatibility);
    BootControls controls;
    post.firstBoundary = display.scanout().boundaries;
    post.start = esp_timer_get_time();

    bool openSettings = false;
    bool softDipHeld = false;
    while (true) {
        const int64_t now = esp_timer_get_time();
        const auto stats = display.scanout();
        const auto input = controls.poll(now);
        softDipHeld = softDipPressed(input);
        if (!openSettings && wantsSoftDip(input)) {
            openSettings = true;
            playBootCue(BootCue::Confirm);
        }
        const bool complete = now - post.start >= postUs;
        drawPost(display, post, stats, now, input.gamepad, post.swaps == 0, complete,
                 complete && !settings.autoAdvance && !openSettings, openSettings);
        drawSoftDipButton(display.canvas(), softDipHeld || openSettings);
        result = display.present();
        if (result != ESP_OK) {
            return result;
        }
        ++post.swaps;
        if (complete) {
            break;
        }
    }
    const auto initial = display.scanout();
    ESP_LOGI(tag, "POST: DSI %.2f Hz, max %" PRIu32 " us, %" PRIu32
                  " swaps, %" PRIu32 " DMA boundaries, USB %s, battery %d mV",
             initial.refreshHz(), initial.longestUs, post.swaps,
             initial.boundaries - post.firstBoundary, esp_err_to_name(post.usb), tabletBattery().millivolts);

    if (!openSettings && (!settings.autoAdvance || softDipHeld)) {
        bool continueHeld = false;
        for (;;) {
            const auto input = controls.poll(esp_timer_get_time());
            openSettings = wantsSoftDip(input);
            if (openSettings || (!settings.autoAdvance && wantsContinue(input))) {
                if (openSettings) drawSoftDipButton(display.canvas(), true);
                else drawContinueButton(display.canvas(), true);
                result = presentBootPress(display, BootCue::Confirm);
                if (result != ESP_OK) return result;
                break;
            }
            const bool softDipDown = softDipPressed(input);
            const bool continueDown = !settings.autoAdvance && continuePressed(input);
            if (settings.autoAdvance && !softDipDown) break;
            if (softDipHeld != softDipDown || continueHeld != continueDown) {
                softDipHeld = softDipDown;
                continueHeld = continueDown;
                drawSoftDipButton(display.canvas(), softDipHeld);
                if (!settings.autoAdvance) drawContinueButton(display.canvas(), continueHeld);
                result = display.present();
                if (result != ESP_OK) return result;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    return openSettings ? openSoftDip(display, controls, settings) : ESP_OK;
}

esp_err_t run()
{
    auto settings = loadSoftDip();
    loadApotrisPreferences();
    displayRotation = settings.rotateDisplay ? 180 : 0;
    ESP_LOGI(tag, "Tab5tris %s / native Apotris / rotation %d",
             esp_app_get_description()->version, displayRotation);
    static Display display;
    auto result = display.start();
    if (result != ESP_OK) return result;
    const bool chargingAtBoot = settings.chargeEnabled;
    const auto charger = setBatteryCharging(chargingAtBoot);
    startBatteryMonitor();
    startAudio();
    result = powerOnSelfTest(display, settings);
    if (result != ESP_OK) return result;
    if (settings.chargeEnabled != chargingAtBoot || charger != ESP_OK)
        setBatteryCharging(settings.chargeEnabled);
    displayRotation = settings.rotateDisplay ? 180 : 0;
    return runApotris(display, settings);
}
}
}

extern "C" void app_main()
{
    const esp_err_t result = tab5tris::run();
    ESP_LOGE("tab5tris", "Stopped: %s", esp_err_to_name(result));
}
