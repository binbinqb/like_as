likeas_bsw_module(NM Nm.c)
set_property(SOURCE Nm.c TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY INCLUDE_DIRECTORIES
    "${BSW}/communication/OsekNm/include" "${BSW}/communication/UdpNm/include")
