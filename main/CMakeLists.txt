# SPDX-License-Identifier: AGPL-3.0-only
idf_component_register(
    SRCS "main.cpp" "display.cpp" "game.cpp" "usb_input.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_timer esp_lcd esp_driver_ppa esp_driver_i2c esp_app_format
)
