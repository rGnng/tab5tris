# SPDX-License-Identifier: AGPL-3.0-only
set(apotris_game
    blockEngine bot descriptions game menus multiplayer multiplayerClasses
    matchmakingQueue prng rumblePatterns scene screenAudio screenControls
    screenCredits screenColorEditor screenException screenGraphics screenHandling screenLinks
    screenMultiplayerResults screenPlayOptions screenSkinEditor skinFile sprites
    stb_impl tetromino)
list(TRANSFORM apotris_game PREPEND "${apotris_SOURCE_DIR}/source/")
list(TRANSFORM apotris_game APPEND ".cpp")

file(GLOB tilengine_core "${tilengine_SOURCE_DIR}/src/*.c")
list(FILTER tilengine_core EXCLUDE REGEX "/(Test|Draw|Palette|Blitters)\\.c$")

idf_component_register(
    SRCS "main.cpp" "display.cpp" "usb_input.cpp" "keyboard_hid.cpp" "soft_dip.cpp" "battery.cpp"
        "tab5/platform.cpp" "tab5/audio.cpp" "tab5/rgb565_blitters.c"
        "${APOTRIS_GENERATED}/entry.cpp" "${APOTRIS_GENERATED}/renderer.cpp" "${APOTRIS_GENERATED}/menu_system.cpp"
        "${APOTRIS_GENERATED}/assets.cpp" "${APOTRIS_GENERATED}/text.cpp" "${APOTRIS_GENERATED}/saving.cpp"
        "${APOTRIS_GENERATED}/screen_title.cpp"
        "${APOTRIS_GENERATED}/qrcodegen.c" "${APOTRIS_GENERATED}/tilengine_draw.c"
        "${APOTRIS_GENERATED}/tilengine_palette.c"
        "${apotris_SOURCE_DIR}/source/xoshiro128plusplus.c"
        ${apotris_game} ${tilengine_core}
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
set_source_files_properties(${apotris_game} "${APOTRIS_GENERATED}/renderer.cpp" "${APOTRIS_GENERATED}/screen_title.cpp"
    PROPERTIES COMPILE_OPTIONS "-O2")
set_source_files_properties(${tilengine_core} "${APOTRIS_GENERATED}/tilengine_draw.c"
    "${APOTRIS_GENERATED}/tilengine_palette.c" "tab5/rgb565_blitters.c" "tab5/platform.cpp"
    PROPERTIES COMPILE_OPTIONS "-O3;-Wno-error=return-type;-Wno-error=format;-Wno-error=format-truncation;-Wno-error=stringop-truncation")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error=address -Wno-error=parentheses -Wno-error=unknown-pragmas -Wno-error=unused-label -Wno-error=incompatible-pointer-types)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=usb_dwc_hal_core_soft_reset")
