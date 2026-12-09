@echo off
rem Keep this entry point ASCII for cmd.exe.
setlocal

if "%PYTHON%"=="" set "PYTHON=%LOCALAPPDATA%\Programs\Python\Python312\python.exe"
set "PYTHONUTF8=1"

if not exist "%PYTHON%" (
    echo [ERROR] Python not found: %PYTHON%
    echo         Set PYTHON to your Python executable.
    exit /b 2
)

rem Toolchain root comes from the environment only; the repository keeps no
rem machine-specific path. See cmake/toolchain/arm-none-eabi.cmake.
if "%ARMGCC%"=="" (
    echo [ERROR] ARMGCC is not set.
    echo         Point it to the Arm GNU GCC root that contains bin\arm-none-eabi-gcc.exe,
    echo         for example: setx ARMGCC C:\app\GCC\10.3.1
    exit /b 2
)

"%PYTHON%" -B "%~dp0tools\build\build.py" %*
exit /b %ERRORLEVEL%
