// SPDX-License-Identifier: AGPL-3.0-only
#include "display.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#include "bsp/display.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_lcd_panel_ops.h"
#include "esp_timer.h"

namespace tab5tris {
namespace {
constexpr auto tag = "display";
constexpr bool flipLandscape = displayRotation == 180;
constexpr std::string_view symbols = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:-/%+()";
using Glyph = std::array<uint8_t, 7>;
constexpr Glyph font[]{
    {0,0,0,0,0,0,0},
    {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
    {14,17,16,23,17,17,15}, {17,17,17,31,17,17,17}, {31,4,4,4,4,4,31},
    {7,2,2,2,2,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17}, {17,25,21,19,17,17,17}, {14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4}, {17,17,17,21,21,27,17}, {17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31},
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,6,8,16,31},
    {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
    {6,8,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
    {14,17,17,15,1,2,12}, {0,0,0,0,0,12,12}, {0,12,12,0,12,12,0},
    {0,0,0,31,0,0,0}, {1,2,2,4,8,8,16}, {17,2,4,4,8,16,17},
    {0,4,4,31,4,4,0}, {2,4,8,8,8,4,2}, {8,4,2,2,2,4,8},
};
static_assert(std::size(font) == symbols.size());
static_assert(BSP_LCD_H_RES == screenHeight && BSP_LCD_V_RES == screenWidth);
}

void Canvas::rect(int x, int y, int width, int height, Pixel color)
{
    const int left = std::max(x, 0);
    const int right = std::min(x + width, screenWidth);
    const int top = std::max(y, 0);
    const int bottom = std::min(y + height, screenHeight);
    if (left >= right || top >= bottom) {
        return;
    }
    // The DSI panel addresses portrait scanlines. Map the clipped landscape
    // rectangle before tracking the physical rows that need to be flushed.
    const int firstLine = flipLandscape ? screenWidth - right : left;
    const int endLine = flipLandscape ? screenWidth - left : right;
    const int firstPixel = flipLandscape ? top : screenHeight - bottom;
    const int endPixel = flipLandscape ? bottom : screenHeight - top;
    firstColumn_ = std::min(firstColumn_, firstLine);
    endColumn_ = std::max(endColumn_, endLine);
    for (int line = firstLine; line < endLine; ++line) {
        Pixel* scanline = pixels_ + line * screenHeight;
        std::fill(scanline + firstPixel, scanline + endPixel, color);
    }
}

void Canvas::text(int x, int y, int scale, Pixel color, std::string_view value)
{
    for (char letter : value) {
        const auto index = symbols.find(letter);
        if (index != std::string_view::npos) {
            const auto& glyph = font[index];
            for (int row = 0; row < 7; ++row) {
                for (int column = 0; column < 5; ++column) {
                    if (glyph[row] & (1 << (4 - column))) {
                        rect(x + column * scale, y + row * scale, scale, scale, color);
                    }
                }
            }
        }
        x += 6 * scale;
    }
}

void Canvas::blitArgb(const uint32_t* source, int width, int height)
{
    if (width != screenWidth || height != screenHeight) {
        const int scale = screenHeight / height;
        const int margin = (screenWidth - width * scale) / 2;
        firstColumn_ = margin;
        endColumn_ = screenWidth - margin;
        // Assemble a portrait row in internal memory, then write it to
        // PSRAM. Re-reading the first copy from PSRAM costs bus time.
        alignas(16) Pixel row[screenHeight];
        for (int x = 0; x < width; ++x) {
            const int line = margin + (flipLandscape ? width - 1 - x : x) * scale;
            for (int y = 0; y < height; ++y) {
                const uint32_t color = source[y * width + x];
                const int column = (flipLandscape ? y : height - 1 - y) * scale;
                std::fill_n(row + column, scale, rgb(color >> 16, color >> 8, color));
            }
            for (int copy = 0; copy < scale; ++copy)
                std::memcpy(pixels_ + (line + copy) * screenHeight, row, sizeof(row));
        }
        return;
    }
    // Process a small square at a time so the software transpose can reuse
    // cache lines from both the source and the portrait scanout buffer.
    constexpr int block = 16;
    static_assert(screenWidth % block == 0 && screenHeight % block == 0);
    markAllDirty();
    for (int by = 0; by < screenHeight; by += block) {
        for (int bx = 0; bx < screenWidth; bx += block) {
            for (int x = bx; x < bx + block; ++x) {
                const int line = flipLandscape ? screenWidth - 1 - x : x;
                auto* output = pixels_ + line * screenHeight;
                for (int y = by; y < by + block; ++y) {
                    const uint32_t color = source[y * screenWidth + x];
                    const int column = flipLandscape ? y : screenHeight - 1 - y;
                    output[column] = rgb(color >> 16, color >> 8, color);
                }
            }
        }
    }
}

void Canvas::resetDirty()
{
    firstColumn_ = screenWidth;
    endColumn_ = 0;
}

double Scanout::refreshHz() const
{
    if (refreshes < 2 || latestUs <= firstUs) {
        return 0;
    }
    return (refreshes - 1) * 1'000'000.0 / (latestUs - firstUs);
}

esp_err_t Display::start()
{
    bsp_display_config_t config{};
    config.dsi_bus.phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT;
    config.dsi_bus.lane_bit_rate_mbps = BSP_LCD_MIPI_DSI_LANE_BITRATE_MBPS;

    esp_lcd_panel_io_handle_t io = nullptr;
    ESP_RETURN_ON_ERROR(bsp_display_new(&config, &panel_, &io), tag, "panel");
    void* first = nullptr;
    void* second = nullptr;
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(panel_, 2, &first, &second),
                        tag, "framebuffers");
    pixels_[0] = static_cast<Pixel*>(first);
    pixels_[1] = static_cast<Pixel*>(second);
    canvases_[0] = Canvas(pixels_[0]);
    canvases_[1] = Canvas(pixels_[1]);

    ppa_client_config_t fill{};
    fill.oper_type = PPA_OPERATION_FILL;
    if (ppa_register_client(&fill, &accelerator_) != ESP_OK) {
        accelerator_ = nullptr;
        ESP_LOGW(tag, "PPA unavailable, using CPU for clears");
    }

    ppa_client_config_t rotation{};
    rotation.oper_type = PPA_OPERATION_SRM;
    if (ppa_register_client(&rotation, &rotationAccelerator_) != ESP_OK)
        rotationAccelerator_ = nullptr;

    task_ = xTaskGetCurrentTaskHandle();
    esp_lcd_dpi_panel_event_callbacks_t callbacks{};
    callbacks.on_frame_buf_complete = frameDone;
    callbacks.on_vsync = vsync;
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_register_event_callbacks(panel_, &callbacks, this),
                        tag, "DSI callbacks");
    return bsp_display_brightness_set(60);
}

void Display::clear(Pixel color)
{
    if (accelerator_ && color == 0) {
        ppa_fill_oper_config_t fill{};
        fill.out.buffer = pixels_[back_];
        fill.out.buffer_size = screenWidth * screenHeight * sizeof(Pixel);
        fill.out.pic_w = screenHeight;
        fill.out.pic_h = screenWidth;
        fill.out.fill_cm = PPA_FILL_COLOR_MODE_RGB565;
        fill.fill_block_w = screenHeight;
        fill.fill_block_h = screenWidth;
        fill.mode = PPA_TRANS_MODE_BLOCKING;
        if (ppa_do_fill(accelerator_, &fill) == ESP_OK) {
            // PPA bypasses Canvas drawing, so mark the updated scanlines here.
            canvas().markAllDirty();
            return;
        }
        ESP_LOGW(tag, "PPA clear failed, using CPU");
        ppa_unregister_client(accelerator_);
        accelerator_ = nullptr;
    }
    canvas().rect(0, 0, screenWidth, screenHeight, color);
}

void Display::drawFrame(const uint32_t* source, int width, int height)
{
    if (rotationAccelerator_ && width == screenWidth && height == screenHeight) {
        const int64_t start = esp_timer_get_time();
        ppa_srm_oper_config_t rotate{};
        rotate.in.buffer = source;
        rotate.in.pic_w = screenWidth;
        rotate.in.pic_h = screenHeight;
        rotate.in.block_w = screenWidth;
        rotate.in.block_h = screenHeight;
        rotate.in.srm_cm = PPA_SRM_COLOR_MODE_ARGB8888;
        rotate.out.buffer = pixels_[back_];
        rotate.out.buffer_size = screenWidth * screenHeight * sizeof(Pixel);
        rotate.out.pic_w = screenHeight;
        rotate.out.pic_h = screenWidth;
        rotate.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
        rotate.rotation_angle = flipLandscape ? PPA_SRM_ROTATION_ANGLE_90 : PPA_SRM_ROTATION_ANGLE_270;
        rotate.scale_x = rotate.scale_y = 1.0f;
        rotate.mode = PPA_TRANS_MODE_BLOCKING;
        const auto status = ppa_do_scale_rotate_mirror(rotationAccelerator_, &rotate);
        if (status == ESP_OK) {
            static bool logged = false;
            if (!logged) {
                const int64_t elapsed = esp_timer_get_time() - start;
                ESP_LOGI(tag, "PPA rotated native 1280x720 frame in %lld us", elapsed);
                if (elapsed > 12000) {
                    ppa_unregister_client(rotationAccelerator_);
                    rotationAccelerator_ = nullptr;
                    ESP_LOGI(tag, "Using tiled CPU transpose for latency");
                }
                logged = true;
            }
            canvas().markAllDirty();
            return;
        }
        ESP_LOGW(tag, "PPA rotation unavailable (%s), using CPU transpose", esp_err_to_name(status));
        ppa_unregister_client(rotationAccelerator_);
        rotationAccelerator_ = nullptr;
    }
    canvas().blitArgb(source, width, height);
}

esp_err_t Display::present()
{
    const int first = canvas().firstColumn();
    const int end = canvas().endColumn();
    if (first >= end) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_RETURN_ON_ERROR(esp_lcd_panel_draw_bitmap(panel_, 0, first, screenHeight, end, pixels_[back_]),
                        tag, "submit");

    // A completion after submission guarantees DMA has selected the submitted
    // buffer. Keep the previous front buffer untouched until then.
    const uint32_t previous = scanout().boundaries;
    const int64_t deadline = esp_timer_get_time() + 200'000;
    while (scanout().boundaries == previous) {
        if (esp_timer_get_time() >= deadline) {
            return ESP_ERR_TIMEOUT;
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
    }
    canvas().resetDirty();
    back_ ^= 1;
    return ESP_OK;
}

Scanout Display::scanout()
{
    portENTER_CRITICAL(&lock_);
    const auto result = scanout_;
    portEXIT_CRITICAL(&lock_);
    return result;
}

bool IRAM_ATTR Display::frameDone(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void* context)
{
    auto& display = *static_cast<Display*>(context);
    portENTER_CRITICAL_ISR(&display.lock_);
    ++display.scanout_.boundaries;
    portEXIT_CRITICAL_ISR(&display.lock_);
    BaseType_t wake = pdFALSE;
    vTaskNotifyGiveFromISR(display.task_, &wake);
    return wake == pdTRUE;
}

bool IRAM_ATTR Display::vsync(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void* context)
{
    auto& display = *static_cast<Display*>(context);
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL_ISR(&display.lock_);
    auto& stats = display.scanout_;
    if (stats.refreshes == 0) {
        stats.firstUs = now;
    } else {
        const uint32_t elapsed = now - stats.latestUs;
        if (elapsed > stats.longestUs) {
            stats.longestUs = elapsed;
        }
    }
    stats.latestUs = now;
    ++stats.refreshes;
    portEXIT_CRITICAL_ISR(&display.lock_);
    return false;
}

}
