// SPDX-License-Identifier: AGPL-3.0-only
#include "platform.hpp"
#include "def.h"
#include "game_settings.hpp"
#include "nvs.h"
#include "options.hpp"
#include "rumblePatterns.hpp"
#include "scene.hpp"
#include "sceneAudio.hpp"
#include "sceneColorEditor.hpp"
#include "sceneControls.hpp"
#include "sceneGameplay.hpp"
#include "sceneGraphics.hpp"
#include "sceneHandling.hpp"
#include "sceneModes.hpp"
#include "sceneSaving.hpp"
#include "sceneStats.hpp"
#include "skinEditor.hpp"
#include "font1tiles_bin.h"
#include "tab5_dot_font_bin.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <vector>

int onRecord();

namespace {
std::string_view test, target;
std::string_view sprintNameCase;
int frame;
int firstGameFrame = -1;
bool sprintFinishPrepared;
SaveEntry savedSprintRecord{};
int reachedMenu = -1;
int creditLinkY;
int scoreBoardFrame = -1;
int progressSaves;
bool skipHighScoreName;
int pauseFrame = -1;
int pausedTimer;
int resumeFrame = -1;
int quitConfirmedAt = -1;
bool requestedPause;
bool passed;
bool leavingOptions;
int savedPreferences;
int settingsPass;
int settingsWrites;
int settingsAttempts;
bool editedHandling;
std::vector<uint8_t> settingsBlob, pendingSettingsBlob;
uint16_t lastRumble;
uint32_t keys, previousKeys;
int brightness = 60, volume = 70;
bool dotFont = true;
tab5tris::Tab5Settings deviceSettings;
int buttonTestRuns;
bool sawCompactSettings, sawTenTab5Rows, sawLastTab5Row;
std::array<uint32_t, tab5hd::width * tab5hd::height> pixels;

struct MenuAdjustment {
    std::string_view option;
    uint32_t key;
    int percent;
    int level;
};
constexpr MenuAdjustment adjustments[]{
    {"Brightness", KEY_LEFT, 1, 0},
    {"Brightness", KEY_LEFT, 1, 0},
    {"Brightness", KEY_CONFIRM, 1, 0},
    {"Brightness", KEY_RIGHT, 11, 1},
    {"Brightness", KEY_RIGHT, 22, 2},
    {"Volume", KEY_LEFT, 0, 0},
    {"Volume", KEY_LEFT, 0, 0},
    {"Volume", KEY_RIGHT, 11, 1},
    {"Volume", KEY_RIGHT, 22, 2},
    {"Volume", KEY_RIGHT, 33, 3},
    {"Volume", KEY_RIGHT, 44, 4},
    {"Volume", KEY_RIGHT, 56, 5},
    {"Volume", KEY_RIGHT, 67, 6},
    {"Volume", KEY_RIGHT, 78, 7},
    {"Volume", KEY_RIGHT, 89, 8},
    {"Volume", KEY_RIGHT, 100, 9},
    {"Volume", KEY_RIGHT, 100, 9},
};
size_t adjustmentIndex;
int adjustmentFrame = -1;

void expect(bool condition, const char* message)
{
    if (condition) return;
    std::fprintf(stderr, "%.*s %.*s, frame %d: %s\n", int(test.size()), test.data(),
                 int(target.size()), target.data() ? target.data() : "", frame, message);
    std::exit(1);
}

uint64_t videoHash()
{
    uint64_t hash = 14695981039346656037ull;
    for (uint32_t pixel : pixels) {
        hash ^= pixel & 0xffff;
        hash *= 1099511628211ull;
    }
    return hash;
}

bool mainMenuTarget()
{
    return target == "Stats" || target == "Skin Editor" ||
           target == "Color Editor" || target == "Credits";
}

bool selectedScreen()
{
    if (!scene) return false;
    if (target == "Stats") return dynamic_cast<StatScene*>(scene);
    if (target == "Skin Editor") return dynamic_cast<EditorScene*>(scene);
    if (target == "Color Editor") return dynamic_cast<ColorSelectorScene*>(scene);
    if (target == "Credits") return dynamic_cast<CreditsScene*>(scene);
    if (target == "Tab5") return dynamic_cast<Tab5OptionsScene*>(scene);
    if (target == "Defaults") return dynamic_cast<SettingsDefaultsScene*>(scene);
    if (target == "Graphics") return dynamic_cast<GraphicsScene*>(scene);
    if (target == "Audio") return dynamic_cast<AudioOptionScene*>(scene);
    if (target == "Controls") return dynamic_cast<ControlOptionScene*>(scene);
    if (target == "Handling") return dynamic_cast<HandlingOptionScene*>(scene);
    if (target == "Gameplay") return dynamic_cast<GameplayOptionScene*>(scene);
    if (target == "Saving") return dynamic_cast<SavingOptionScene*>(scene);
    return false;
}

uint32_t selectOption(const SimpleListScene& list, std::string_view option)
{
    const auto found = std::find(list.optionList.begin(), list.optionList.end(), option);
    expect(found != list.optionList.end(), "expected menu option");
    const int index = std::distance(list.optionList.begin(), found);
    if (list.selection == index) return KEY_CONFIRM;
    return list.selection > index ? KEY_UP : KEY_DOWN;
}

uint32_t scriptedKeys()
{
    if (test == "small_text" || test == "rumble" || test == "settings_migration") return 0;
    if (test == "settings_nvs") {
        if (const auto* menu = dynamic_cast<MainMenuScene*>(scene)) return selectOption(*menu, "Settings");
        if (const auto* menu = dynamic_cast<SettingsScene*>(scene))
            return editedHandling ? KEY_B : selectOption(*menu, "Handling");
        if (dynamic_cast<HandlingOptionScene*>(scene)) {
            if (editedHandling) return KEY_B;
            editedHandling = true;
            return KEY_RIGHT;
        }
        if (const auto* prompt = dynamic_cast<ConfirmSaveScene*>(scene))
            return settingsPass == 0 && prompt->cancel ? KEY_LEFT : KEY_CONFIRM;
        return 0;
    }
    if (test == "attract")
        return frame >= 2300 && dynamic_cast<GameScene*>(scene) ? KEY_CONFIRM : 0;
    if (test == "demo_off") return frame == 216 ? KEY_B : 0;
    if (const auto* menu = dynamic_cast<MainMenuScene*>(scene)) {
        if (test == "main_menu_controls") {
            if (adjustmentIndex == std::size(adjustments) || adjustmentFrame >= 0)
                return 0;
            const auto& adjustment = adjustments[adjustmentIndex];
            const auto key = selectOption(*menu, adjustment.option);
            if (key != KEY_CONFIRM) return key;
            adjustmentFrame = frame;
            return adjustment.key;
        }
        if (test == "options") return leavingOptions ? 0 : selectOption(*menu, "Settings");
        if (test == "quit") {
            if (quitConfirmedAt >= 0) return 0;
            const auto key = selectOption(*menu, "Quit");
            if (key == KEY_CONFIRM) quitConfirmedAt = frame;
            return key;
        }
        if (test == "menu") return selectOption(*menu, mainMenuTarget() ? target : "Settings");
        return selectOption(*menu, "Play");
    }
    if (const auto* menu = dynamic_cast<ModeListScene*>(scene))
        return selectOption(*menu, test == "pause" || test == "high_scores" ? "Marathon" : target);
    if (selectedScreen())
        return target == "Credits" && reachedMenu >= 0 && frame > reachedMenu + 90 ? KEY_B : 0;
    if (auto* menu = dynamic_cast<Tab5OptionsScene*>(scene)) {
        if (menu->selection == 0) return brightness == 60 ? KEY_RIGHT : KEY_DOWN;
        if (menu->selection == 1) return volume == 70 ? KEY_RIGHT : KEY_DOWN;
        if (menu->selection == 2) return dotFont ? KEY_RIGHT : KEY_DOWN;
        if (menu->selection == 3) return deviceSettings.demoDelaySeconds == tab5tris::Tab5Settings::defaultDelaySeconds ? KEY_RIGHT : KEY_DOWN;
        if (menu->selection == 4) return deviceSettings.demoSoundLevel == 0 ? KEY_RIGHT : KEY_DOWN;
        if (menu->selection == 5) return deviceSettings.rotateDisplay ? KEY_LEFT : KEY_DOWN;
        if (menu->selection == 6) return deviceSettings.usbCompatibility ? KEY_LEFT : KEY_DOWN;
        if (menu->selection == 7) return deviceSettings.showFps ? KEY_LEFT : KEY_DOWN;
        if (menu->selection == 8) return deviceSettings.chargeEnabled ? KEY_LEFT : KEY_DOWN;
        if (menu->selection == 9) return deviceSettings.skipHighScoreName ? KEY_LEFT : KEY_DOWN;
        if (!buttonTestRuns) return KEY_CONFIRM;
        leavingOptions = true;
        return KEY_B;
    }
    if (const auto* menu = dynamic_cast<SettingsScene*>(scene))
        return leavingOptions ? KEY_B : selectOption(*menu, test == "options" ? "Tab5" : target);

    if (const auto* menu = dynamic_cast<PlayOptionScene*>(scene)) {
        if (test == "high_scores" && (menu->onScore || menu->movingScore)) return 0;
        return KEY_CONFIRM;
    }
    if (!dynamic_cast<GameScene*>(scene) || game->inGameTimer < 12) return 0;
    if (test == "sprint_finish") {
        if (!game->won) return sprintFinishPrepared ? KEY_UP : 0;
        return skipHighScoreName ? 0 : KEY_CONFIRM;
    }
    if (test == "pause") {
        if (!requestedPause) {
            requestedPause = true;
            return KEY_START;
        }
        if (paused && pauseFrame >= 0 && frame > pauseFrame + 30) return KEY_CONFIRM;
        return 0;
    }
    // A held soft drop plus intermittent locks exercises Classic as well
    // as modes with hard drop.
    constexpr uint32_t actions[]{KEY_DOWN, KEY_A, KEY_DOWN, KEY_L, KEY_DOWN, KEY_UP, KEY_DOWN, KEY_DOWN};
    return actions[(frame / 8) % std::size(actions)];
}

void rules()
{
    using namespace BlockEngine;
    static Save defaults{};
    savefile = &defaults;
    randSetSeed(12345);
    randSetSeed2(12345);
    Game sprint(SPRINT, 12345, false);
    game = &sprint;
    sprint.setRandomizer(BAG_7);
    sprint.queue.clear();
    sprint.queue.push_back(PIECE_T);
    sprint.queue.push_back(PIECE_I);
    sprint.next();
    expect(sprint.pawn.current == PIECE_T, "controlled spawn");
    const int spawnX = sprint.pawn.x;
    sprint.keyLeft(1);
    expect(sprint.pawn.x == spawnX - 1, "initial movement on press");
    for (int i = 0; i < 12; ++i) sprint.update();
    expect(sprint.pawn.x < spawnX - 1, "DAS and ARR repeat");
    sprint.keyLeft(0);
    const int releasedX = sprint.pawn.x;
    for (int i = 0; i < 8; ++i) sprint.update();
    expect(sprint.pawn.x == releasedX, "release stops DAS");
    sprint.rotateCW(1);
    expect(sprint.pawn.rotation == 1, "clockwise rotation");
    sprint.rotateCW(0);
    sprint.rotateCCW(1);
    expect(sprint.pawn.rotation == 0, "counterclockwise rotation");
    sprint.rotateCCW(0);
    sprint.hold(1);
    expect(sprint.held == PIECE_T && sprint.pawn.current == PIECE_I, "hold advances the queue");
    sprint.hold(0);
    sprint.hold(1);
    expect(sprint.pawn.current == PIECE_I && sprint.statTracker.holds == 1, "one hold per piece");

    Game clear(SPRINT, 12345, false);
    game = &clear;
    clear.setRandomizer(BAG_7);
    clear.setGoal(1);
    clear.queue.clear();
    clear.queue.push_back(PIECE_I);
    clear.next();
    const int bottom = clear.lengthY - 1;
    for (int x = 0; x < clear.lengthX; ++x) {
        if (x >= clear.pawn.x && x < clear.pawn.x + 4) continue;
        clear.board[bottom][x] = 1;
        clear.bitboard[bottom] |= 1 << x;
        clear.columnHeights[x] = 1;
    }
    clear.stackHeight = bottom;
    clear.pawn.lowest = clear.lowest();
    clear.hardDrop();
    expect(clear.linesCleared == 1 && clear.score > 0, "hard-drop line clear and scoring");
    clear.removeClearLock();
    clear.update();
    expect(clear.won, "Sprint victory after the line clear");

    for (const auto mode : {ULTRA, BLITZ}) {
        Game timed(mode, 12345, false);
        game = &timed;
        timed.setGoal(600);
        timed.setRandomizer(BAG_7);
        timed.next();
        timed.timer = 599;
        timed.update();
        expect(!timed.won, "timed mode remains active at the time limit");
        timed.update();
        expect(timed.won, "timed mode reaches its end condition");
    }

    Game zone(MARATHON, 42, false);
    zone.zoneCharge = 32;
    zone.activateZone(1);
    expect(zone.zoneTimer > 0 && zone.zoneCharge == 0, "Zone activation");

    Game bag(SPRINT, 12345, false);
    game = &bag;
    bag.setRandomizer(BAG_7);
    int pieces = 0;
    for (int i = 0; i < 7; ++i) {
        bag.next();
        pieces |= 1 << bag.pawn.current;
    }
    expect(pieces == 127, "first seven-bag contains every tetromino");
    game = nullptr;
}

void checkFrame()
{
    if (frame == 8)
        expect(dynamic_cast<MainMenuScene*>(scene), "boot opens the main menu without input");
    if (test == "high_scores") {
        if (frame == 8) {
            skipHighScoreName = true;
            auto& boards = savefile->boards;
            auto& oldRecord = boards.marathon[0].entries[0];
            oldRecord.value = 100;
            std::strcpy(oldRecord.name, "ALICE");
            std::strcpy(savefile->latestName, "ALICE   ");

            using namespace BlockEngine;
            const struct {
                Modes mode;
                EntryBoard& board;
                int value;
            } records[]{
                {MARATHON, boards.marathon[0], 200}, {SPRINT, boards.sprint[0], 300},
                {MASTER, boards.master[0], 300}, {DEATH, boards.death[0], 300},
            };
            const auto savesBefore = progressSaves;
            for (const auto& record : records) {
                Game result(record.mode, 12345, false);
                game = &result;
                game->score = 200;
                game->won = 1;
                game->grade = 5;
                game->level = 400;
                gameSeconds = 300;
                expect(onRecord() == 0 && record.board.entries[0].value == record.value &&
                       record.board.entries[0].name[0] == '\0', "the ranking saves without a name prompt");
            }
            game = nullptr;
            expect(progressSaves == savesBefore + 4, "anonymous records use the normal progress save");
            expect(boards.master[0].entries[0].grade == 5 && hasDeathLevel(boards.death[0].entries[0].grade),
                   "anonymous records preserve ranking information");
            expect(std::string_view(savefile->latestName) == "ALICE   ", "the remembered name is preserved");
        }
        if (const auto* menu = dynamic_cast<PlayOptionScene*>(scene); menu && menu->onScore) {
            if (scoreBoardFrame < 0) scoreBoardFrame = frame;
            if (frame == scoreBoardFrame + 24) {
                expect(menu->labels[0]->text == "1." && menu->labels[1]->text == "2." &&
                       menu->wordSprites[0]->text == "200" && menu->wordSprites[1]->text == "100",
                       "the scoreboard hides both new and existing names and shows the scores");
                skipHighScoreName = false;
            } else if (frame == scoreBoardFrame + 25) {
                expect(menu->labels[1]->text == "2. ALICE" && menu->wordSprites[1]->text == "100",
                       "disabling the switch shows existing names again");
                passed = true;
            }
        }
        return;
    }
    if (test == "settings_presets") {
        if (frame != 8) return;
        expect(savefile->settings.skin == 8 && savefile->settings.palette == 7 &&
               !savefile->settings.smoothGravity, "new profiles use the captured Tab5tris preset");
        savefile->stats.gamesCompleted = 42;
        savefile->boards.marathon[0].entries[0].value = 777;
        savefile->customPalettes[0][0][0] = 0x001f;
        savefile->customSkins[0].board.data[0] = 0x12121212;
        expect(tab5tris::saveDefaultPreset(*savefile, false), "Apotris preset saves to NVS");
        expect(savefile->settings.skin == 12 && savefile->settings.palette == 5 &&
               savefile->settings.smoothGravity && savefile->settings.volume == 10,
               "Apotris preset uses upstream defaults");
        expect(tab5tris::saveDefaultPreset(*savefile, true), "Tab5tris preset saves to NVS");
        expect(savefile->stats.gamesCompleted == 42 && savefile->boards.marathon[0].entries[0].value == 777,
               "both presets preserve scores and statistics");
        Save restored{};
        tab5tris::loadGameSettings(restored, false);
        expect(restored.settings.skin == 8 && restored.settings.palette == 7 &&
               !restored.settings.smoothGravity && restored.settings.volume == 0,
               "Tab5tris preset survives reload");
        expect(savefile->customPalettes[0][0][0] == 0x001f &&
               savefile->customSkins[0].board.data[0] == 0x12121212,
               "both presets preserve custom assets");
        passed = true;
        return;
    }
    if (test == "settings_nvs") {
        if (frame == 8)
            expect(settingsBlob.empty() && savefile->settings.das == 11, "defaults load without microSD or NVS");
        if (editedHandling && dynamic_cast<MainMenuScene*>(scene)) {
            expect(settingsWrites == 1 && settingsAttempts == 2 && savefile->settings.das == 9,
                   "Save retries a failed NVS write and discarding a later edit performs no write");
            editedHandling = false;
            if (++settingsPass == 2) {
                loadSave();
                expect(savefile->settings.das == 9 && settingsWrites == 1,
                       "the chosen handling setting reloads without microSD");
                passed = true;
            }
        }
        return;
    }
    if (test == "settings_migration") {
        if (frame != 8) return;
        expect(settingsWrites == 1 && savefile->settings.das == 16, "import settings from an existing save");
        Save otherCard{};
        otherCard.settings.das = 8;
        otherCard.stats.gamesCompleted = 25;
        tab5tris::loadGameSettings(otherCard, true);
        expect(otherCard.settings.das == 16 && otherCard.settings.rumbleStrength == 6 &&
               otherCard.settings.keys.rotateCW == KEY_R && otherCard.customSkins[0].board.data[0] == 0x12121212 &&
               otherCard.customPalettes[0][0][0] == 0x001f && otherCard.stats.gamesCompleted == 25 && settingsWrites == 1,
               "NVS takes precedence over microSD settings and leaves progress intact");
        settingsBlob.resize(8);
        otherCard.settings.das = 8;
        tab5tris::loadGameSettings(otherCard, true);
        expect(otherCard.settings.das == 8 && settingsWrites == 1, "an invalid record leaves fallback settings intact");
        passed = true;
        return;
    }
    if (test == "small_text") {
        if (frame != 8) return;
        const auto pixel = [](int tile, int x, int y) {
            return *TLN_GetTilesetPtr(tilesets[2], tile, x * tab5hd::scale, y * tab5hd::scale);
        };
        setSmallTextArea(220, 1, 1, 1, 2);
        clearTiles(2, 222, 1);
        setTilesetPixel(2, 222, 0, 0, 5);
        aprints("aa", 4, 8, 2);
        aprints("H", 0, 16, 2);
        expect(pixel(221, 4, 0) == 0 && pixel(221, 5, 1) == 2 && pixel(221, 4, 2) == 2,
               "Dot Matrix mode uses the compact font's designed glyphs");
        expect(pixel(222, 0, 0) == 5 && pixel(222, 1, 1) == 0, "compact text stays inside its area");
        clearSmallText();
        expect(pixel(221, 5, 1) == 0 && pixel(222, 0, 0) == 5, "clear covers the last allocated row only");
        resetSmallText();
        passed = true;
        return;
    }
    if (test == "rumble") {
        if (frame == 8) {
            savefile->settings.rumbleStrength = 8;
            TestRumbleElement testPattern;
            testPattern.action();
        } else if (frame == 9 || frame == 10) {
            expect(lastRumble == 7, "the placement preview starts immediately at full pulse strength");
            frameCounter = 1;
        } else if (frame == 11) {
            expect(lastRumble == 0, "the placement pulse stops after two ticks even when the game counter resets");
            savefile->settings.rumbleStrength = 4;
            rumblePattern(RUMBLE_PERFECT_CLEAR);
        } else if (frame == 12 || frame == 13) {
            expect(lastRumble == 4, "the clear pulse respects the user's strength setting");
        } else if (frame == 14) {
            expect(lastRumble == 0, "the clear pulse stops without a tail");
            savefile->settings.rumbleStrength = 0;
            rumblePattern(RUMBLE_QUAD);
        } else if (frame == 15) {
            expect(lastRumble == 0, "Off suppresses the pulse");
            passed = true;
        }
        return;
    }
    if (test == "demo_off") {
        if (scene)
            expect(dynamic_cast<MainMenuScene*>(scene), "demo off and Back leave the main menu active");
        if (frame == 720) passed = true;
        return;
    }
    if (test == "attract") {
        if (frame == 220) {
            const auto* menu = dynamic_cast<MainMenuScene*>(scene);
            expect(menu && !demo, "menu stays active before the demo delay");
            expect(menu->wordSprites[8]->text == "Quit" && menu->wordSprites[8]->sprites[0]->enabled &&
                       !menu->arrowSprites[1]->enabled,
                   "all nine main-menu entries fit on screen");
            expect(videoHash() == 0x9e94acf513785c2dull, "main menu RGB565 regression");
        }
        if (frame == 1500)
            expect(demo && videoHash() == 0x37265004f869436eull, "idle demo RGB565 regression");
        if (frame == 1610)
            expect(videoHash() == 0xa0bc12ee44425ff7ull, "Zone mosaic RGB565 regression");
        if (frame == 2232)
            expect(videoHash() == 0x783f405c1488a3a0ull, "second Zone mosaic RGB565 regression");
        if (frame > 2300 && dynamic_cast<MainMenuScene*>(scene)) {
            expect(!demo, "input exits the demo to the menu");
            passed = true;
        }
        return;
    }
    if (test == "quit") {
        if (quitConfirmedAt >= 0 && frame > quitConfirmedAt + 20) {
            const auto* menu = dynamic_cast<MainMenuScene*>(scene);
            expect(menu && selectOption(*menu, "Quit") == KEY_CONFIRM, "Quit leaves the main menu active");
            passed = true;
        }
        return;
    }
    if (test == "main_menu_controls") {
        const auto* menu = dynamic_cast<MainMenuScene*>(scene);
        if (scene)
            expect(menu, "adjusting a level leaves the main menu active");
        if (adjustmentIndex == std::size(adjustments)) {
            if (savedPreferences) {
                expect(savedPreferences == 1, "menu adjustments saved together");
                passed = true;
            }
        } else if (adjustmentFrame >= 0 && frame > adjustmentFrame) {
            const auto& adjustment = adjustments[adjustmentIndex++];
            const bool backlight = adjustment.option == "Brightness";
            expect((backlight ? brightness : volume) == adjustment.percent, "correct level sent to the device");
            const std::string label(adjustment.option);
            expect(menu->optionLabel(label) == label + " <" + std::to_string(adjustment.level) + ">",
                   "menu displays the updated 0-9 level");
            adjustmentFrame = -1;
        }
        return;
    }
    if (test == "options") {
        if (const auto* settings = dynamic_cast<SettingsScene*>(scene); settings && !settings->refreshText) {
            expect(settings->wordSprites[0]->text == "Tab5" && settings->wordSprites[7]->text == "Defaults" &&
                       settings->wordSprites[7]->sprites[0]->enabled && !settings->arrowSprites[1]->enabled,
                   "all eight Settings categories fit on screen");
            sawCompactSettings = true;
        }
        if (const auto* options = dynamic_cast<Tab5OptionsScene*>(scene)) {
            if (options->listStart == 0 && !options->moving) {
                const auto* first = options->labels[0]->sprites[0];
                const auto* tenth = options->labels[9];
                const auto* usbLabel = options->labels[6];
                const auto* usbValue = options->wordSprites[6];
                expect(tenth && tenth->text == "Skip High Score Name" && tenth->sprites[0]->enabled,
                       "ten Tab5 settings are visible without scrolling");
                expect(tenth->sprites[0]->y - first->y == 9 * 12 &&
                           tenth->sprites[0]->y + 8 <= options->scrollingText[0]->sprites[0]->y,
                       "all ten rows fit above the footer");
                expect(options->wordSprites[10]->text == "Settings > Tab5",
                       "the settings breadcrumb has its own sprite tiles");
                expect(usbLabel->sprites[0]->x + usbLabel->width + 4 <= usbValue->sprites[0]->x,
                       "the USB label and value have a readable gap");
                sawTenTab5Rows = true;
            }
            if (options->listStart == 3 && !options->moving) {
                const auto* last = options->labels[2];
                const auto* rateLabel = options->labels[0];
                const auto* rateValue = options->wordSprites[0];
                expect(last->text == "Controller battery" && last->sprites[0]->enabled,
                       "scrolling brings the last Tab5 row into view");
                expect(rateLabel->sprites[0]->x + rateLabel->width + 4 <= rateValue->sprites[0]->x,
                       "the controller report rate fits beside its label");
                sawLastTab5Row = true;
            }
            const auto value = [&](std::string_view label) {
                for (auto* item : options->elementList)
                    if (item->getLabel() == label) return item->getCurrentOption();
                return std::string{};
            };
            expect(value("Controller Rate") == "125 Hz",
                   "Settings labels the controller report rate");
            const auto gauge = value("Controller battery");
            expect(gauge == std::string(3, tab5tris::filledBatterySegment) + tab5tris::emptyBatterySegment &&
                       getVariableWidth(gauge) == 28,
                   "Settings shows three filled controller battery segments and one empty segment");
            if (buttonTestRuns) {
                expect(value("Demo Mode") == "66 s" && value("Demo Sound") == "1",
                       "Settings displays demo delay and sound level");
                expect(value("Screen Rotation") == "0 deg" && value("USB (Next Boot)") == "High Speed",
                       "Settings displays rotation and next-boot USB selection");
                expect(value("FPS Display") == "Off" && value("Battery Charging") == "Off" &&
                           value("Skip High Score Name") == "Off",
                       "Settings displays the updated switches");
            }
        }
        if (const auto* menu = dynamic_cast<MainMenuScene*>(scene); leavingOptions && menu) {
            expect(brightness == 67 && volume == 78 && !dotFont, "Settings uses the main menu's level mapping");
            expect(menu->optionLabel("Brightness") == "Brightness <6>" && menu->optionLabel("Volume") == "Volume <7>",
                   "main menu reflects changes in Settings");
            expect(savedPreferences > 0, "settings requested persistence on exit");
            expect(buttonTestRuns == 1, "Button Test is reachable from the options menu");
            expect(sawCompactSettings, "the compact Settings menu was drawn");
            expect(sawTenTab5Rows && sawLastTab5Row, "Tab5 shows the expanded list at both ends");
            passed = true;
        }
        return;
    }
    if (test == "menu") {
        if (target == "Credits") {
            if (const auto* menu = dynamic_cast<MainMenuScene*>(scene)) {
                expect(std::find(menu->optionList.begin(), menu->optionList.end(), "Links") == menu->optionList.end(),
                       "the main menu has no separate Links entry");
                if (reachedMenu >= 0) {
                    expect(selectOption(*menu, "Credits") == KEY_CONFIRM, "Back returns to Credits on the main menu");
                    passed = true;
                }
                return;
            }
        }
        if (!selectedScreen()) return;
        if (reachedMenu < 0) reachedMenu = frame;
        if (const auto* credits = dynamic_cast<CreditsScene*>(scene)) {
            if (frame == reachedMenu + 30 || frame == reachedMenu + 90) {
                constexpr std::string_view links[]{"apotris.com", "apotris.com/wiki",
                                                   "apotris.com/donate", "apotris.com/discord"};
                for (const auto link : links) {
                    const auto word = std::find_if(std::begin(credits->wordSprites), std::end(credits->wordSprites),
                        [&](const auto* sprite) { return sprite->text == link && sprite->sprites[0]->enabled; });
                    expect(word != std::end(credits->wordSprites), "credits display each URL as text");
                    if (link == "apotris.com") {
                        const auto y = (*word)->sprites[0]->y;
                        if (frame == reachedMenu + 30) creditLinkY = y;
                        else expect(y < creditLinkY, "the link scrolls up with the credits");
                    }
                }
            }
            return;
        }
        if (frame == reachedMenu + 30) {
            expect(std::any_of(pixels.begin(), pixels.end(), [](auto pixel) { return pixel & 0xffff; }),
                   "target menu rendered visible pixels");
            passed = true;
        }
        return;
    }
    const auto* gameScene = dynamic_cast<GameScene*>(scene);
    if (!gameScene) return;
    if (firstGameFrame < 0) firstGameFrame = frame;
    if (test == "sprint_finish") {
        if (!sprintFinishPrepared && game->inGameTimer > 170 && !game->clearLock && !game->entryDelay) {
            expect(game->gameMode == BlockEngine::SPRINT && game->goal == 40,
                   "started the 40-line Sprint from the menu");
            game->linesCleared = game->goal - 1;
            game->queue.push_front(BlockEngine::PIECE_I);
            game->next();

            const int bottom = game->lengthY - 1;
            for (int x = 0; x < game->lengthX; ++x) {
                if (x >= game->pawn.x && x < game->pawn.x + 4) continue;
                game->board[bottom][x] = 1;
                game->bitboard[bottom] |= 1 << x;
                game->columnHeights[x] = 1;
            }
            game->stackHeight = bottom;
            game->pawn.lowest = game->lowest();
            if (sprintNameCase == "empty") savefile->latestName[0] = '\0';
            sprintFinishPrepared = true;
        }
        if (sprintFinishPrepared && gameScene->wordSprites[2].text == "Again") {
            expect(game->won && game->linesCleared == game->goal,
                   "hard drop clears the last line and wins Sprint");
            expect(savedSprintRecord.value > 0 && savedSprintRecord.value == gameSeconds,
                   "the results screen follows a saved Sprint time");
            const std::string_view expectedName = skipHighScoreName ? "" : "        ";
            expect(std::string_view(savedSprintRecord.name) == expectedName,
                   "the saved name matches the name-entry setting");
            passed = true;
        }
        return;
    }
    if (test == "pause") {
        if (requestedPause && paused && pauseFrame < 0) {
            pauseFrame = frame;
            pausedTimer = game->inGameTimer;
        }
        if (pauseFrame >= 0 && paused) expect(game->inGameTimer == pausedTimer, "game clock stopped on pause");
        if (pauseFrame >= 0 && !paused && resumeFrame < 0) resumeFrame = frame;
        if (resumeFrame >= 0 && frame > resumeFrame + 200) {
            expect(game->inGameTimer > pausedTimer, "game clock resumed");
            passed = true;
        }
        return;
    }
    if (frame > firstGameFrame + 400) {
        const auto mode = target == "CPU Battle" ? std::string_view("Battle") : target;
        expect(previousGameOptions && modeToString(previousGameOptions->mode) == mode,
               "menu launched the selected ruleset");
        expect(!demo && game->timer > 0 && game->pieceCounter > 0, "player started and placed pieces");
        passed = true;
    }
}
}

