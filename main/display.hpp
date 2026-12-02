// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstdint>
#include <string_view>

#include "driver/ppa.h"
#include "esp_lcd_mipi_dsi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

namespace tab5tris {

constexpr int screenWidth = 1280;
constexpr int screenHeight = 720;
#ifdef CONFIG_TAB5TRIS_ROTATION_180
constexpr int defaultDisplayRotation = 180;
#else
constexpr int defaultDisplayRotation = 0;
#endif
extern int displayRotation;
using Pixel = uint16_t;

constexpr Pixel rgb(unsigned red, unsigned green, unsigned blue)
{
    return ((red & 0xf8) << 8) | ((green & 0xfc) << 3) | (blue >> 3);
}

class Canvas {
public:
    explicit Canvas(Pixel* pixels) : pixels_(pixels) {}
    void rect(int x, int y, int width, int height, Pixel color);
    void text(int x, int y, int scale, Pixel color, std::string_view text);
    void resetDirty();
    void markColumnsDirty(int first, int end);
    void markAllDirty() { markColumnsDirty(0, screenWidth); }
    int firstColumn() const { return firstColumn_; }
    int endColumn() const { return endColumn_; }

private:
    Pixel* pixels_;
    int firstColumn_ = screenWidth;
    int endColumn_ = 0;
};

struct Scanout {
    uint32_t boundaries = 0;
    uint32_t presented = 0;
    uint32_t refreshes = 0;
    uint32_t longestUs = 0;
    int64_t firstUs = 0;
    int64_t latestUs = 0;

    double refreshHz() const;
};

class Display {
public:
    esp_err_t start();
    Canvas& canvas() { return canvases_[back_]; }
    void clear(Pixel color);
    Pixel* backBuffer() { return pixels_[back_]; }
    int backBufferIndex() const { return back_; }
    bool ready();
    esp_err_t submit();
    esp_err_t present();
    Scanout scanout();
    bool usingPpa() const { return accelerator_ != nullptr; }

private:
    static bool frameDone(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void* context);
    static bool vsync(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void* context);

    esp_lcd_panel_handle_t panel_ = nullptr;
    ppa_client_handle_t accelerator_ = nullptr;
    TaskHandle_t task_ = nullptr;
    Pixel* pixels_[2]{};
    Canvas canvases_[2]{Canvas(nullptr), Canvas(nullptr)};
    int back_ = 1;
    bool submitted_ = false;
    uint32_t submittedBoundary_ = 0;
    portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
    Scanout scanout_{};
};

}
