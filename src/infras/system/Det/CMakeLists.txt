# The reporter is always linked by this App. MODULE_DET controls the validation macros.
likeas_image_sources(Det.c)
target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
