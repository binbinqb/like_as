@echo off
rem ============================================================================
rem  like_as build entry (GCC + SCons)
rem
rem  Usage:
rem    build.bat                 build App
rem    build.bat --app=AppB      build the given application
rem    build.bat --lib=Can       build a single library
rem
rem  NOTE: keep this file pure ASCII. A UTF-8 .bat with Chinese comments is
rem        decoded as GBK by cmd.exe, which garbles the text AND breaks the
rem        parentheses of if/else blocks (symptom: "'t' is not recognized as
rem        an internal or external command").
rem
rem  Override PYTHON or ARMGCC before calling this script on another machine.
rem ============================================================================
setlocal

if "%PYTHON%"=="" set "PYTHON=%LOCALAPPDATA%\Programs\Python\Python312\python.exe"
if "%ARMGCC%"=="" set "ARMGCC=C:\app\GCC\10.3.1"
if "%ARMGCC_VERSION%"=="" set "ARMGCC_VERSION=10.3.1"
set "PYTHONUTF8=1"

rem ar/objcopy/size are invoked by bare name (building.py does not prefix them
rem with ARMGCC), so the toolchain bin dir must be on PATH. Without this the
rem build only fails at the very end: "ar rc ... No such file or directory".
set "PATH=%ARMGCC%\bin;%PATH%"

if not exist "%PYTHON%" (
    echo [ERROR] Python not found: %PYTHON%
    echo         Set PYTHON to an interpreter that has scons installed.
    exit /b 2
)
if not exist "%ARMGCC%\bin\arm-none-eabi-gcc.exe" (
    echo [ERROR] Arm GNU GCC not found: %ARMGCC%\bin\arm-none-eabi-gcc.exe
    exit /b 2
)

if "%~1"=="" (
    set "ARGS=--app=App"
) else (
    set "ARGS=%*"
)

pushd "%~dp0" || exit /b 2
"%PYTHON%" -m SCons --cpl=CM4GCC %ARGS%
set "BUILD_RC=%ERRORLEVEL%"
popd
exit /b %BUILD_RC%
