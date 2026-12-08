# like_as — CMake 并行构建验证（只构建 App）
#
# 目的：与现有 SCons 构建并行运行，验证 CMake 能否产出等价固件。
# 这一阶段不改 SCons、不删 SConscript；SCons 仍是默认构建路径。
#
# 设计原则：
#   1. 只接管编译与链接。配置生成继续走现有 Python 链（config.py / gen_gate.py），
#      本文件不重新实现任何生成逻辑。
#   2. 编译选项与 include 顺序逐项对齐 SCons 基线（compile_commands.json）。
#      基线来源在 tools/cmake/build_compare.py 里核对。
#   3. 产物落到与 SCons 相同的 build/nt/CM4GCC/App/ 目录，因为 tools/flash.py
#      和 tools/uds_flash.py 把路径写死了。为避免覆盖 SCons 产物，验证阶段
#      用 -DCMAKE_RUNTIME_OUTPUT_DIRECTORY 指向独立目录，确认等价后再对齐。
#
# 用法（在仓库根执行）：
#   cmake -S cmake -B build/cmake -G Ninja \
#     -DTOOLCHAIN_DIR=C:/app/GCC/10.3.1 \
#     -DCMAKE_RUNTIME_OUTPUT_DIRECTORY=<输出目录>
#   cmake --build build/cmake

cmake_minimum_required(VERSION 3.20)

# 编译器与系统名必须在 project() 之前确定：
#   - CMAKE_SYSTEM_NAME=Generic 让 CMake 进入交叉编译模式，跳过 Windows ABI 探测
#     （否则它拿 -lkernel32 / --major-image-version 去测 ARM 链接器，必然失败）。
if(NOT TOOLCHAIN_DIR)
    set(TOOLCHAIN_DIR "C:/app/GCC/10.3.1")
endif()
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_C_COMPILER "${TOOLCHAIN_DIR}/bin/arm-none-eabi-gcc.exe" CACHE FILEPATH "" FORCE)
set(CMAKE_ASM_COMPILER "${TOOLCHAIN_DIR}/bin/arm-none-eabi-gcc.exe" CACHE FILEPATH "" FORCE)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

project(like_as_app C ASM)

# ---------------------------------------------------------------------------
# 路径与工具链
# ---------------------------------------------------------------------------
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(PROJECT_NAME "cvm0146_evb")
set(PROJECT_DIR "${REPO_ROOT}/project/${PROJECT_NAME}")
set(APP_DIR "${PROJECT_DIR}/app")
set(BUILD_CONFIG_DIR "${REPO_ROOT}/build/config")
set(CMAKE_OBJCOPY "${TOOLCHAIN_DIR}/bin/arm-none-eabi-objcopy.exe")
# 必须是装了 SCons/kconfiglib 的 Python312，不能用 PATH 里的 WorkBuddy Python。
set(PYTHON312 "$ENV{LOCALAPPDATA}/Programs/Python/Python312/python.exe")
if(NOT EXISTS "${PYTHON312}")
    message(FATAL_ERROR "Python312 not found: ${PYTHON312}")
endif()

# ---------------------------------------------------------------------------
# 功能选择：由 Kconfig 决定，CMake 只消费
# ---------------------------------------------------------------------------
# 配置阶段先跑一次桥接，产出 modules.env 与 autoconf.h。
execute_process(
    COMMAND "${PYTHON312}" "${REPO_ROOT}/tools/menuconfig/kconfig_bridge.py" generate
    WORKING_DIRECTORY "${REPO_ROOT}"
    RESULT_VARIABLE KCONFIG_RC
    OUTPUT_VARIABLE KCONFIG_OUT
    ERROR_VARIABLE KCONFIG_ERR
)
if(NOT KCONFIG_RC EQUAL 0)
    message(FATAL_ERROR "kconfig_bridge.py generate failed:\n${KCONFIG_OUT}\n${KCONFIG_ERR}")
endif()

# 解析 modules.env 的三个字段。CMake 3.20 没有 file(STRINGS) 的键值解析，
# 用 file(STRINGS) + 正则逐个提取。
set(MODULES_ENV "${BUILD_CONFIG_DIR}/modules.env")
file(STRINGS "${MODULES_ENV}" MODULES_LINES)
foreach(line IN LISTS MODULES_LINES)
    if(line MATCHES "^LIKEAS_PLATFORM=(.*)$")
        set(LIKEAS_PLATFORM "${CMAKE_MATCH_1}")
    elseif(line MATCHES "^LIKEAS_MODULES=(.*)$")
        set(LIKEAS_MODULES "${CMAKE_MATCH_1}")
    elseif(line MATCHES "^LIKEAS_FEATURES=(.*)$")
        set(LIKEAS_FEATURES "${CMAKE_MATCH_1}")
    endif()
endforeach()
if(NOT LIKEAS_PLATFORM)
    message(FATAL_ERROR "LIKEAS_PLATFORM missing in ${MODULES_ENV}")
endif()
string(REPLACE "," ";" MODULE_LIST "${LIKEAS_MODULES}")
string(REPLACE "," ";" FEATURE_LIST "${LIKEAS_FEATURES}")
message(STATUS "Kconfig platform=${LIKEAS_PLATFORM}, modules=${LIKEAS_MODULES}")

