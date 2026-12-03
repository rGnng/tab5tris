// SPDX-License-Identifier: AGPL-3.0-only
#include "platform.hpp"

#include <algorithm>
#include <atomic>
#include <bitset>
#include <cerrno>
#include <cinttypes>
#include <cmath>
#include <cstring>
#include <memory>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "def.h"
#include "scene.hpp"
#include "battery.hpp"
#include "board_power.hpp"
#include "button_test.hpp"
#include "controller_battery.hpp"
#include "display.hpp"
#include "status_icons.hpp"
#include "text.h"
#include "usb_input.hpp"
#include "usb_gamepad.hpp"

#include "bsp/m5stack_tab5.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_private/dma2d.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "font1tiles_bin.h"
#include "tab5_dot_font_bin.h"
#include "nvs_flash.h"
#include "soc/dma2d_channel.h"

namespace {
tab5tris::Display* display;
uint32_t down, hit, released;
bool running = true;
bool rendering = true;
bool storage;
int64_t startTime;
int64_t frameNumber;
esp_timer_handle_t tickTimer;
constexpr int defaultBrightness = 11;
constexpr int defaultVolume = 22;
int brightness = defaultBrightness;
int gamepadRate = -1;
int gamepadBattery = -1;
std::atomic<int> speakerVolume{defaultVolume};
bool dotFont = true;
uint32_t savedPreferences;
constexpr const char* preferencesNamespace = "apotris_tab5";
constexpr int stripLines = 8;
constexpr int outputScale = tab5tris::screenWidth / tab5hd::width;
bool flipLandscape;
tab5tris::Tab5Settings deviceSettings;
constexpr int hudTop = 8;
constexpr int hudHeight = 50;
constexpr int statusLeft = 16;
constexpr int iconPitch = 3;
constexpr int iconWidth = 16 * iconPitch;
constexpr int iconGap = 8;
constexpr int gaugeSegmentWidth = 9;
constexpr int gaugeGap = 3;
constexpr int gaugeWidth = tab5tris::controllerBatterySegments * (gaugeSegmentWidth + gaugeGap) - gaugeGap;
constexpr int gaugeHeight = 16;
constexpr int gaugePadding = 4;
constexpr int hudFontScale = 2;
constexpr int hudGlyphWidth = 8 * hudFontScale;
constexpr int batteryWidth = iconWidth + iconGap + 4 * hudGlyphWidth + iconGap;
constexpr int statusWidth = batteryWidth + 2 * (iconWidth + iconGap) + gaugeWidth + 2 * gaugePadding;
constexpr int fpsRight = tab5tris::screenWidth - 16;
constexpr int fpsWidth = 16 * hudGlyphWidth;
constexpr int fpsLeft = fpsRight - fpsWidth;
constexpr int lowBatteryPercent = 20;
constexpr int64_t alertHalfPeriodUs = 500'000;
struct HudStatus {
    tab5tris::BatteryReading battery;
    tab5tris::UsbInputPresence usb;
    const u8* font = nullptr;
    int controllerBars = -1;
    bool batteryWarning = false;
    bool controllerLow = false;
    bool showInputWarning = false;
    int fpsTenths = -1;
    int panelTenths = -1;
};
HudStatus hud;
HudStatus drawnHud[2];
constexpr int blocksPerStrip = tab5hd::width / stripLines;
constexpr int stripsPerFrame = (tab5hd::height + stripLines - 1) / stripLines;
constexpr int stripsPerBand = 6;
constexpr int bandsPerFrame = (stripsPerFrame + stripsPerBand - 1) / stripsPerBand;
static_assert(tab5hd::height * outputScale == tab5tris::screenHeight);
static_assert(tab5hd::width % stripLines == 0);
alignas(16) uint32_t tileStrip[stripLines][tab5hd::width];
struct RasterBlock { tab5tris::Pixel columns[stripLines][stripLines]; };
RasterBlock* rasterCache;
std::bitset<stripsPerBand> dirtyStrips[2][bandsPerFrame][blocksPerStrip];
int64_t outputTime;
int64_t renderStarted;
int64_t rasterDone;
bool resetFrameSample;
std::atomic<bool> transferPending;
std::atomic<int> publishedBands;
TaskHandle_t gameTask;
TaskHandle_t displayTask;
const char* renderScene;
#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
extern "C" uint32_t tab5RasterCycles[5];
extern "C" int tab5MosaicHeight;
#endif
void renderFrame();
void displayWorker(void*);

void invalidateScanout()
{
    for (auto& buffer : dirtyStrips)
        for (auto& band : buffer)
            for (auto& column : band)
                column.set();
    for (auto& previous : drawnHud) previous = {};
}

class ScanoutCopy {
public:
    bool start(tab5tris::Pixel* target)
    {
        if constexpr (outputScale == 1) return false;
        for (columns_ = 8; columns_ > 0; columns_ /= 2) {
            space_ = static_cast<tab5tris::Pixel*>(heap_caps_aligned_alloc(64,
                2 * columns_ * pixelsPerBlock * sizeof(tab5tris::Pixel), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
            if (space_) break;
        }
        if (!space_) return false;
        done_ = xSemaphoreCreateBinary();
        tx_ = static_cast<dma2d_descriptor_t*>(heap_caps_aligned_alloc(64,
            columns_ * stripLines * outputScale * sizeof(*tx_), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
        transfer_ = static_cast<dma2d_trans_t*>(heap_caps_calloc(1, dma2d_get_trans_elm_size(), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        const dma2d_pool_config_t config{};
        if (done_ && tx_ && transfer_ && dma2d_acquire_pool(&config, &pool_) == ESP_OK && verify(target))
            return true;
        if (pool_) dma2d_release_pool(pool_);
        pool_ = nullptr;
        if (done_) vSemaphoreDelete(done_);
        heap_caps_free(space_);
        heap_caps_free(tx_);
        heap_caps_free(transfer_);
        return false;
    }

    bool enabled() const { return pool_ != nullptr; }
    int columnsPerCopy() const { return columns_; }

    void prepare(tab5tris::Pixel* target)
    {
        ESP_ERROR_CHECK(esp_cache_msync(target, tab5tris::screenWidth * tab5tris::screenHeight *
            sizeof(tab5tris::Pixel), ESP_CACHE_MSYNC_FLAG_DIR_M2C));
    }

    tab5tris::Pixel* staging() { return space_ + slot_ * columns_ * pixelsPerBlock; }

    void flushOverlay(tab5tris::Pixel* target, int first, int end)
    {
        auto* pixels = target + first * tab5tris::screenHeight;
        const auto bytes = (end - first) * tab5tris::screenHeight * sizeof(*pixels);
        ESP_ERROR_CHECK(esp_cache_msync(pixels, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M |
            ESP_CACHE_MSYNC_FLAG_INVALIDATE | ESP_CACHE_MSYNC_FLAG_UNALIGNED));
    }

    void copy(tab5tris::Pixel* target, int x, int y, int width, int height)
    {
        wait();
        ESP_ERROR_CHECK(enqueue(target, x, y, width, height));
    }

    void wait()
    {
        if (!busy_) return;
        ESP_ERROR_CHECK(xSemaphoreTake(done_, pdMS_TO_TICKS(100)) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT);
        busy_ = false;
    }

private:
    esp_err_t enqueue(tab5tris::Pixel* target, int x, int y, int width, int height)
    {
        auto* source = staging();
        ESP_ERROR_CHECK(esp_cache_msync(source, width * height * sizeof(*source),
            ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED));
        const int scanlines = height * outputScale;
        const int bytesPerRow = width * sizeof(*source);
        // Reuse each source row for all of its physical scanlines. The
        // destination descriptor scatters the stream into the portrait panel.
        for (int line = 0; line < scanlines; ++line) {
            auto& desc = tx_[line];
            desc = {};
            desc.buffer = source + line / outputScale * width;
            desc.vb_size = desc.hb_length = bytesPerRow;
            desc.owner = DMA2D_DESCRIPTOR_BUFFER_OWNER_DMA;
            desc.suc_eof = line == scanlines - 1;
            desc.next = desc.suc_eof ? nullptr : &tx_[line + 1];
        }
        rx_ = {};
        rx_.buffer = target;
        rx_.ha_length = tab5tris::screenHeight;
        rx_.va_size = tab5tris::screenWidth;
        rx_.hb_length = width;
        rx_.vb_size = scanlines;
        rx_.x = x;
        rx_.y = y;
        rx_.pbyte = DMA2D_DESCRIPTOR_PBYTE_2B0_PER_PIXEL;
        rx_.dma2d_en = rx_.suc_eof = 1;
        rx_.owner = DMA2D_DESCRIPTOR_BUFFER_OWNER_DMA;
        ESP_ERROR_CHECK(esp_cache_msync(tx_, scanlines * sizeof(*tx_),
            ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED));
        ESP_ERROR_CHECK(esp_cache_msync(&rx_, sizeof(rx_), ESP_CACHE_MSYNC_FLAG_DIR_C2M |
            ESP_CACHE_MSYNC_FLAG_INVALIDATE | ESP_CACHE_MSYNC_FLAG_UNALIGNED));
        const dma2d_trans_config_t config{
            .tx_channel_num = 1, .rx_channel_num = 1,
            .channel_flags = DMA2D_CHANNEL_FUNCTION_FLAG_SIBLING,
            .on_job_picked = startTransfer, .user_config = this,
        };
        const auto result = dma2d_enqueue(pool_, &config, transfer_);
        if (result != ESP_OK) return result;
        slot_ ^= 1;
        busy_ = true;
        return ESP_OK;
    }

    bool verify(tab5tris::Pixel* target)
    {
        constexpr int width = 32, height = 4;
        constexpr int x = 32, y = 16;
        for (int i = 0; i < width * height; ++i) staging()[i] = uint16_t(0x5284 + i * 17);
        prepare(target);
        if (enqueue(target, x, y, width, height) != ESP_OK) return false;
        if (xSemaphoreTake(done_, pdMS_TO_TICKS(100)) != pdTRUE) {
            if (dma2d_dequeue(pool_, transfer_) == ESP_ERR_NOT_FOUND) {
                bool yield = false;
                ESP_ERROR_CHECK(dma2d_force_end(transfer_, &yield));
            }
            busy_ = false;
            return false;
        }
        busy_ = false;
        for (int row = 0; row < height * outputScale; ++row) {
            auto* out = target + (y + row) * tab5tris::screenHeight + x;
            if (out[-1] || out[width]) return false;
            for (int i = 0; i < width; ++i) {
                if (out[i] != uint16_t(0x5284 + (row / outputScale * width + i) * 17)) return false;
            }
        }
        return true;
    }

    static bool startTransfer(uint32_t, const dma2d_trans_channel_info_t* channels, void* data)
    {
        auto& self = *static_cast<ScanoutCopy*>(data);
        dma2d_channel_handle_t tx = nullptr, rx = nullptr;
        for (int i = 0; i < 2; ++i) {
            if (channels[i].dir == DMA2D_CHANNEL_DIRECTION_TX) tx = channels[i].chan;
            else rx = channels[i].chan;
        }
        const dma2d_trigger_t from{DMA2D_TRIG_PERIPH_M2M, SOC_DMA2D_TRIG_PERIPH_M2M_TX};
        const dma2d_trigger_t to{DMA2D_TRIG_PERIPH_M2M, SOC_DMA2D_TRIG_PERIPH_M2M_RX};
        dma2d_connect(tx, &from);
        dma2d_connect(rx, &to);
        dma2d_rx_event_callbacks_t callbacks{.on_recv_eof = complete};
        dma2d_register_rx_event_callbacks(rx, &callbacks, self.done_);
        dma2d_set_desc_addr(tx, reinterpret_cast<intptr_t>(self.tx_));
        dma2d_set_desc_addr(rx, reinterpret_cast<intptr_t>(&self.rx_));
        dma2d_start(tx);
        dma2d_start(rx);
        return false;
    }

    static bool complete(dma2d_channel_handle_t, dma2d_event_data_t*, void* data)
    {
        BaseType_t wake = pdFALSE;
        xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(data), &wake);
        return wake == pdTRUE;
    }

    static constexpr int pixelsPerBlock = stripLines * stripsPerBand * stripLines * outputScale;
    alignas(64) dma2d_descriptor_t rx_{};
    dma2d_pool_handle_t pool_ = nullptr;
    dma2d_descriptor_t* tx_ = nullptr;
    dma2d_trans_t* transfer_ = nullptr;
    SemaphoreHandle_t done_ = nullptr;
    tab5tris::Pixel* space_ = nullptr;
    int columns_ = 0;
    int slot_ = 0;
    bool busy_ = false;
};
ScanoutCopy scanoutCopy;

uint32_t packPreferences()
{
    return static_cast<uint32_t>(brightness) |
           (static_cast<uint32_t>(speakerVolume.load(std::memory_order_relaxed)) << 8) |
           (static_cast<uint32_t>(dotFont) << 16);
}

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
void loadApotrisPreferences()
{
    savedPreferences = packPreferences();
    if (nvs_flash_init() != ESP_OK) return;
    nvs_handle_t prefs;
    if (nvs_open(preferencesNamespace, NVS_READONLY, &prefs) != ESP_OK) return;
    uint32_t packed;
    if (nvs_get_u32(prefs, "settings", &packed) == ESP_OK) {
        brightness = std::clamp(static_cast<int>(packed & 255), 1, 100);
        speakerVolume.store(std::min(static_cast<int>((packed >> 8) & 255), 100), std::memory_order_relaxed);
        dotFont = (packed >> 16) & 1;
        savedPreferences = packed;
    }
    nvs_close(prefs);
}

esp_err_t runApotris(Display& panel, const Tab5Settings& settings)
{
    display = &panel;
    flipLandscape = settings.rotateDisplay;
    deviceSettings = settings;
    tab5SetBrightness(brightness);
    // The launcher leaves the card in SPI mode across a warm restart.
    bsp_sdcard_cfg_t sdConfig{};
    storage = bsp_sdcard_sdspi_mount(&sdConfig) == ESP_OK;
    ESP_LOGI("apotris", "SD saves %s", storage ? "available" : "unavailable");
    esp_timer_create_args_t clock{};
    clock.callback = [](void* task) { xTaskNotifyGive(static_cast<TaskHandle_t>(task)); };
    gameTask = xTaskGetCurrentTaskHandle();
    clock.arg = gameTask;
    clock.name = "apotris_tick";
    ESP_ERROR_CHECK(esp_timer_create(&clock, &tickTimer));
    display->clear(0);
    ESP_ERROR_CHECK(display->present());
    const int cacheCaps = tab5hd::scale == 1 ? MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT : MALLOC_CAP_SPIRAM;
    rasterCache = static_cast<RasterBlock*>(heap_caps_calloc(blocksPerStrip * stripsPerFrame, sizeof(RasterBlock), cacheCaps));
    if (!rasterCache)
        rasterCache = static_cast<RasterBlock*>(heap_caps_calloc(blocksPerStrip * stripsPerFrame, sizeof(RasterBlock), MALLOC_CAP_SPIRAM));
    if (!rasterCache) return ESP_ERR_NO_MEM;
    display->clear(0);
    ESP_ERROR_CHECK(display->present());
    const bool dmaCopy = scanoutCopy.start(display->backBuffer());
    if constexpr (outputScale > 1) {
        display->clear(0);
        ESP_ERROR_CHECK(display->present());
    }
    ESP_LOGI("apotris", "Framebuffer copy %s", dmaCopy ? "2D DMA repeated rows verified" : "CPU");
    if (xTaskCreatePinnedToCore(displayWorker, "apotris_video", 4096, nullptr, 5, &displayTask, 0) != pdPASS)
        return ESP_ERR_NO_MEM;
    ESP_LOGI("apotris", "Starting Apotris %s", APOTRIS_VERSION);
    ESP_LOGI("apotris", "Demo delay %d s, demo sound level %d, rotation %d, FPS overlay %s",
             deviceSettings.demoDelaySeconds, deviceSettings.demoSoundLevel, displayRotation,
             deviceSettings.showFps ? "on" : "off");
    down = nativeKeys(takeKeyboard().keys.held | readGamepad().keys.held);
    return apotrisMain() == 0 ? ESP_OK : ESP_FAIL;
}
}

int tab5DemoDelayFrames() { return deviceSettings.demoDelaySeconds * 60; }
int tab5DemoSoundLevel() { return deviceSettings.demoSoundLevel; }
bool tab5SkipHighScoreName() { return deviceSettings.skipHighScoreName; }

void tab5WaitTick()
{
    if (startTime == 0) startTime = esp_timer_get_time();
    const int64_t deadline = startTime + frameNumber++ * 1000000 / 60;
    const int64_t wait = deadline - esp_timer_get_time();
    if (wait <= 0) return;
    ESP_ERROR_CHECK(esp_timer_start_once(tickTimer, wait));
    while (esp_timer_get_time() < deadline) {
        if (rendering && !transferPending.load(std::memory_order_acquire) && display->ready()) renderFrame();
        else ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30));
    }
}

extern "C" uint32_t* tab5VideoLine(int line)
{
    return tileStrip[line % stripLines];
}

extern "C" void tab5VideoLineReady(int line)
{
    const int count = line % stripLines + 1;
    if (count != stripLines && line + 1 != tab5hd::height) return;

    const auto start = esp_timer_get_time();
    const int strip = line / stripLines;
    const int band = strip / stripsPerBand;
    for (int column = 0; column < blocksPerStrip; ++column) {
        alignas(16) RasterBlock block{};
        for (int x = 0; x < stripLines; ++x) {
            for (int y = 0; y < count; ++y)
                block.columns[x][y] = tileStrip[y][column * stripLines + x];
        }
        auto& saved = rasterCache[column * stripsPerFrame + strip];
        if (std::memcmp(&saved, &block, sizeof(block)) == 0) continue;
        saved = block;
        dirtyStrips[0][band][column].set(strip % stripsPerBand);
        dirtyStrips[1][band][column].set(strip % stripsPerBand);
    }
    outputTime += esp_timer_get_time() - start;
    if (strip % stripsPerBand == stripsPerBand - 1 && strip + 1 < stripsPerFrame) {
        publishedBands.store(band + 1, std::memory_order_release);
        xTaskNotifyGive(displayTask);
    }
}

namespace {
size_t copyDirtyBand(int band, tab5tris::Pixel* dmaTarget)
{
    using tab5tris::Pixel;
    alignas(16) Pixel row[tab5tris::screenHeight];
    auto* target = display->backBuffer();
    auto& dirty = dirtyStrips[display->backBufferIndex()][band];
    const int bandStart = band * stripsPerBand;
    size_t copied = 0;
    for (int column = 0; column < blocksPerStrip;) {
        auto strips = dirty[column];
        if (strips.none()) { ++column; continue; }
        int columns = 1;
        if (dmaTarget) {
            while (columns < scanoutCopy.columnsPerCopy() && column + columns < blocksPerStrip &&
                   dirty[column + columns] == strips)
                ++columns;
        }
        for (int i = 0; i < columns; ++i) dirty[column + i].reset();
        const int left = column * stripLines;
        const int logicalColumns = columns * stripLines;
        const int physicalFirst = (flipLandscape ? tab5hd::width - left - logicalColumns : left) * outputScale;
        display->canvas().markColumnsDirty(physicalFirst, physicalFirst + logicalColumns * outputScale);
        for (int first = 0; first < stripsPerBand;) {
            if (!strips[first]) { ++first; continue; }
            int end = first + 1;
            while (end < stripsPerBand && strips[end]) ++end;
            const int y0 = (bandStart + first) * stripLines;
            const int y1 = std::min((bandStart + end) * stripLines, tab5hd::height);
            const int offset = (flipLandscape ? y0 : tab5hd::height - y1) * outputScale;
            const auto bytes = (y1 - y0) * outputScale * sizeof(Pixel);
            copied += bytes * outputScale * logicalColumns;
            const int rowWidth = (y1 - y0) * outputScale;
            for (int x = 0; x < logicalColumns; ++x) {
                const auto* source = rasterCache + (column + x / stripLines) * stripsPerFrame;
                const int rowOffset = flipLandscape ? logicalColumns - 1 - x : x;
                auto* expanded = dmaTarget ? scanoutCopy.staging() + rowOffset * rowWidth : row;
                for (int y = y0; y < y1; ++y) {
                    const int position = (flipLandscape ? y - y0 : y1 - 1 - y) * outputScale;
                    std::fill_n(expanded + position, outputScale, source[y / stripLines].columns[x % stripLines][y % stripLines]);
                }
                if (!dmaTarget) {
                    auto* dst = target + (physicalFirst + rowOffset * outputScale) * tab5tris::screenHeight + offset;
                    for (int copy = 0; copy < outputScale; ++copy)
                        std::memcpy(dst + copy * tab5tris::screenHeight, row, bytes);
                }
            }
            if (dmaTarget) scanoutCopy.copy(dmaTarget, offset, physicalFirst, rowWidth, logicalColumns);
            first = end;
        }
        column += columns;
    }
    return copied;
}

bool sameStatus(const HudStatus& a, const HudStatus& b)
{
    return a.battery.percent == b.battery.percent && a.battery.state == b.battery.state &&
           a.usb.keyboard == b.usb.keyboard && a.usb.gamepad == b.usb.gamepad &&
           a.controllerBars == b.controllerBars && a.batteryWarning == b.batteryWarning &&
           a.controllerLow == b.controllerLow &&
           a.showInputWarning == b.showInputWarning && a.font == b.font;
}

bool sameFps(const HudStatus& a, const HudStatus& b)
{
    return a.fpsTenths == b.fpsTenths && a.panelTenths == b.panelTenths && a.font == b.font;
}

bool showStatus(const HudStatus& status)
{
    return status.battery.percent >= 0 || status.usb.keyboard || status.usb.gamepad || status.controllerLow ||
           status.showInputWarning;
}

void restoreHud(int back, int left, int width)
{
    // Copy the cached scene back beneath a changed or disappearing mark.
    constexpr int blockSize = stripLines * outputScale;
    for (int strip = hudTop / blockSize; strip <= (hudTop + hudHeight - 1) / blockSize; ++strip)
        for (int column = left / blockSize; column <= (left + width - 1) / blockSize; ++column)
            dirtyStrips[back][strip / stripsPerBand][column].set(strip % stripsPerBand);
}

bool sampleDeviceStatus(bool activePlay, bool attractMode, int controllerPercent, int64_t now)
{
    const auto battery = tab5tris::tabletBattery();
    hud.usb = activePlay ? tab5tris::UsbInputPresence{} : tab5tris::usbInputPresence();
    const bool inputMissing = !activePlay && !hud.usb.keyboard && !hud.usb.gamepad;
    const bool batteryLow = battery.percent >= 0 && battery.percent <= lowBatteryPercent;
    const bool batteryAlert = batteryLow && battery.state != tab5tris::BatteryState::Charging;
    const int controllerBars = tab5tris::controllerBatteryBars(controllerPercent);
    const bool controllerAlert = (activePlay || hud.usb.gamepad) &&
                                 controllerBars >= 0 && controllerBars <= 1;
    // Existing alerts set the phase for any new alert that appears.
    static int64_t alertsSince = 0;
    const bool anyAlert = attractMode || batteryAlert || controllerAlert || inputMissing;
    if (!anyAlert) alertsSince = 0;
    else if (alertsSince == 0) alertsSince = now;
    const bool flashOn = anyAlert && ((now - alertsSince) / alertHalfPeriodUs) % 2 == 0;

    const bool showBattery = !activePlay || (batteryLow && (!batteryAlert || flashOn));
    hud.battery = showBattery ? battery : tab5tris::BatteryReading{};
    hud.batteryWarning = batteryAlert && flashOn;
    hud.showInputWarning = inputMissing && flashOn;
    hud.controllerLow = controllerAlert && flashOn;
    hud.controllerBars = hud.usb.gamepad || hud.controllerLow ? controllerBars : -1;
    hud.font = tab5FontTiles();
    return flashOn;
}

void sampleFps(const tab5tris::Scanout& scanout)
{
    if (deviceSettings.showFps) {
        static tab5tris::Scanout sample;
        if (hud.panelTenths < 0) sample = scanout;
        hud.panelTenths = std::lround(scanout.refreshHz() * 10);
        const auto elapsed = scanout.latestUs - sample.latestUs;
        if (elapsed >= 500'000) {
            const auto presented = scanout.presented - sample.presented;
            hud.fpsTenths = (presented * 10'000'000LL + elapsed / 2) / elapsed;
            sample = scanout;
        }
    } else {
        hud.fpsTenths = hud.panelTenths = -1;
    }
}

void renderFrame()
{
    if (flipLandscape != deviceSettings.rotateDisplay) {
        // The previous transfer is complete. Update both rendering paths together.
        flipLandscape = deviceSettings.rotateDisplay;
        tab5tris::displayRotation = flipLandscape ? 180 : 0;
        invalidateScanout();
    }
    renderStarted = esp_timer_get_time();
    outputTime = 0;
    const bool gameScene = dynamic_cast<GameScene*>(scene) != nullptr;
    const bool activePlay = gameScene && !paused && !demo && !replaying;
    const bool attractMode = gameScene && demo;
    renderScene = gameScene ? "game" : "menu";
    const auto scanout = display->scanout();
    const bool flashOn = sampleDeviceStatus(activePlay, attractMode, gamepadBattery, renderStarted);
    if (attractMode)
        aprint(flashOn ? "DEMO" : "    ", savefile->settings.aspectRatio == 0 ? 1 : 3, 1);
    sampleFps(scanout);
    const auto back = display->backBufferIndex();
    if (showStatus(drawnHud[back]) && !sameStatus(hud, drawnHud[back]))
        restoreHud(back, statusLeft, statusWidth);
    if (drawnHud[back].panelTenths >= 0 && !sameFps(hud, drawnHud[back]))
        restoreHud(back, fpsLeft, fpsWidth);
    publishedBands.store(0, std::memory_order_relaxed);
    transferPending.store(true, std::memory_order_release);
#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
    std::fill_n(tab5RasterCycles, 5, 0);
    tab5MosaicHeight = 0;
#endif
    TLN_UpdateFrame(0);
    rasterDone = esp_timer_get_time();
    fps = scanout.refreshHz();
    // The last publication also makes the frame timings visible to core 0.
    publishedBands.store(bandsPerFrame, std::memory_order_release);
    xTaskNotifyGive(displayTask);
}

void recordFrames(int64_t now, int64_t copyTime, size_t copied, const tab5tris::Scanout& scanout)
{
    static int64_t sampleStart = now;
    static uint32_t sampleBoundary = scanout.boundaries;
    static int64_t composeTime, transferTime, longest;
    static int64_t peakRaster, peakTail;
    static size_t peakBytes;
#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
    static uint32_t peakCycles[5];
    static int peakMosaicHeight;
#endif
    static uint64_t bytesWritten;
    static unsigned submitted;
    static const char* lastScene;
    if (renderScene != lastScene || resetFrameSample) {
        resetFrameSample = false;
        lastScene = renderScene;
        sampleStart = now;
        sampleBoundary = scanout.boundaries;
        composeTime = transferTime = longest = 0;
        bytesWritten = 0;
        submitted = 0;
        ESP_LOGI("apotris", "Presenting %s (%dx%d RGB565 scene, 1280x720 scanout)",
                 renderScene, tab5hd::width, tab5hd::height);
    }
    composeTime += rasterDone - renderStarted - outputTime;
    transferTime += outputTime + copyTime;
    bytesWritten += copied;
    if (now - renderStarted > longest) {
        longest = now - renderStarted;
        peakRaster = rasterDone - renderStarted;
        peakTail = now - rasterDone;
        peakBytes = copied;
#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
        std::copy_n(tab5RasterCycles, 5, peakCycles);
        peakMosaicHeight = tab5MosaicHeight;
#endif
    }
    if (++submitted == 288) {
        const uint32_t boundaries = scanout.boundaries - sampleBoundary;
        const uint32_t missed = boundaries > submitted - 1 ? boundaries - (submitted - 1) : 0;
        ESP_LOGI("apotris", "Frame submission %s %.2f fps, panel %.2f Hz, %" PRIu32
                 " missed scans, raster %.2f ms, scanout writes %.2f ms, %.0f KiB/frame, max %.2f ms", renderScene,
                 (submitted - 1) * 1000000.0 / (now - sampleStart), scanout.refreshHz(), missed,
                 composeTime / (1000.0 * submitted), transferTime / (1000.0 * submitted),
                 bytesWritten / (1024.0 * submitted), longest / 1000.0);
        if (missed) {
            ESP_LOGI("apotris", "Slowest frame %.0f KiB, %.2f ms through raster, %.2f ms after raster",
                peakBytes / 1024.0, peakRaster / 1000.0, peakTail / 1000.0);
#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
            const double cyclesPerMs = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1000.0;
            ESP_LOGI("apotris", "Raster breakdown ms %.2f background, %.2f sprites, %.2f foreground, %.2f priority sprites, %.2f tile cache, mosaic height %d",
                peakCycles[0] / cyclesPerMs, peakCycles[1] / cyclesPerMs, peakCycles[2] / cyclesPerMs,
                peakCycles[3] / cyclesPerMs, peakCycles[4] / cyclesPerMs, peakMosaicHeight);
#endif
        }
        sampleStart = now;
        sampleBoundary = scanout.boundaries;
        composeTime = transferTime = longest = 0;
        bytesWritten = 0;
        submitted = 1;
    }
}

bool dirtyAt(int first, int end, int left, int width)
{
    const int physical = flipLandscape ? tab5tris::screenWidth - left - width : left;
    return first < physical + width && end > physical && first < end;
}

constexpr auto hudInk = tab5tris::rgb(246, 244, 239);
constexpr auto hudShadow = tab5tris::rgb(24, 23, 35);
constexpr auto hudWarning = tab5tris::rgb(255, 178, 123);

void hudText(tab5tris::Canvas& canvas, int left, std::string_view text, tab5tris::Pixel color = hudInk)
{
    // Apotris stores each 8x8 glyph as packed 4-bit palette indices.
    constexpr int top = hudTop + (iconWidth - 8 * hudFontScale) / 2;
    for (const unsigned char letter : text) {
        if (letter != ' ') {
            const auto* glyph = hud.font + (letter - '!') * 32;
            for (int row = 0; row < 8; ++row) {
                for (int column = 0; column < 8; ++column) {
                    const int ink = (glyph[row * 4 + column / 2] >> (4 * (column % 2))) & 15;
                    if (ink) {
                        canvas.rect(left + column * hudFontScale, top + row * hudFontScale,
                                    hudFontScale, hudFontScale, ink == 3 ? hudShadow : color);
                    }
                }
            }
        }
        left += hudGlyphWidth;
    }
}

void hudIcon(tab5tris::Canvas& canvas, int left, const tab5tris::statusIcons::Icon& icon, tab5tris::Pixel color)
{
    for (int row = 0; row < 16; ++row) {
        auto dots = icon[row];
        while (dots) {
            const int column = __builtin_ctz(dots);
            const int x = left + column * iconPitch;
            const int y = hudTop + row * iconPitch;
            canvas.rect(x + 1, y + 1, 2, 2, hudShadow);
            canvas.rect(x, y, 2, 2, color);
            dots &= dots - 1;
        }
    }
}

void drawBattery(tab5tris::Canvas& canvas)
{
    using namespace tab5tris;
    using namespace statusIcons;
    const int level = hud.battery.percent;
    const bool charging = hud.battery.state == BatteryState::Charging;
    const auto& icon = charging ? batteryCharging : level >= 75 ? batteryFull : level >= 25 ? batteryHalf : batteryLow;
    const auto color = charging ? rgb(135, 240, 188) : hud.batteryWarning ? hudWarning : hudInk;
    hudIcon(canvas, statusLeft, icon, color);
    char percent[16];
    std::snprintf(percent, sizeof(percent), "%d%%", level);
    hudText(canvas, statusLeft + iconWidth + iconGap, percent, hud.batteryWarning ? hudWarning : hudInk);
}

void drawControllerBattery(tab5tris::Canvas& canvas, int left, int bars, tab5tris::Pixel color)
{
    const int top = hudTop + (iconWidth - gaugeHeight) / 2;
    for (int i = 0; i < tab5tris::controllerBatterySegments; ++i) {
        canvas.rect(left, top, gaugeSegmentWidth, gaugeHeight, color);
        if (i >= bars)
            canvas.rect(left + 2, top + 2, gaugeSegmentWidth - 4, gaugeHeight - 4, hudShadow);
        left += gaugeSegmentWidth + gaugeGap;
    }
}

bool drawStatusOverlay(int first, int end, const HudStatus& previous)
{
    if (!showStatus(hud) || (sameStatus(hud, previous) && !dirtyAt(first, end, statusLeft, statusWidth)))
        return false;

    using namespace tab5tris::statusIcons;
    auto& canvas = display->canvas();
    int left = statusLeft;
    if (hud.battery.percent >= 0) {
        drawBattery(canvas);
        left += batteryWidth;
    }
    if (hud.usb.keyboard) {
        hudIcon(canvas, left, keyboard, hudInk);
        left += iconWidth + iconGap;
    }
    if (hud.showInputWarning)
        hudIcon(canvas, left, gamepadDisconnected, hudWarning);
    if (hud.usb.gamepad || hud.controllerLow) {
        const auto color = hud.controllerLow ? hudWarning : hudInk;
        const bool gameplayWarning = hud.controllerLow && !hud.usb.gamepad;
        if (gameplayWarning) {
            canvas.rect(left, hudTop + gaugePadding, iconWidth + iconGap + gaugeWidth + 2 * gaugePadding,
                        iconWidth - 2 * gaugePadding, hudShadow);
            left += gaugePadding;
        }
        hudIcon(canvas, left, gamepad, color);
        if (hud.controllerBars >= 0)
            drawControllerBattery(canvas, left + iconWidth + iconGap, hud.controllerBars, color);
    }
    return true;
}

bool drawFpsOverlay(int first, int end, const HudStatus& previous)
{
    if (hud.panelTenths < 0 || (sameFps(hud, previous) && !dirtyAt(first, end, fpsLeft, fpsWidth)))
        return false;

    char text[32];
    const int length = hud.fpsTenths < 0 ? std::snprintf(text, sizeof(text), "--.- FPS") :
        std::snprintf(text, sizeof(text), "%d.%d/%d.%d FPS",
                      hud.fpsTenths / 10, hud.fpsTenths % 10, hud.panelTenths / 10, hud.panelTenths % 10);
    const int width = length * hudGlyphWidth;
    if (width <= 0 || width > fpsWidth)
        return false;
    hudText(display->canvas(), fpsRight - width, text);
    return true;
}

void displayWorker(void*)
{
    bool prepared[2]{};
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!transferPending.load(std::memory_order_acquire)) continue;
        int64_t copyTime = 0;
        size_t copied = 0;
        auto* dmaTarget = scanoutCopy.enabled() ? display->backBuffer() : nullptr;
        if (dmaTarget && !prepared[display->backBufferIndex()]) {
            scanoutCopy.prepare(dmaTarget);
            prepared[display->backBufferIndex()] = true;
        }
        for (int band = 0; band < bandsPerFrame; ++band) {
            while (publishedBands.load(std::memory_order_acquire) <= band)
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            const auto started = esp_timer_get_time();
            copied += copyDirtyBand(band, dmaTarget);
            copyTime += esp_timer_get_time() - started;
        }
        const auto waiting = esp_timer_get_time();
        scanoutCopy.wait();
        copyTime += esp_timer_get_time() - waiting;
        auto& canvas = display->canvas();
        const int first = canvas.firstColumn();
        const int end = canvas.endColumn();
        auto& previous = drawnHud[display->backBufferIndex()];
        // Flush the two HUD regions independently when DMA owns the scene.
        if (dmaTarget) canvas.resetDirty();
        if (drawStatusOverlay(first, end, previous) && dmaTarget) {
            scanoutCopy.flushOverlay(dmaTarget, canvas.firstColumn(), canvas.endColumn());
            canvas.resetDirty();
        }
        if (drawFpsOverlay(first, end, previous) && dmaTarget) {
            scanoutCopy.flushOverlay(dmaTarget, canvas.firstColumn(), canvas.endColumn());
            canvas.resetDirty();
        }
        previous = hud;
        // An unchanged back buffer can differ from the visible buffer.
        if (display->canvas().firstColumn() >= display->canvas().endColumn())
            display->canvas().markColumnsDirty(0, 1);
        const auto submitting = esp_timer_get_time();
        ESP_ERROR_CHECK(display->submit());
        const auto now = esp_timer_get_time();
        recordFrames(now, copyTime + now - submitting, copied, display->scanout());
        transferPending.store(false, std::memory_order_release);
        xTaskNotifyGive(gameTask);
    }
}
}

void key_poll()
{
    const auto keyboard = tab5tris::takeKeyboard();
    const auto pad = tab5tris::readGamepad();
    static uint32_t previousReports = 0;
    static int64_t reportTime = 0;
    const int64_t now = esp_timer_get_time();
    static bool wasConnected = false;
    static uint16_t previousVendor = 0;
    static uint16_t previousProduct = 0;
    if (!pad.connected || !wasConnected || pad.vendor != previousVendor ||
        pad.product != previousProduct || pad.reports < previousReports) {
        previousReports = pad.reports;
        reportTime = now;
        gamepadRate = -1;
    } else if (now - reportTime >= 1000000) {
        gamepadRate = static_cast<int>((pad.reports - previousReports) * 1000000LL / (now - reportTime));
        reportTime = now;
        previousReports = pad.reports;
    }
    wasConnected = pad.connected;
    previousVendor = pad.vendor;
    previousProduct = pad.product;
    gamepadBattery = pad.connected ? pad.battery : -1;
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

int tab5GamepadRate() { return gamepadRate; }
int tab5GamepadBattery() { return gamepadBattery; }

int tab5Brightness() { return brightness; }

void tab5SetBrightness(int percent)
{
    const int value = std::clamp(percent, 1, 100);
    if (bsp_display_brightness_set(value) == ESP_OK)
        brightness = value;
}

int tab5Volume() { return speakerVolume.load(std::memory_order_relaxed); }

void tab5SetVolume(int percent)
{
    speakerVolume.store(std::clamp(percent, 0, 100), std::memory_order_relaxed);
}

bool tab5DotFont() { return dotFont; }

const u8* tab5FontTiles() { return dotFont ? tab5_dot_font_bin : font1tiles_bin; }

void tab5SetDotFont(bool enabled)
{
    if (dotFont == enabled) return;
    dotFont = enabled;
    loadTiles(2, 1, tab5FontTiles(), font1tiles_bin_size / 32);
}

bool tab5SavePreferences()
{
    const auto deviceResult = tab5tris::saveTab5Settings(deviceSettings);
    if (deviceResult != ESP_OK)
        ESP_LOGW("apotris", "Couldn't save device settings: %s", esp_err_to_name(deviceResult));
    const uint32_t packed = packPreferences();
    if (packed == savedPreferences) return deviceResult == ESP_OK;
    nvs_handle_t prefs;
    auto err = nvs_open(preferencesNamespace, NVS_READWRITE, &prefs);
    if (err == ESP_OK) {
        err = nvs_set_u32(prefs, "settings", packed);
        if (err == ESP_OK) err = nvs_commit(prefs);
        nvs_close(prefs);
    }
    if (err == ESP_OK) savedPreferences = packed;
    else ESP_LOGW("apotris", "Couldn't save Tab5 settings: %s", esp_err_to_name(err));
    return deviceResult == ESP_OK && err == ESP_OK;
}

bool tab5RestoreDefaultPreferences()
{
    if (!tab5ApplySettings(tab5tris::Tab5Settings{})) return false;
    tab5SetBrightness(defaultBrightness);
    tab5SetVolume(defaultVolume);
    tab5SetDotFont(true);
    return tab5SavePreferences() && brightness == defaultBrightness;
}

const tab5tris::Tab5Settings& tab5Settings() { return deviceSettings; }

bool tab5ApplySettings(const tab5tris::Tab5Settings& settings)
{
    if (settings.chargeEnabled != deviceSettings.chargeEnabled &&
        tab5tris::setBatteryCharging(settings.chargeEnabled) != ESP_OK) return false;
    deviceSettings = settings;
    return true;
}

void tab5ButtonTest()
{
    while (transferPending.load(std::memory_order_acquire) || !display->ready())
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30));
    const tab5tris::ButtonTestOverlay overlay{
        [](int64_t now, int controllerPercent) {
            const auto previous = hud;
            sampleDeviceStatus(false, false, controllerPercent, now);
            return !sameStatus(hud, previous);
        },
        [] { drawStatusOverlay(0, tab5tris::screenWidth, {}); },
    };
    const auto result = tab5tris::runButtonTest(*display, overlay);
    if (result != ESP_OK)
        ESP_LOGW("apotris", "Button Test stopped: %s", esp_err_to_name(result));
    invalidateScanout();
    // Resume the game clock and discard inputs consumed by the diagnostic.
    startTime = frameNumber = 0;
    resetFrameSample = true;
    hud.fpsTenths = hud.panelTenths = -1;
    down = nativeKeys(tab5tris::takeKeyboard().keys.held | tab5tris::readGamepad().keys.held);
    hit = released = 0;
}

void windowInit() {}
bool closed() { return running; }
void quit() { running = false; }
void refreshWindowSize() {}
void toggleRendering(bool enabled) { rendering = enabled; }
void initRumble() {}
void rumbleOutput(uint16_t strength) { tab5tris::setProtocolGamepadRumble(demo ? 0 : strength); }
void rumbleStop() { tab5tris::setProtocolGamepadRumble(0); }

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
