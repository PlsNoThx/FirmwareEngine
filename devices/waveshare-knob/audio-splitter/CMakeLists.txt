# Knob audio share: bluetooth-a2dp-splitter for the knob's second ESP32. Build with ./build.sh
# or idf.py. Settings: config/splitter_config.h.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Keep the build machine's folder names out of the binary.
idf_build_set_property(COMPILE_OPTIONS "-ffile-prefix-map=$ENV{HOME}=~" APPEND)
project(knob_audio_share)
