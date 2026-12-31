# SPDX-License-Identifier: GPL-3.0-only
# A small program with the full firmware's name and its component aedoor: one file, started from both layouts
cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS ../components)
set(COMPONENTS main)
set(AEDOOR_WHO ONE)
set(AEDOOR_FULL 1)
set(DG_TEST 1)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(aether-wifi-adapter)
