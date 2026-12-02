// SPDX-License-Identifier: AGPL-3.0-only
#include "usb_input.hpp"

#include <algorithm>
#include <array>

#include "bsp/m5stack_tab5.h"
#include "esp_log.h"
#include "keyboard_hid.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/usb_dwc_hal.h"
#include "sdkconfig.h"
#include "usb/hid_host.h"
#include "usb/usb_host.h"

namespace tab5tris {
namespace {
constexpr auto tag = "usb_input";
constexpr unsigned usbAPort = 0;
QueueHandle_t connectedInterfaces;
portMUX_TYPE readingLock = portMUX_INITIALIZER_UNLOCKED;
GamepadReading reading;
hid_host_device_handle_t active;
KeyboardReading keyboard;
hid_host_device_handle_t activeKeyboard;

KeyboardLayout keyboardLayout;
std::array<uint16_t, 256> keyboardReportStates;
bool bootKeyboard;
bool bootLayoutAllowed;
unsigned rawKeyboardReports;
bool previousEnterToken;

void keyboardEvent(hid_host_device_handle_t handle, hid_host_interface_event_t event)
{
    if (event == HID_HOST_INTERFACE_EVENT_DISCONNECTED) {
        portENTER_CRITICAL(&readingLock);
        activeKeyboard = nullptr;
        keyboard = {};
        portEXIT_CRITICAL(&readingLock);
        ESP_LOGI(tag, "Keyboard disconnected");
        return;
    }
    if (event != HID_HOST_INTERFACE_EVENT_INPUT_REPORT) {
        return;
    }
    std::array<uint8_t, 128> data{};
    size_t length = 0;
    if (hid_host_device_get_raw_input_report_data(handle, data.data(), data.size(), &length) != ESP_OK) {
        return;
    }
    uint16_t held = 0;
    uint8_t id = 0;
    bool decoded = bootKeyboard ? decodeBootKeyboard(data.data(), length, held) :
                   keyboardLayout.decode(data.data(), length, id, held);
    if (!decoded && bootLayoutAllowed && length == 8) {
        decoded = decodeBootKeyboard(data.data(), length, held);
        if (decoded) {
            bootKeyboard = true;
        }
    }
    const auto end = data.begin() + length;
    const bool enterToken = std::find(data.begin(), end, 0x28) != end ||
                            std::find(data.begin(), end, 0x58) != end;
    if (++rawKeyboardReports <= 4 || enterToken != previousEnterToken) {
        ESP_LOGI(tag, "Keyboard report %u: bytes=%zu, id=%u, decoded=%d, enter-usage=%d, controls=%03x",
                 rawKeyboardReports, length, id, decoded, enterToken, held);
    }
    previousEnterToken = enterToken;
    if (!decoded) {
        return;
    }
    if (!bootKeyboard) {
        keyboardReportStates[id] = held;
        held = 0;
        for (size_t i = 0; i < keyboardLayout.size; ++i) {
            held |= keyboardReportStates[keyboardLayout.fields[i].reportId];
        }
    }
    portENTER_CRITICAL(&readingLock);
    const auto pressed = held & ~keyboard.keys.held;
    keyboard.keys.pressed |= pressed;
    keyboard.keys.held = held;
    const bool first = keyboard.reports++ == 0;
    portEXIT_CRITICAL(&readingLock);
    if (first) {
        ESP_LOGI(tag, "First keyboard input report, %zu bytes", length);
    }
    if (pressed & Play) {
        ESP_LOGI(tag, "Keyboard Enter mapped to Play");
    }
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
            const unsigned hat = data[8] & 15;
            uint16_t buttons = 0;
            if (hat >= 5 && hat <= 7) buttons |= Left;
            if (hat >= 1 && hat <= 3) buttons |= Right;
            if (hat >= 3 && hat <= 5) buttons |= Down;
            if (hat == 0) buttons |= Drop;
            if (data[8] & 0x20) buttons |= RotateClockwise;
            if (data[8] & 0x10) buttons |= RotateAnticlockwise;
            if (data[9] & 3) buttons |= Hold;
            if (data[9] & 0x20) buttons |= Play;
            if (data[9] & 0x10) buttons |= Pause;
            reading.keys.pressed |= buttons & ~reading.keys.held;
            reading.keys.held = buttons;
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

void hidEvent(hid_host_device_handle_t handle, hid_host_interface_event_t event, void* context)
{
    portENTER_CRITICAL(&readingLock);
    const bool isKeyboard = activeKeyboard == handle;
    portEXIT_CRITICAL(&readingLock);
    if (isKeyboard) {
        keyboardEvent(handle, event);
    } else {
        interfaceEvent(handle, event, context);
    }
}

void setupInterface(hid_host_device_handle_t handle)
{
    hid_host_dev_params_t params{};
    if (hid_host_device_get_params(handle, &params) != ESP_OK) {
        return;
    }
    const bool keyboardBootInterface = params.proto == HID_PROTOCOL_KEYBOARD &&
                                       params.sub_class == HID_SUBCLASS_BOOT_INTERFACE;
    if (!keyboardBootInterface && params.proto != HID_PROTOCOL_NONE) {
        return;
    }

    hid_host_device_config_t config{};
    config.callback = hidEvent;
    if (const auto error = hid_host_device_open(handle, &config); error != ESP_OK) {
        ESP_LOGW(tag, "Open HID interface %u: %s", params.iface_num, esp_err_to_name(error));
        return;
    }

    hid_host_dev_info_t info{};
    hid_host_get_device_info(handle, &info);
    ESP_LOGI(tag, "HID %04x:%04x interface %u, protocol %u, subclass %u",
             info.VID, info.PID, params.iface_num, params.proto, params.sub_class);

    size_t length = 0;
    const auto* descriptor = hid_host_get_report_descriptor(handle, &length);
    const auto layout = parseKeyboard(descriptor, length);
    bool useBoot = false;
    if (keyboardBootInterface && layout.size != 0) {
        const auto protocol = hid_class_request_set_protocol(handle, HID_REPORT_PROTOCOL_REPORT);
        if (protocol != ESP_OK) {
            ESP_LOGW(tag, "Keyboard report protocol: %s", esp_err_to_name(protocol));
        }
    }
    if (keyboardBootInterface && layout.size == 0) {
        const auto protocol = hid_class_request_set_protocol(handle, HID_REPORT_PROTOCOL_BOOT);
        useBoot = protocol == ESP_OK;
        if (!useBoot) {
            ESP_LOGW(tag, "Keyboard boot protocol: %s", esp_err_to_name(protocol));
        }
        if (useBoot) {
            hid_class_request_set_idle(handle, 0, 0);
        }
    }
    const bool useKeyboard = useBoot || layout.size != 0;
    const bool usePad = !useKeyboard && descriptor && gamepadDescriptor(descriptor, length);

    portENTER_CRITICAL(&readingLock);
    const bool claimKeyboard = useKeyboard && !activeKeyboard;
    const bool claimPad = usePad && !active;
    if (claimKeyboard) {
        keyboardLayout = layout;
        keyboardReportStates.fill(0);
        bootKeyboard = useBoot;
        bootLayoutAllowed = keyboardBootInterface;
        rawKeyboardReports = 0;
        previousEnterToken = false;
        activeKeyboard = handle;
        keyboard = {};
        keyboard.connected = true;
    } else if (claimPad) {
        active = handle;
        reading.vendor = info.VID;
        reading.product = info.PID;
        reading.connected = true;
    }
    portEXIT_CRITICAL(&readingLock);
    if (!claimKeyboard && !claimPad) {
        hid_host_device_close(handle);
        return;
    }

    if (const auto error = hid_host_device_start(handle); error != ESP_OK) {
        ESP_LOGW(tag, "Start HID interface %u: %s", params.iface_num, esp_err_to_name(error));
        hidEvent(handle, HID_HOST_INTERFACE_EVENT_DISCONNECTED, nullptr);
        hid_host_device_close(handle);
        return;
    }
    ESP_LOGI(tag, "USB %s connected", claimKeyboard ? (useBoot ? "boot keyboard" : "report keyboard") : "gamepad");
}

void hostEvents(void*)
{
    while (true) {
        uint32_t flags = 0;
        if (usb_host_lib_handle_events(portMAX_DELAY, &flags) == ESP_OK &&
            (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)) {
            usb_host_device_free_all();
        }
    }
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

#ifdef CONFIG_TAB5TRIS_USB_FULL_LOW_SPEED
extern "C" void __real_usb_dwc_hal_core_soft_reset(usb_dwc_hal_context_t* hal);

extern "C" void __wrap_usb_dwc_hal_core_soft_reset(usb_dwc_hal_context_t* hal)
{
    __real_usb_dwc_hal_core_soft_reset(hal);
#ifndef USB_DWC_HAL_INIT_HAS_CONFIG
    // A disconnect can reset the controller and clear its host configuration.
    if (hal->dev == USB_DWC_LL_GET_HW(usbAPort)) {
        usb_dwc_ll_hcfg_set_fsls_supp_only(hal->dev);
    }
#endif
}
#endif

esp_err_t startUsbInput()
{
    connectedInterfaces = xQueueCreate(8, sizeof(hid_host_device_handle_t));
    if (!connectedInterfaces) {
        return ESP_ERR_NO_MEM;
    }
    usb_host_config_t host{};
    host.root_port_unpowered = true;
    host.intr_flags = ESP_INTR_FLAG_LOWMED;
    host.peripheral_map = 1u << usbAPort;
#ifdef CONFIG_TAB5TRIS_USB_FULL_LOW_SPEED
#ifdef USB_DWC_HAL_INIT_HAS_CONFIG
    host.fsls_only = true;
#endif
#endif
    const auto result = usb_host_install(&host);
    if (result != ESP_OK) {
        vQueueDelete(connectedInterfaces);
        return result;
    }
#ifdef CONFIG_TAB5TRIS_USB_FULL_LOW_SPEED
#ifndef USB_DWC_HAL_INIT_HAS_CONFIG
    // ESP-IDF 5.5 exposes FSLSSupp through the low-level API. Set it before
    // enabling the root port so the first bus reset uses the selected mode.
    usb_dwc_ll_hcfg_set_fsls_supp_only(USB_DWC_LL_GET_HW(usbAPort));
#endif
    ESP_LOGI(tag, "USB-A mode: full/low speed");
#else
    ESP_LOGI(tag, "USB-A mode: high speed enabled");
#endif

    hid_host_driver_config_t config{};
    config.create_background_task = true;
    config.task_priority = 6;
    config.stack_size = 4096;
    config.core_id = 0;
    config.callback = driverEvent;
    const auto installed = hid_host_install(&config);
    if (installed != ESP_OK) {
        usb_host_uninstall();
        vQueueDelete(connectedInterfaces);
        return installed;
    }

    TaskHandle_t handler = nullptr;
    if (xTaskCreatePinnedToCore(worker, "usb_input", 6144, nullptr, 4, &handler, 0) != pdPASS ||
        xTaskCreatePinnedToCore(hostEvents, "usb_events", 4096, nullptr, 9, nullptr, 0) != pdPASS) {
        if (handler) {
            vTaskDelete(handler);
        }
        hid_host_uninstall();
        usb_host_uninstall();
        vQueueDelete(connectedInterfaces);
        return ESP_ERR_NO_MEM;
    }

    const auto power = bsp_feature_enable(BSP_FEATURE_USB, true);
    if (power != ESP_OK) {
        return power;
    }
    return usb_host_lib_set_root_port_power(true);
}

GamepadReading readGamepad()
{
    portENTER_CRITICAL(&readingLock);
    const auto sample = reading;
    reading.keys.pressed = 0;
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
