include(FetchContent)
FetchContent_Declare(apotris
    GIT_REPOSITORY https://gitea.com/akouzoukos/apotris.git
    GIT_SUBMODULES ""
    GIT_TAG c0b7d1a5ca7475a429666632807d1e471b8d144b)
FetchContent_Declare(tilengine
    GIT_REPOSITORY https://gitea.com/Apotris/Tilengine.git
    GIT_TAG 114c5e794c39cc8e8a3db36eec6eb3442cdd08ed)
FetchContent_Declare(font8x8
    GIT_REPOSITORY https://github.com/dhepper/font8x8.git
    GIT_TAG 8e279d2d864e79128e96188a6b9526cfa3fbfef9)
foreach(dep apotris tilengine font8x8)
    FetchContent_Populate(${dep})
endforeach()

find_program(TAB5_PYTHON python3 REQUIRED)
set(APOTRIS_GENERATED "${CMAKE_BINARY_DIR}/apotris-tab5")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/prepare.py")
execute_process(
    COMMAND "${TAB5_PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/prepare.py"
            "${apotris_SOURCE_DIR}" "${APOTRIS_GENERATED}" "${font8x8_SOURCE_DIR}/font8x8_basic.h"
            "${tilengine_SOURCE_DIR}"
    RESULT_VARIABLE prepare_result)
if(NOT prepare_result EQUAL 0)
    message(FATAL_ERROR "Apotris Tab5 source preparation failed")
endif()
