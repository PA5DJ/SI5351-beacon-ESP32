@echo off
rem ============================================================================
rem  Fetches the ESP32 build tools ONCE (no Arduino IDE, no Python, no PlatformIO):
rem    - arduino-cli (one exe)
rem    - the Arduino ESP32 core (Espressif) with its compiler and esptool
rem  into %LOCALAPPDATA%\SI5351Beacon\esp32 (own arduino-cli configuration, so an
rem  installed Arduino IDE is neither used nor changed).
rem
rem  Call it with "call": it sets CLI, CLICFG, FQBN and ESP32_TC for the caller.
rem  The versions are pinned: every build uses exactly the same tools.
rem ============================================================================

set "CLI_VER=1.6.0"
set "CORE_VER=3.3.13"
set "ESP32_TC=%LOCALAPPDATA%\SI5351Beacon\esp32"
set "CLI=%ESP32_TC%\arduino-cli.exe"
set "CLICFG=%ESP32_TC%\arduino-cli.yaml"
rem ESP32 Dev Module, partitions with 2 x 1.9 MB app (OTA update from the web page)
set "FQBN=esp32:esp32:esp32:PartitionScheme=min_spiffs"

if not exist "%ESP32_TC%" mkdir "%ESP32_TC%"

if exist "%CLI%" goto cli_ok
echo  Fetching arduino-cli %CLI_VER% ...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ProgressPreference='SilentlyContinue'; [Net.ServicePointManager]::SecurityProtocol='Tls12'; Invoke-WebRequest -UseBasicParsing -Uri 'https://github.com/arduino/arduino-cli/releases/download/v%CLI_VER%/arduino-cli_%CLI_VER%_Windows_64bit.zip' -OutFile '%ESP32_TC%\arduino-cli.zip'; Expand-Archive -Force '%ESP32_TC%\arduino-cli.zip' '%ESP32_TC%'; Remove-Item '%ESP32_TC%\arduino-cli.zip'"
if not exist "%CLI%" (
  echo ERROR: arduino-cli could not be fetched.
  exit /b 1
)
:cli_ok

rem Own configuration: everything stays in ESP32_TC
> "%CLICFG%" echo board_manager:
>>"%CLICFG%" echo   additional_urls:
>>"%CLICFG%" echo     - https://espressif.github.io/arduino-esp32/package_esp32_index.json
>>"%CLICFG%" echo directories:
>>"%CLICFG%" echo   data: %ESP32_TC%\data
>>"%CLICFG%" echo   downloads: %ESP32_TC%\staging
>>"%CLICFG%" echo   user: %ESP32_TC%\user
>>"%CLICFG%" echo network:
>>"%CLICFG%" echo   connection_timeout: 600s
>>"%CLICFG%" echo updater:
>>"%CLICFG%" echo   enable_notification: false

if exist "%ESP32_TC%\data\packages\esp32\hardware\esp32\%CORE_VER%\platform.txt" goto core_ok
echo  Fetching the ESP32 core %CORE_VER% (once, about 1 GB - this takes a while) ...
"%CLI%" --config-file "%CLICFG%" core update-index
if errorlevel 1 goto core_fail
"%CLI%" --config-file "%CLICFG%" core install esp32:esp32@%CORE_VER%
if errorlevel 1 goto core_fail
if not exist "%ESP32_TC%\data\packages\esp32\hardware\esp32\%CORE_VER%\platform.txt" goto core_fail
:core_ok
exit /b 0

:core_fail
echo ERROR: the ESP32 core %CORE_VER% could not be installed.
exit /b 1
