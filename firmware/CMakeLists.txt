# Puffs keychain recorder firmware
# Board: Waveshare ESP32-S3-Touch-AMOLED-1.75 (-B = with case)
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# LVGL includes main/lvfast/puffs_blend.h (CONFIG_LV_DRAW_SW_ASM_CUSTOM_INCLUDE)
idf_build_set_property(COMPILE_OPTIONS "-I${CMAKE_CURRENT_LIST_DIR}/main/lvfast" APPEND)
# The version is the commit alone ("build 9646eef" in battery.log): IDF's own would name the newest git tag instead
execute_process(COMMAND git describe --always --dirty --abbrev=7 --match no-tag-like-this WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
                OUTPUT_VARIABLE PROJECT_VER OUTPUT_STRIP_TRAILING_WHITESPACE)
project(puffs)
# Text wraps at spaces and hyphens only (31 Dec): LVGL's own set has the comma and the full stop too, so a line could end
# right after one and the next began with its space
idf_component_get_property(puffs_lvgl_lib lvgl__lvgl COMPONENT_LIB)
target_compile_definitions(${puffs_lvgl_lib} PRIVATE "LV_TXT_BREAK_CHARS=\" -\"")
