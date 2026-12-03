// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

class Save;

namespace tab5tris {

void loadGameSettings(Save& save, bool importLegacy);
bool saveGameSettings(const Save& save);

}
