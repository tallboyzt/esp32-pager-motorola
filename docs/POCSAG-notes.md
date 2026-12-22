# POCSAG 协议

> 

---

## 1. POCSAG 帧结构（本项目实际用的）

```
preamble:  576 bit 0xAAAA…（18 个 32-bit 字 0xAAAAAAAA，只在第 1 次发送前）
SYNC:      0x7CD215D8
batch:     SYNC + 16 个码字（8 帧 × 2 码字）
           每 16 个码字后再插一个 SYNC
IDLE:      0x7A89C197（空闲码字）
```

一个码字 = 32 bit：

| bit    | 内容                      |
| ------ | ----------------------- |
| 31     | flag：0 = 地址码字，1 = 消息码字  |
| 30..11 | 20 位数据                  |
| 10..1  | BCH(31,21) 校验位          |
| 0      | 总体偶校验（整个 32 位 1 的个数为偶数） |

- BCH 生成多项式：`x^10 + x^9 + x^8 + x^6 + x^5 + x^3 + 1` = **0x769** (0b11101101001)
- 地址码字的数据 = `((addr >> 3) << 2) | (function_code & 3)`
  （18 位地址 + 2 位功能位）
- 地址码字在 batch 内的位置 = **`(addr & 7) * 2`**（帧号 = 地址低 3 位），前面填 IDLE
- 文字消息：7 位字符，**从字符 LSB 开始**，连续打包进 20 位数据区（**stride 7**，
  一个字符可跨码字）；最后补 0
- 数字消息：4 位 BCD，LSB‑first，5 个数字/码字，补 0xC（空格）
- 传输时 bit31 先发（MSB first）

### 编码器里对应的函数（pocsag_tx.h）

| 函数                                                     | 作用                                      |
| ------------------------------------------------------ | --------------------------------------- |
| `crc()` / `parity()` / `encodeCodeword()`              | BCH(31,21) + 偶校验 → 32 位码字               |
| `encodeASCII(offset, txt, out)`                        | 7 位字符打包（offset = batch 内已用字数）           |
| `encodeNumeric(offset, txt, out)`                      | 4 位 BCD 数字                              |
| `addressOffset(addr)`                                  | `(addr & 7) * 2`                        |
| `messageSyncCount()` / `batchPadding()`                | 估算 / 补齐 batch                           |
| `encodeTransmission(rep, addr, fb, numeric, msg, buf)` | 生成一整次发送的码字序列                            |
| `textMessageLength()` / `numericMessageLength()`       | 计算 malloc 需要多少字                         |
| `sendRepetition(words, n, inverted, bitDelay)`         | 按 bit31→bit0 逐位 bit‑bang 到 GPIO20       |
| `txPOCSAGMessage(...)`                                 | 对外入口（UTF‑8→GB2312、SO/SI、按 data_type 分支） |

格式：`data_type` = 0 字母数字 / 1 数字 / 2 提示音 / 3 中文；
`function_code` = 0..3（2 位）。

---

## 2. 中文 & SO/SI 混排（YD/T 1053‑2000 A1.1(2)）

- 「汉字机编码」：一个 GB2312 汉字 = 两个 7 位值（去掉每个字节的最高位）。
  例：你 = C4E3 → 0x44 0x63；好 = BAC3 → 0x3A 0x43。
- 每一个 7 位值按 **LSB‑first** 发；字符顺序 = 阅读顺序。
- **混合编码**用两个转义字符切换：
  - `0x0E`（SO / shift out）→ 后续是 14 位汉字
  - `0x0F`（SI / shift in）→ 后续是 7 位 ASCII
- 我们实现的方案：
  - 汉字段前插 `0x0E`、ASCII 段前插 `0x0F`，**结尾若是 ASCII 态再补 `0x0E`**
  - 例 `你好AB` → `0E 44 63 3A 43 0F 41 42 0E` → 显示 `你好AB`
  - 空格(0x20)在汉字态会被丢弃（≤32 的值都忽略），必须走 ASCII 段（0x0F）才显示
  - 全角标点（，=A3AC、！=A3A1）是 GB2312 字节，照常在汉字态里

