#!/bin/bash
# ============================================================
#  雷霆2000 通讯综合测试系统 — Mac 便携版 启动器
#  支持 Apple Silicon（arm64）和 Intel（x86_64）Mac
#  双击运行即可。
# ============================================================

DIR="$(cd "$(dirname "$0")" && pwd)"

pause_exit() {
    echo
    read -n 1 -r -s -p "按任意键关闭窗口..."
    echo
}
die() {
    echo
    echo "错误：$1"
    pause_exit
    exit 1
}

ARCH="$(uname -m)"
case "$ARCH" in
    arm64)  APP="$DIR/DOSBox-X/arm64/dosbox-x.app" ;;
    x86_64) APP="$DIR/DOSBox-X/x86_64/dosbox-x.app" ;;
    *) die "不支持的处理器架构：$ARCH（本包支持 Apple Silicon 和 Intel Mac）" ;;
esac
BIN="$APP/Contents/MacOS/dosbox-x"
[ -x "$BIN" ] || die "找不到内置的 DOSBox-X：$BIN"

# 去掉从网络下载带来的隔离属性，避免 Gatekeeper 拦截
xattr -dr com.apple.quarantine "$APP" 2>/dev/null || true

# 用 ASCII 路径的临时软链接（避免 DOSBox 挂载中文路径的问题）
TMP_DIR="${TMPDIR:-/tmp}"
TMP_DIR="${TMP_DIR%/}"
LINK="$TMP_DIR/lt2000dos"
ln -sfn "$DIR" "$LINK" || die "无法创建临时链接：$LINK"

# ---------- 串口选择 ----------
# 优先级：1) 环境变量 LT2000_SERIAL  2) 同目录 串口.txt 里填写的设备  3) 自动检测
SERIAL="${LT2000_SERIAL:-}"

if [ -z "$SERIAL" ] && [ -f "$DIR/串口.txt" ]; then
    CFG_SERIAL="$(sed -e 's/\r$//' -e 's/^[[:space:]]*//' "$DIR/串口.txt" 2>/dev/null | grep -v '^#' | grep -v '^$' | head -1 | tr -d '[:space:]')"
    case "$CFG_SERIAL" in
        ""|auto|AUTO|Auto|自动) ;;
        /dev/*) SERIAL="$CFG_SERIAL" ;;
        *) SERIAL="/dev/$CFG_SERIAL" ;;
    esac
fi

if [ -n "$SERIAL" ] && [ ! -e "$SERIAL" ]; then
    echo "提示：指定的串口设备不存在：$SERIAL"
    echo "      将改为自动检测。可以双击「查看串口.command」确认设备名。"
    SERIAL=""
fi

if [ -z "$SERIAL" ]; then
    for d in /dev/cu.usbserial-* /dev/cu.wchusbserial* /dev/cu.usbmodem* /dev/cu.SLAB_USBtoUART* /dev/cu.usbtoSerial*; do
        if [ -e "$d" ]; then SERIAL="$d"; break; fi
    done
fi

if [ -n "$SERIAL" ]; then
    SERIAL_NAME="${SERIAL#/dev/}"
    echo "串口设备：$SERIAL"
else
    SERIAL_NAME="dummy"
    echo "警告：未检测到 USB 转串口设备（寻呼机编程器）。"
    echo "      软件仍会启动，但要读写寻呼机请插好编程器后重新双击本启动器。"
fi

# 生成运行时配置（替换路径与串口占位符）
# 注意：macOS 自带 bash 3.2 对大字符串做 ${var//...} 替换会极慢，所以用 sed
TEMPLATE="$DIR/dosbox-x.conf"
RUNTIME="$TMP_DIR/lt2000dos-runtime.conf"
[ -f "$TEMPLATE" ] || die "找不到配置文件：$TEMPLATE"
LINK_SED="$(printf '%s' "$LINK" | sed -e 's/\//\\\//g' -e 's/&/\\&/g')"
SERIAL_SED="$(printf '%s' "$SERIAL_NAME" | sed -e 's/\//\\\//g' -e 's/&/\\&/g')"
sed -e "s/__LTDIR__/$LINK_SED/g" -e "s/__SERIAL__/$SERIAL_SED/g" "$TEMPLATE" > "$RUNTIME" || die "无法写入运行时配置：$RUNTIME"

cd "$DIR" || die "无法进入目录：$DIR"
echo "正在启动 雷霆2000 ..."
"$BIN" -conf "$RUNTIME"
