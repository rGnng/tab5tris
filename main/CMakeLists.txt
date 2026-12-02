# SPDX-License-Identifier: AGPL-3.0-only
idf_component_register(
    SRCS "main.cpp" "display.cpp" "game.cpp" "apotris/blockEngine.cpp" "apotris/tetromino.cpp" "apotris/xoshiro128plusplus.c" "usb_input.cpp" "keyboard_hid.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_timer esp_lcd esp_driver_ppa esp_driver_i2c esp_app_format hal
)

if(CONFIG_TAB5TRIS_USB_FULL_LOW_SPEED)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=usb_dwc_hal_core_soft_reset")
endif()
