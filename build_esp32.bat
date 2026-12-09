@echo off
rem ============================================================================
rem  Builds the SI5351 Beacon ESP32 firmware (ESP32 DevKit / ESP32-WROOM-32).
rem    1. build tools (fetched once, see ensure_esp32_toolchain.bat)
rem    2. web\index.html -> SI5351BeaconESP32\web_ui.h (gzip, in the firmware)
rem    3. arduino-cli compile -> bin\
rem  Usage: build_esp32.bat   (from anywhere)
rem ============================================================================
setlocal
set "HERE=%~dp0"
set "SKETCH=%HERE%SI5351BeaconESP32"
set "BIN=%HERE%bin"
set "BUILD=%TEMP%\si5351-beacon-esp32-build"

echo.
echo ============================================================
echo  Step 1 - Build tools
echo ============================================================
call "%HERE%ensure_esp32_toolchain.bat"
if errorlevel 1 goto fail
echo  arduino-cli : %CLI%
echo  board       : %FQBN%

echo.
echo ============================================================
echo  Step 2 - Web interface into the firmware
echo ============================================================
powershell -NoProfile -ExecutionPolicy Bypass -File "%HERE%make_web.ps1" -In "%HERE%web\index.html" -Out "%SKETCH%\web_ui.h"
if errorlevel 1 goto fail

echo.
echo ============================================================
echo  Step 3 - Compile
echo ============================================================
if not exist "%BIN%" mkdir "%BIN%"
"%CLI%" --config-file "%CLICFG%" compile --fqbn %FQBN% --build-path "%BUILD%" --output-dir "%BIN%" --warnings default "%SKETCH%"
if errorlevel 1 goto fail

echo.
echo ============================================================
echo  Done! %BIN%\SI5351BeaconESP32.ino.bin (update from the web page)
echo        %BIN%\SI5351BeaconESP32.ino.merged.bin (complete flash image)
echo  Flash it with flash_esp32.bat
echo ============================================================
exit /b 0

:fail
echo.
echo ERROR: the ESP32 firmware build failed - see the messages above.
exit /b 1
