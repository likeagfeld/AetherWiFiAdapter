cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# The portal only accepts firmware files whose project name is exactly this (aw_update.c).
project(aether-wifi-adapter)
