# SPDX-License-Identifier: AGPL-3.0-only
cmake_minimum_required(VERSION 3.16)
project(tab5tris_tests LANGUAGES C CXX)
enable_testing()

set(firmware "${CMAKE_CURRENT_LIST_DIR}/../main")
include("${firmware}/tab5/upstream.cmake")
include("${firmware}/tab5/sources.cmake")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_executable(game_tests game.cpp "${firmware}/tab5/rgb565_blitters.c" ${tab5_game_sources})
target_compile_features(game_tests PRIVATE cxx_std_17)
target_compile_definitions(game_tests PRIVATE TE TAB5 TLN_EXCLUDE_WINDOW TAB5_TILE_SCALE=1)
target_include_directories(game_tests PRIVATE
    "${firmware}/tab5" "${APOTRIS_GENERATED}" "${tilengine_SOURCE_DIR}/include"
    "${apotris_SOURCE_DIR}/include" "${tilengine_SOURCE_DIR}/src")
target_compile_options(game_tests PRIVATE -ffunction-sections -fdata-sections)
if(APPLE)
    target_link_options(game_tests PRIVATE -Wl,-dead_strip)
else()
    target_link_options(game_tests PRIVATE -Wl,--gc-sections)
endif()

add_executable(hid_tests hid.cpp "${firmware}/keyboard_hid.cpp")
target_include_directories(hid_tests PRIVATE "${firmware}")
target_compile_features(hid_tests PRIVATE cxx_std_17)
add_test(NAME hid_reports COMMAND hid_tests)

add_test(NAME rules COMMAND game_tests rules)
add_test(NAME attract COMMAND game_tests attract)
add_test(NAME demo_off COMMAND game_tests demo_off)
add_test(NAME pause_resume COMMAND game_tests pause)
add_test(NAME tab5_options COMMAND game_tests options)
add_test(NAME quit COMMAND game_tests quit)
foreach(mode IN ITEMS Marathon Sprint Dig Ultra Blitz Combo Survival Classic Master Death Zen "CPU Battle" Training)
    string(REPLACE " " "_" name "${mode}")
    add_test(NAME "mode_${name}" COMMAND game_tests mode "${mode}")
endforeach()

foreach(screen IN ITEMS Stats Links "Skin Editor" "Color Editor" Credits Tab5 Graphics Audio Controls Handling Gameplay Saving)
    string(REPLACE " " "_" name "${screen}")
    add_test(NAME "menu_${name}" COMMAND game_tests menu "${screen}")
endforeach()
add_test(NAME scanout_audit COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/test_scanout.py")

foreach(module IN ITEMS battery soft_dip)
    add_executable("${module}_tests" "${module}.cpp" "${firmware}/${module}.cpp")
    target_include_directories("${module}_tests" PRIVATE "${firmware}" fakes)
    target_compile_features("${module}_tests" PRIVATE cxx_std_17)
    add_test(NAME "${module}" COMMAND "${module}_tests")
endforeach()

get_property(test_names DIRECTORY PROPERTY TESTS)
set_tests_properties(${test_names} PROPERTIES TIMEOUT 30)
