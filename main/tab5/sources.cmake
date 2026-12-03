# SPDX-License-Identifier: AGPL-3.0-only
set(apotris_game
    blockEngine bot descriptions multiplayer multiplayerClasses
    matchmakingQueue prng screenAudio
    screenColorEditor screenException screenGraphics screenHandling
    screenMultiplayerResults screenPlayOptions screenSkinEditor skinFile sprites
    stb_impl tetromino)
list(TRANSFORM apotris_game PREPEND "${apotris_SOURCE_DIR}/source/")
list(TRANSFORM apotris_game APPEND ".cpp")

file(GLOB tilengine_core "${tilengine_SOURCE_DIR}/src/*.c")
list(FILTER tilengine_core EXCLUDE REGEX "/(Test|Draw|Palette|Blitters)\\.c$")

set(tab5_game_sources
    "${APOTRIS_GENERATED}/entry.cpp" "${APOTRIS_GENERATED}/renderer.cpp" "${APOTRIS_GENERATED}/menu_system.cpp"
    "${APOTRIS_GENERATED}/assets.cpp" "${APOTRIS_GENERATED}/text.cpp" "${APOTRIS_GENERATED}/saving.cpp"
    "${APOTRIS_GENERATED}/screen_menu.cpp" "${APOTRIS_GENERATED}/scene.cpp"
    "${APOTRIS_GENERATED}/screen_credits.cpp" "${CMAKE_CURRENT_LIST_DIR}/credits_links.cpp"
    "${APOTRIS_GENERATED}/game.cpp" "${APOTRIS_GENERATED}/game_menus.cpp" "${APOTRIS_GENERATED}/qrcodegen.c"
    "${CMAKE_CURRENT_LIST_DIR}/game_settings.cpp"
    "${APOTRIS_GENERATED}/rumble_patterns.cpp" "${APOTRIS_GENERATED}/screen_controls.cpp"
    "${APOTRIS_GENERATED}/tilengine_draw.c" "${APOTRIS_GENERATED}/tilengine_palette.c"
    "${apotris_SOURCE_DIR}/source/xoshiro128plusplus.c"
    ${apotris_game} ${tilengine_core})
