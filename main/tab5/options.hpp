// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "scene.hpp"
#include "tab5_platform.hpp"

class Tab5SettingElement : public Element {
public:
    std::string getCursor(std::string text) override { return "<" + text + ">"; }
};

class Tab5BrightnessElement : public Tab5SettingElement {
public:
    std::string getLabel() override { return "Brightness"; }
    std::string getCurrentOption() override { return std::to_string(tab5Brightness()) + "%"; }
    void action(int direction) override {
        tab5SetBrightness(tab5Brightness() + direction * 5);
        sfx(SFX_MENUMOVE);
    }
};

class Tab5SpeakerElement : public Tab5SettingElement {
public:
    std::string getLabel() override { return "Volume"; }
    std::string getCurrentOption() override { return std::to_string(tab5Volume()) + "%"; }
    void action(int direction) override {
        tab5SetVolume(tab5Volume() + direction * 10);
        sfx(SFX_MENUMOVE);
    }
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

class Tab5GamepadStatus : public Element {
public:
    explicit Tab5GamepadStatus(bool battery) : battery_(battery) {}

    std::string getLabel() override { return battery_ ? "Pad battery" : "USB pad rate"; }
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
        return {new Tab5BrightnessElement(), new Tab5SpeakerElement(), new Tab5FontElement(),
                new Tab5GamepadStatus(false), new Tab5GamepadStatus(true)};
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