int tab5Brightness() { return brightness; }
void tab5SetBrightness(int level) { brightness = level; }
int tab5Volume() { return volume; }
void tab5SetVolume(int level) { volume = level; }
bool tab5DotFont() { return dotFont; }
const u8* tab5FontTiles() { return dotFont ? tab5_dot_font_bin : font1tiles_bin; }
void tab5SetDotFont(bool enabled) { dotFont = enabled; loadTiles(2, 1, tab5FontTiles(), font1tiles_bin_size / 32); }
bool tab5SavePreferences() { ++savedPreferences; return true; }
bool tab5RestoreDefaultPreferences() { return true; }
const tab5tris::Tab5Settings& tab5Settings() { return deviceSettings; }
bool tab5ApplySettings(const tab5tris::Tab5Settings& settings) { deviceSettings = settings; return true; }
void tab5ButtonTest() { ++buttonTestRuns; }
int tab5DemoDelayFrames() { return test == "attract" ? 600 : 0; }
int tab5DemoSoundLevel() { return 0; }
bool tab5SkipHighScoreName() { return skipHighScoreName; }
int tab5GamepadRate() { return test == "options" ? 125 : -1; }
int tab5GamepadBattery() { return test == "options" ? 75 : -1; }
void tab5RenderStart() {}

