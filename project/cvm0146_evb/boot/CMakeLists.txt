cmake_minimum_required(VERSION 3.20)

# ============================ [ 工具链：必须在 project() 之前 ] ============================
# 与 ../app/CMakeLists.txt 的同名段落保持一致；工具链根目录统一由 -DTOOLCHAIN_DIR 传入。
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR cortex-m4)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(TOOLCHAIN_DIR "C:/app/GCC/10.3.1" CACHE PATH "Arm GNU Toolchain root")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES TOOLCHAIN_DIR)
if(CMAKE_HOST_WIN32)
    set(tool_suffix ".exe")
endif()
set(CMAKE_C_COMPILER "${TOOLCHAIN_DIR}/bin/arm-none-eabi-gcc${tool_suffix}")
set(CMAKE_ASM_COMPILER "${CMAKE_C_COMPILER}")
set(CMAKE_OBJCOPY "${TOOLCHAIN_DIR}/bin/arm-none-eabi-objcopy${tool_suffix}"
    CACHE FILEPATH "Arm GNU objcopy")

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
project(cvm0146_evb_boot LANGUAGES C ASM)

# ============================ [ 路径与开关 ] ============================
find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(BOOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
get_filename_component(PROJECT_DIR "${BOOT_DIR}/.." ABSOLUTE)
set(BSW "${REPO_ROOT}/src/infras")
set(PLATFORM "${REPO_ROOT}/src/platform/cvm0146")

set(LIKEAS_IMAGE "Boot" CACHE STRING "CVM0146 Boot image")
set_property(CACHE LIKEAS_IMAGE PROPERTY STRINGS Boot)
if(NOT LIKEAS_IMAGE STREQUAL "Boot")
    message(FATAL_ERROR "boot 工程只构建 Boot；App / AppB 请配置 ../app")
endif()
set(LIKEAS_IMAGE_TARGET "Boot")
option(LIKEAS_APP_PRODUCTION "Disable development-only firmware hooks" OFF)
option(LIKEAS_BOOT_FORCE_UDS "Keep Boot in the UDS session on startup" OFF)

# ============================ [ Kconfig：功能开关 ] ============================
# boot.conf 与本工程同目录；旧缓存可能指向已删除的 project/*_cmake，只清失效值。
if(DEFINED LIKEAS_BOOT_CONFIG AND NOT EXISTS "${LIKEAS_BOOT_CONFIG}")
    unset(LIKEAS_BOOT_CONFIG CACHE)
endif()
set(LIKEAS_BOOT_CONFIG "${BOOT_DIR}/boot.conf" CACHE FILEPATH "Boot Kconfig input")

set(KCONFIG_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/kconfig")
set(bridge "${REPO_ROOT}/tools/build/kconfig_bridge.py")
file(GLOB_RECURSE module_kconfigs CONFIGURE_DEPENDS "${REPO_ROOT}/src/*Kconfig*")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${REPO_ROOT}/Kconfig" ${module_kconfigs} "${LIKEAS_BOOT_CONFIG}" "${bridge}")
execute_process(
    COMMAND "${Python3_EXECUTABLE}" -B "${bridge}" generate
        --config "${LIKEAS_BOOT_CONFIG}" --output-dir "${KCONFIG_OUTPUT}/resolved"
    WORKING_DIRECTORY "${REPO_ROOT}"
    COMMAND_ERROR_IS_FATAL ANY)
foreach(output IN ITEMS autoconf.h modules.env)
    configure_file("${KCONFIG_OUTPUT}/resolved/${output}" "${KCONFIG_OUTPUT}/${output}" COPYONLY)
endforeach()
file(STRINGS "${KCONFIG_OUTPUT}/modules.env" kconfig_entries)
foreach(entry IN LISTS kconfig_entries)
    if(entry MATCHES "^LIKEAS_(PLATFORM|MODULES|FEATURES)=(.*)$")
        string(REPLACE "," ";" "LIKEAS_${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}")
    endif()
endforeach()

if(NOT LIKEAS_PLATFORM STREQUAL "cvm0146")
    message(FATAL_ERROR "Boot requires CONFIG_PLATFORM_CVM0146=y")
endif()
# Boot 只提供刷写所需的最小能力与模块子集：多开一项就说明配置和工程不匹配。
set(boot_features can gpio storage flash update)
foreach(feature IN LISTS LIKEAS_FEATURES)
    if(NOT feature IN_LIST boot_features)
        string(TOUPPER "${feature}" symbol)
        message(FATAL_ERROR "Boot does not provide CONFIG_FEATURE_${symbol}")
    endif()
endforeach()
foreach(feature IN LISTS boot_features)
    if(NOT feature IN_LIST LIKEAS_FEATURES)
        string(TOUPPER "${feature}" symbol)
        message(FATAL_ERROR "Boot requires CONFIG_FEATURE_${symbol}=y")
    endif()
endforeach()
set(boot_modules CAN DIO PORT NVM MEMENGINE CANIF CANTP PDUR DCM DET)
foreach(module IN LISTS LIKEAS_MODULES)
    if(NOT module IN_LIST boot_modules)
        message(FATAL_ERROR "Boot does not provide CONFIG_MODULE_${module}")
    endif()
endforeach()

# ============================ [ 生成：板级 / 通信 ] ============================
set(generator "${REPO_ROOT}/tools/build/generate_config.py")
set(generator_inputs_root "${REPO_ROOT}/tools")
file(GLOB_RECURSE generator_inputs CONFIGURE_DEPENDS
    "${REPO_ROOT}/tools/generator/*.py" "${REPO_ROOT}/tools/generator/templates/*")

set(board_json "${PROJECT_DIR}/config/Board/Board.json")
set(BOARD_GEN "${CMAKE_CURRENT_BINARY_DIR}/generated/Board/GEN")
set(board_outputs
    "${BOARD_GEN}/Board_Cfg.c" "${BOARD_GEN}/IoHwAb_Cfg.c" "${BOARD_GEN}/Mux_Cfg.c"
    "${BOARD_GEN}/Board_Cfg.h" "${BOARD_GEN}/IoHwAb_Cfg.h" "${BOARD_GEN}/Mux_Cfg.h"
    "${BOARD_GEN}/Rte_Ports.h" "${BOARD_GEN}/Rte_Schedule.h")
add_custom_command(OUTPUT ${board_outputs}
    COMMAND "${Python3_EXECUTABLE}" -B "${generator}" "${generator_inputs_root}" Board
        "${board_json}" "${BOARD_GEN}/.."
    DEPENDS "${board_json}" "${generator}" ${generator_inputs}
    VERBATIM)

# 通信参数同步仍由 tools/config/config.py 持有锁与入库产物，Ninja 只认这个 stamp。
set(communication_dir "${PROJECT_DIR}/config")
file(GLOB communication_dbcs CONFIGURE_DEPENDS "${communication_dir}/dbc/*.dbc")
set(communication_inputs
    ${communication_dbcs}
    "${communication_dir}/Can/Can.json" "${communication_dir}/CanIf/CanIf.json"
    "${communication_dir}/PduR/PduR.json" "${communication_dir}/Com/Com.json")
foreach(file IN ITEMS Can_Cfg.c CanIf_Cfg.c CanIf_Cfg.h PduR_Cfg.c PduR_Cfg.h Com_Cfg.c Com_Cfg.h)
    list(APPEND communication_inputs "${communication_dir}/${file}")
endforeach()
set(COMMUNICATION_STAMP "${CMAKE_CURRENT_BINARY_DIR}/generated/communication.stamp")
add_custom_command(OUTPUT "${COMMUNICATION_STAMP}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
    COMMAND "${CMAKE_COMMAND}" -E env
        --unset=LIKEAS_CFG_DIR "LIKEAS_PROJECT=cvm0146_evb"
        "LIKEAS_GEN_DB=${CMAKE_CURRENT_BINARY_DIR}/generated/communication.gendb"
        "${Python3_EXECUTABLE}" -B "${REPO_ROOT}/tools/config/config.py" sync
    COMMAND "${CMAKE_COMMAND}" -E touch "${COMMUNICATION_STAMP}"
    DEPENDS ${communication_inputs} ${generator_inputs}
        "${REPO_ROOT}/tools/config/config.py" "${REPO_ROOT}/tools/config/gen_gate.py"
        "${REPO_ROOT}/tools/config/sync_can.py" "${REPO_ROOT}/tools/config/sync_canif.py"
        "${REPO_ROOT}/tools/config/sync_pdur.py" "${REPO_ROOT}/tools/config/can_table_check.py"
        "${REPO_ROOT}/tools/checks/a4_gen_check.py"
    WORKING_DIRECTORY "${REPO_ROOT}"
    VERBATIM)
add_custom_target(firmware_configuration DEPENDS ${board_outputs} "${COMMUNICATION_STAMP}")

# ============================ [ 目标与源码 ] ============================
include("${BSW}/cmake/image_module.cmake")
set(LIKEAS_IMAGE_CONFIG_DEPENDS "${COMMUNICATION_STAMP}")

add_executable(Boot)
set_target_properties(Boot PROPERTIES SUFFIX ".exe")
target_compile_options(Boot PRIVATE
    -mthumb -mcpu=cortex-m4
    "$<$<COMPILE_LANGUAGE:C>:-std=gnu99;-Wall;-g;-ffunction-sections;-fdata-sections;-Os>"
    "$<$<COMPILE_LANGUAGE:C>:SHELL:-include \"${KCONFIG_OUTPUT}/autoconf.h\">")
target_compile_definitions(Boot PRIVATE
    $<$<BOOL:${LIKEAS_APP_PRODUCTION}>:BOOT_MODE_PRODUCTION=1>
    $<$<BOOL:${LIKEAS_BOOT_FORCE_UDS}>:BOOT_FORCE_UDS=1>
    USE_CANSM)
target_link_options(Boot PRIVATE -Wl,--fatal-warnings)
add_dependencies(Boot firmware_configuration)

# Boot 自己的诊断配置排在项目公共表之前，避免拉进 App 的 CanIf / PduR 路由。
set(shared_config "${PROJECT_DIR}/config")
set(boot_config "${BOOT_DIR}/config")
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
add_subdirectory("${PLATFORM}" "${CMAKE_CURRENT_BINARY_DIR}/obj/platform/cvm0146")

# ============================ [ 链接与产物 ] ============================
# 与 ../app/CMakeLists.txt 的同名段落保持一致。
# build/ 内的层级：kconfig/（配置解析）、generated/（生成代码）、obj/（中间目标）、
# firmware/（唯一交付物：.exe / .s19 / .map）。CMake 与 Ninja 自己的文件留在 build/ 根。
set(linker_script "${BOOT_DIR}/linker/CVM0146_boot.ld")
set(image_output "${CMAKE_CURRENT_BINARY_DIR}/firmware/Boot")
set_target_properties(Boot PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/firmware")
set_property(TARGET Boot APPEND PROPERTY LINK_DEPENDS "${linker_script}")
target_link_options(Boot PRIVATE
    -mthumb -mcpu=cortex-m4 -nostartfiles -specs=nosys.specs
    "-T${linker_script}" -Wl,--gc-sections "-Wl,-Map=${image_output}.map")
add_custom_command(TARGET Boot POST_BUILD
    BYPRODUCTS "${image_output}.map"
    COMMAND "${CMAKE_COMMAND}" -E true
    VERBATIM)
add_custom_command(OUTPUT "${image_output}.s19"
    COMMAND "${CMAKE_OBJCOPY}" -O srec --srec-forceS3 --srec-len 32
        "$<TARGET_FILE:Boot>" "${image_output}.s19"
    DEPENDS Boot
    VERBATIM)
add_custom_target(BootImage ALL DEPENDS "${image_output}.s19")
