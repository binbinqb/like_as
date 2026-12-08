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
