# audio_chip.bin is the second ESP32's firmware (../../../audio-splitter), copied
# here before the build. With it, the app can update that chip; without it, it can't.
set(audio "")
if(EXISTS ${CMAKE_CURRENT_LIST_DIR}/audio_chip.bin)
    set(audio audio_chip.bin)
endif()
idf_component_register(SRCS "app_share.c" REQUIRES knob_app
                       PRIV_REQUIRES esp_driver_uart esp_timer esp_app_format bootloader_support
                       PRIV_INCLUDE_DIRS ../../../audio-splitter/main
                       EMBED_FILES ${audio})
if(audio)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_AUDIO_CHIP_BIN)
endif()
