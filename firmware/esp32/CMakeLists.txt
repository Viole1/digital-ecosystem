# ESP-IDF project for ESP32-S3 (N16R8: 16 MB flash, 8 MB PSRAM).
#
# Build from this directory with the ESP-IDF environment active, e.g. on Windows:
#   C:\esp\v6.1.1\export.ps1
#   idf.py set-target esp32s3
#   idf.py build
#   idf.py -p COM5 flash monitor
#
# The simulation core itself is not copied here: components/digital_ecosystem_core references
# the repository's include/ and src/ directly (see its CMakeLists.txt), so the desktop build and
# the firmware always compile the exact same evolution/VM/world logic.
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(digital_ecosystem_firmware)
