@echo off
rem Puts the Astral desktop on this PC. Options are passed on: install.cmd --help
setlocal
set "ROOT=%LOCALAPPDATA%\Astral"
set "ZIP=%~dp0dist\astral-windows-x64.zip"
if not exist "%ZIP%" (
  echo.
  echo   dist\astral-windows-x64.zip isn't beside this file.
  echo   Extract the whole download first, then run install.cmd from the folder.
  echo.
  pause
  exit /b 1
)
if /i "%PROCESSOR_ARCHITECTURE%"=="x86" if not defined PROCESSOR_ARCHITEW6432 (
  echo   Astral needs 64-bit Windows.
  pause
  exit /b 1
)
echo.
echo   Astral
echo.
if exist "%ROOT%\app\setup.py" "%ROOT%\app\python\python.exe" "%ROOT%\app\setup.py" stop
if exist "%ROOT%\app" rmdir /s /q "%ROOT%\app"
if not exist "%ROOT%" mkdir "%ROOT%"
echo   Unpacking...
"%SystemRoot%\System32\tar.exe" -xf "%ZIP%" -C "%ROOT%"
if errorlevel 1 (
  echo   The program couldn't be unpacked: something still holds %ROOT%\app.
  echo   Sign out of Windows and back in, then run this again.
  pause
  exit /b 1
)
"%ROOT%\app\python\python.exe" "%ROOT%\app\setup.py" install "%~dp0." %*
set "CODE=%ERRORLEVEL%"
if not defined ASTRAL_NO_PAUSE pause
exit /b %CODE%
