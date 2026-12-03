// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "levels.hpp"
#include "scene.hpp"

class Tab5SettingElement : public Element {
public:
    std::string getCursor(std::string text) override { return "<" + text + ">"; }
};

class Tab5LevelElement : public Tab5SettingElement {
public:
    explicit Tab5LevelElement(tab5tris::LevelSetting setting) : setting_(setting) {}
    std::string getLabel() override { return setting_ == tab5tris::LevelSetting::Brightness ? "Brightness" : "Volume"; }
    std::string getCurrentOption() override { return std::to_string(tab5tris::settingLevel(setting_)); }
    void action(int direction) override {
        if (tab5tris::adjustSettingLevel(setting_, direction))
            sfx(SFX_MENUMOVE);
    }
private:
    tab5tris::LevelSetting setting_;
};

class Tab5FontElement : public Tab5SettingElement {
public:
    std::string getLabel() override { return "Font"; }
    std::string getCurrentOption() override { return tab5DotFont() ? "Dot Matrix" : "Original"; }
    void action(int) override {
        tab5SetDotFont(!tab5DotFont());
        if (auto* page = dynamic_cast<OptionListScene*>(scene))
            page->refreshText = true;
        sfx(SFX_MENUMOVE);
    }
};

class Tab5ControllerStatus : public Element {
public:
    explicit Tab5ControllerStatus(bool battery) : battery_(battery) {}

    std::string getLabel() override { return battery_ ? "Controller battery" : "Controller report rate"; }
    bool isSelectable() override { return false; }

    std::string getCurrentOption() override {
        const int reading = battery_ ? tab5GamepadBattery() : tab5GamepadRate();
        return reading < 0 ? "Unavailable" : std::to_string(reading) + (battery_ ? "%" : " Hz");
    }

private:
    bool battery_;
};

class Tab5OptionsScene : public OptionListScene {
public:
    std::string name() override { return "Tab5"; }

    std::list<Element*> getElementList() override {
        using tab5tris::LevelSetting;
        return {new Tab5LevelElement(LevelSetting::Brightness), new Tab5LevelElement(LevelSetting::Volume),
                new Tab5FontElement(), new Tab5ControllerStatus(false), new Tab5ControllerStatus(true)};
    }

    std::function<Scene*()> previousScene() override { return [] { return new SettingsScene(); }; }

    void update() override {
        OptionListScene::update();
        const int rate = tab5GamepadRate();
        const int battery = tab5GamepadBattery();
        if (rate != rate_ || battery != battery_) {
            rate_ = rate;
            battery_ = battery;
            refreshOption = true;
        }
    }

    ~Tab5OptionsScene() override { tab5SavePreferences(); }

private:
    int rate_ = -1;
    int battery_ = -1;
};
