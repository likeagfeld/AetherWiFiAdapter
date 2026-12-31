# SPDX-License-Identifier: GPL-3.0-only
# The Door. idf.py -DAEDOOR_WHO=DOOR [-DDG_TEST=1] build
cmake_minimum_required(VERSION 3.16)
set(AEDOOR_WHO DOOR)
set(EXTRA_COMPONENT_DIRS ../components)
if(AEDOOR_REHEARSE)     # the rehearsal's addresses, and the chooser's "this start went well"
    list(APPEND EXTRA_COMPONENT_DIRS ../rehearse/rh_app)
    set(COMPONENTS main rh_app)
else()
    set(COMPONENTS main)
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
file(STRINGS version.txt PROJECT_VER)
project(aether-wifi-adapter-door)
