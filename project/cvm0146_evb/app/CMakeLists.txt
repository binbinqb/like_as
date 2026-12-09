cmake_minimum_required(VERSION 3.20)

# ============================ [ 工具链：必须在 project() 之前 ] ============================
# 与 ../boot/CMakeLists.txt 的同名段落保持一致；工具链根目录统一由 -DTOOLCHAIN_DIR 传入。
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
project(cvm0146_evb_app LANGUAGES C ASM)

# ============================ [ 路径与开关 ] ============================
find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(APP_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
get_filename_component(PROJECT_DIR "${APP_DIR}/.." ABSOLUTE)
set(BSW "${REPO_ROOT}/src/infras")
set(PLATFORM "${REPO_ROOT}/src/platform/cvm0146")

set(LIKEAS_IMAGE "App" CACHE STRING "CVM0146 App image")
set_property(CACHE LIKEAS_IMAGE PROPERTY STRINGS App AppB)
if(NOT LIKEAS_IMAGE MATCHES "^(App|AppB)$")
    message(FATAL_ERROR "app 工程只构建 App / AppB；Boot 请配置 ../boot")
endif()
set(LIKEAS_IMAGE_TARGET "${LIKEAS_IMAGE}")
option(LIKEAS_APP_PRODUCTION "Disable development-only firmware hooks" OFF)

# ============================ [ Kconfig：功能开关 ] ============================
# app.conf 与本工程同目录；旧缓存可能指向已删除的 project/*_cmake，只清失效值。
foreach(cfg_var LIKEAS_APP_CONFIG LIKEAS_APP_CONFIG_FRAGMENT)
    if(DEFINED ${cfg_var} AND NOT "${${cfg_var}}" STREQUAL "" AND NOT EXISTS "${${cfg_var}}")
        unset(${cfg_var} CACHE)
    endif()
endforeach()
set(LIKEAS_APP_CONFIG "${APP_DIR}/app.conf" CACHE FILEPATH "App and AppB Kconfig input")
set(LIKEAS_APP_CONFIG_FRAGMENT "" CACHE FILEPATH "Overrides for the App and AppB Kconfig input")

set(kconfig_args --config "${LIKEAS_APP_CONFIG}")
set(kconfig_inputs "${LIKEAS_APP_CONFIG}")
if(LIKEAS_APP_CONFIG_FRAGMENT)
    list(APPEND kconfig_args --fragment "${LIKEAS_APP_CONFIG_FRAGMENT}")
    list(APPEND kconfig_inputs "${LIKEAS_APP_CONFIG_FRAGMENT}")
endif()
set(KCONFIG_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/kconfig")
set(bridge "${REPO_ROOT}/tools/build/kconfig_bridge.py")
file(GLOB_RECURSE module_kconfigs CONFIGURE_DEPENDS "${REPO_ROOT}/src/*Kconfig*")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${REPO_ROOT}/Kconfig" ${module_kconfigs} ${kconfig_inputs} "${bridge}")
execute_process(
    COMMAND "${Python3_EXECUTABLE}" -B "${bridge}" generate
        ${kconfig_args} --output-dir "${KCONFIG_OUTPUT}/resolved"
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
    message(FATAL_ERROR "${LIKEAS_IMAGE} requires CONFIG_PLATFORM_CVM0146=y")
endif()
# App 运行期与配置表直接调用这些能力，缺一不可。
foreach(feature IN ITEMS can gpio storage flash update adc_pwm io timer)
    if(NOT feature IN_LIST LIKEAS_FEATURES)
        string(TOUPPER "${feature}" symbol)
        message(FATAL_ERROR "${LIKEAS_IMAGE} requires CONFIG_FEATURE_${symbol}=y")
    endif()
endforeach()

# ============================ [ 生成：板级 / Shell / 通信 ] ============================
set(generator "${REPO_ROOT}/tools/build/generate_config.py")
set(generator_inputs_root "${REPO_ROOT}/tools")
file(GLOB_RECURSE generator_inputs CONFIGURE_DEPENDS
    "${REPO_ROOT}/tools/generator/*.py" "${REPO_ROOT}/tools/generator/templates/*")

set(board_json "${PROJECT_DIR}/config/Board/Board.json")
set(BOARD_GEN "${CMAKE_CURRENT_BINARY_DIR}/generated/Board/GEN")
set(BOARD_C_SOURCES "${BOARD_GEN}/Board_Cfg.c" "${BOARD_GEN}/IoHwAb_Cfg.c" "${BOARD_GEN}/Mux_Cfg.c")
set(board_outputs ${BOARD_C_SOURCES}
    "${BOARD_GEN}/Board_Cfg.h" "${BOARD_GEN}/IoHwAb_Cfg.h" "${BOARD_GEN}/Mux_Cfg.h"
    "${BOARD_GEN}/Rte_Ports.h" "${BOARD_GEN}/Rte_Schedule.h")
add_custom_command(OUTPUT ${board_outputs}
    COMMAND "${Python3_EXECUTABLE}" -B "${generator}" "${generator_inputs_root}" Board
        "${board_json}" "${BOARD_GEN}/.."
    DEPENDS "${board_json}" "${generator}" ${generator_inputs}
    VERBATIM)

set(SHELL_COMMAND_DEFINES)
set(SHELL_C_SOURCE)
set(shell_outputs)
if("SHELL" IN_LIST LIKEAS_MODULES)
    set(shell_json "${APP_DIR}/config/Shell/Shell.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${shell_json}")
    file(READ "${shell_json}" shell_config)
    string(JSON command_count ERROR_VARIABLE command_error LENGTH "${shell_config}" disabledCmds)
    if(NOT command_error STREQUAL "NOTFOUND")
        message(FATAL_ERROR "Invalid Shell.json disabledCmds: ${command_error}")
    endif()
    if(command_count GREATER 0)
        math(EXPR command_last "${command_count} - 1")
        foreach(index RANGE ${command_last})
            string(JSON command_name GET "${shell_config}" disabledCmds ${index})
            if(NOT command_name MATCHES "^[a-zA-Z0-9_]+$")
                message(FATAL_ERROR "Invalid Shell.json command name: ${command_name}")
            endif()
            string(TOUPPER "${command_name}" command_name)
            list(APPEND SHELL_COMMAND_DEFINES "SH_DISABLE_CMD_${command_name}")
        endforeach()
    endif()

    set(SHELL_GEN "${CMAKE_CURRENT_BINARY_DIR}/generated/Shell/GEN")
    set(SHELL_C_SOURCE "${SHELL_GEN}/Shell_Cfg.c")
    set(shell_outputs "${SHELL_C_SOURCE}" "${SHELL_GEN}/Shell_Cfg.h")
    add_custom_command(OUTPUT ${shell_outputs}
        COMMAND "${Python3_EXECUTABLE}" -B "${generator}" "${generator_inputs_root}" Shell
            "${shell_json}" "${SHELL_GEN}/.."
        DEPENDS "${shell_json}" "${generator}" ${generator_inputs}
        VERBATIM)
endif()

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
add_custom_target(firmware_configuration DEPENDS
    ${board_outputs} ${shell_outputs} "${COMMUNICATION_STAMP}")
add_custom_target(app_configuration)
add_dependencies(app_configuration firmware_configuration)

# ============================ [ 目标与源码 ] ============================
include("${BSW}/cmake/image_module.cmake")
set(LIKEAS_IMAGE_CONFIG_DEPENDS "${COMMUNICATION_STAMP}")

add_executable(${LIKEAS_IMAGE_TARGET})
set_target_properties(${LIKEAS_IMAGE_TARGET} PROPERTIES SUFFIX ".exe")
target_compile_options(${LIKEAS_IMAGE_TARGET} PRIVATE
    -mthumb -mcpu=cortex-m4
    "$<$<COMPILE_LANGUAGE:C>:-std=gnu99;-Wall;-g;-ffunction-sections;-fdata-sections>"
    "$<$<COMPILE_LANGUAGE:C>:SHELL:-include \"${KCONFIG_OUTPUT}/autoconf.h\">")
add_dependencies(${LIKEAS_IMAGE_TARGET} firmware_configuration)

if(LIKEAS_IMAGE STREQUAL "AppB")
    set(slot 1)
    set(linker_script "${APP_DIR}/linker/CVM0146_app_b.ld")
else()
    set(slot 0)
    set(linker_script "${APP_DIR}/linker/CVM0146_app_a.ld")
endif()

# App 拥有自己的运行期拓扑，并选择对应的 BSW 配置表。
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
    "${APP_DIR}/config" "${PROJECT_DIR}/config" "${BOARD_GEN}"
    "${BSW}/common/include" "${BSW}/diagnostic/FlashLoader/include"
    "${BSW}/memory/MemIf/include" "${BSW}/memory/Ea/include" "${BSW}/memory/Fee/include")

# 这两个单元直接使用 Com 与 EcuM 的私有类型。
set_property(SOURCE "${APP_DIR}/src/com_app.c"
    APPEND PROPERTY INCLUDE_DIRECTORIES "${BSW}/communication/Com")
set_property(SOURCE "${APP_DIR}/src/runtime/ecum_callout.c" "${APP_DIR}/src/runtime/EcuM_Cfg.c"
    APPEND PROPERTY INCLUDE_DIRECTORIES "${BSW}/system/EcuM")

set(shared_config "${PROJECT_DIR}/config")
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
add_subdirectory("${PLATFORM}" "${CMAKE_CURRENT_BINARY_DIR}/obj/platform/cvm0146")

target_compile_definitions(${LIKEAS_IMAGE_TARGET} PRIVATE
    APP_SLOT_INDEX=${slot} NDEBUG
    $<$<BOOL:${LIKEAS_APP_PRODUCTION}>:BOOT_MODE_PRODUCTION=1>
    ${SHELL_COMMAND_DEFINES})
target_sources(${LIKEAS_IMAGE_TARGET} PRIVATE ${BOARD_C_SOURCES} ${SHELL_C_SOURCE})

# ============================ [ 链接与产物 ] ============================
# 与 ../boot/CMakeLists.txt 的同名段落保持一致。
# build/ 内的层级：kconfig/（配置解析）、generated/（生成代码）、obj/（中间目标）、
# firmware/（唯一交付物：.exe / .s19 / .map）。CMake 与 Ninja 自己的文件留在 build/ 根。
set(image_output "${CMAKE_CURRENT_BINARY_DIR}/firmware/${LIKEAS_IMAGE_TARGET}")
set_target_properties(${LIKEAS_IMAGE_TARGET} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/firmware")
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
