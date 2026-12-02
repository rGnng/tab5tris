# SPDX-License-Identifier: AGPL-3.0-only
cmake_minimum_required(VERSION 3.16)
set(IDF_TARGET esp32p4 CACHE STRING "Tab5 processor")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
include(main/tab5/upstream.cmake)
project(tab5tris VERSION 0.4.0)
