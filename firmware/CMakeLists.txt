# Puffs keychain recorder firmware
# Board: Waveshare ESP32-S3-Touch-AMOLED-1.75 (-B = with case)
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# LVGL includes main/lvfast/puffs_blend.h (CONFIG_LV_DRAW_SW_ASM_CUSTOM_INCLUDE)
idf_build_set_property(COMPILE_OPTIONS "-I${CMAKE_CURRENT_LIST_DIR}/main/lvfast" APPEND)
project(puffs)
