cmake_minimum_required(VERSION 3.22)
# Doomek: PrBoom on an ESP32-S3 (based on arkadijs/esp32-doom), picture on a 128x64 OLED, log on UART0.
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.port" "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.doomek")
set(COMPONENTS esptool_py main prboom-esp32-compat prboom doomek)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(doomek)
