cmake_minimum_required(VERSION 3.20)

# 工具链由 cmake/toolchain/arm-none-eabi.cmake 提供，经 CMakePresets（本目录
# CMakePresets.json）或 -DCMAKE_TOOLCHAIN_FILE=… 传入。CMake 要求它在 project()
# 之前生效，所以这里只做检查，不提供默认值。
if(NOT CMAKE_TOOLCHAIN_FILE)
    message(FATAL_ERROR
        "未指定工具链文件：请用 `cmake --preset boot`（见本目录 CMakePresets.json），"
        "或传 -DCMAKE_TOOLCHAIN_FILE=<仓库根>/cmake/toolchain/arm-none-eabi.cmake")
endif()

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
option(LIKEAS_APP_PRODUCTION "Disable development-only firmware hooks" OFF)
option(LIKEAS_BOOT_FORCE_UDS "Keep Boot in the UDS session on startup" OFF)

# 旧缓存可能指向已删除的 project/*_cmake，只清失效值。
if(DEFINED LIKEAS_BOOT_CONFIG AND NOT EXISTS "${LIKEAS_BOOT_CONFIG}")
    unset(LIKEAS_BOOT_CONFIG CACHE)
endif()
set(LIKEAS_BOOT_CONFIG "${BOOT_DIR}/boot.conf" CACHE FILEPATH "Boot Kconfig input")

include("${REPO_ROOT}/cmake/likeas_image.cmake")

# ============================ [ Kconfig：功能开关 ] ============================
# Boot 只提供刷写所需的最小能力与模块子集：多开一项就说明配置和工程不匹配。
likeas_kconfig(
    IMAGE Boot
    CONFIG "${LIKEAS_BOOT_CONFIG}"
    PLATFORM cvm0146
    REQUIRE_FEATURES can gpio storage flash update
    ALLOWED_FEATURES can gpio storage flash update
    ALLOWED_MODULES CAN CANTRCV DIO PORT NVM MEMENGINE CANIF CANTP PDUR DCM DET)

# ============================ [ 生成：板级 / 通信 ] ============================
likeas_configuration("${PROJECT_DIR}")

# ============================ [ 目标与源码 ] ============================
set(linker_script "${BOOT_DIR}/linker/CVM0146_boot.ld")
likeas_image_begin(Boot
    LINKER "${linker_script}"
    C_FLAGS -std=gnu99 -Wall -g -ffunction-sections -fdata-sections -Os)
target_link_options(Boot PRIVATE -Wl,--fatal-warnings)

# Boot 自己的诊断配置排在项目公共表之前，避免拉进 App 的 CanIf / PduR 路由。
set(shared_config "${PROJECT_DIR}/config")
set(boot_config "${BOOT_DIR}/config")
target_include_directories(${LIKEAS_IMAGE_TARGET} PRIVATE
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
likeas_image_module(mcal/CanTrcv "${shared_config}/CanTrcv_Cfg.c")
likeas_image_module(mcal/Dio "${shared_config}/Dio_Cfg.c")
likeas_image_module(mcal/Port "${shared_config}/Port_Cfg.c")
likeas_image_module(communication/CanIf "${boot_config}/CanIf_Cfg.c")
likeas_image_module(libraries/mempool)
likeas_image_module(communication/CanTp "${boot_config}/CanTp_Cfg.c")
likeas_image_module(communication/PduR "${boot_config}/PduR_Cfg.c")
likeas_image_module(diagnostic/Dcm "${boot_config}/Dcm_Cfg.c")
add_subdirectory("${PLATFORM}" "${CMAKE_CURRENT_BINARY_DIR}/obj/platform/cvm0146")

# ============================ [ 编译宏与产物 ] ============================
likeas_image_end(Boot
    DEFINES $<$<BOOL:${LIKEAS_APP_PRODUCTION}>:BOOT_MODE_PRODUCTION=1>
            $<$<BOOL:${LIKEAS_BOOT_FORCE_UDS}>:BOOT_FORCE_UDS=1>
            USE_CANSM)
