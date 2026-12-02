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

class Tab5OptionsScene : public OptionListScene {
public:
    std::string name() override { return "Tab5"; }

    std::list<Element*> getElementList() override {
        return {new Tab5BrightnessElement(), new Tab5SpeakerElement(), new Tab5FontElement()};
    }

    std::function<Scene*()> previousScene() override { return [] { return new SettingsScene(); }; }

    ~Tab5OptionsScene() override { tab5SavePreferences(); }
};
