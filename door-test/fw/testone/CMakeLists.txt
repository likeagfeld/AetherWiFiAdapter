# SPDX-License-Identifier: GPL-3.0-only
# A small program with the full firmware's name and its component aedoor: one file, started from both layouts
cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS ../components)
set(COMPONENTS main)
set(name aether-wifi-adapter)
if(AEDOOR_REHEARSE)      # on the user's adapter: also the part that tells the chooser "this one went well"
    list(APPEND EXTRA_COMPONENT_DIRS ../rehearse/rh_app)
    list(APPEND COMPONENTS rh_app)
    set(name aether-wifi-adapter-one)
endif()
set(AEDOOR_WHO ONE)
set(AEDOOR_FULL 1)
set(DG_TEST 1)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(${name})
