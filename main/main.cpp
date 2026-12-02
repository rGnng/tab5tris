// SPDX-License-Identifier: AGPL-3.0-only
#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <string_view>

#include "bsp/m5stack_tab5.h"
#include "display.hpp"
#include "driver/i2c_master.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "usb_input.hpp"

namespace tab5tris { esp_err_t runApotris(Display& display); }

namespace tab5tris {
namespace {
constexpr auto tag = "tab5tris";
constexpr Pixel black = 0;
constexpr Pixel paper = rgb(236, 242, 232);
constexpr Pixel muted = rgb(105, 135, 130);
constexpr Pixel mint = rgb(105, 244, 186);
constexpr Pixel gold = rgb(251, 204, 104);
constexpr Pixel warning = rgb(255, 143, 95);
constexpr Pixel grid = rgb(20, 37, 40);
constexpr int64_t postUs = 3'000'000;
struct Post {
    int64_t start = 0;
    uint32_t firstBoundary = 0;
    uint32_t swaps = 0;
    int batteryMv = -1;
    esp_err_t usb = ESP_ERR_NOT_FINISHED;
};

int readBatteryMv()
{
    const auto bus = bsp_i2c_get_handle();
    if (!bus) {
        return -1;
    }
    i2c_device_config_t config{};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = 0x41;
    config.scl_speed_hz = 100'000;
    i2c_master_dev_handle_t meter = nullptr;
    if (i2c_master_bus_add_device(bus, &config, &meter) != ESP_OK) {
        return -1;
    }
    const uint8_t reg = 2;
    uint8_t value[2]{};
    const auto result = i2c_master_transmit_receive(meter, &reg, 1, value, sizeof(value), 25);
    i2c_master_bus_rm_device(meter);
    return result == ESP_OK ? ((value[0] << 8) | value[1]) * 5 / 4 : -1;
}

void row(Canvas& canvas, int y, std::string_view label, std::string_view value, Pixel color = paper)
{
    canvas.rect(525, y - 3, 620, 28, black);
    canvas.text(74, y, 3, muted, label);
    canvas.text(525, y, 3, color, value);
}

void drawPost(Display& display, const Post& post, const Scanout& stats, int64_t now,
              bool firstPaint, bool complete)
{
    auto& canvas = display.canvas();
    if (firstPaint) {
        display.clear(black);
        canvas.text(74, 59, 4, gold, "TAB5TRIS POWER-ON SELF-TEST");
        canvas.rect(74, 106, 1132, 2, muted);
        canvas.text(74, 622, 2, muted, "ESP32-P4 / RGB565 MIPI DSI");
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
    const auto gamepad = readGamepad();
    if (gamepad.connected) {
        std::snprintf(value, sizeof(value), "%04X:%04X / %" PRIu32 " REPORTS",
                      gamepad.vendor, gamepad.product, gamepad.reports);
        row(canvas, 370, "GAMEPAD", value, mint);
    } else {
        row(canvas, 370, "GAMEPAD", "WAITING FOR USB PAD", muted);
    }
    if (post.batteryMv >= 0) {
        std::snprintf(value, sizeof(value), "%d MV", post.batteryMv);
        row(canvas, 415, "TAB5 BATTERY MONITOR", value, mint);
    } else {
        row(canvas, 415, "TAB5 BATTERY MONITOR", "UNAVAILABLE", muted);
    }

    canvas.rect(74, 502, 1132, 6, grid);
    const auto elapsed = std::clamp(now - post.start, int64_t{0}, postUs);
    canvas.rect(74, 502, 1132 * elapsed / postUs, 6, gold);
    canvas.rect(74, 536, 640, 34, black);
    canvas.text(74, 539, 3, paper, complete ? "STARTING APOTRIS" : "MEASURING FRAME PACING");
    canvas.rect(1000, 575, 160, 26, black);
    std::snprintf(value, sizeof(value), "ID %04" PRIu32, post.swaps + 1);
    canvas.text(1000, 577, 2, paper, value);
    canvas.rect(1180, 576, 24, 24, post.swaps % 2 ? paper : black);
}

esp_err_t run()
{
    static Display display;
    esp_err_t result = display.start();
    if (result != ESP_OK) {
        return result;
    }

    Post post{};
    post.start = esp_timer_get_time();
    drawPost(display, post, display.scanout(), post.start, true, false);
    result = display.present();
    if (result != ESP_OK) {
        return result;
    }
    post.usb = startUsbInput();
    post.batteryMv = readBatteryMv();
    post.firstBoundary = display.scanout().boundaries;
    post.start = esp_timer_get_time();

    bool initSecondPostBuffer = true;
    while (true) {
        const int64_t now = esp_timer_get_time();
        const auto stats = display.scanout();
        const bool complete = now - post.start >= postUs;
        drawPost(display, post, stats, now, initSecondPostBuffer, complete);
        initSecondPostBuffer = false;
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
             initial.boundaries - post.firstBoundary, esp_err_to_name(post.usb), post.batteryMv);

    return tab5tris::runApotris(display);

}
}
}

extern "C" void app_main()
{
    ESP_LOGI("tab5tris", "Tab5tris %s / native Apotris / rotation %d",
             esp_app_get_description()->version, tab5tris::displayRotation);
    const esp_err_t result = tab5tris::run();
    ESP_LOGE("tab5tris", "Stopped: %s", esp_err_to_name(result));
}
