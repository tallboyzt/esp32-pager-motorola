#!/bin/bash
# 用法: ./flash_usb.sh [串口路径]
# 默认 /dev/cu.usbmodem2101（ESP32-C3 原生 USB；CH340 口是 /dev/cu.usbserial-*）
# 只写 bootloader/分区/otadata/app 四段，不动 NVS（WiFi 记忆与设置保留）。
set -e
PORT="${1:-/dev/cu.usbmodem2101}"
DIR="$(cd "$(dirname "$0")" && pwd)"
ESPTOOL="$HOME/Library/Arduino15/packages/esp32/tools/esptool_py/5.3.1/esptool"
"$ESPTOOL" --port "$PORT" --baud 460800 write_flash \
  --flash_mode dio --flash_freq 80m --flash_size 4MB \
  0x0 "$DIR/esp32pager.ino.bootloader.bin" \
  0x8000 "$DIR/esp32pager.ino.partitions.bin" \
  0xe000 "$DIR/boot_app0.bin" \
  0x10000 "$DIR/esp32pager.ino.bin"
