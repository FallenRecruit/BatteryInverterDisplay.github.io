@echo off
rem Starts install.ps1 without needing to change PowerShell's script policy.
rem Extra words are passed on, e.g.:  install.bat -Port COM9 -Yes
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
set RESULT=%ERRORLEVEL%
rem Stay open when started by double-click (no words after the name)
if "%~1"=="" pause
exit /b %RESULT%
