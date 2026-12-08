target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../include" "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/sdk" "${CMAKE_CURRENT_SOURCE_DIR}/sdk/reg")

file(GLOB_RECURSE sdk_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/sdk/drivers/*.c")
set(platform_sources ${sdk_sources} sdk/drivers/cpu/startup/startup_M014x_gcc.S sdk/mcu.c
    src/platform_cvm0146.c src/perf_mon.c src/CanAc.c src/PortAc.c src/DioAc.c
    src/AdcAc.c src/PwmAc.c src/AdcSamplerAc.c src/IoHwAbAc.c src/MuxAc.c
    src/StdTimerAc.c src/FeeAc.c src/FlashAc.c src/BootMeta.c src/FlashLoader.c)
likeas_image_sources(${platform_sources})
set_property(SOURCE ${platform_sources} ${BOARD_C_SOURCES} TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY
    COMPILE_DEFINITIONS MCU_CVM0146FMLQ START_FROM_FLASH)

foreach(module IN ITEMS Can Port Dio Adc Pwm)
    set_property(SOURCE "src/${module}Ac.c" TARGET_DIRECTORY ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY
        INCLUDE_DIRECTORIES "${BSW}/mcal/${module}")
endforeach()
