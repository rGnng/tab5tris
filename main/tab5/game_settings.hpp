// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

class Save;
struct Settings;
Settings upstreamGameDefaults();

namespace tab5tris {

void applyTab5GameDefaults(Settings& settings);
bool saveDefaultPreset(Save& save, bool tab5Preset);
void loadGameSettings(Save& save, bool importLegacy);
bool saveGameSettings(const Save& save);

}
