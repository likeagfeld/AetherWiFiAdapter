# SPDX-License-Identifier: GPL-3.0-only
# The helper library (saturnet/helper/link, helper/p2) and its shell (saturnet/aether/fw), copied here by
# tools/build-meas.sh. keep.txt names the functions the linker must keep although nothing calls them yet,
# so that the library's own static data is in the image as it will be.
file(GLOB srcs "${CMAKE_CURRENT_LIST_DIR}/*.c")
# the modem side (firmware-modem), when the build joins it: its link layer in RAM
set(lf "")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/modem.lf")
    set(lf LDFRAGMENTS "modem.lf")
endif()
idf_component_register(SRCS ${srcs} INCLUDE_DIRS "." PRIV_REQUIRES lwip aw_core ${lf})
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/keep.txt" keep)
foreach(sym ${keep})
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u ${sym}")
endforeach()

if(CONFIG_AW_MM_KEEP)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC AEFW_KEEP=1)
endif()
