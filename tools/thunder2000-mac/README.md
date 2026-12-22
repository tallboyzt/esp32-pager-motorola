# 雷霆2000 通讯综合测试系统 — Mac 便携版

用 **DOSBox‑X** 在 macOS 上运行原 **雷霆2000（LT2000）** DOS 寻呼台软件，
通过 USB 转串口编程器读写 Motorola 寻呼机。支持 Apple Silicon（arm64）和 Intel（x86_64）。

## ⚠️ 版权声明（重要）

本目录 `C/` 里的文件是 **原雷霆2000（LT2000）等商业 DOS 软件**，版权归雷霆公司 / 原开发商所有；
`DOSBox-X/` 内的 DOSBox‑X 是 **GPL‑3.0 开源软件**。

本仓库收录它们**仅用于个人学习 / 研究 / 自用**，**请勿商用、请勿再分发**；
如需商用或公开发布，请自行向版权方获得授权。

## 使用

1. 把寻呼机编程器的 USB 转串口线插到 Mac。
2. 串口默认自动检测；要固定串口，编辑 `串口.txt`（写 `auto` 或设备名如 `cu.usbserial-1110`），
   或双击 `改串口.command` 交互选择。
3. 双击 `运行雷霆2000.command`。
   - 首次若被 Gatekeeper 拦：右键 → 打开；或终端 `xattr -dr com.apple.quarantine 本目录`。
   - 若无执行权限：`chmod +x 运行雷霆2000.command`。

启动器会按芯片（Apple Silicon / Intel）选内置 DOSBox‑X，找到 USB 串口接到 DOS 的 COM1，
挂载 `C:`（软件）和 `D:`（原盘，空），自动运行 LT2000。

## 文件说明

| 文件 / 目录 | 作用 |
|---|---|
| `运行雷霆2000.command` | 启动器：按芯片选 DOSBox‑X、找串口、挂载 C:/D:、运行 LT2000 |
| `dosbox-x.conf` | DOSBox‑X 配置模板（`__LTDIR__`/`__SERIAL__` 启动时自动替换） |
| `串口.txt` | 串口设置（`auto`=自动检测；可写死设备名） |
| `改串口.command` | 列出本机串口并交互写入 `串口.txt` |
| `查看串口.command` | 列出本机当前串口设备 |
| `使用说明.txt` | 原便携版的详细使用说明 |
| `C/` | 原 DOS 软件（C 盘，商业软件，见版权声明） |
| `D/` | 原 DOS 软盘内容（D 盘，原盘为空） |
| `DOSBox-X/arm64/` `DOSBox-X/x86_64/` | 内置 DOSBox‑X 2026.12.01（Apple Silicon / Intel） |

> 已知坑：DOSBox‑X 的 `serial1` 对应 DOS 的 COM1；`directserial` 在 `realport` 时
> 会自动加 `/dev/`，所以设备名要写不带 `/dev/` 的形式（如 `cu.usbserial-1110`），
> 否则会出现 DATA COMMUNICATION ERROR。
