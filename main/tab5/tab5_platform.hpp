// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "liba_pc.h"
#include "audio_files.h"
#include "../tab5_settings.hpp"
#include <map>
#define PLATFORM 7

enum : uint32_t {
    KEY_LEFT = 1 << 0,
    KEY_RIGHT = 1 << 1,
    KEY_DOWN = 1 << 2,
    KEY_UP = 1 << 3,
    KEY_A = 1 << 4,
    KEY_B = 1 << 5,
    KEY_L = 1 << 6,
    KEY_R = 1 << 7,
    KEY_START = 1 << 8,
    KEY_SELECT = 1 << 9,
    KEY_CONFIRM = 1 << 10,
    KEY_RESET = 1 << 11,
    KEY_180 = 1 << 12,
    KEY_FULL = 0x1fff,
};

void windowInit();
void key_poll();
uint32_t keys_raw();
uint32_t key_is_down(uint32_t mask);
uint32_t key_hit(uint32_t mask);
uint32_t key_released(uint32_t mask);
uint32_t key_first();
extern std::map<int, std::string> keyToString;

void tab5WaitTick();
int tab5DemoDelayFrames();
int tab5DemoSoundLevel();
bool tab5SkipHighScoreName();
int apotrisMain();
extern int rowStart;
extern int rowEnd;

int tab5Brightness();
void tab5SetBrightness(int percent);
int tab5Volume();
void tab5SetVolume(int percent);
bool tab5DotFont();
void tab5SetDotFont(bool enabled);
const u8* tab5FontTiles();
bool tab5SavePreferences();
bool tab5RestoreDefaultPreferences();
const tab5tris::Tab5Settings& tab5Settings();
bool tab5ApplySettings(const tab5tris::Tab5Settings& settings);
void tab5ButtonTest();

int tab5GamepadRate();
int tab5GamepadBattery();
