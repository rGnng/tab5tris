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
#include "display.hpp"
#include "usb_input.hpp"

#include "bsp/m5stack_tab5.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "font1tiles_bin.h"
#include "tab5_dot_font_bin.h"
#include "nvs_flash.h"

namespace {
tab5tris::Display* display;
uint32_t down, hit, released;
bool running = true;
bool rendering = true;
bool storage;
int64_t startTime;
int64_t frameNumber;
esp_timer_handle_t tickTimer;
int brightness = 60;
int gamepadRate = -1;
int gamepadBattery = -1;
std::atomic<int> speakerVolume{70};
bool dotFont = true;
uint32_t savedPreferences;
constexpr const char* preferencesNamespace = "apotris_tab5";
constexpr int stripLines = 8;
constexpr int outputScale = tab5tris::screenWidth / tab5hd::width;
constexpr bool flipLandscape = tab5tris::displayRotation == 180;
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
std::atomic<bool> transferPending;
std::atomic<int> publishedBands;
TaskHandle_t gameTask;
TaskHandle_t displayTask;
const char* renderScene;
void renderFrame();
void displayWorker(void*);

uint32_t packPreferences()
{
    return static_cast<uint32_t>(brightness) |
           (static_cast<uint32_t>(speakerVolume.load(std::memory_order_relaxed)) << 8) |
           (static_cast<uint32_t>(dotFont) << 16);
}

void loadPreferences()
{
    savedPreferences = packPreferences();
    if (nvs_flash_init() != ESP_OK) return;
    nvs_handle_t prefs;
    if (nvs_open(preferencesNamespace, NVS_READONLY, &prefs) != ESP_OK) return;
    uint32_t packed;
    if (nvs_get_u32(prefs, "settings", &packed) == ESP_OK) {
        brightness = std::clamp(static_cast<int>(packed & 255), 5, 100);
        speakerVolume.store(std::min(static_cast<int>((packed >> 8) & 255), 100), std::memory_order_relaxed);
        dotFont = (packed >> 16) & 1;
        savedPreferences = packed;
    }
    nvs_close(prefs);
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
esp_err_t runApotris(Display& panel)
{
    display = &panel;
    loadPreferences();
    tab5SetBrightness(brightness);
    storage = bsp_sdcard_mount() == ESP_OK;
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
    if (xTaskCreatePinnedToCore(displayWorker, "apotris_video", 4096, nullptr, 5, &displayTask, 0) != pdPASS)
        return ESP_ERR_NO_MEM;
    ESP_LOGI("apotris", "Starting Apotris %s", APOTRIS_VERSION);
#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
    ESP_LOGI("apotris", "Debug FPS overlay enabled");
#endif
    return apotrisMain() == 0 ? ESP_OK : ESP_FAIL;
}
}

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
void copyDirtyBand(int band)
{
    using tab5tris::Pixel;
    alignas(16) Pixel row[tab5tris::screenHeight];
    auto* target = display->backBuffer();
    auto& dirty = dirtyStrips[display->backBufferIndex()][band];
    const int bandStart = band * stripsPerBand;
    for (int column = 0; column < blocksPerStrip; ++column) {
        auto strips = dirty[column];
        if (strips.none()) continue;
        dirty[column].reset();
        const int left = column * stripLines;
        const int physicalFirst = (flipLandscape ? tab5hd::width - left - stripLines : left) * outputScale;
        display->canvas().markColumnsDirty(physicalFirst, physicalFirst + stripLines * outputScale);
        const auto* source = rasterCache + column * stripsPerFrame;
        for (int first = 0; first < stripsPerBand;) {
            if (!strips[first]) { ++first; continue; }
            int end = first + 1;
            while (end < stripsPerBand && strips[end]) ++end;
            const int y0 = (bandStart + first) * stripLines;
            const int y1 = std::min((bandStart + end) * stripLines, tab5hd::height);
            const int offset = (flipLandscape ? y0 : tab5hd::height - y1) * outputScale;
            const auto bytes = (y1 - y0) * outputScale * sizeof(Pixel);
            for (int x = 0; x < stripLines; ++x) {
                for (int y = y0; y < y1; ++y) {
                    const int position = (flipLandscape ? y - y0 : y1 - 1 - y) * outputScale;
                    std::fill_n(row + position, outputScale, source[y / stripLines].columns[x][y % stripLines]);
                }
                const int line = physicalFirst + (flipLandscape ? stripLines - 1 - x : x) * outputScale;
                auto* dst = target + line * tab5tris::screenHeight + offset;
                for (int copy = 0; copy < outputScale; ++copy)
                    std::memcpy(dst + copy * tab5tris::screenHeight, row, bytes);
            }
            first = end;
        }
    }
}

void renderFrame()
{
    renderStarted = esp_timer_get_time();
    outputTime = 0;
    renderScene = dynamic_cast<GameScene*>(scene) ? "game" : dynamic_cast<TitleScene*>(scene) ? "title" : "menu";
    publishedBands.store(0, std::memory_order_relaxed);
    transferPending.store(true, std::memory_order_release);
    TLN_UpdateFrame(0);
    rasterDone = esp_timer_get_time();
    fps = display->scanout().refreshHz();
    // The last publication also makes the frame timings visible to core 0.
    publishedBands.store(bandsPerFrame, std::memory_order_release);
    xTaskNotifyGive(displayTask);
}

void recordFrames(int64_t now, int64_t copyTime, const tab5tris::Scanout& scanout)
{
    static int64_t sampleStart = now;
    static uint32_t sampleBoundary = scanout.boundaries;
    static int64_t composeTime, transferTime, longest;
    static unsigned submitted;
    static const char* lastScene;
    if (renderScene != lastScene) {
        lastScene = renderScene;
        sampleStart = now;
        sampleBoundary = scanout.boundaries;
        composeTime = transferTime = longest = 0;
        submitted = 0;
        ESP_LOGI("apotris", "Presenting %s (%dx%d RGB565 scene, 1280x720 scanout)",
                 renderScene, tab5hd::width, tab5hd::height);
    }
    composeTime += rasterDone - renderStarted - outputTime;
    transferTime += outputTime + copyTime;
    longest = std::max(longest, now - renderStarted);
    if (++submitted == 288) {
        const uint32_t boundaries = scanout.boundaries - sampleBoundary;
        const uint32_t missed = boundaries > submitted - 1 ? boundaries - (submitted - 1) : 0;
        ESP_LOGI("apotris", "Frame submission %s %.2f fps, panel %.2f Hz, %" PRIu32
                 " missed scans, raster %.2f ms, scanout writes %.2f ms, max %.2f ms", renderScene,
                 (submitted - 1) * 1000000.0 / (now - sampleStart), scanout.refreshHz(), missed,
                 composeTime / (1000.0 * submitted), transferTime / (1000.0 * submitted), longest / 1000.0);
        sampleStart = now;
        sampleBoundary = scanout.boundaries;
        composeTime = transferTime = longest = 0;
        submitted = 1;
    }
}

#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
void drawFpsOverlay()
{
    using namespace tab5tris;
    const auto scanout = display->scanout();
    static auto sample = scanout;
    static char text[32] = "FPS ...";
    static unsigned revision = 1;
    static unsigned painted[2];
    if (scanout.latestUs - sample.latestUs >= 500'000) {
        const double rate = (scanout.presented - sample.presented) * 1'000'000.0 /
                            (scanout.latestUs - sample.latestUs);
        char updated[sizeof(text)];
        std::snprintf(updated, sizeof(updated), "FPS %4.1F / %4.1F", rate, scanout.refreshHz());
        if (std::strcmp(text, updated) != 0) {
            std::strcpy(text, updated);
            ++revision;
        }
        sample = scanout;
    }
    constexpr int left = screenWidth - 222;
    constexpr int width = 210;
    constexpr int first = flipLandscape ? screenWidth - left - width : left;
    auto& canvas = display->canvas();
    auto& backRevision = painted[display->backBufferIndex()];
    if (backRevision == revision && (canvas.firstColumn() >= first + width || canvas.endColumn() <= first))
        return;
    canvas.rect(left, 12, width, 24, rgb(8, 14, 20));
    canvas.text(left + 8, 17, 2, rgb(225, 246, 235), text);
    backRevision = revision;
}
#endif

void displayWorker(void*)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!transferPending.load(std::memory_order_acquire)) continue;
        int64_t copyTime = 0;
        for (int band = 0; band < bandsPerFrame; ++band) {
            while (publishedBands.load(std::memory_order_acquire) <= band)
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            const auto started = esp_timer_get_time();
            copyDirtyBand(band);
            copyTime += esp_timer_get_time() - started;
        }
#ifdef CONFIG_TAB5TRIS_DEBUG_FPS
        drawFpsOverlay();
#endif
        // An unchanged back buffer can differ from the visible buffer.
        if (display->canvas().firstColumn() >= display->canvas().endColumn())
            display->canvas().markColumnsDirty(0, 1);
        const auto submitting = esp_timer_get_time();
        ESP_ERROR_CHECK(display->submit());
        const auto now = esp_timer_get_time();
        recordFrames(now, copyTime + now - submitting, display->scanout());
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
    const int value = std::clamp(percent, 5, 100);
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

void tab5SavePreferences()
{
    const uint32_t packed = packPreferences();
    if (packed == savedPreferences) return;
    nvs_handle_t prefs;
    auto err = nvs_open(preferencesNamespace, NVS_READWRITE, &prefs);
    if (err == ESP_OK) {
        err = nvs_set_u32(prefs, "settings", packed);
        if (err == ESP_OK) err = nvs_commit(prefs);
        nvs_close(prefs);
    }
    if (err == ESP_OK) savedPreferences = packed;
    else ESP_LOGW("apotris", "Couldn't save Tab5 settings: %s", esp_err_to_name(err));
}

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
