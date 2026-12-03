// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>

#include "tab5_platform.hpp"

namespace tab5tris {

enum class LevelSetting { Brightness, Volume };
constexpr int maximumSettingLevel = 9;

constexpr int levelForPercent(int percent)
{
    return (percent * maximumSettingLevel + 50) / 100;
}

inline int settingLevel(LevelSetting setting)
{
    return levelForPercent(setting == LevelSetting::Brightness ? tab5Brightness() : tab5Volume());
}

inline bool adjustSettingLevel(LevelSetting setting, int direction)
{
    const bool brightness = setting == LevelSetting::Brightness;
    const auto read = brightness ? tab5Brightness : tab5Volume;
    const auto set = brightness ? tab5SetBrightness : tab5SetVolume;
    const int before = read();
    const int level = std::clamp(levelForPercent(before) + direction, 0, maximumSettingLevel);
    const int percent = brightness && level == 0 ? 1 :
        (level * 100 + maximumSettingLevel / 2) / maximumSettingLevel;
    if (percent == before) return false;
    set(percent);
    return read() != before;
}

}
