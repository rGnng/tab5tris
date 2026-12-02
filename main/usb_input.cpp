// SPDX-License-Identifier: AGPL-3.0-only
#include "usb_input.hpp"

#include <algorithm>
#include <array>

#include "bsp/m5stack_tab5.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "usb/hid_host.h"

namespace tab5tris {
namespace {
constexpr auto tag = "usb_input";
QueueHandle_t connectedInterfaces;
portMUX_TYPE readingLock = portMUX_INITIALIZER_UNLOCKED;
GamepadReading reading;
hid_host_device_handle_t active;
KeyboardReading keyboard;
hid_host_device_handle_t activeKeyboard;

uint16_t keyForUsage(uint8_t usage)
{
    switch (usage) {
        case 0x50: return Left;
        case 0x4f: return Right;
        case 0x51: return Down;
        case 0x52: case 0x1b: return RotateClockwise;   // Up or X
        case 0x1d: return RotateAnticlockwise;          // Z
        case 0x2c: return Drop;                         // Space
        case 0x06: return Hold;                         // C
        case 0x28: case 0x58: return Play;              // Enter or keypad Enter
        case 0x29: return Pause;                        // Esc
        case 0x15: return Reset;                        // R
        default: return 0;
    }
}

void keyboardEvent(hid_host_device_handle_t handle, hid_host_interface_event_t event, void*)
{
    if (event == HID_HOST_INTERFACE_EVENT_DISCONNECTED) {
        portENTER_CRITICAL(&readingLock);
        if (handle == activeKeyboard) {
            activeKeyboard = nullptr;
            keyboard = {};
        }
        portEXIT_CRITICAL(&readingLock);
        return;
    }
    if (event != HID_HOST_INTERFACE_EVENT_INPUT_REPORT) {
        return;
    }
    std::array<uint8_t, 8> data{};
    size_t length = 0;
    if (hid_host_device_get_raw_input_report_data(handle, data.data(), data.size(), &length) != ESP_OK ||
        length != data.size()) {
        return;
    }
    uint16_t held = 0;
    for (size_t i = 2; i < data.size(); ++i) {
        if (data[i] >= 1 && data[i] <= 3) {
            // The keyboard is reporting rollover or a report error.
            return;
        }
        held |= keyForUsage(data[i]);
    }
    portENTER_CRITICAL(&readingLock);
    if (handle == activeKeyboard) {
        keyboard.keys.pressed |= held & ~keyboard.keys.held;
        keyboard.keys.held = held;
    }
    portEXIT_CRITICAL(&readingLock);
}

void setupKeyboard(hid_host_device_handle_t handle)
{
    portENTER_CRITICAL(&readingLock);
    const bool connected = keyboard.connected;
    portEXIT_CRITICAL(&readingLock);
    if (connected) {
        return;
    }
    hid_host_device_config_t config{};
    config.callback = keyboardEvent;
    if (hid_host_device_open(handle, &config) != ESP_OK) {
        return;
    }
    const auto protocol = hid_class_request_set_protocol(handle, HID_REPORT_PROTOCOL_BOOT);
    if (protocol != ESP_OK) {
        ESP_LOGW(tag, "Keyboard boot protocol: %s", esp_err_to_name(protocol));
        hid_host_device_close(handle);
        return;
    }
    portENTER_CRITICAL(&readingLock);
    activeKeyboard = handle;
    keyboard.connected = true;
    portEXIT_CRITICAL(&readingLock);
    if (hid_host_device_start(handle) != ESP_OK) {
        hid_host_device_close(handle);
        keyboardEvent(handle, HID_HOST_INTERFACE_EVENT_DISCONNECTED, nullptr);
        return;
    }
    ESP_LOGI(tag, "USB boot keyboard connected");
}

bool gamepadDescriptor(const uint8_t* desc, size_t length)
{
    uint32_t page = 0;
    uint32_t usage = 0;
    for (size_t offset = 0; offset < length;) {
        const uint8_t item = desc[offset++];
        if (item == 0xfe) {
            if (length - offset < 2 || desc[offset] > length - offset - 2) {
                return false;
            }
            offset += 2 + desc[offset];
            continue;
        }
        const unsigned field = item & 3;
        const size_t bytes = field == 3 ? 4 : field;
        if (bytes > length - offset) {
            return false;
        }
        uint32_t value = 0;
        for (size_t i = 0; i < bytes; ++i) {
            value |= uint32_t(desc[offset++]) << (8 * i);
        }
        switch (item & 0xfc) {
            case 0x04: page = value; break;
            case 0x08: usage = value; break;
            case 0xa0: {
                const uint32_t usagePage = usage > 0xffff ? usage >> 16 : page;
                const uint32_t id = usage & 0xffff;
                if (value == 1 && usagePage == 1 && (id == 4 || id == 5)) {
                    return true;
                }
                usage = 0;
                break;
            }
            default:
                if ((item & 0x0c) == 0) {
                    usage = 0;
                }
                break;
        }
    }
    return false;
}

void interfaceEvent(hid_host_device_handle_t handle, hid_host_interface_event_t event, void*)
{
    if (event == HID_HOST_INTERFACE_EVENT_DISCONNECTED) {
        portENTER_CRITICAL(&readingLock);
        if (handle == active) {
            active = nullptr;
            reading = {};
        }
        portEXIT_CRITICAL(&readingLock);
        return;
    }
    if (event != HID_HOST_INTERFACE_EVENT_INPUT_REPORT) {
        return;
    }

    std::array<uint8_t, 128> data{};
    size_t length = 0;
    if (hid_host_device_get_raw_input_report_data(handle, data.data(), data.size(), &length) != ESP_OK ||
        length == 0) {
        return;
    }

    portENTER_CRITICAL(&readingLock);
    if (handle == active) {
        const bool dualsense = reading.vendor == 0x054c && reading.product == 0x0ce6;
        if (!dualsense || (length == 64 && data[0] == 1)) {
            ++reading.reports;
        }
        if (dualsense && length == 64 && data[0] == 1) {
            // DualSense USB report 01 holds charge state and battery band at byte 53.
            const unsigned level = data[53] & 0xf;
            const unsigned state = data[53] >> 4;
            reading.battery = -1;
            reading.charging = -1;
            if (state <= 2 && level <= 10) {
                reading.battery = state == 2 ? 100 : std::min(100U, 10 * level + 5);
                reading.charging = state == 1;
            }
        }
    }
    portEXIT_CRITICAL(&readingLock);
}

void setupInterface(hid_host_device_handle_t handle)
{
    hid_host_dev_params_t params{};
    if (hid_host_device_get_params(handle, &params) != ESP_OK) {
        return;
    }
    if (params.proto == HID_PROTOCOL_KEYBOARD && params.sub_class == HID_SUBCLASS_BOOT_INTERFACE) {
        setupKeyboard(handle);
        return;
    }
    if (params.proto != HID_PROTOCOL_NONE || readGamepad().connected) {
        return;
    }
    hid_host_device_config_t config{};
    config.callback = interfaceEvent;
    if (hid_host_device_open(handle, &config) != ESP_OK) {
        return;
    }

    size_t length = 0;
    const auto* descriptor = hid_host_get_report_descriptor(handle, &length);
    if (!descriptor || !gamepadDescriptor(descriptor, length)) {
        hid_host_device_close(handle);
        return;
    }
    hid_host_dev_info_t info{};
    hid_host_get_device_info(handle, &info);
    portENTER_CRITICAL(&readingLock);
    active = handle;
    reading.vendor = info.VID;
    reading.product = info.PID;
    reading.connected = true;
    portEXIT_CRITICAL(&readingLock);

    if (hid_host_device_start(handle) != ESP_OK) {
        hid_host_device_close(handle);
        interfaceEvent(handle, HID_HOST_INTERFACE_EVENT_DISCONNECTED, nullptr);
        return;
    }
    ESP_LOGI(tag, "USB HID pad %04x:%04x", info.VID, info.PID);
}

void worker(void*)
{
    hid_host_device_handle_t handle;
    while (xQueueReceive(connectedInterfaces, &handle, portMAX_DELAY) == pdTRUE) {
        setupInterface(handle);
    }
    vTaskDelete(nullptr);
}

void driverEvent(hid_host_device_handle_t handle, hid_host_driver_event_t event, void*)
{
    if (event == HID_HOST_DRIVER_EVENT_CONNECTED && xQueueSend(connectedInterfaces, &handle, 0) != pdTRUE) {
        ESP_LOGW(tag, "HID interface queue full");
    }
}
}

esp_err_t startUsbInput()
{
    connectedInterfaces = xQueueCreate(8, sizeof(hid_host_device_handle_t));
    if (!connectedInterfaces) {
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t result = bsp_usb_host_start(BSP_USB_HOST_POWER_MODE_USB_DEV, true);
    if (result != ESP_OK) {
        vQueueDelete(connectedInterfaces);
        return result;
    }

    hid_host_driver_config_t config{};
    config.create_background_task = true;
    config.task_priority = 6;
    config.stack_size = 4096;
    config.core_id = 0;
    config.callback = driverEvent;
    const esp_err_t installed = hid_host_install(&config);
    if (installed != ESP_OK) {
        vQueueDelete(connectedInterfaces);
        return installed;
    }
    if (xTaskCreatePinnedToCore(worker, "usb_gamepad", 4096, nullptr, 4, nullptr, 0) != pdPASS) {
        // Preserve the queue if the host can't uninstall while enumerating.
        if (hid_host_uninstall() == ESP_OK) {
            vQueueDelete(connectedInterfaces);
        }
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

GamepadReading readGamepad()
{
    portENTER_CRITICAL(&readingLock);
    const auto sample = reading;
    portEXIT_CRITICAL(&readingLock);
    return sample;
}

KeyboardReading takeKeyboard()
{
    portENTER_CRITICAL(&readingLock);
    const auto sample = keyboard;
    keyboard.keys.pressed = 0;
    portEXIT_CRITICAL(&readingLock);
    return sample;
}

}
