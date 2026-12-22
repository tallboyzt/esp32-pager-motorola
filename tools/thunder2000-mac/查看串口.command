#!/bin/bash
# ============================================================
#  查看本机当前可用的 USB 串口设备
#  双击运行即可
# ============================================================

DIR="$(cd "$(dirname "$0")" && pwd)"

echo "=============================================="
echo "  本机可用的 USB 串口设备"
echo "=============================================="
echo

FOUND=0
for d in /dev/cu.usbserial-* /dev/cu.wchusbserial* /dev/cu.usbmodem* /dev/cu.SLAB_USBtoUART* /dev/cu.usbtoSerial*; do
    if [ -e "$d" ]; then
        echo "  $d"
        FOUND=1
    fi
done

echo
if [ "$FOUND" = "0" ]; then
    echo "没有找到 USB 串口设备。"
    echo "请检查 USB 转串口线（PL2303 / CH340 等）是否插好，然后重新运行本文件。"
fi

echo "---------------- 全部 /dev/cu.* ----------------"
ls /dev/cu.* 2>/dev/null
echo
echo "把上面的设备名填到同目录的「串口.txt」里即可（不带 /dev/ 也行）。"
echo "也可以双击「改串口.command」交互选择。"
echo
read -n 1 -r -s -p "按任意键关闭窗口..."
echo
