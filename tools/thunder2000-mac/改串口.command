#!/bin/bash
# ============================================================
#  改串口：列出本机串口设备 → 输入序号 → 写入 串口.txt
#  双击运行即可
# ============================================================

DIR="$(cd "$(dirname "$0")" && pwd)"
TXT="$DIR/串口.txt"

# 收集常见 USB 串口设备
PORTS=()
for d in /dev/cu.usbserial-* /dev/cu.wchusbserial* /dev/cu.usbmodem* /dev/cu.SLAB_USBtoUART* /dev/cu.usbtoSerial*; do
    [ -e "$d" ] && PORTS+=("$d")
done

echo "=============================================="
echo "  雷霆2000 Mac 便携版 — 串口选择"
echo "=============================================="
echo
echo "本机检测到的 USB 串口："
if [ ${#PORTS[@]} -eq 0 ]; then
    echo "  （没有检测到）"
    echo
    echo "请插好 USB 转串口线后重新运行本文件。下面是全部 /dev/cu.*："
    ls /dev/cu.* 2>/dev/null
else
    i=1
    for p in "${PORTS[@]}"; do
        echo "  $i) $p"
        i=$((i+1))
    done
fi
echo
echo "  0) 自动检测（推荐）"
echo
printf '请输入序号并回车（直接回车 = 自动检测）: '
read -r sel

chosen=""
case "$sel" in
    ""|0) chosen="auto" ;;
    *)
        if printf '%s' "$sel" | grep -qE '^[0-9]+$' && [ "$sel" -ge 1 ] && [ "$sel" -le ${#PORTS[@]} ]; then
            chosen="${PORTS[$((sel-1))]}"
        elif [ -e "$sel" ]; then
            chosen="$sel"
        elif [ -e "/dev/$sel" ]; then
            chosen="/dev/$sel"
        fi
        ;;
esac

if [ -z "$chosen" ]; then
    echo
    echo "无效的输入：$sel"
    read -n 1 -r -s -p "按任意键关闭窗口..."
    echo
    exit 1
fi

{
    echo "# 雷霆2000 Mac 便携版 — 串口设置（由「改串口.command」写入）"
    echo "# auto = 自动检测；也可写 cu.usbserial-XXXX 或 /dev/cu.usbserial-XXXX"
    echo "$chosen"
} > "$TXT" || {
    echo
    echo "无法写入 $TXT"
    read -n 1 -r -s -p "按任意键关闭窗口..."
    echo
    exit 1
}

echo
echo "已保存到 串口.txt：$chosen"
echo

printf '现在启动雷霆2000吗？（直接回车 = 是，输入 n 回车 = 否）: '
read -r yn
case "$yn" in
    n|N)
        echo "好的，已保存。以后双击「运行雷霆2000.command」即可。"
        echo
        read -n 1 -r -s -p "按任意键关闭窗口..."
        echo
        ;;
    *)
        exec "$DIR/运行雷霆2000.command"
        ;;
esac
