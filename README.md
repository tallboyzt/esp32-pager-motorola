# esp32 pager 改造 Motorola 传呼机

用 ESP32‑C3 SuperMini 做一台 **POCSAG 寻呼发射机**：手机/电脑连它的网页，输入消息 + 地址码，
它就用 GPIO 位敲（bit‑bang）出 POCSAG 信号，送给传呼机的数据输入脚。

实测目标：**Motorola advisor 中文 BP 机**（1200 bps，capcode 576270，function_code=3），
也保留了给 **Motorola Bravo Plus 等数字机**（512 bps）的 4 位数字编码。


注意：1.此方案不需要任何无线电射频设备
2.改装方案为了用原有电池仓，所以需要将机器主板线路进行改造
3.电源采用3.7v电源
![Image text](https://github.com/tallboyzt/esp32-pager-motorola/blob/main/hardware/%E4%B8%BB%E6%9D%BF%E6%AD%A3%E9%9D%A2.png?raw=true)

![Image text](https://github.com/tallboyzt/esp32-pager-motorola/blob/main/hardware/%E4%B8%BB%E6%9D%BF%E5%8F%8D%E9%9D%A2.png?raw=true)



> 本工程源自 / 修改自 esp32pager（Hardcore Corey Harding）/ rpitx（F5OEO）/ advisorradio 等开源代码。
> 详见文末「来源与许可」。

>
>
>  注意接线图
> 
---

## 目录结构

```
esp32pager/
├── README.md                  ← 本文件
├── LICENSE                    原工程许可（GPL）
├── 3RD_PARTY_LICENSE/         第三方许可
├── esp32pager/                   Arduino sketch（可直接 arduino-cli 编译）
│   ├── esp32pager.ino            主程序：WiFi、网页路由、发送调度
│   ├── pocsag_tx.h            POCSAG 编码器：BCH、7 位文本、4 位数字、SO/SI 中文混排
│   ├── pocsag_website.h       主页 HTML（POCSAG 编码器 / 型号 / 消息表单）
│   ├── ota_website.h          OTA 升级页 HTML（ElegantOTA）
│   ├── settings.h             引脚、默认参数、版本号（2.1.0）
│   ├── gb2312.h               Unicode ↔ GB2312 转换表（7445 项）
│   ├── tx_guard.h             发送时冻结 FreeRTOS 调度器（防 WiFi 打断时序）
│   ├── tx_setup.h             TX 引脚初始化
│   └── build_opt.h            编译选项（ElegantOTA async）
├── bin/                       已编译好的固件
│   ├── esp32pager.ino.bin              app 固件（OTA / 0x10000 用）
│   ├── esp32pager.ino.merged.bin       整片 4MB，0x0 一次烧完
│   ├── esp32pager.ino.bootloader.bin   0x0
│   ├── esp32pager.ino.partitions.bin   0x8000
│   ├── boot_app0.bin                0xe000
│   ├── flash_args                   上面 4 个的偏移（esptool 用）
│   └── flash_usb.sh                 便捷 USB 刷机脚本（保留 NVS）
├── hardware/                    原理图 + PCB（自己画的板子）
│   ├── README.md                硬件说明
│   ├── schematic.pdf            原理图
│   └── pcb-gerber.zip           PCB Gerber（可直接打样）
├── tools/                       配套工具（macOS）
│   ├── README.md                工具总览
│   ├── thunder2000-mac/         雷霆2000 Mac 便携版（C/、D/、DOSBox-X/ 完整 + 启动器/配置/说明，Git LFS）
│   └── boot-prompt-converter/  摩托罗拉 BB 机开机提示语转换（app + 说明）
└── docs/
    └── POCSAG-notes.md          POCSAG 协议 + Motorola advisor 传呼机固件逆向笔记
```

---

## 硬件与接线

| 项目 | 值 |
|---|---|
| 板子 | ESP32‑C3 SuperMini（4 MB flash，单核；用 LOLIN C3 Mini 的 board 配置） |
| TX 引脚 | **GPIO20**（`settings.h` 的 `TX_PIN`）→ 接传呼机数据输入 |
| 休眠检测 | GPIO3（`SLEEP_PIN`，`ENABLE_SLEEP=false` 时不用） |
| 供电 | USB 5V |
| 原理图 / PCB | [`hardware/`](hardware/)：`schematic.pdf`（原理图）+ `pcb-gerber.zip`（Gerber，可直接打样） |

实测目标机：**Motorola advisor 中文机**，参数 `capcode=576270`、`1200 bps`、`function_code=3`、
`inverted=1`；中文 / 英文 / 纯数字 / 全角标点 / 混排均可正确显示（`data_type=3` + SO/SI）。

接法参考 `settings.h` 注释：**ESP32 的 GND 与传呼机共地**，GPIO20 接传呼机原来的数据脚
（早期记录：Bravo Plus 用 Pin3/Pin4 那条线，Pin7 是心跳 → GPIO3）。
串口建议用 ESP32‑C3 的原生 USB（会出现 `/dev/cu.usbmodem*`），
或者板载 CH340（`/dev/cu.usbserial-*`，要手按 BOOT 才能进下载模式）。

---

## 编译

依赖（Arduino 库，装在 `~/Documents/Arduino/libraries`）：
`ESPAsyncWebServer`、`AsyncTCP`、`ElegantOTA`；
ESP32 的 core（`esp32:esp32` 3.3.12）自带 WiFi/ESPmDNS/Preferences 等。

```bash
cd esp32pager
arduino-cli compile --fqbn esp32:esp32:lolin_c3_mini esp32pager
# 指定产物目录：
arduino-cli compile --fqbn esp32:esp32:lolin_c3_mini \
    --build-path build esp32pager
```

`esp32pager.ino` 同级跟着所有 `.h` 文件。（`esp32pager.ino` 里 `#include "tx_setup.h"` 写在 setup() 里面，正常能编。）

---

## 刷机

### A. USB（esptool，最稳）

```bash
cd esp32pager/bin
esptool --port /dev/cu.usbmodem2101 write_flash \
  --flash_mode dio --flash_freq 80m --flash_size 4MB \
  0x0 esp32pager.ino.bootloader.bin \
  0x8000 esp32pager.ino.partitions.bin \
  0xe000 boot_app0.bin \
  0x10000 esp32pager.ino.bin
# 或者整片合并镜像（会顺带擦 NVS！）：
esptool --port /dev/cu.usbmodem2101 write_flash 0x0 esp32pager.ino.merged.bin
```

> **不要**用 merged.bin 的方式保留设置：它会覆盖整片 flash（包括 NVS：WiFi 记忆 / POCSAG 设置）。
> 只想保留 NVS 就按上面 4 段写；只改 app 也可以只写 `0x10000 esp32pager.ino.bin`。
> esptool 位置：`~/Library/Arduino15/packages/esp32/tools/esptool_py/5.3.1/esptool`。
> 也可以直接跑附带的脚本（默认原生 USB 口，保留 NVS）：`./bin/flash_usb.sh [串口]`。

### B. OTA（网页）

`http://esp32pager.local/upgrade` → 选 `bin/esp32pager.ino.bin` → 开始升级。
页面 JS 的流程：`GET /ota/start` → `POST /ota/upload`（multipart 字段 `firmware`）。
`GET /ota/metadata` 返回 `{"hw":"ESP32","ar":true,"fwa":1310720,"fsa":1441792,"fwu":<运行中固件大小>}`。

> ⚠️ 经验：OTA 上传如果半途断了（客户端只收到 `100 Continue` 没有最终响应），
> ElegantOTA 的 `Update` 会卡在「进行中」，之后 `/ota/start` 返回 **400 "No Error"**。
> 此时用 USB esptool 重刷最省事。

---

## 网页使用

开机 → 自动连上次的 WiFi → 打开 `http://esp32pager.local/`（或 IP，比如 192.168.3.232）。
第一次用（没存过 WiFi）会开热点 **`ESP32pager` / 密码 `12345678`**，浏览器打开 `http://192.168.4.1/` 配网。
连不上网络会**自动回热点配网**：开机时试 10 秒失败即开热点；**运行中断网 2 分钟**仍连不上也自动切热点
（`WIFI_AP_FALLBACK_MS`，`settings.h`，默认 `120000` ms；设 `0` 则关闭、只无限重连）。
热点模式下**每 10 秒重试一次已保存的 WiFi**，连上就自动关掉热点、切回正常联网；没连上继续保留热点配网。
最多存 5 个 WiFi（NVS `wifimem`，index0 最新、优先尝试）。

### 主页字段

| 字段 | 说明 |
|---|---|
| **消息** | 要发的文本（UTF‑8）。中文按 GB2312 转码；ASCII 原样 |
| **地址码 (Capcode)** | 传呼机的地址（0..2097151）；Motorola advisor 是 576270；Bravo Plus 默认 1234567 |
| **波特率** | 512 / 1200 / 2400 bps（Motorola advisor=1200；Bravo Plus=512） |
| **型号** | **数字型 / 英文型 / 中文型**（见下表） |
| **反相** | `inverted=1`（对 Motorola advisor 必须勾上；勾选框会记住） |
| **重复次数** | 1..3（整帧重复发送） |

### 型号 → 编码参数（固件自动映射）

| 型号 | data_type | function_code | 编码方式 |
|---|---|---|---|
| 数字型 `numeric` | 1 | 0 | 4 位 BCD 数字，5 个数字/码字（POCSAG numeric） |
| 英文型 `english` | 0 | 3 | 7 位 ASCII，无 SO/SI 切换 |
| 中文型 `chinese` | 3 | 3 | UTF‑8→GB2312，**加 SO/SI 混排**（见下） |

选中型号后只需输入消息内容；`data_type`、`function_code` 下拉框已经去掉（它们在后台按型号自动设置）。
「发送成功」页会显示本次的型号 / 功能码 / 数据类型。

> **Motorola advisor 中文机只有「中文型」能正确显示任何内容**（中文、英文、纯数字都行：靠 SO/SI 切状态）。
> 「数字型」「英文型」是给对应的机器用的；发给 Motorola advisor 会显示 `***` / 乱码（实测）。

### HTTP API

```
GET /pocsag?msg=<文本>&cap=<地址>&baud=<512|1200|2400>&model=chinese&inverted=1&repeat=2
```
- 还支持直接给 `data_type=0..3` / `function_code=0..3`（会覆盖型号映射，给高级调试用）。
- `msg` 用 URL 编码（UTF‑8）。
- 其它路由：`/`（编码器页）、`/upgrade`（OTA 页）、`/wifiscan`、`/wifisave?ssid=&pass=`、
  `/resetconfig`（清 WiFi 记忆）、`/blink7`（GPIO20 闪 10 次诊断）、`/testwifilost`。

---

## POCSAG 编码要点（详见 `docs/POCSAG-notes.md`）

- 码字 32 bit：`[flag 1][20 位数据][10 位 BCH][1 位偶校验]`
- sync `0x7CD215D8`，idle `0x7A89C197`，preamble 576 位 `0xAA…`（18 个 0xAAAAAAAA）
- batch = SYNC + 16 个码字；每 16 个字后插 SYNC
- 地址码字：flag=0，数据 = `(addr>>3)<<2 | function_code`；位置 = `(addr & 7) * 2`（帧号=addr 低 3 位）
- BCH(31,21) 多项式 `0x769`（x¹⁰+x⁹+x⁸+x⁶+x⁵+x³+1）；整体偶校验
- 文字消息：7 位字符 **LSB‑first** 连续打包进 20 位数据（字符可跨码字，stride 7）
- 数字消息：4 位 BCD，LSB‑first，5 数字/码字
- 地址码字、消息码字之后的位置若不满 batch，用 IDLE 填满

### 中文 — SO/SI 混排（YD/T 1053‑2000 A1.1(2)）

Motorola advisor 中文机收到 7 位字符后有一个「状态字节」：

- **state 0（默认，汉字态）**：每个 >32 的 7 位值 `|=0x80` 后作为 GB2312 字节，两字节拼一个汉字
- **state 1（ASCII 态）**：7 位值原样输出
- **0x0E（SO）** → 进入汉字态；**0x0F（SI）** → 进入 ASCII 态

混排编码的做法：汉字段前插 `0x0E`、ASCII 段前插 `0x0F`；结尾若在 ASCII 态再补 `0x0E` 回汉字态。
例：`你好AB` → `0E 44 63 3A 43 0F 41 42 0E`（7 位值）→ 传呼机显示 `你好AB`。

> 这是 2026‑12‑21 修掉的核心问题：之前没插 SO/SI 时 `AB` 被当 GB2312 字节 `C1 C2` → 显示「谅」。

---


---

## 配套工具（macOS）

见 [`tools/`](tools/README.md)：

| 工具 | 用途 |
|---|---|
| [雷霆2000 通讯综合测试系统（Mac 便携版）](tools/thunder2000-mac/) | 用 DOSBox‑X 跑原 LT2000 DOS 寻呼台，经 USB 串口编程器读写 Motorola 寻呼机 |
| [摩托罗拉 BB 机开机提示语转换mac版](tools/boot-prompt-converter/) | 1–7 个汉字 → 原机「开机提示语」代码（Text2 / 十六进制 / .bin） |

> ⚠️ `tools/thunder2000-mac/` 已**完整包含**原便携版（约 336 MB，含 `C/`、`D/`、`DOSBox-X/`）。
> 其中 
> 本仓库收录仅供**个人学习 / 研究 / 自用**，**请勿商用或再分发**；商用需自行向版权方获得授权。
> 详见该目录 [README](tools/thunder2000-mac/README.md)。

> 📦 **大文件走 Git LFS**：`tools/thunder2000-mac/C/`（88 MB 原 DOS 软件）与 `DOSBox-X/`（248 MB 双架构）
> 约 336 MB 用 Git LFS 管理。本地克隆前请 `brew install git-lfs && git lfs install`，否则这两处只会
> checkout 出指针文件；GitHub 网页浏览 / 直接下载不受影响。

---

## 来源与许可

- 原 esp32pager by Hardcore Corey Harding（本工程的 esp32pager.ino / pocsag_tx.h 顶部仍保留原作者署名）
- POCSAG 编码参考 rpitx（F5OEO）与 hadaclio「motolora-advisor」的 advisorradio.ino（见 3RD_PARTY_LICENSE/）
- 中文编码参考 YD/T 1053‑2000《信息寻呼网络数据传输协议（POCSAG 部分）》
- 许可证：见 `LICENSE`（GPL）与 `3RD_PARTY_LICENSE/`

