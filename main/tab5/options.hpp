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

class Tab5NumberElement : public Tab5SettingElement {
public:
    Tab5NumberElement(const char* label, int tab5tris::Tab5Settings::* field, int maximum, bool seconds = false)
        : label_(label), field_(field), maximum_(maximum), seconds_(seconds) {}

    std::string getLabel() override { return label_; }

    std::string getCurrentOption() override {
        const int value = tab5Settings().*field_;
        if (seconds_) return value == 0 ? "Off" : std::to_string(value) + " s";
        return std::to_string(value);
    }

    void action(int direction) override {
        auto settings = tab5Settings();
        int& value = settings.*field_;
        const int next = std::clamp(value + direction, 0, maximum_);
        if (next == value) return;
        value = next;
        if (tab5ApplySettings(settings)) sfx(SFX_MENUMOVE);
    }

private:
    const char* label_;
    int tab5tris::Tab5Settings::* field_;
    int maximum_;
    bool seconds_;
};

class Tab5SwitchElement : public Tab5SettingElement {
public:
    Tab5SwitchElement(const char* label, bool tab5tris::Tab5Settings::* field,
                      const char* off = "Off", const char* on = "On")
        : label_(label), field_(field), off_(off), on_(on) {}

    std::string getLabel() override { return label_; }
    std::string getCurrentOption() override { return tab5Settings().*field_ ? on_ : off_; }
    void action(int direction) override { set(direction > 0); }
    bool action() override {
        set(!(tab5Settings().*field_));
        return false;
    }

private:
    void set(bool enabled) {
        auto settings = tab5Settings();
        if (settings.*field_ == enabled) return;
        settings.*field_ = enabled;
        if (tab5ApplySettings(settings)) sfx(SFX_MENUMOVE);
    }

    const char* label_;
    bool tab5tris::Tab5Settings::* field_;
    const char* off_;
    const char* on_;
};

class Tab5ButtonTestElement : public Element {
public:
    std::string getLabel() override { return "Button Test"; }
    bool action() override {
        sfx(SFX_MENUCONFIRM);
        tab5ButtonTest();
        return false;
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
    Tab5OptionsScene() : OptionListScene(true) {}

    std::string name() override { return "Tab5"; }

    std::list<Element*> getElementList() override {
        using tab5tris::LevelSetting;
        using tab5tris::Tab5Settings;
        return {
            new Tab5LevelElement(LevelSetting::Brightness),
            new Tab5LevelElement(LevelSetting::Volume),
            new Tab5FontElement(),
            new Tab5NumberElement("Demo Mode", &Tab5Settings::demoDelaySeconds, Tab5Settings::maxDelaySeconds, true),
            new Tab5NumberElement("Demo Sound", &Tab5Settings::demoSoundLevel, tab5tris::maximumSettingLevel),
            new Tab5SwitchElement("Screen Rotation", &Tab5Settings::rotateDisplay, "0 deg", "180 deg"),
            new Tab5SwitchElement("USB (Next Boot)", &Tab5Settings::usbCompatibility, "High Speed", "Compatibility"),
            new Tab5SwitchElement("FPS Display", &Tab5Settings::showFps),
            new Tab5SwitchElement("Battery Charging", &Tab5Settings::chargeEnabled),
            new Tab5SwitchElement("Skip High Score Name", &Tab5Settings::skipHighScoreName),
            new Tab5ControllerStatus(false),
            new Tab5ButtonTestElement(),
            new Tab5ControllerStatus(true),
        };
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
