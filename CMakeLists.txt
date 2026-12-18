cmake_minimum_required(VERSION 3.16)

set(PROJECT_VER "v1.1.0")
# Build only what main depends on; every other IDF component is left out.
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ESP32-S3-Touch-RLCD-4.2B)
