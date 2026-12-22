# 硬件（原理图 / PCB）

ESP32‑C3 POCSAG 寻呼发射机的原理图与 PCB（自己画的，2026‑12‑22）。

| 文件 | 说明 |
|---|---|
| `schematic.pdf` | 原理图（PDF） |
| `pcb-gerber.zip` | PCB Gerber 全套，可直接投板/打样 |

`pcb-gerber.zip` 内容（Gerber X2，单位 mm）：

- `Gerber_TopLayer.GTL` / `Gerber_BottomLayer.GBL` — 顶层 / 底层铜
- `Gerber_TopSilkscreenLayer.GTO` / `Gerber_BottomSilkscreenLayer.GBO` — 丝印
- `Gerber_TopSolderMaskLayer.GTS` / `Gerber_BottomSolderMaskLayer.GBS` — 阻焊
- `Gerber_TopPasteMaskLayer.GTP` — 锡膏（贴片）
- `Gerber_BoardOutlineLayer.GKO` — 板框
- `Drill_PTH_Through.DRL` / `Drill_PTH_Through_Via.DRL` — 钻孔
- `Gerber_DocumentLayer.GDL` / `Gerber_DrillDrawingLayer.GDD` — 文档 / 钻孔图
- `FlyingProbeTesting.json` — 飞针测试点

> 解压后还有一个 `PCB打样+阻焊.txt` 之类的中文文件名，是打样备注；它的文件名是 GBK 编码，
> 在部分系统（Windows / zip 工具）会显示成乱码，属正常现象，不影响 Gerber 本身。
