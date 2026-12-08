include("${BSW}/cmake/image_module.cmake")
set(LIKEAS_IMAGE_CONFIG_DEPENDS "${COMMUNICATION_STAMP}")

# The App owns its runtime topology and selects the corresponding BSW configurations.
likeas_image_sources(
    "${APP_DIR}/src/can_test.c"
    "${APP_DIR}/src/com_app.c"
    "${APP_DIR}/src/storage_app.c")
foreach(group IN ITEMS runtime features rte services/signals services/io)
    file(GLOB group_sources CONFIGURE_DEPENDS "${APP_DIR}/src/${group}/*.c")
    likeas_image_sources(${group_sources})
    target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE "${APP_DIR}/src/${group}")
endforeach()

likeas_image_sources("${APP_DIR}/src/bench/led_bench.c")
target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE "${APP_DIR}/src/bench")
if("SHELL" IN_LIST LIKEAS_MODULES)
    file(GLOB shell_commands CONFIGURE_DEPENDS "${APP_DIR}/src/bench/cmd/*.c")
    likeas_image_sources("${APP_DIR}/src/bench/sh_app.c" ${shell_commands})
    target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE "${APP_DIR}/src/bench/cmd" "${SHELL_GEN}")
    set_property(SOURCE "${APP_DIR}/src/bench/cmd/bcm_cmd.c"
        APPEND PROPERTY INCLUDE_DIRECTORIES "${BSW}/communication/Com")
endif()
target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE
    "${APP_DIR}/src" "${APP_DIR}/src/services/io/include"
    "${APP_DIR}/config" "${APP_PROJECT}/config" "${BOARD_GEN}"
    "${BSW}/common/include" "${BSW}/diagnostic/FlashLoader/include"
    "${BSW}/memory/MemIf/include" "${BSW}/memory/Ea/include" "${BSW}/memory/Fee/include")

# These application units integrate directly with private Com and EcuM types.
set_property(SOURCE "${APP_DIR}/src/com_app.c"
    APPEND PROPERTY INCLUDE_DIRECTORIES "${BSW}/communication/Com")
set_property(SOURCE "${APP_DIR}/src/runtime/ecum_callout.c" "${APP_DIR}/src/runtime/EcuM_Cfg.c"
    APPEND PROPERTY INCLUDE_DIRECTORIES "${BSW}/system/EcuM")

set(shared_config "${APP_PROJECT}/config")
set(app_config "${APP_DIR}/config")
likeas_image_module(mcal/Can "${shared_config}/Can_Cfg.c")
likeas_image_module(mcal/Dio "${shared_config}/Dio_Cfg.c")
likeas_image_module(mcal/Port "${shared_config}/Port_Cfg.c")
likeas_image_module(mcal/Adc "${app_config}/Adc_Cfg.c")
likeas_image_module(mcal/Pwm "${app_config}/Pwm_Cfg.c")
likeas_image_module(communication/CanIf "${shared_config}/CanIf_Cfg.c")
likeas_image_module(communication/CanTp "${shared_config}/CanTp_Cfg.c")
likeas_image_module(communication/PduR "${shared_config}/PduR_Cfg.c")
likeas_image_module(communication/Com "${shared_config}/Com_Cfg.c")
likeas_image_module(communication/CanSM "${app_config}/CanSM_Cfg.c")
likeas_image_module(communication/ComM "${app_config}/ComM_Cfg.c")
likeas_image_module(communication/Nm "${app_config}/Nm_Cfg.c")
likeas_image_module(communication/CanNm "${app_config}/CanNm_Cfg.c")
likeas_image_module(diagnostic/Dcm "${app_config}/Dcm_Cfg.c")
likeas_image_module(diagnostic/Dem "${app_config}/Dem_Cfg.c")
likeas_image_module(memory/NvM "${shared_config}/NvM_Cfg.c")
likeas_image_module(memory/vendor "${shared_config}/Fee_Cfg.c")
likeas_image_module(system/EcuM)
likeas_image_module(system/timer)
if("SHELL" IN_LIST LIKEAS_MODULES)
    likeas_image_module(shell)
endif()

likeas_image_module(system/Det)
likeas_image_module(libraries/lwrb)
likeas_image_module(libraries/mempool)
likeas_image_module(libraries/stdbit)
likeas_image_module(libraries/crc)
add_subdirectory("${PLATFORM}" "${CMAKE_CURRENT_BINARY_DIR}/platform/cvm0146")
