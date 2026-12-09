@echo off
rem ============================================================================
rem  Builds (when needed) and flashes the SI5351 Beacon ESP32 firmware over USB.
rem  Usage: flash_esp32.bat [COMx] [rebuild]
rem  Later updates can also go through the web page (System > Firmware update).
rem ============================================================================
setlocal
set "HERE=%~dp0"
set "SKETCH=%HERE%SI5351BeaconESP32"
set "BIN=%HERE%bin"
set "PORT=%~1"

if /i "%~2"=="rebuild" goto build
if exist "%BIN%\SI5351BeaconESP32.ino.bin" goto built
:build
call "%HERE%build_esp32.bat"
if errorlevel 1 exit /b 1
:built
call "%HERE%ensure_esp32_toolchain.bat"
if errorlevel 1 exit /b 1

if not "%PORT%"=="" goto port_ok
echo.
echo  Serial ports:
"%CLI%" --config-file "%CLICFG%" board list
set /p "PORT=COM port of the ESP32 (e.g. COM5): "
if "%PORT%"=="" exit /b 1
:port_ok

echo.
echo ============================================================
echo  Flash on %PORT%
echo ============================================================
"%CLI%" --config-file "%CLICFG%" upload -p %PORT% --fqbn %FQBN% --input-dir "%BIN%" "%SKETCH%"
if errorlevel 1 (
  echo.
  echo ERROR: flashing failed. Hold the BOOT button of the ESP32 while it connects, and try again.
  exit /b 1
)
echo.
echo ============================================================
echo  Done! Open http://si5351-beacon.local or join the WiFi network
echo  "SI5351-Beacon-xxxx" (password beacon5351) and open http://192.168.4.1
echo ============================================================
exit /b 0
