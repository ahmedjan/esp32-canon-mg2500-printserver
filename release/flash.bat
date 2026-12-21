@echo off
setlocal enabledelayedexpansion
rem Flash the prebuilt merged image for ESP32-S3-N16R8 + Canon MG2500 series.
rem Usage: flash.bat [COM port]   (default COM6)
set "DIR=%~dp0"
set "IMG="
for %%f in ("%DIR%*.bin") do set "IMG=%%f"
if "%IMG%"=="" (
  echo No .bin image next to this script.
  exit /b 1
)
set "PORT=%~1"
if "%PORT%"=="" set "PORT=COM6"

echo Image: %IMG%
echo Port : %PORT%
python -m pip install --quiet esptool || goto :fail
python -m esptool --chip esp32s3 --port %PORT% -b 460800 write_flash -z ^
  --flash_mode dio --flash_freq 40m --flash_size 16MB 0x0 "%IMG%"
if errorlevel 1 goto :fail
echo.
echo Done. Unplug, connect the printer to the board's USB (OTG) port, power up,
echo then open http://canon-mg2500.local/ (or the IP your router gives it).
exit /b 0

:fail
echo.
echo Flashing failed. Check the cable and the port name, or try the board's
echo native USB port instead of the CH343 one.
exit /b 1
