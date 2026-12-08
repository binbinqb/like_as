likeas_image_sources(
    src/Crc_8.c src/Crc_8H2F.c src/Crc_16.c src/Crc_32.c src/Crc_32P4.c)
target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