float fps = 60;
int batteryPercentage = -1;
bool charging = false;
int rowStart = 0, rowEnd = tab5hd::height;
ShaderStatus shaderStatus = ShaderStatus::NO_GL;
std::map<int, std::string> keyToString{
    {KEY_LEFT,"Left"}, {KEY_RIGHT,"Right"}, {KEY_DOWN,"Down"}, {KEY_UP,"Up"},
    {KEY_A,"X"}, {KEY_B,"Z"}, {KEY_R,"C"}, {KEY_L,"S"}, {KEY_CONFIRM,"Enter"},
    {KEY_START,"Escape"}, {KEY_180,"A"}, {UNBOUND,"Unbound"}};
Songs songs;
int currentMenu = 0, currentlyPlayingSong = -1;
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
void checkSongs() {}
void stopMusic() {}
void sfx(int) {}
void sfxRate(int, float) {}
void windowInit() {}
bool closed() { return frame < 3000 && !passed; }
void quit()
{
    expect(false, "the app requested an unexpected exit");
}
void refreshWindowSize() {}
void toggleRendering(bool) {}
void initRumble() {}
void rumbleOutput(uint16_t strength)
{
    lastRumble = strength;
}
void rumbleStop() { lastRumble = 0; }
void loadSavefile()
{
    savefile = new Save{};
    if (test != "settings_migration") return;
    savefile->platform = PLATFORM;
    savefile->newGame = SAVE_TAG;
    savefile->settings.das = 16;
    savefile->settings.rumbleStrength = 6;
    savefile->settings.keys.rotateCW = KEY_R;
    savefile->customSkins[0].board.data[0] = 0x12121212;
    savefile->customPalettes[0][0][0] = 0x001f;
}
void saveSavefile()
{
    ++progressSaves;
    if (test == "sprint_finish" && sprintFinishPrepared)
        savedSprintRecord = savefile->boards.sprint[mode].entries[0];
}
std::string getSavefilePath() { return {}; }

