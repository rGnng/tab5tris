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
#include "esp_timer.h"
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
constexpr uint32_t headphoneDetect = IO_EXPANDER_PIN_NUM_7;
constexpr int64_t pollIntervalUs = 10000;
constexpr int64_t speakerDelayUs = 100000;

class JackSwitch {
public:
    void start(esp_codec_dev_handle_t codec)
    {
        codec_ = codec;
        expander_ = bsp_io_expander_init();
        // The BSP enables the amplifier when it opens the codec. Disable
        // it before the first PCM write and before setting up jack sensing.
        if (bsp_feature_enable(BSP_FEATURE_SPEAKER, false) != ESP_OK)
            ESP_LOGW("apotris", "Could not mute the speaker during audio initialization");
        if (!expander_ ||
            esp_io_expander_set_dir(expander_, headphoneDetect, IO_EXPANDER_INPUT) != ESP_OK ||
            esp_io_expander_set_pullupdown(expander_, headphoneDetect, IO_EXPANDER_PULL_NONE) != ESP_OK) {
            expander_ = nullptr;
            ESP_LOGW("apotris", "Headphone detection unavailable");
            return;
        }
        poll();
    }

    void poll()
    {
        const int64_t now = esp_timer_get_time();
        if (!expander_ || now < nextPoll_) return;
        nextPoll_ = now + pollIntervalUs;
        uint32_t pins = 0;
        const bool valid = esp_io_expander_get_level(expander_, headphoneDetect | BSP_SPEAKER_EN, &pins) == ESP_OK;
        const bool unplugged = valid && !(pins & headphoneDetect);
        const int jackState = !valid ? -1 : unplugged ? 0 : 1;
        if (jackState != jackState_) {
            jackState_ = jackState;
            ESP_LOGI("apotris", "3.5 mm jack %s", !valid ? "unreadable" : unplugged ? "unplugged" : "plugged in");
        }
        if (!unplugged) {
            unpluggedSince_ = 0;
        } else if (!unpluggedSince_) {
            unpluggedSince_ = now;
        }
        const bool speakerOn = unplugged && now - unpluggedSince_ >= speakerDelayUs;
        // Both outputs share the DAC signal. Hold it quiet while the
        // speaker amplifier shuts down, then resume playback on the jack.
        if (!unplugged && valid && (pins & BSP_SPEAKER_EN) && !mutedUntil_ &&
            esp_codec_dev_set_out_mute(codec_, true) == ESP_CODEC_DEV_OK)
            mutedUntil_ = now + speakerDelayUs;
        if (!valid || bool(pins & BSP_SPEAKER_EN) != speakerOn) {
            if (esp_io_expander_set_level(expander_, BSP_SPEAKER_EN, speakerOn) != ESP_OK ||
                esp_io_expander_get_level(expander_, BSP_SPEAKER_EN, &pins) != ESP_OK ||
                bool(pins & BSP_SPEAKER_EN) != speakerOn) return;
        }
        if (mutedUntil_ && now >= mutedUntil_ &&
            esp_codec_dev_set_out_mute(codec_, false) == ESP_CODEC_DEV_OK)
            mutedUntil_ = 0;
        if (speakerOn != speakerOn_ || !reported_) {
            speakerOn_ = speakerOn;
            reported_ = true;
            ESP_LOGI("apotris", "Speaker amp %s", speakerOn ? "enabled" : "muted");
        }
    }

private:
    esp_io_expander_handle_t expander_ = nullptr;
    esp_codec_dev_handle_t codec_ = nullptr;
    int64_t nextPoll_ = 0;
    int64_t unpluggedSince_ = 0;
    int64_t mutedUntil_ = 0;
    int jackState_ = -2;
    bool speakerOn_ = false;
    bool reported_ = false;
};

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
    JackSwitch jack;
    jack.start(speaker);
    int master = tab5Volume();
    esp_codec_dev_set_out_vol(speaker, master);
    std::array<Voice, 4> voices{};
    std::array<int16_t, 256 * 2> output{};
    ESP_LOGI("apotris", "Apotris sound effects ready");
    while (true) {
        const bool busy = std::any_of(voices.begin(), voices.end(), [](const Voice& v) { return v.running(); });
        jack.poll();
        Sound sound;
        const bool queued = xQueueReceive(queue, &sound, busy ? 0 : pdMS_TO_TICKS(10)) == pdTRUE;
        if (!busy && !queued) continue;
        if (queued) {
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
