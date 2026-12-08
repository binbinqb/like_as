cmake_minimum_required(VERSION 3.20)

set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/cmake/arm-gcc.cmake"
    CACHE FILEPATH "CVM0146 toolchain")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
project(cvm0146_evb LANGUAGES C ASM)

find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(APP_PROJECT "${REPO_ROOT}/project/cvm0146_evb")
set(APP_DIR "${APP_PROJECT}/app")
set(BOOT_DIR "${APP_PROJECT}/boot")
set(BSW "${REPO_ROOT}/src/infras")
set(PLATFORM "${REPO_ROOT}/src/platform/cvm0146")

set(LIKEAS_IMAGE "App" CACHE STRING "CVM0146 firmware image")
set_property(CACHE LIKEAS_IMAGE PROPERTY STRINGS App AppB Boot)
if(NOT LIKEAS_IMAGE MATCHES "^(App|AppB|Boot)$")
    message(FATAL_ERROR "Unknown CVM0146 firmware image: ${LIKEAS_IMAGE}")
endif()
set(LIKEAS_IMAGE_TARGET "${LIKEAS_IMAGE}")
option(LIKEAS_APP_PRODUCTION "Disable development-only firmware hooks" OFF)
option(LIKEAS_BOOT_FORCE_UDS "Keep Boot in the UDS session on startup" OFF)

include(cmake/image_configuration.cmake)

add_executable(${LIKEAS_IMAGE_TARGET})
set_target_properties(${LIKEAS_IMAGE_TARGET} PROPERTIES SUFFIX ".exe")
target_compile_options(${LIKEAS_IMAGE_TARGET} PRIVATE
    -mthumb -mcpu=cortex-m4
    "$<$<COMPILE_LANGUAGE:C>:-std=gnu99;-Wall;-g;-ffunction-sections;-fdata-sections>"
    "$<$<COMPILE_LANGUAGE:C>:SHELL:-include \"${KCONFIG_OUTPUT}/autoconf.h\">")
target_compile_definitions(${LIKEAS_IMAGE_TARGET} PRIVATE
    $<$<BOOL:${LIKEAS_APP_PRODUCTION}>:BOOT_MODE_PRODUCTION=1>)
add_dependencies(${LIKEAS_IMAGE_TARGET} firmware_configuration)

if(LIKEAS_IMAGE STREQUAL "Boot")
    include(cmake/boot_sources.cmake)
    set(linker_script "${BOOT_DIR}/linker/CVM0146_boot.ld")
    target_compile_options(${LIKEAS_IMAGE_TARGET} PRIVATE "$<$<COMPILE_LANGUAGE:C>:-Os>")
    target_compile_definitions(${LIKEAS_IMAGE_TARGET} PRIVATE
        $<$<BOOL:${LIKEAS_BOOT_FORCE_UDS}>:BOOT_FORCE_UDS=1>)
    target_link_options(${LIKEAS_IMAGE_TARGET} PRIVATE -Wl,--fatal-warnings)
else()
    if(LIKEAS_IMAGE STREQUAL "AppB")
        set(slot 1)
        set(linker_script "${APP_DIR}/linker/CVM0146_app_b.ld")
    else()
        set(slot 0)
        set(linker_script "${APP_DIR}/linker/CVM0146_app_a.ld")
    endif()
    include(cmake/app_sources.cmake)
    target_compile_definitions(${LIKEAS_IMAGE_TARGET} PRIVATE
        APP_SLOT_INDEX=${slot} NDEBUG ${SHELL_COMMAND_DEFINES})
    target_sources(${LIKEAS_IMAGE_TARGET} PRIVATE ${BOARD_C_SOURCES} ${SHELL_C_SOURCE})
endif()

set(image_output "${CMAKE_CURRENT_BINARY_DIR}/${LIKEAS_IMAGE_TARGET}")
set_property(TARGET ${LIKEAS_IMAGE_TARGET} APPEND PROPERTY LINK_DEPENDS "${linker_script}")
target_link_options(${LIKEAS_IMAGE_TARGET} PRIVATE
    -mthumb -mcpu=cortex-m4 -nostartfiles -specs=nosys.specs
    "-T${linker_script}" -Wl,--gc-sections "-Wl,-Map=${image_output}.map")
add_custom_command(TARGET ${LIKEAS_IMAGE_TARGET} POST_BUILD
    BYPRODUCTS "${image_output}.map"
    COMMAND "${CMAKE_COMMAND}" -E true
    VERBATIM)
add_custom_command(OUTPUT "${image_output}.s19"
    COMMAND "${CMAKE_OBJCOPY}" -O srec --srec-forceS3 --srec-len 32
        "$<TARGET_FILE:${LIKEAS_IMAGE_TARGET}>" "${image_output}.s19"
    DEPENDS ${LIKEAS_IMAGE_TARGET}
    VERBATIM)
add_custom_target(${LIKEAS_IMAGE_TARGET}Image ALL DEPENDS "${image_output}.s19")
