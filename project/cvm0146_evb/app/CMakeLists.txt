cmake_minimum_required(VERSION 3.20)

# 工具链由 cmake/toolchain/arm-none-eabi.cmake 提供，经 CMakePresets（本目录
# CMakePresets.json）或 -DCMAKE_TOOLCHAIN_FILE=… 传入。CMake 要求它在 project()
# 之前生效，所以这里只做检查，不提供默认值。
if(NOT CMAKE_TOOLCHAIN_FILE)
    message(FATAL_ERROR
        "未指定工具链文件：请用 `cmake --preset app_a`（见本目录 CMakePresets.json），"
        "或传 -DCMAKE_TOOLCHAIN_FILE=<仓库根>/cmake/toolchain/arm-none-eabi.cmake")
endif()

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
option(LIKEAS_APP_PRODUCTION "Disable development-only firmware hooks" OFF)

# 旧缓存可能指向已删除的 project/*_cmake，只清失效值。
foreach(cfg_var LIKEAS_APP_CONFIG LIKEAS_APP_CONFIG_FRAGMENT)
    if(DEFINED ${cfg_var} AND NOT "${${cfg_var}}" STREQUAL "" AND NOT EXISTS "${${cfg_var}}")
        unset(${cfg_var} CACHE)
    endif()
endforeach()
set(LIKEAS_APP_CONFIG "${APP_DIR}/app.conf" CACHE FILEPATH "App and AppB Kconfig input")
set(LIKEAS_APP_CONFIG_FRAGMENT "" CACHE FILEPATH "Overrides for the App and AppB Kconfig input")

include("${REPO_ROOT}/cmake/likeas_image.cmake")

# ============================ [ Kconfig：功能开关 ] ============================
likeas_kconfig(
    IMAGE "${LIKEAS_IMAGE}"
    CONFIG "${LIKEAS_APP_CONFIG}"
    FRAGMENT "${LIKEAS_APP_CONFIG_FRAGMENT}"
    PLATFORM cvm0146
    REQUIRE_FEATURES can gpio storage flash update adc_pwm io timer)

# ============================ [ 生成：板级 / Shell / 通信 ] ============================
likeas_configuration("${PROJECT_DIR}" SHELL_JSON "${APP_DIR}/config/Shell/Shell.json")
# 旧目标名保留：CMakePresets 之外的脚本可能还在用 --target app_configuration。
add_custom_target(app_configuration)
add_dependencies(app_configuration firmware_configuration)

# ============================ [ 目标与源码 ] ============================
if(LIKEAS_IMAGE STREQUAL "AppB")
    set(slot 1)
    set(linker_script "${APP_DIR}/linker/CVM0146_app_b.ld")
else()
    set(slot 0)
    set(linker_script "${APP_DIR}/linker/CVM0146_app_a.ld")
endif()

likeas_image_begin(${LIKEAS_IMAGE}
    LINKER "${linker_script}"
    C_FLAGS -std=gnu99 -Wall -g -ffunction-sections -fdata-sections)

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
likeas_image_module(mcal/CanTrcv "${shared_config}/CanTrcv_Cfg.c")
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

# ============================ [ 编译宏与产物 ] ============================
likeas_image_end(${LIKEAS_IMAGE}
    DEFINES APP_SLOT_INDEX=${slot} NDEBUG
            $<$<BOOL:${LIKEAS_APP_PRODUCTION}>:BOOT_MODE_PRODUCTION=1>
            ${SHELL_COMMAND_DEFINES})
target_sources(${LIKEAS_IMAGE_TARGET} PRIVATE ${BOARD_C_SOURCES} ${SHELL_C_SOURCE})
