#!/usr/bin/env bash
# Collects the release files of one PlatformIO environment (run after `pio run -e <env>` in a build WITHOUT personal secrets):
#   <env>_v<ver>_ota.bin    the app only: for updates over Wi-Fi (OTA), or `write_flash 0x10000` over the cable
#   <env>_v<ver>_full.bin   bootloader + partition table + boot_app0 + app, 4 MB layout: for the FIRST flash over the cable (`write_flash 0x0`)
#   SHA256SUMS
# Usage: tools/make_release_bins.sh [env] [out-dir]     (defaults: EleksTube_Gen2, release/)
set -euo pipefail
cd "$(dirname "$0")/.."
ENV_NAME="${1:-EleksTube_Gen2}"; OUT="${2:-release}"
B=".pio/build/$ENV_NAME"
APP="$(ls "$B"/${ENV_NAME}_v*.bin | head -1)"; [ -f "$APP" ] || { echo "build first: pio run -e $ENV_NAME" >&2; exit 1; }
VER="$(basename "$APP" .bin | sed -E "s/^${ENV_NAME}_v//")"
BOOT_APP0="$(find "${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages/framework-arduinoespressif32/tools/partitions" -name boot_app0.bin | head -1)"
[ -f "$BOOT_APP0" ] || { echo "boot_app0.bin not found in the PlatformIO packages" >&2; exit 1; }
if command -v esptool >/dev/null; then ESPTOOL=(esptool); elif command -v esptool.py >/dev/null; then ESPTOOL=(esptool.py); else ESPTOOL=(python3 -m esptool); fi
mkdir -p "$OUT"
cp "$APP" "$OUT/${ENV_NAME}_v${VER}_ota.bin"
"${ESPTOOL[@]}" --chip esp32 merge_bin -o "$OUT/${ENV_NAME}_v${VER}_full.bin" --flash_mode dio --flash_freq 40m --flash_size 4MB \
  0x1000 "$B/bootloader.bin" 0x8000 "$B/partitions.bin" 0xe000 "$BOOT_APP0" 0x10000 "$APP"
(cd "$OUT" && shasum -a 256 *.bin > SHA256SUMS && cat SHA256SUMS)
