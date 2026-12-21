#!/usr/bin/env bash
# Flash the prebuilt merged image for ESP32-S3-N16R8 + Canon MG2500 series.
# Usage: ./flash.sh [serial port]   (default /dev/ttyUSB0)
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
IMG="$(ls "$DIR"/*.bin 2>/dev/null | head -1 || true)"
[ -n "$IMG" ] || { echo "No .bin image next to this script."; exit 1; }
PORT="${1:-/dev/ttyUSB0}"

echo "Image: $IMG"
echo "Port : $PORT"
python3 -m pip install --quiet esptool

python3 -m esptool --chip esp32s3 --port "$PORT" -b 460800 write_flash -z \
  --flash_mode dio --flash_freq 40m --flash_size 16MB 0x0 "$IMG" || {
    echo
    echo "Flashing failed. Check the cable and the port name, or try the board's"
    echo "native USB port instead of the CH343 one."
    exit 1
  }

echo
echo "Done. Unplug, connect the printer to the board's USB (OTG) port, power up,"
echo "then open http://canon-mg2500.local/ (or the IP your router gives it)."