---



### 3.关键函数/地址（Thumb）

| 地址        | 作用                                         |
| --------- | ------------------------------------------ |
| 0x8017F64 | 位级接收：移位寄存器找 SYNC/IDLE、收 32 位码字             |
| 0x8018038 | 码字分派：地址码字 vs 消息码字                          |
| 0x801809A | 消息码字 → 取 20 位数据 → 按 func 决定 text / numeric |
| 0x80180B8 | **功能位分派**：`cmp func,#3`                    |
| 0x80180FA | 7 位文本累加循环（r4=19..0，LSB‑first）              |
| 0x8017BF0 | **字符处理 / 状态机**（见下）                         |
| 0x8018136 | 4 位数字路径（nibble 查表 → 字符处理）                  |
| 0x80164C0 | 由 21 位信息重新生成 32 位 POCSAG 码字（BCH + 校验）      |
| 0x8019224 | parity（折叠 + 0x6996 查表）                     |
| 0x8017B38 | 把 32 位码字写入 buffer                          |
| 0x8017B54 | 写位到位缓冲（MSB‑first: 0x80>>(pos&7)）           |
| 0x8017EDC | 清零一堆解码状态（复位函数）                             |

### 4.功能位（function_code）的分派

`0x80180B8`：`cmp r0,#3` → 若 **func == 3** → 设 `[0x80181A0] = 1` → 走 **7 位文本路径**
（0x80180FA 的累加循环）。

若 func != 3 → 走「启发式」：

- 用掩码 **0x5757** 检查 20 位数据的各个 nibble：
  `0x5757` 的置位 = {0,1,2,4,6,8,10,12,14}
  （即数字按 LSB‑first 打包后反转的 nibble：数字 0–8 命中，数字 9 不命中）
- 全命中 → 4 位数字路径；否则 → 文本（7 位）路径。
- 4 位数字路径（0x8018136）：
  - 先把状态字节设 1（ASCII 态）
  - 从 20 位数据按 shift 16,12,8,4,0 取 5 个 nibble，nibble==0xF 跳过
  - `table[nibble]`（表在 0x0801CEEF，超出 dump）→ 送 0x8017BF0
- 地址匹配时会把文本状态清零：0x2000326E(mode)、0x20003271(len)、
  0x200032E4(acc)、0x200032E2(count) —— 所以每条新消息重新开始。

### 5.字符处理 0x8017BF0（状态机）

状态字节 **0x2000326F**：

```
if (c == 0x0E) { state = 0; return; }       // SO → 汉字态
if (c == 0x0F) { state = 1; return; }       // SI → ASCII 态
if (state == 0) {                            // 汉字态（默认）
    if (c <= 32) return;                      // 忽略控制/空格
    c |= 0x80;                                // 变成 GB2312 字节
    append(c);
} else {                                      // ASCII 态
    if (c <= 31 || c == 127) return;
    append(c);                                // 原样
}
```

- 默认 state = 0（汉字态）→ 这就是为什么没 SO/SI 的 ASCII 会变「谅」（AB→C1C2→谅）
- 所以 7 位文本模式（fc=3）**任何内容都能显示**：中文用 0E/0F 切换即可

### 6.解码结果对 Motorola advisor 的行为

- func=3 的 7 位文本模式：**可用**（中文、英文、纯数字都行 — 需要 SO/SI）
- func=0/1/2 的数字路径：在 Motorola advisor 上显示 `***`（Motorola advisor 不爱这种）
- data_type=0（英文型 7 位 ASCII、无 SO/SI）+ fc3 → 「谅帽渤」之类（默认汉字态）

---

## 7. 参考

- YD/T 1053‑2000《信息寻呼网络数据传输协议（POCSAG 部分）》
  

