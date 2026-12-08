@echo off
call "%~dp0..\..\..\build.bat" --project=cvm0146_evb --app=Boot %*
exit /b %ERRORLEVEL%
