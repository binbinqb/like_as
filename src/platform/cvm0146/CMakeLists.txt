target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../include" "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/sdk" "${CMAKE_CURRENT_SOURCE_DIR}/sdk/reg")

file(GLOB_RECURSE sdk_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/sdk/drivers/*.c")
set(platform_sources ${sdk_sources} sdk/drivers/cpu/startup/startup_M014x_gcc.S sdk/mcu.c
    src/platform_cvm0146.c src/perf_mon.c)

function(append_platform_sources feature)
    if(feature IN_LIST LIKEAS_FEATURES)
        set(platform_sources ${platform_sources} ${ARGN} PARENT_SCOPE)
    endif()
endfunction()

append_platform_sources(can src/CanAc.c src/CanAcDbg.c)
append_platform_sources(gpio src/PortAc.c src/DioAc.c)
append_platform_sources(adc_pwm src/AdcAc.c src/PwmAc.c)
append_platform_sources(io src/AdcSamplerAc.c src/IoHwAbAc.c src/MuxAc.c)
append_platform_sources(timer src/StdTimerAc.c)
append_platform_sources(storage src/FeeAc.c)
append_platform_sources(flash src/FlashAc.c)
append_platform_sources(update src/BootMeta.c src/FlashLoader.c)
likeas_image_sources(${platform_sources})

set(platform_defines MCU_CVM0146FMLQ START_FROM_FLASH)
if(LIKEAS_IMAGE STREQUAL "Boot")
    list(APPEND platform_defines PLATFORM_MINIMAL_INIT)
else()
    list(APPEND platform_sources ${BOARD_C_SOURCES})
endif()
set_property(SOURCE ${platform_sources} TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY
    COMPILE_DEFINITIONS ${platform_defines})

foreach(module IN ITEMS Can Port Dio Adc Pwm)
    set_property(SOURCE "src/${module}Ac.c" TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY
        INCLUDE_DIRECTORIES "${BSW}/mcal/${module}")
endforeach()

# 调试实现与核心分开文件，但同样需要 MCAL 模块头
set_property(SOURCE "src/CanAcDbg.c" TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY
    INCLUDE_DIRECTORIES "${BSW}/mcal/Can")
