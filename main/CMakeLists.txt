# SPDX-License-Identifier: AGPL-3.0-only
set(apotris_game
    blockEngine bot descriptions game menuSystem menus multiplayer multiplayerClasses
    matchmakingQueue prng rumblePatterns scene screenAudio screenControls
    screenCredits screenColorEditor screenException screenGraphics screenHandling screenLinks
    screenMultiplayerResults screenPlayOptions screenSkinEditor skinFile screenTitle sprites
    stb_impl tetromino)
list(TRANSFORM apotris_game PREPEND "${apotris_SOURCE_DIR}/source/")
list(TRANSFORM apotris_game APPEND ".cpp")

file(GLOB tilengine_core "${tilengine_SOURCE_DIR}/src/*.c")
list(FILTER tilengine_core EXCLUDE REGEX "/Test\\.c$")

idf_component_register(
    SRCS "main.cpp" "display.cpp" "usb_input.cpp" "keyboard_hid.cpp"
        "tab5/platform.cpp" "tab5/audio.cpp"
        "${APOTRIS_GENERATED}/entry.cpp" "${APOTRIS_GENERATED}/renderer.cpp"
        "${APOTRIS_GENERATED}/assets.cpp" "${APOTRIS_GENERATED}/text.cpp" "${APOTRIS_GENERATED}/saving.cpp"
        "${APOTRIS_GENERATED}/qrcodegen.c"
        "${apotris_SOURCE_DIR}/source/xoshiro128plusplus.c"
        ${apotris_game} ${tilengine_core}
    EMBED_FILES "${APOTRIS_GENERATED}/effects.pcm"
    INCLUDE_DIRS "." "tab5" "${APOTRIS_GENERATED}" "${tilengine_SOURCE_DIR}/include" "${apotris_SOURCE_DIR}/include"
    PRIV_REQUIRES esp_timer esp_lcd esp_driver_ppa esp_driver_i2c esp_app_format hal
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE TAB5 TE TLN_EXCLUDE_WINDOW)
set_source_files_properties(${tilengine_core}
    PROPERTIES COMPILE_OPTIONS "-Wno-error=return-type;-Wno-error=format;-Wno-error=format-truncation")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error=address -Wno-error=parentheses -Wno-error=unknown-pragmas -Wno-error=unused-label -Wno-error=incompatible-pointer-types)
if(CONFIG_TAB5TRIS_USB_FULL_LOW_SPEED)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=usb_dwc_hal_core_soft_reset")
endif()
