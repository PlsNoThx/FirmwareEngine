# Knob audio share: bluetooth-a2dp-splitter for the knob's second ESP32. Build with ./build.sh
# or idf.py. Settings: config/splitter_config.h.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Keep the build machine's folder names out of the binary.
idf_build_set_property(COMPILE_OPTIONS "-ffile-prefix-map=$ENV{HOME}=~" APPEND)
# The version is the git hash of this folder: Knob OS offers its copy to the
# audio chip when the two differ, so it must change only when this code does.
execute_process(COMMAND git -c safe.directory=* rev-parse --short=10 HEAD:./
                WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
                OUTPUT_VARIABLE PROJECT_VER OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git -c safe.directory=* status --porcelain -- .
                WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR} OUTPUT_VARIABLE dirty ERROR_QUIET)
if(NOT PROJECT_VER)
    set(PROJECT_VER "unknown")
elseif(dirty)
    string(TIMESTAMP now "%m%d%H%M%S")
    string(APPEND PROJECT_VER "+${now}")
endif()
project(knob_audio_share)
