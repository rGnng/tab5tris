# SPDX-License-Identifier: AGPL-3.0-only
include("${CMAKE_CURRENT_LIST_DIR}/tab5/sources.cmake")

idf_component_register(
    SRCS "main.cpp" "display.cpp" "usb_input.cpp" "usb_gamepad.cpp" "keyboard_hid.cpp" "gamepad_protocol.cpp"
        "tab5_settings.cpp" "button_test.cpp" "battery.cpp" "board_power.cpp"
        "tab5/platform.cpp" "tab5/audio.cpp" "tab5/rgb565_blitters.c"
        ${tab5_game_sources}
    EMBED_FILES "${APOTRIS_GENERATED}/effects.pcm"
    INCLUDE_DIRS "." "tab5" "${APOTRIS_GENERATED}" "${tilengine_SOURCE_DIR}/include" "${apotris_SOURCE_DIR}/include"
    PRIV_INCLUDE_DIRS "${tilengine_SOURCE_DIR}/src"
    PRIV_REQUIRES esp_timer esp_lcd espressif__esp_lcd_touch esp_driver_ppa esp_driver_i2c
                  esp_app_format esp_mm esp_hw_support hal nvs_flash
)
if(CONFIG_TAB5TRIS_DETAIL_NATIVE)
    set(tab5_scene_scale 4)
elseif(CONFIG_TAB5TRIS_DETAIL_FAST)
    set(tab5_scene_scale 1)
else()
    set(tab5_scene_scale 2)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE TAB5 TE TLN_EXCLUDE_WINDOW TAB5_TILE_SCALE=${tab5_scene_scale})
set_source_files_properties("display.cpp" PROPERTIES COMPILE_OPTIONS "-O3")
set_source_files_properties(${apotris_game} "${APOTRIS_GENERATED}/renderer.cpp"
    "${APOTRIS_GENERATED}/screen_menu.cpp" "${APOTRIS_GENERATED}/scene.cpp" "${APOTRIS_GENERATED}/game.cpp"
    "${APOTRIS_GENERATED}/screen_credits.cpp" "${APOTRIS_GENERATED}/game_menus.cpp"
    "${APOTRIS_GENERATED}/screen_play_options.cpp"
    "${APOTRIS_GENERATED}/rumble_patterns.cpp" "${APOTRIS_GENERATED}/screen_controls.cpp"
    PROPERTIES COMPILE_OPTIONS "-O2")
set_source_files_properties(${tilengine_core} "${APOTRIS_GENERATED}/tilengine_draw.c"
    "${APOTRIS_GENERATED}/tilengine_palette.c" "tab5/rgb565_blitters.c" "tab5/platform.cpp"
    PROPERTIES COMPILE_OPTIONS "-O3;-Wno-error=return-type;-Wno-error=format;-Wno-error=format-truncation;-Wno-error=stringop-truncation")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error=address -Wno-error=parentheses -Wno-error=unknown-pragmas -Wno-error=unused-label -Wno-error=incompatible-pointer-types)
idf_component_get_property(usb_component_dir espressif__usb COMPONENT_DIR)
target_include_directories(${COMPONENT_LIB} PRIVATE "${usb_component_dir}/private_include")
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=i2s_new_channel"
    "-Wl,--wrap=hcd_port_recover" "-Wl,--wrap=hcd_port_command" "-Wl,--wrap=enum_install")
