// SPDX-License-Identifier: AGPL-3.0-only
#include "usb_input.hpp"

#include <algorithm>
#include <array>

#include "bsp/m5stack_tab5.h"
#include "esp_log.h"
#include "keyboard_hid.hpp"
#include "gamepad_hid.hpp"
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
#ifndef USB_DWC_HAL_INIT_HAS_CONFIG
bool useFullLowSpeed;
#endif
QueueHandle_t connectedInterfaces;
portMUX_TYPE readingLock = portMUX_INITIALIZER_UNLOCKED;
GamepadReading reading;
GamepadLayout gamepadLayout;
std::array<uint16_t, 256> gamepadReportStates{};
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
        uint8_t id;
        uint16_t buttons;
        int battery;
        if (gamepadLayout.decode(data.data(), length, id, buttons, battery)) {
            ++reading.reports;
            gamepadReportStates[id] = buttons;
            uint16_t held = 0;
            for (const auto state : gamepadReportStates) held |= state;
            reading.keys.pressed |= held & ~reading.keys.held;
            reading.keys.held = held;
            if (battery >= 0) reading.battery = battery;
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
    if (event == HID_HOST_INTERFACE_EVENT_DISCONNECTED) {
        const auto error = hid_host_device_close(handle);
        if (error != ESP_OK)
            ESP_LOGW(tag, "Close disconnected HID interface: %s", esp_err_to_name(error));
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
    const auto pad = useKeyboard ? GamepadLayout{} : parseGamepad(descriptor, length);
    const bool usePad = pad.size != 0;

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
        gamepadLayout = pad;
        gamepadReportStates.fill(0);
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

extern "C" void __real_usb_dwc_hal_core_soft_reset(usb_dwc_hal_context_t* hal);

extern "C" void __wrap_usb_dwc_hal_core_soft_reset(usb_dwc_hal_context_t* hal)
{
    __real_usb_dwc_hal_core_soft_reset(hal);
#ifndef USB_DWC_HAL_INIT_HAS_CONFIG
    // A disconnect can reset the controller and clear its host configuration.
    if (useFullLowSpeed && hal->dev == USB_DWC_LL_GET_HW(usbAPort)) {
        usb_dwc_ll_hcfg_set_fsls_supp_only(hal->dev);
    }
#endif
}

esp_err_t startUsbInput(bool fullLowSpeed)
{
    connectedInterfaces = xQueueCreate(8, sizeof(hid_host_device_handle_t));
    if (!connectedInterfaces) {
        return ESP_ERR_NO_MEM;
    }
    usb_host_config_t host{};
    host.root_port_unpowered = true;
    host.intr_flags = ESP_INTR_FLAG_LOWMED;
    host.peripheral_map = 1u << usbAPort;
#ifdef USB_DWC_HAL_INIT_HAS_CONFIG
    host.fsls_only = fullLowSpeed;
#else
    useFullLowSpeed = fullLowSpeed;
#endif
    const auto result = usb_host_install(&host);
    if (result != ESP_OK) {
        vQueueDelete(connectedInterfaces);
        return result;
    }
#ifndef USB_DWC_HAL_INIT_HAS_CONFIG
    // ESP-IDF 5.5 exposes FSLSSupp through the low-level API. Set it before
    // enabling the root port so the first bus reset uses the selected mode.
    if (fullLowSpeed) usb_dwc_ll_hcfg_set_fsls_supp_only(USB_DWC_LL_GET_HW(usbAPort));
#endif
    ESP_LOGI(tag, "USB-A mode: %s", fullLowSpeed ? "full/low speed" : "high speed enabled");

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
