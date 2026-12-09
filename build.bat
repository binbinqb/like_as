@echo off
rem Keep this entry point ASCII for cmd.exe.
setlocal

if "%PYTHON%"=="" set "PYTHON=%LOCALAPPDATA%\Programs\Python\Python312\python.exe"
if "%ARMGCC%"=="" set "ARMGCC=C:\app\GCC\10.3.1"
if "%ARMGCC_VERSION%"=="" set "ARMGCC_VERSION=10.3.1"
set "PYTHONUTF8=1"
set "PATH=%ARMGCC%\bin;%PATH%"

if not exist "%PYTHON%" (
    echo [ERROR] Python not found: %PYTHON%
    echo         Set PYTHON to your Python executable.
    exit /b 2
)
if not exist "%ARMGCC%\bin\arm-none-eabi-gcc.exe" (
    echo [ERROR] Arm GNU GCC not found: %ARMGCC%\bin\arm-none-eabi-gcc.exe
    exit /b 2
)

"%PYTHON%" -B "%~dp0tools\build&flash\build_firmware.py" %*
exit /b %ERRORLEVEL%
