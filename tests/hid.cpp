// SPDX-License-Identifier: AGPL-3.0-only
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "keyboard_hid.hpp"
#include "gamepad_hid.hpp"
#include "gamepad_protocol.hpp"
#include "keys.hpp"
using namespace tab5tris;
int main()
{
    uint16_t held = 0;
    uint8_t report[8]{};
    report[2] = 0x1b;
    assert(decodeBootKeyboard(report, sizeof(report), held) && held == RotateClockwise);
    assert((held & ~RotateClockwise) == 0);
    report[2] = 0x05;
    assert(decodeBootKeyboard(report, sizeof(report), held) && held == Other);
    report[2] = 0x28;
    assert(decodeBootKeyboard(report, sizeof(report), held) && held == Play);
    report[2] = 0;
    report[0] = 1;
    assert(decodeBootKeyboard(report, sizeof(report), held) && held == Other);
    report[0] = 0;
    report[2] = 1;
    assert(!decodeBootKeyboard(report, sizeof(report), held));
    KeyboardLayout keyboard;
    keyboard.fields[keyboard.size++] = {0, 1, 0, 8, 0, false};
    uint8_t id = 0;
    report[0] = 0x1b;
    assert(keyboard.decode(report, 1, id, held) && held == RotateClockwise);
    report[0] = 0x06;
    assert(keyboard.decode(report, 1, id, held) && held == Hold);
    report[0] = 0x07;
    assert(keyboard.decode(report, 1, id, held) && held == Other);
    GamepadLayout pad;
    pad.extendedButtons = true;
    pad.fields[pad.size++] = {0, 1, 0, 0x90009, 0, 1};
    pad.fields[pad.size++] = {1, 1, 0, 0x90001, 0, 1};
    pad.fields[pad.size++] = {2, 1, 0, 0x9000b, 0, 1};
    int battery = 0;
    report[0] = 1;
    assert(pad.decode(report, 1, id, held, battery) && held == Select);
    assert((held & ~Select) == 0);
    report[0] = 2;
    assert(pad.decode(report, 1, id, held, battery) && held == RotateClockwise);
    report[0] = 4;
    assert(pad.decode(report, 1, id, held, battery) && held == Other);

    const uint8_t descriptor[]{
        0x05,0x01, 0x09,0x05, 0xa1,0x01, // Generic Desktop, Game Pad, Application
        0x85,0x03,                       // report ID 3
        0x05,0x09, 0x19,0x01, 0x29,0x10, // 16 buttons
        0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x10, 0x81,0x02,
        0x05,0x01, 0x09,0x39,             // hat with a neutral/null value
        0x15,0x00, 0x25,0x07, 0x75,0x08, 0x95,0x01, 0x81,0x42,
        0x05,0x06, 0x09,0x20,             // battery strength
        0x15,0x00, 0x25,0x64, 0x75,0x08, 0x95,0x01, 0x81,0x02,
        0xc0,
    };
    auto parsed = parseGamepad(descriptor, sizeof(descriptor));
    assert(parsed.reportIds && parsed.extendedButtons && parsed.size == 18);
    uint8_t wire[]{3, 0, 1, 1, 78};
    assert(parsed.decode(wire, sizeof(wire), id, held, battery));
    assert(id == 3 && held == (Select | Up | Right) && battery == 78);
    wire[3] = 8;
    assert(parsed.decode(wire, sizeof(wire), id, held, battery) && held == Select);
    assert(!parsed.decode(wire, sizeof(wire) - 1, id, held, battery));
    assert(parseGamepad(descriptor, sizeof(descriptor) - 1).size == 0);
    assert(gamepadProtocol(0x2dc8, 0x310b) == GamepadProtocol::XInput);
    assert(gamepadProtocol(0x057e, 0x2009) == GamepadProtocol::Switch);
    assert(gamepadProtocol(0x3434, 0x1260) == GamepadProtocol::Hid);
    const uint8_t xinput[20]{0, 20, 0x19, 0x14};
    assert(decodeGamepadPacket(GamepadProtocol::XInput, xinput, sizeof(xinput), held, battery));
    assert(held == (Up | Right | Pause | RotateClockwise | Other) && battery == -1);
    assert(!decodeGamepadPacket(GamepadProtocol::XInput, xinput, 19, held, battery));
    const uint8_t switchFull[12]{0x30, 0, 0x60, 0x08, 0x01, 0x02, 0, 8, 128};
    assert(decodeGamepadPacket(GamepadProtocol::Switch, switchFull, sizeof(switchFull), held, battery));
    assert(held == (RotateClockwise | Select | Up) && battery == 75);
    const uint8_t switchSimple[12]{0x3f, 0x02, 0x02, 7};
    assert(decodeGamepadPacket(GamepadProtocol::Switch, switchSimple, sizeof(switchSimple), held, battery));
    assert(held == (RotateClockwise | Pause | Up | Left) && battery == -1);
    const uint8_t handshake[]{0x81, 0x02};
    assert(!decodeGamepadPacket(GamepadProtocol::Switch, handshake, sizeof(handshake), held, battery));
    assert(!decodeGamepadPacket(GamepadProtocol::Switch, switchFull, 7, held, battery));
    uint8_t output[64]{};
    assert(encodeGamepadRumble(GamepadProtocol::XInput, 8, 0, output, sizeof(output)) == 8);
    assert(output[0] == 0 && output[1] == 8 && output[3] == 255 && output[4] == 255);
    assert(encodeGamepadRumble(GamepadProtocol::XInput, 0, 0, output, sizeof(output)) == 8);
    assert(output[3] == 0 && output[4] == 0);
    assert(encodeGamepadRumble(GamepadProtocol::Switch, 4, 0x21, output, sizeof(output)) == 64);
    assert(output[0] == 0x10 && output[1] == 1 && output[3] == 0x89 && output[7] == 0x89);
    assert(encodeGamepadRumble(GamepadProtocol::Switch, 0, 2, output, sizeof(output)) == 64);
    assert(output[2] == 0 && output[3] == 1 && output[4] == 0x40 && output[5] == 0x40);
    assert(encodeGamepadRumble(GamepadProtocol::Switch, 4, 0, output, 63) == 0);
    puts("Keyboard, HID gamepad, XInput and Switch reports passed");
}
