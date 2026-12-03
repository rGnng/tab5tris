// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

namespace tab5tris {

constexpr int maximumSettingLevel = 9;

constexpr int levelForPercent(int percent)
{
    return (percent * maximumSettingLevel + 50) / 100;
}

constexpr int percentForLevel(int level)
{
    return (level * 100 + maximumSettingLevel / 2) / maximumSettingLevel;
}

}
