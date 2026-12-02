// SPDX-License-Identifier: AGPL-3.0-only
#include "platform.hpp"
#include "def.h"
#include "effects.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "bsp/m5stack_tab5.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

extern const uint8_t pcm[] asm("_binary_effects_pcm_start");

namespace {
struct Sound {
    int effect;
    int volume;
    uint32_t step;
};

struct Voice {
    const int16_t* samples = nullptr;
    unsigned count = 0;
    uint64_t position = 0;
    uint32_t step = 0;
    int volume = 0;

    bool running() const { return (position >> 16) < count; }
};

QueueHandle_t queue;
constexpr unsigned sampleRate = 22050;

void mixer(void*)
{
    auto speaker = bsp_audio_codec_speaker_init();
    esp_codec_dev_sample_info_t format{};
    format.sample_rate = sampleRate;
    format.channel = 2;
    format.bits_per_sample = 16;
    if (!speaker || esp_codec_dev_open(speaker, &format) != ESP_CODEC_DEV_OK) {
        ESP_LOGE("apotris", "Unable to open Tab5 speaker for sound effects");
        vTaskDelete(nullptr);
        return;
    }
    int master = tab5Volume();
    esp_codec_dev_set_out_vol(speaker, master);
    std::array<Voice, 4> voices{};
    std::array<int16_t, 256 * 2> output{};
    ESP_LOGI("apotris", "Apotris sound effects ready on Tab5 speaker");
    while (true) {
        const bool busy = std::any_of(voices.begin(), voices.end(), [](const Voice& v) { return v.running(); });
        Sound sound;
        if (xQueueReceive(queue, &sound, busy ? 0 : portMAX_DELAY) == pdTRUE) {
            do {
                auto voice = std::find_if(voices.begin(), voices.end(), [](const Voice& v) { return !v.running(); });
                if (voice == voices.end()) voice = voices.begin();
                const auto range = effectRanges[sound.effect];
                *voice = {reinterpret_cast<const int16_t*>(pcm) + range.offset,
                          range.samples, 0, sound.step, sound.volume};
            } while (xQueueReceive(queue, &sound, 0) == pdTRUE);
        }
        const int selectedVolume = tab5Volume();
        if (selectedVolume != master && esp_codec_dev_set_out_vol(speaker, selectedVolume) == ESP_CODEC_DEV_OK)
            master = selectedVolume;
        for (size_t i = 0; i < output.size(); i += 2) {
            int value = 0;
            for (auto& voice : voices) {
                if (!voice.running()) continue;
                value += voice.samples[voice.position >> 16] * voice.volume / 10;
                voice.position += voice.step;
            }
            output[i] = output[i + 1] = std::clamp(value, -32768, 32767);
        }
        if (esp_codec_dev_write(speaker, output.data(), sizeof(output)) != ESP_CODEC_DEV_OK)
            vTaskDelay(pdMS_TO_TICKS(10));
    }
}
}

void tab5StartAudio()
{
    queue = xQueueCreate(12, sizeof(Sound));
    if (queue && xTaskCreatePinnedToCore(mixer, "apotris_sfx", 4096, nullptr, 6, nullptr, 0) != pdPASS) {
        vQueueDelete(queue);
        queue = nullptr;
    }
}

void sfxRate(int effect, float speed)
{
    if (!queue || !savefile || effect < 0 || effect >= static_cast<int>(std::size(effectRanges))) return;
    const int volume = savefile->settings.sfxVolume;
    if (volume <= 0) return;
    const Sound sound{effect, std::min(volume, 10), static_cast<uint32_t>(std::clamp(speed, 0.1f, 4.0f) * 65536)};
    xQueueSend(queue, &sound, 0);
}

void sfx(int effect) { sfxRate(effect, 1.0f); }

Songs songs;
int currentMenu = 0;
int currentlyPlayingSong = -1;
int getNextSong(int, int) { return -1; }

void setMusicTempo(int) {}
void setMusicVolume(int) {}
void startSong(int, bool) {}
void stopSong() {}
void pauseSong() {}
void resumeSong() {}
std::string getSongName(int) { return {}; }

void playSong(int, int) {}
void playSongRandom(int) {}
void playNextSong() {}
std::string getDisplayTrackName(int) { return {}; }
void toggleSong(int, int, bool) {}
bool getSongState(int, int) { return false; }
void checkSongs() { savefile->settings.volume = 0; }
void stopMusic() {}
