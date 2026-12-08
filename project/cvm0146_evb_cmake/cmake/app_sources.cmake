# Application groups match the existing App's source tree.
set(APP_SOURCES
    "${APP_DIR}/src/can_test.c"
    "${APP_DIR}/src/com_app.c"
    "${APP_DIR}/src/storage_app.c")
set(app_source_dirs runtime features rte services/signals services/io bench bench/cmd)
foreach(group IN LISTS app_source_dirs)
    file(GLOB group_sources CONFIGURE_DEPENDS "${APP_DIR}/src/${group}/*.c")
    list(APPEND APP_SOURCES ${group_sources})
    target_include_directories(App PRIVATE "${APP_DIR}/src/${group}")
endforeach()

target_include_directories(App PRIVATE
    "${APP_DIR}/src" "${APP_DIR}/src/services/io/include"
    "${APP_DIR}/config" "${APP_PROJECT}/config" "${BOARD_GEN}" "${SHELL_GEN}"
    "${REPO_ROOT}/src/platform/include" "${PLATFORM}/include"
    "${PLATFORM}/sdk" "${PLATFORM}/sdk/reg"
    "${BSW}/common/include"
    "${BSW}/diagnostic/FlashLoader/include"
    "${BSW}/memory" "${BSW}/memory/vendor"
    "${BSW}/memory/MemIf/include" "${BSW}/memory/Ea/include" "${BSW}/memory/Fee/include"
    "${BSW}/libraries/crc/include" "${BSW}/libraries/lwrb/include"
    "${BSW}/libraries/mempool/include" "${BSW}/libraries/stdbit/include"
    "${BSW}/system/Det/include")
set_property(SOURCE "${BSW}/communication/CanTp/CanTp.c" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${BSW}/system/topic/include")
set_property(SOURCE "${BSW}/communication/ComM/ComM.c" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${BSW}/system/BswM/include")
set_property(SOURCE "${BSW}/communication/Nm/Nm.c" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${BSW}/communication/OsekNm/include" "${BSW}/communication/UdpNm/include")

# The existing application initializes and schedules these modules. Reject an
# incompatible configuration before compiling the application's fixed topology.
function(app_module symbol directory config_source)
    if(NOT symbol IN_LIST APP_MODULES)
        message(FATAL_ERROR "The CVM0146 App requires CONFIG_MODULE_${symbol}=y")
    endif()
    set(sources)
    foreach(source IN LISTS ARGN)
        list(APPEND sources "${BSW}/${directory}/${source}")
    endforeach()
    if(config_source)
        list(APPEND sources "${config_source}")
    endif()
    set(APP_SOURCES ${APP_SOURCES} ${sources} PARENT_SCOPE)
    target_include_directories(App PRIVATE "${BSW}/${directory}")
    if(IS_DIRECTORY "${BSW}/${directory}/include")
        target_include_directories(App PRIVATE "${BSW}/${directory}/include")
    endif()
endfunction()

set(shared_config "${APP_PROJECT}/config")
set(app_config "${APP_DIR}/config")
app_module(CAN mcal/Can "${shared_config}/Can_Cfg.c" Can.c)
app_module(DIO mcal/Dio "${shared_config}/Dio_Cfg.c" Dio.c)
app_module(PORT mcal/Port "${shared_config}/Port_Cfg.c" Port.c)
app_module(ADC mcal/Adc "${app_config}/Adc_Cfg.c" Adc.c)
app_module(PWM mcal/Pwm "${app_config}/Pwm_Cfg.c" Pwm.c)
app_module(CANIF communication/CanIf "${shared_config}/CanIf_Cfg.c" CanIf.c)
app_module(CANTP communication/CanTp "${shared_config}/CanTp_Cfg.c" CanTp.c)
app_module(PDUR communication/PduR "${shared_config}/PduR_Cfg.c"
    PduR.c PduR_CanIf.c PduR_CanTp.c PduR_Com.c PduR_Dcm.c)
app_module(COM communication/Com "${shared_config}/Com_Cfg.c" Com.c)
app_module(CANSM communication/CanSM "${app_config}/CanSM_Cfg.c" CanSM.c)
app_module(COMM communication/ComM "${app_config}/ComM_Cfg.c" ComM.c)
app_module(NM communication/Nm "${app_config}/Nm_Cfg.c" Nm.c)
app_module(CANNM communication/CanNm "${app_config}/CanNm_Cfg.c" CanNm.c)
app_module(DCM diagnostic/Dcm "${app_config}/Dcm_Cfg.c" Dcm.c Dcm_Dsd.c Dcm_Dsl.c Dcm_Dsp.c)
app_module(DEM diagnostic/Dem "${app_config}/Dem_Cfg.c" Dem.c)
app_module(NVM memory/NvM "${shared_config}/NvM_Cfg.c" NvM.c)
app_module(MEMENGINE memory/vendor "${shared_config}/Fee_Cfg.c"
    fee/fee.c fee/fee_initialization.c nvm/nvm.c nvm/nvm_block.c
    nvm/nvm_queue.c nvm/nvm_statemachine.c)
app_module(ECUM system/EcuM "" EcuM.c)
app_module(STDTIMER system/timer "" std_timer.c)
app_module(SHELL shell "" sh_bg.c sh_cmd.c sh_compat.c sh_core.c sh_history.c sh_io.c sh_parse.c)

list(APPEND APP_SOURCES
    "${BSW}/system/Det/Det.c"
    "${BSW}/libraries/lwrb/lwrb.c"
    "${BSW}/libraries/mempool/mempool.c"
    "${BSW}/libraries/stdbit/src/std_bit.c"
    "${BSW}/libraries/crc/src/Crc_8.c"
    "${BSW}/libraries/crc/src/Crc_8H2F.c"
    "${BSW}/libraries/crc/src/Crc_16.c"
    "${BSW}/libraries/crc/src/Crc_32.c"
    "${BSW}/libraries/crc/src/Crc_32P4.c")

file(GLOB_RECURSE sdk_sources CONFIGURE_DEPENDS "${PLATFORM}/sdk/drivers/*.c")
set(platform_sources ${sdk_sources}
    "${PLATFORM}/sdk/drivers/cpu/startup/startup_M014x_gcc.S" "${PLATFORM}/sdk/mcu.c")
foreach(name IN ITEMS platform_cvm0146 perf_mon CanAc PortAc DioAc AdcAc PwmAc
        AdcSamplerAc IoHwAbAc MuxAc StdTimerAc FeeAc FlashAc BootMeta FlashLoader)
    list(APPEND platform_sources "${PLATFORM}/src/${name}.c")
endforeach()
set_property(SOURCE ${platform_sources} ${BOARD_C_SOURCES} APPEND PROPERTY COMPILE_DEFINITIONS
    MCU_CVM0146FMLQ START_FROM_FLASH)
list(APPEND APP_SOURCES ${platform_sources})
