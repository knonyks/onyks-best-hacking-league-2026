# ESP-IDF component (used when the project adds this folder to EXTRA_COMPONENT_DIRS).
# PlatformIO uses library.json instead.
idf_component_register(SRCS "src/map_tiles.cpp" "src/map_inflate.cpp"
                       INCLUDE_DIRS "src")
