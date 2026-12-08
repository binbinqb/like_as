likeas_bsw_module(COMM ComM.c)
set_property(SOURCE ComM.c TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY INCLUDE_DIRECTORIES
    "${BSW}/system/BswM/include")
