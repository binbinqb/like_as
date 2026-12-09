# Arm GNU GCC 工具链。仓库里唯一读取工具链根目录的地方。
#
# 来源：环境变量 ARMGCC。不提供机器相关的默认值 —— 换机器只改环境变量，
# 不改仓库。找不到时直接失败，避免 CMake 悄悄退回宿主编译器。
#
# 用法（由 CMakePresets 传入，或显式指定）：
#   cmake --preset app_a
#   cmake -S project/<项目>/app -B build -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain/arm-none-eabi.cmake
cmake_minimum_required(VERSION 3.20)

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR cortex-m4)
# 交叉编译无法运行目标程序：try_compile 只编不链接。
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

if(NOT DEFINED ENV{ARMGCC} OR "$ENV{ARMGCC}" STREQUAL "")
	message(FATAL_ERROR
		"环境变量 ARMGCC 未设置。请指向含 bin/arm-none-eabi-gcc 的目录，"
		"例如 setx ARMGCC C:/app/GCC/10.3.1 后重开终端。")
endif()
set(LIKEAS_TOOLCHAIN_ROOT "$ENV{ARMGCC}" CACHE PATH "Arm GNU toolchain root")

if(CMAKE_HOST_WIN32)
	set(likeas_exe_suffix ".exe")
endif()
set(CMAKE_C_COMPILER   "${LIKEAS_TOOLCHAIN_ROOT}/bin/arm-none-eabi-gcc${likeas_exe_suffix}")
set(CMAKE_ASM_COMPILER "${CMAKE_C_COMPILER}")
set(CMAKE_OBJCOPY      "${LIKEAS_TOOLCHAIN_ROOT}/bin/arm-none-eabi-objcopy${likeas_exe_suffix}"
	CACHE FILEPATH "Arm GNU objcopy")
