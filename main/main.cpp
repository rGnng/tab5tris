// SPDX-License-Identifier: AGPL-3.0-only
#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <string_view>

#include "bsp/m5stack_tab5.h"
#include "game.hpp"
#include "display.hpp"
#include "driver/i2c_master.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "usb_input.hpp"

namespace tab5tris {
namespace {
constexpr auto tag = "tab5tris";
constexpr Pixel black = 0;
constexpr Pixel paper = rgb(236, 242, 232);
constexpr Pixel muted = rgb(105, 135, 130);
constexpr Pixel mint = rgb(105, 244, 186);
constexpr Pixel gold = rgb(251, 204, 104);
constexpr Pixel warning = rgb(255, 143, 95);
constexpr Pixel boardFill = rgb(8, 22, 25);
constexpr Pixel grid = rgb(20, 37, 40);
constexpr std::array<Pixel, 7> tiles{
    rgb(77, 209, 238), rgb(243, 204, 104), rgb(174, 134, 238), rgb(89, 220, 152),
    rgb(242, 114, 128), rgb(111, 142, 245), rgb(248, 163, 101),
};
constexpr int64_t postUs = 3'000'000;
constexpr int tileSize = 31;
constexpr int boardX = 485;
constexpr int boardY = 49;
constexpr int boardWidth = Game::columns * tileSize;
constexpr int boardHeight = Game::rows * tileSize;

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
    canvas.text(74, 539, 3, paper, complete ? "STARTING DEMO" : "MEASURING FRAME PACING");
    canvas.rect(1000, 575, 160, 26, black);
    std::snprintf(value, sizeof(value), "ID %04" PRIu32, post.swaps + 1);
    canvas.text(1000, 577, 2, paper, value);
    canvas.rect(1180, 576, 24, 24, post.swaps % 2 ? paper : black);
}

void tile(Canvas& canvas, int x, int y, int size, Pixel color)
{
    const int start = std::max(y, boardY);
    const int end = std::min(y + size - 2, boardY + boardHeight);
    if (end <= start) {
        return;
    }
    canvas.rect(x + 1, start + 1, size - 2, end - start, color);
    if (y >= boardY) {
        canvas.rect(x + 3, start + 2, size - 6, 2, paper);
    }
}

void drawGame(Display& display, const Game& game, const Post& post, const Scanout& initial,
              const GamepadReading& pad, int reportRate, const KeyboardReading& keyboard,
              int64_t now, bool firstPaint)
{
    auto& canvas = display.canvas();
    if (firstPaint) {
        display.clear(black);
        canvas.text(57, 65, 6, paper, "TAB5TRIS");
        canvas.rect(57, 123, 236, 3, mint);
        canvas.text(57, 245, 2, muted, "SCORE");
        canvas.text(57, 362, 2, muted, "LINES");
        canvas.text(57, 604, 2, muted, "DISPLAY");
        canvas.text(872, 73, 3, paper, "NEXT");
        canvas.text(872, 294, 2, muted, "USB GAMEPAD");
        canvas.rect(boardX - 2, boardY - 2, boardWidth + 4, boardHeight + 4, muted);
        if (initial.refreshHz() > 0) {
            char info[32];
            std::snprintf(info, sizeof(info), "%.2F HZ DSI", initial.refreshHz());
            canvas.text(57, 641, 2, paper, info);
        }
        if (post.batteryMv >= 0) {
            char info[32];
            std::snprintf(info, sizeof(info), "TAB5 %d MV", post.batteryMv);
            canvas.text(872, 641, 2, paper, info);
        }
    }

    canvas.rect(57, 150, 330, 35, black);
    canvas.text(57, 157, 3, mint, game.automatic() ? "DEMO MODE" : "PLAYER MODE");
    canvas.rect(boardX, boardY, boardWidth, boardHeight, boardFill);
    for (int column = 1; column < Game::columns; ++column) {
        canvas.rect(boardX + column * tileSize, boardY, 1, boardHeight, grid);
    }
    for (int row = 0; row < Game::rows; ++row) {
        canvas.rect(boardX, boardY + row * tileSize, boardWidth, 1, grid);
        for (int column = 0; column < Game::columns; ++column) {
            const int kind = game.board()[row][column];
            if (kind) {
                tile(canvas, boardX + column * tileSize, boardY + row * tileSize, tileSize,
                     tiles[kind - 1]);
            }
        }
    }

    if (game.kind() >= 0) for (const auto cell : game.active()) {
        tile(canvas, boardX + game.pixelX(now, tileSize) + cell.x * tileSize,
             boardY + game.pixelY(now, tileSize) + cell.y * tileSize, tileSize, tiles[game.kind()]);
    }
    if (game.paused() || game.lost()) {
        canvas.rect(boardX + 10, 290, boardWidth - 20, 105, black);
        canvas.text(boardX + 38, 313, 3, gold, game.paused() ? "PAUSED" : "GAME OVER");
        canvas.text(boardX + 38, 353, 2, paper, game.paused() ? "ESC TO RESUME" : "R TO RESTART");
    }
    canvas.rect(870, 123, 195, 120, boardFill);
    for (const auto cell : shape(game.next(), 0)) {
        tile(canvas, 894 + cell.x * 29, 154 + cell.y * 29, 29, tiles[game.next()]);
    }

    char value[40];
    canvas.rect(57, 275, 330, 47, black);
    std::snprintf(value, sizeof(value), "%06d", game.score());
    canvas.text(57, 277, 5, paper, value);
    canvas.rect(57, 393, 330, 47, black);
    std::snprintf(value, sizeof(value), "%04d", game.lines());
    canvas.text(57, 395, 5, paper, value);

    canvas.rect(57, 452, 341, 121, black);
    if (!game.automatic()) {
        canvas.text(57, 452, 2, muted, "HOLD");
        const int held = game.heldPiece();
        if (held >= 0) {
            for (const auto cell : shape(held, 0)) {
                tile(canvas, 61 + cell.x * 21, 481 + cell.y * 21, 21, tiles[held]);
            }
        }
    }

    canvas.rect(872, 420, 366, 188, black);
    if (post.usb != ESP_OK) {
        canvas.text(872, 428, 2, warning, "USB-A HOST FAILED");
    } else if (!keyboard.connected) {
        canvas.text(872, 428, 2, muted, game.automatic() ? "CONNECT USB KEYBOARD" : "RECONNECT USB KEYBOARD");
    } else if (game.automatic()) {
        canvas.text(872, 428, 2, mint, "ENTER TO PLAY");
        if (keyboard.reports == 0) {
            canvas.text(872, 457, 2, muted, "WAITING FOR KEY REPORT");
        }
    } else {
        canvas.text(872, 428, 2, paper, "ARROWS MOVE / SOFT DROP");
        canvas.text(872, 457, 2, paper, "UP / X / Z ROTATE");
        canvas.text(872, 486, 2, paper, "SPACE DROP / C HOLD");
        canvas.text(872, 515, 2, paper, "ESC PAUSE / R RESET");
        canvas.text(872, 544, 2, muted, "ENTER DEMO MODE");
    }

    canvas.rect(872, 325, 366, 90, black);
    if (!pad.connected) {
        canvas.text(872, 328, 2, muted, "NO PAD");
        return;
    }
    std::snprintf(value, sizeof(value), "%04X:%04X / %d REPORTS/S",
                  pad.vendor, pad.product, reportRate);
    canvas.text(872, 328, 2, mint, value);
    if (pad.battery >= 0) {
        std::snprintf(value, sizeof(value), "PAD %d%%%s", pad.battery,
                      pad.charging == 1 ? " CHARGING" : "");
        canvas.text(872, 362, 2, paper, value);
    } else {
        canvas.text(872, 362, 2, muted, "PAD BATTERY UNAVAILABLE");
    }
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

    Game game;
    int initialFrames = 2;
    int reportRate = 0;
    GamepadReading previous{};
    int64_t previousTime = esp_timer_get_time();
    bool hadKeyboard = false;
    while (true) {
        const int64_t now = esp_timer_get_time();
        const auto pad = readGamepad();
        if (pad.connected != previous.connected || pad.vendor != previous.vendor ||
            pad.product != previous.product || pad.reports < previous.reports) {
            previous = pad;
            previousTime = now;
            reportRate = 0;
        }
        if (now - previousTime >= 1'000'000) {
            reportRate = (pad.reports - previous.reports) * 1'000'000LL / (now - previousTime);
            previous = pad;
            previousTime = now;
        }
        auto keyboard = takeKeyboard();
        if (hadKeyboard && !keyboard.connected && !game.automatic() && !game.paused()) {
            keyboard.keys.pressed |= Pause;
        }
        hadKeyboard = keyboard.connected;
        const bool previouslyAutomatic = game.automatic();
        Keys controls{static_cast<uint16_t>(keyboard.keys.held | pad.keys.held),
                      static_cast<uint16_t>(keyboard.keys.pressed | pad.keys.pressed)};
        game.update(now, controls);
        if (game.automatic() != previouslyAutomatic) {
            ESP_LOGI(tag, "Keyboard switched to %s", game.automatic() ? "demo" : "player mode");
        }
        drawGame(display, game, post, initial, pad, reportRate, keyboard, now, initialFrames > 0);
        initialFrames = std::max(0, initialFrames - 1);
        result = display.present();
        if (result != ESP_OK) {
            return result;
        }
    }
}
}
}

extern "C" void app_main()
{
    ESP_LOGI("tab5tris", "Tab5tris %s / autoplay / rotation %d",
             esp_app_get_description()->version, tab5tris::displayRotation);
    const esp_err_t result = tab5tris::run();
    ESP_LOGE("tab5tris", "Stopped: %s", esp_err_to_name(result));
}