esp_err_t nvs_open(const char* ns, int mode, nvs_handle_t* handle)
{
    expect(std::string_view(ns) == "apotris_tab5", "the game uses its own NVS namespace");
    *handle = mode;
    return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t, const char* key, void* value, size_t* size)
{
    expect(std::string_view(key) == "game_settings", "the game setting key is separate from Tab5 preferences");
    if (settingsBlob.empty()) return ESP_ERR_NVS_NOT_FOUND;
    if (*size < settingsBlob.size()) return ESP_ERR_NVS_INVALID_LENGTH;
    *size = settingsBlob.size();
    std::memcpy(value, settingsBlob.data(), *size);
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t handle, const char* key, const void* value, size_t size)
{
    expect(handle == NVS_READWRITE && std::string_view(key) == "game_settings", "write game settings through NVS");
    if (++settingsAttempts == 1 && test == "settings_nvs") return -1;
    const auto* bytes = static_cast<const uint8_t*>(value);
    pendingSettingsBlob.assign(bytes, bytes + size);
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t handle)
{
    expect(handle == NVS_READWRITE && !pendingSettingsBlob.empty(), "commit the game settings blob");
    settingsBlob = std::move(pendingSettingsBlob);
    ++settingsWrites;
    return ESP_OK;
}
void nvs_close(nvs_handle_t) { pendingSettingsBlob.clear(); }

