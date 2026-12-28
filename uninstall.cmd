@echo off
rem Takes the Astral desktop off this PC and puts Windows back as it was.
setlocal
set "APP=%LOCALAPPDATA%\Astral\app"
if not exist "%APP%\setup.py" (
  echo   Astral isn't installed.
  pause
  exit /b 1
)
"%APP%\python\python.exe" "%APP%\setup.py" uninstall
set "CODE=%ERRORLEVEL%"
if not defined ASTRAL_NO_PAUSE pause
exit /b %CODE%
