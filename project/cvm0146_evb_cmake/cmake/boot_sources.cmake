include("${BSW}/cmake/image_module.cmake")
set(LIKEAS_IMAGE_CONFIG_DEPENDS "${COMMUNICATION_STAMP}")
set(shared_config "${APP_PROJECT}/config")
set(boot_config "${BOOT_DIR}/config")

# Include Boot's UDS configuration before the project-wide application tables.
target_include_directories(Boot PRIVATE
    "${boot_config}" "${BOOT_DIR}/include" "${shared_config}" "${BOARD_GEN}"
    "${BSW}/common/include" "${BSW}/diagnostic/FlashLoader/include"
    "${BSW}/memory/MemIf/include" "${BSW}/memory/Ea/include" "${BSW}/memory/Fee/include"
    "${BSW}/system/timer/include")

likeas_image_sources(
    "${BOOT_DIR}/src/boot_choice.c"
    "${BOOT_DIR}/src/boot_fault.c"
    "${BOOT_DIR}/src/boot_stubs.c"
    "${BOOT_DIR}/src/main.c")
# This macro enables CanIf's notification path. Boot supplies the hook in boot_stubs.c.
target_compile_definitions(Boot PRIVATE USE_CANSM)

likeas_image_module(libraries/lwrb)
likeas_image_module(libraries/crc)
likeas_image_module(memory/NvM "${shared_config}/NvM_Cfg.c")
likeas_image_module(memory/vendor "${shared_config}/Fee_Cfg.c")
likeas_image_module(system/Det)
likeas_image_module(mcal/Can "${shared_config}/Can_Cfg.c")
likeas_image_module(mcal/Dio "${shared_config}/Dio_Cfg.c")
likeas_image_module(mcal/Port "${shared_config}/Port_Cfg.c")
likeas_image_module(communication/CanIf "${boot_config}/CanIf_Cfg.c")
likeas_image_module(libraries/mempool)
likeas_image_module(communication/CanTp "${boot_config}/CanTp_Cfg.c")
likeas_image_module(communication/PduR "${boot_config}/PduR_Cfg.c")
likeas_image_module(diagnostic/Dcm "${boot_config}/Dcm_Cfg.c")
add_subdirectory("${PLATFORM}" "${CMAKE_CURRENT_BINARY_DIR}/platform/cvm0146")