void key_poll()
{
    previousKeys = keys;
    keys = frame % 8 == 0 ? scriptedKeys() : 0;
}
uint32_t keys_raw() { return keys; }
uint32_t key_hit(uint32_t mask) { return keys & ~previousKeys & mask; }
uint32_t key_released(uint32_t mask) { return previousKeys & ~keys & mask; }
uint32_t key_is_down(uint32_t mask) { return keys & mask; }
uint32_t key_first() { return keys; }

extern "C" uint32_t* tab5VideoLine(int line) { return pixels.data() + line * tab5hd::width; }
extern "C" void tab5VideoLineReady(int) {}
void tab5WaitTick()
{
    ++frame;
    TLN_UpdateFrame(0);
    checkFrame();
}

int main(int argc, char** argv)
{
    if (argc < 2) return 2;
    test = argv[1];
    if (argc >= 3) target = argv[2];
    if (test == "sprint_finish" && argc == 4) {
        sprintNameCase = argv[3];
        skipHighScoreName = sprintNameCase == "skip";
    }
    if (test == "rules") {
        rules();
        return 0;
    }
    if (test == "main_menu_controls")
        brightness = volume = 10;
    const int result = apotrisMain();
    expect(result == 0 && passed, "timed out before the expected result");
    return 0;
}
