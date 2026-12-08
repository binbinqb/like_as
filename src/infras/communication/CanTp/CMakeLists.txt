likeas_bsw_module(CANTP CanTp.c)
set_property(SOURCE CanTp.c TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY INCLUDE_DIRECTORIES
    "${BSW}/system/topic/include")
