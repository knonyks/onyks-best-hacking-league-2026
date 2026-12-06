# ESP-IDF component (used when the project adds this folder to EXTRA_COMPONENT_DIRS).
# PlatformIO uses library.json instead. Needs RadioLib as a component (e.g. idf_component.yml).
idf_component_register(SRCS "src/bunker_proto.cpp" "src/bunker_radio.cpp"
                       INCLUDE_DIRS "src"
                       REQUIRES esp_driver_spi esp_driver_gpio RadioLib)
