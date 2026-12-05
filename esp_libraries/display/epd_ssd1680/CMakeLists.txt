# ESP-IDF component (used when the project adds this folder to EXTRA_COMPONENT_DIRS).
# PlatformIO uses library.json instead.
idf_component_register(SRCS "src/epd_ssd1680.cpp" "src/epd_convert.cpp"
                       INCLUDE_DIRS "src"
                       REQUIRES esp_driver_spi esp_driver_gpio esp_timer)