# ---------------------------------------------------------------------------
# 编译选项：模块宏来自 Kconfig，通用宏固定
# ---------------------------------------------------------------------------
set(COMMON_FLAGS "-std=gnu99;-Wall;-g;-ffunction-sections;-fdata-sections;-mthumb;-mcpu=cortex-m4")
add_compile_options(${COMMON_FLAGS})
set(COMPILE_DEFS MCU_CVM0146FMLQ START_FROM_FLASH APP_SLOT_INDEX=0 NDEBUG)
foreach(module IN LISTS MODULE_LIST)
    list(APPEND COMPILE_DEFS "USE_${module}")
endforeach()
add_compile_definitions(${COMPILE_DEFS})

# include 顺序对齐 SCons 基线。重复项由 CMake 自动去重，保留首次出现顺序。
# include 列表从 SCons 基线自动生成，避免手工抄写遗漏私有头目录。
include("${CMAKE_CURRENT_SOURCE_DIR}/includes_generated.cmake")

# ---------------------------------------------------------------------------
# 配置生成：复用现有 Python 链，不重新实现
# ---------------------------------------------------------------------------
set(GEN_STAMP "${APP_DIR}/build/nt/CM4GCC/App/.gen.stamp")
# 走 config.py sync 而不是 SConstruct --generate：后者要 SCons 的 option
# 解析器，直接用 python 执行 SConstruct 会 ModuleNotFoundError。
add_custom_command(
    OUTPUT "${GEN_STAMP}"
    COMMAND "${CMAKE_COMMAND}" -E env "LIKEAS_PROJECT=${PROJECT_NAME}"
            "${PYTHON312}" "${REPO_ROOT}/tools/config.py" sync
    COMMAND "${CMAKE_COMMAND}" -E touch "${GEN_STAMP}"
    WORKING_DIRECTORY "${REPO_ROOT}"
    COMMENT "Sync configuration through existing Python chain"
    VERBATIM
)

# ---------------------------------------------------------------------------
# 源文件：与 SCons 的 APP_SOURCE_DIRS 及各模块库一致
# ---------------------------------------------------------------------------
file(GLOB APP_SOURCES
    "${APP_DIR}/src/*.c"
    "${APP_DIR}/src/runtime/*.c"
    "${APP_DIR}/src/features/*.c"
    "${APP_DIR}/src/rte/*.c"
    "${APP_DIR}/src/services/signals/*.c"
    "${APP_DIR}/src/services/io/*.c"
    "${APP_DIR}/src/bench/*.c"
    "${APP_DIR}/src/bench/cmd/*.c"
    "${APP_DIR}/config/*.c"
)
file(GLOB INFRAS_SOURCES
    "${REPO_ROOT}/src/infras/*/*.c"
    "${REPO_ROOT}/src/infras/*/*/*.c"
    "${REPO_ROOT}/src/infras/*/*/src/*.c"
    "${REPO_ROOT}/src/infras/memory/vendor/fee/*.c"
    "${REPO_ROOT}/src/infras/memory/vendor/nvm/*.c"
    "${PROJECT_DIR}/config/*.c"
)
# 生成器产物：SCons 把它们当编译单元，CMake 也要显式加入。
file(GLOB GENERATED_SOURCES
    "${APP_DIR}/build/nt/CM4GCC/App/generated/*/GEN/*.c"
)
set(PLATFORM_DIR "${REPO_ROOT}/src/platform/${LIKEAS_PLATFORM}")
if(NOT IS_DIRECTORY "${PLATFORM_DIR}")
    message(FATAL_ERROR "Platform '${LIKEAS_PLATFORM}' has no directory: ${PLATFORM_DIR}")
endif()
file(GLOB_RECURSE PLATFORM_C_SOURCES "${PLATFORM_DIR}/src/*.c")
file(GLOB_RECURSE SDK_C_SOURCES "${PLATFORM_DIR}/sdk/drivers/**/*.c")
list(APPEND SDK_C_SOURCES "${PLATFORM_DIR}/sdk/mcu.c")
set(SDK_ASM_SOURCES "${PLATFORM_DIR}/sdk/drivers/cpu/startup/startup_M014x_gcc.S")

set(ALL_SOURCES ${APP_SOURCES} ${INFRAS_SOURCES} ${GENERATED_SOURCES}
                ${PLATFORM_C_SOURCES} ${SDK_C_SOURCES} ${SDK_ASM_SOURCES}
                "${GEN_STAMP}")

add_executable(App ${ALL_SOURCES})
target_include_directories(App PRIVATE ${APP_INCLUDES})
add_dependencies(App config_stamp_target)
add_custom_target(config_stamp_target DEPENDS "${GEN_STAMP}")

target_link_options(App PRIVATE
    # 链接器也要拿到架构参数：否则 GCC 选默认 libgcc.a 而不是
    # thumb/v7e-m/nofp/ 下的版本，C 库函数尺寸会漂移（实测 text 差 0x29c）。
    "-mthumb"
    "-mcpu=cortex-m4"
    "-T${APP_DIR}/linker/CVM0146_app_a.ld"
    "-Wl,--gc-sections"
    "-Wl,-Map=${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/App.map"
    "-nostartfiles"
    "-specs=nosys.specs"
)

set_target_properties(App PROPERTIES
    OUTPUT_NAME "App"
    SUFFIX ".exe"
)

add_custom_command(TARGET App POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O srec "$<TARGET_FILE:App>"
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/App.s19"
    COMMENT "Generate S19 from App.exe"
)
