cmake_minimum_required(VERSION 3.20)

set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/cmake/arm-gcc.cmake"
    CACHE FILEPATH "CVM0146 toolchain")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
project(cvm0146_evb_app LANGUAGES C ASM)

find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(APP_PROJECT "${REPO_ROOT}/project/cvm0146_evb")
set(APP_DIR "${APP_PROJECT}/app")
set(BSW "${REPO_ROOT}/src/infras")
set(PLATFORM "${REPO_ROOT}/src/platform/cvm0146")

option(LIKEAS_APP_PRODUCTION "Disable development-only App hooks" OFF)
include(cmake/app_configuration.cmake)

add_executable(App)
set_target_properties(App PROPERTIES SUFFIX ".exe")
target_compile_options(App PRIVATE
    -mthumb -mcpu=cortex-m4
    "$<$<COMPILE_LANGUAGE:C>:-std=gnu99;-Wall;-g;-ffunction-sections;-fdata-sections>")
target_compile_definitions(App PRIVATE APP_SLOT_INDEX=0 NDEBUG ${SHELL_COMMAND_DEFINES}
    $<$<BOOL:${LIKEAS_APP_PRODUCTION}>:BOOT_MODE_PRODUCTION=1>)
target_compile_options(App PRIVATE
    "$<$<COMPILE_LANGUAGE:C>:SHELL:-include \"${KCONFIG_OUTPUT}/autoconf.h\">")

include(cmake/app_sources.cmake)
add_dependencies(App app_configuration)
set_property(SOURCE ${APP_SOURCES} APPEND PROPERTY OBJECT_DEPENDS "${COMMUNICATION_STAMP}")
target_sources(App PRIVATE ${APP_SOURCES} ${BOARD_C_SOURCES} ${SHELL_C_SOURCE})

set(linker_script "${APP_DIR}/linker/CVM0146_app_a.ld")
set_property(TARGET App APPEND PROPERTY LINK_DEPENDS "${linker_script}")
target_link_options(App PRIVATE
    -mthumb -mcpu=cortex-m4 -nostartfiles -specs=nosys.specs
    "-T${linker_script}" -Wl,--gc-sections
    "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/App.map")
add_custom_command(TARGET App POST_BUILD
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/App.map"
    COMMAND "${CMAKE_COMMAND}" -E true
    VERBATIM)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/App.s19"
    COMMAND "${CMAKE_OBJCOPY}" -O srec --srec-forceS3 --srec-len 32
        "$<TARGET_FILE:App>" "${CMAKE_CURRENT_BINARY_DIR}/App.s19"
    DEPENDS App
    VERBATIM)
add_custom_target(AppImage ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/App.s19")
