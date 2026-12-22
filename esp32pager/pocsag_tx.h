// esp32pager by Hardcore Corey Harding
/*-------------------------------------------------------------
   POCSAG encoder for ESP32
   // Based on rpitx by F5OEO (https://github.com/F5OEO/rpitx)
   // rpitx License: "./3RD_PARTY_LICENSE/license_rpitx.h" (https://github.com/F5OEO/rpitx/blob/master/LICENCE)
   // Also adapted from Arduino Nano reference code from:
   //   https://hackaday.io/project/183267-motolora-advisor
   // advisorradio.ino License: "./3RD_PARTY_LICENSE/license_advisorradio.h"
-------------------------------------------------------------*/


/*-------------------------------------------------------------------
   POCSAG 编码器总览（本文件）

   码字 (32 bit): [flag 1][20 位数据][10 位 BCH][1 位偶校验]
     - 前导 preamble: 576 位 0xAAAAAAAA (18 个 32-bit 字，只在第 1 次发)
     - 同步码 SYNC = 0x7CD215D8，之后 16 个码字组成一个 batch
     - 地址码字 flag=0: 18 位地址 (addr>>3) + 2 位功能码 (function_code)；
       它出现在 batch 内的位置 = (addr & 7) * 2（帧号 = 地址低 3 位）
     - 消息码字 flag=1: 20 位数据 —— 文字=7 位字符 LSB-first 连续打包，
       数字=4 位 BCD 连续打包；字符可跨码字
     - 每 16 个码字后插 SYNC；不满的 batch 用 IDLE 0x7A89C197 补满
     - BCH(31,21) 多项式 x^10+x^9+x^8+x^6+x^5+x^3+1 = 0x769 (0b11101101001)
     - 总体偶校验：32 位里 1 的个数为偶数

   编码路径（txPOCSAGMessage 的 data_type / function_code）:
     中文型 data_type=3 -> UTF-8→GB2312 -> 插入 SO/SI -> encodeASCII (7 位)
     英文型 data_type=0 -> encodeASCII (7 位 ASCII，无 SO/SI)
     数字型 data_type=1 -> encodeNumeric (4 位 BCD, 5 数字/码字)
     提示音 data_type=2 -> 空消息 (只有地址码字)
   K1 中文机实测: 只有 function_code=3 的 7 位文本模式能正确显示 —— 中文、
   ASCII、纯数字都可以，只要用 SO/SI 切换状态。fc=0/1/2 是 4 位数字路径，
   在 K1 上显示 ***（那是给数字机用的）。

   SO/SI 混排（YD/T 1053-2000 A1.1(2)）—— 见 txPOCSAGMessage 的 chinese 块:
     - 状态 0 = 汉字态: 每个 >32 的 7 位值会被传呼机 |=0x80 当 GB2312 字节，
       两字节配成一个汉字；状态 1 = ASCII 态: 7 位值原样输出。
     - 0x0E (SO) → 汉字态, 0x0F (SI) → ASCII 态
     - 汉字段前插 0x0E、ASCII 段前插 0x0F；结尾若在 ASCII 态补 0x0E 回去
     - K1 固件 pager.bin 的字符处理 0x8017BF0 / 状态字节 0x2000326F 印证

   本文件中【未使用】的遗留函数（历史实验留下，只作参考，不参与编码）:
     stm32BchParity / stm32Rev8 / stm32EncodeText / stm32CalcAddr
     encodeBytes8 / encodeBytes8Transmission / bytes8MessageLength
-------------------------------------------------------------------*/

#include <Arduino.h>
#include <stdint.h>
#include <string.h>
#include <driver/gpio.h>
#include "tx_guard.h"
#include "gb2312.h"

/*-------------------------------------------------------------------
   Protocol‑level constants
--------------------------------------------------------------------*/
#define SYNC               0x7CD215D8UL
#define IDLE               0x7A89C197UL
#define FRAME_SIZE         2
#define BATCH_SIZE         16
#define PREAMBLE_LENGTH    576
#define FLAG_ADDRESS       0x000000UL
#define FLAG_MESSAGE       0x100000UL
#define TEXT_BITS_PER_WORD 20
#define TEXT_BITS_PER_CHAR 7
#define CRC_BITS           10
#define NUMERIC_BITS_PER_WORD   20
#define NUMERIC_BITS_PER_DIGIT   4
#define NUMERIC_DIGITS_PER_WORD (NUMERIC_BITS_PER_WORD / NUMERIC_BITS_PER_DIGIT)

/*-------------------------------------------------------------------
   BCH‑CRC helpers – generate the 10‑bit CRC and overall parity
   encodeCodeword(data21) → 32 位码字: [data21][10 位 BCH][1 位偶校验]
   data21 = FLAG_MESSAGE(0x100000) | 20 位消息数据 / 地址=0 地址码字
--------------------------------------------------------------------*/
static uint32_t crc(uint32_t msg) {
    const uint32_t poly = 0b11101101001U << 20;
    uint32_t reg = msg << CRC_BITS;
    for (int i = 0; i <= 20; ++i) {
        if ((reg >> (30 - i)) & 1U)
            reg ^= (poly >> i);
    }
    return reg & 0x3FFU;
}

static uint32_t parity(uint32_t x) {
    uint32_t p = 0;
    for (int i = 0; i < 32; ++i) {
        p ^= (x & 1U);
        x >>= 1;
    }
    return p;
}

static uint32_t encodeCodeword(uint32_t data) {
    uint32_t cw = (data << CRC_BITS) | crc(data);
    return (cw << 1) | parity(cw);
}

/*-------------------------------------------------------------------
   encodeASCII — 7 位字符打包成 20 位信息码字（标准 POCSAG 文字格式）
   - 每个字符 7 位，从 LSB 开始依次塞进 20 位数据区；跨码字连续
     （一个字符可能被 20 位边界截断，后半段进下一个码字）
   - 每填满 20 位 → encodeCodeword(cur | FLAG_MESSAGE)
   - offset = 当前 batch 已用码字数（batch 16 个字）；到 16 插 SYNC 归零
   - txt 可能是: ASCII 文本 / UTF-8→GB2312 后的字节（含插入的 SO/SI 切换码）
--------------------------------------------------------------------*/
static uint32_t encodeASCII(uint32_t offset,
                            const char *txt,
                            uint32_t *out) {
    uint32_t words = 0;
    uint32_t cur   = 0;
    uint32_t bits  = 0;
    uint32_t pos   = offset;

    while (*txt) {
        unsigned char c = static_cast<unsigned char>(*txt++);
        for (int i = 0; i < TEXT_BITS_PER_CHAR; ++i) {
            cur <<= 1;
            cur |= (c >> i) & 1U;
            bits++;
            if (bits == TEXT_BITS_PER_WORD) {
                *out++ = encodeCodeword(cur | FLAG_MESSAGE);
                ++words;
                cur  = 0;
                bits = 0;
                ++pos;
                if (pos == BATCH_SIZE) {
                    *out++ = SYNC;
                    ++words;
                    pos = 0;
                }
            }
        }
    }

    if (bits) {
        cur <<= TEXT_BITS_PER_WORD - bits;
        *out++ = encodeCodeword(cur | FLAG_MESSAGE);
        ++words;
        ++pos;
        if (pos == BATCH_SIZE) {
            *out++ = SYNC;
            ++words;
        }
    }
    return words;
}

/*-------------------------------------------------------------------
   【遗留 / 未使用】STM32 版 POCSAG 发射器的汉字编码
   (STM32_POCSAG_Transmit, pocsag.c 的 calc_TextData / calc_bch_and_parity /
    calc_addr)。
   它假设每个码字是 [flag][19 位数据: 7 位字符] —— 这个判断后来被推翻：
   K1 中文机是标准 POCSAG —— 20 位数据 + 7 位字符连续打包 (stride 7)，
   见 encodeASCII + txPOCSAGMessage 里的 SO/SI 混排。
   本段保留仅作参考，txPOCSAGMessage 不会调用它们。
-------------------------------------------------------------------*/
static uint32_t stm32BchParity(uint32_t cw_e) {
    const uint32_t poly = 0xED200000UL;
    uint32_t local_cw = cw_e;
    for (int i = 1; i <= 21; ++i, cw_e <<= 1)
        if (cw_e & 0x80000000UL)
            cw_e ^= poly;
    cw_e &= 0xFFC00000UL;
    local_cw |= (cw_e >> 21);
    uint32_t p = 0;
    cw_e = local_cw;
    for (int i = 0; i < 31; ++i, cw_e <<= 1)
        if (cw_e & 0x80000000UL)
            p ^= 1;
    if (p)
        local_cw += 1;
    return local_cw;
}

static uint8_t stm32Rev8(uint8_t b) {
    uint8_t r = 0;
    for (int i = 0; i < 8; ++i)
        r |= ((b >> i) & 1U) << (7 - i);
    return r;
}

// Encode a GB2312 message as STM32 POCSAG message codewords.
// Returns the number of codewords written (7 per 20‑byte block).
static uint32_t stm32EncodeText(const uint8_t *msg, size_t len, uint32_t *out) {
    uint32_t total = 0;
    for (size_t base = 0; base < len; base += 20) {
        uint8_t U[20];
        memset(U, 0, sizeof(U));
        size_t n = (len - base < 20) ? (len - base) : 20;
        for (size_t i = 0; i < n; ++i)
            U[i] = stm32Rev8(msg[base + i]) & 0xFEU;
        uint32_t w;
        w = 0x80000000UL | (U[0]<<23) | (U[1]<<16) | (U[2]<<9);
        w &= 0xfffff800UL; *out++ = stm32BchParity(w);
        w = 0x80000000UL | (U[2]<<29); w &= 0xC0000000UL;
        w |= (U[3]<<22)|(U[4]<<15)|(U[5]<<8); w &= 0xfffff800UL;
        *out++ = stm32BchParity(w);
        w = 0x80000000UL | (U[5]<<28); w &= 0xE0000000UL;
        w |= (U[6]<<21)|(U[7]<<14)|(U[8]<<7); w &= 0xfffff800UL;
        *out++ = stm32BchParity(w);
        w = 0x80000000UL | (U[8]<<27); w &= 0xF0000000UL;
        w |= (U[9]<<20)|(U[10]<<13)|(U[11]<<6); w &= 0xfffff800UL;
        *out++ = stm32BchParity(w);
        w = 0x80000000UL | (U[11]<<26); w &= 0xF8000000UL;
        w |= (U[12]<<19)|(U[13]<<12)|(U[14]<<5); w &= 0xfffff800UL;
        *out++ = stm32BchParity(w);
        w = 0x80000000UL | (U[14]<<25); w &= 0xFC000000UL;
        w |= (U[15]<<18)|(U[16]<<11)|(U[17]<<4); w &= 0xfffff800UL;
        *out++ = stm32BchParity(w);
        w = 0x80000000UL | (U[17]<<24); w &= 0xFE000000UL;
        w |= (U[18]<<17)|(U[19]<<10); w &= 0xfffff800UL;
        *out++ = stm32BchParity(w);
        total += 7;
    }
    return total;
}

static uint32_t stm32CalcAddr(uint32_t addr, int fun) {
    uint32_t adr = ((addr & 0xFFFFFFF8UL) << 10) |
                   ((uint32_t)(fun & 0x3) << 11);
    return stm32BchParity(adr);
}

/*-------------------------------------------------------------------
   Numeric helpers – translate characters to 4‑bit POCSAG digits
   encodeNumeric — POCSAG 数字格式: 4 位 BCD, LSB-first, 5 数字/码字
   数字表: 0-9 数字; A=小数点; B=斜线; C=空格; D=回车; E=跳格; F=保留
   （这里沿用 Motorola 系: S/s=0xA, U/u=0xB, 空格=0xC, -=0xD, ]/=0xE, [(=0xF）
   用于 data_type=1（数字型），function_code 依机型。
--------------------------------------------------------------------*/
static uint32_t digitValue(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    switch (c) {
        case 'S': case 's': return 0xA;
        case 'U': case 'u': return 0xB;
        case ' ':          return 0xC;
        case '-':          return 0xD;
        case ']': case ')':return 0xE;
        case '[': case '(':return 0xF;
        default:           return 0xC;
    }
}

static uint32_t encodeNumeric(uint32_t offset,
                              const char *txt,
                              uint32_t *out) {
    uint32_t words = 0;
    uint32_t cur   = 0;
    uint32_t bits  = 0;
    uint32_t pos   = offset;

    while (*txt) {
        uint32_t digit = digitValue(*txt++);
        for (uint32_t bit = 0; bit < NUMERIC_BITS_PER_DIGIT; ++bit) {
            cur <<= 1;
            cur |= (digit >> bit) & 1U;
            bits++;
            if (bits == NUMERIC_BITS_PER_WORD) {
                *out++ = encodeCodeword(cur | FLAG_MESSAGE);
                ++words;
                cur  = 0;
                bits = 0;
                ++pos;
                if (pos == BATCH_SIZE) {
                    *out++ = SYNC;
                    ++words;
                    pos = 0;
                }
            }
        }
    }

    if (bits) {
        while (bits < NUMERIC_BITS_PER_WORD) {
            uint32_t paddingDigit = 0xC;
            for (uint32_t bit = 0;
                 bit < NUMERIC_BITS_PER_DIGIT && bits < NUMERIC_BITS_PER_WORD;
                 ++bit) {
                cur <<= 1;
                cur |= (paddingDigit >> bit) & 1U;
                ++bits;
            }
        }
        *out++ = encodeCodeword(cur | FLAG_MESSAGE);
        ++words;
        ++pos;
        if (pos == BATCH_SIZE) {
            *out++ = SYNC;
            ++words;
        }
    }
    return words;
}

/*-------------------------------------------------------------------
   地址处理 — 决定地址码字在 batch 内的位置
   POCSAG 帧号 = 地址低 3 位 (addr & 7)，每帧 2 个码字
   → 地址码字前面放 (addr & 7) * 2 个 IDLE（0..14）
--------------------------------------------------------------------*/
static inline int addressOffset(long addr) {
    return (addr & 0x7) * FRAME_SIZE;
}

/*-------------------------------------------------------------------
   Batch 辅助
   batch = 1 个 SYNC + 16 个码字（17 个字）
--------------------------------------------------------------------*/
/* messageSyncCount — 预估消息码字 messageWords 在 batch 中跨过多少次 SYNC */
static size_t messageSyncCount(size_t offset,
                               size_t messageWords) {
    size_t syncs = 0;
    size_t pos   = offset;
    for (size_t i = 0; i < messageWords; ++i) {
        ++pos;
        if (pos == BATCH_SIZE) {
            ++syncs;
            pos = 0;
        }
    }
    return syncs;
}

/* batchPadding — 把 words 补成 17 的倍数（每 batch 1 SYNC + 16 字） */
static size_t batchPadding(size_t words) {
    return (BATCH_SIZE + 1 - (words % (BATCH_SIZE + 1))) %
           (BATCH_SIZE + 1);
}

/*-------------------------------------------------------------------
   Build a complete transmission buffer for one repetition
--------------------------------------------------------------------*/
/*-------------------------------------------------------------------
   UTF-8 → GB2312 转换表（gb2312.h）的查表函数
   表按 Unicode code point 升序排，每项 = (codepoint<<16)|gb2312_code
-------------------------------------------------------------------*/

// Binary search: Unicode codepoint -> GB2312 code (0 if unmapped)
static uint32_t utf8ToGb2312(uint32_t cp) {
    size_t lo = 0, hi = GB2312_TABLE_LEN;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        uint32_t entry = pgm_read_dword(&gb2312_table[mid]);
        uint32_t ecp = entry >> 16;
        if (ecp < cp) lo = mid + 1;
        else if (ecp > cp) hi = mid;
        else return entry & 0xFFFFU;
    }
    return 0;
}

// Convert a UTF-8 string to GB2312 bytes. Returns the byte count.
static size_t utf8ToGb2312Buf(const char *msg, uint8_t *out, size_t outSize) {
    size_t outLen = 0;
    while (*msg && outLen + 2 < outSize) {
        uint32_t cp = 0;
        unsigned char c = (unsigned char)*msg;
        if (c < 0x80) {
            cp = c; msg += 1;
        } else if ((c & 0xE0) == 0xC0) {
            cp = ((c & 0x1F) << 6) | ((unsigned char)msg[1] & 0x3F);
            msg += 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = ((c & 0x0F) << 12) | (((unsigned char)msg[1] & 0x3F) << 6) |
                 ((unsigned char)msg[2] & 0x3F);
            msg += 3;
        } else if ((c & 0xF8) == 0xF0) {
            cp = ((c & 0x07) << 18) | (((unsigned char)msg[1] & 0x3F) << 12) |
                 (((unsigned char)msg[2] & 0x3F) << 6) |
                 ((unsigned char)msg[3] & 0x3F);
            msg += 4;
        } else {
            msg += 1;   // invalid UTF-8, skip
            continue;
        }
        if (cp < 0x80) {
            out[outLen++] = (uint8_t)cp;       // ASCII passes through
        } else {
            uint32_t gb = utf8ToGb2312(cp);
            if (gb) {
                out[outLen++] = (uint8_t)(gb >> 8);
                out[outLen++] = (uint8_t)(gb & 0xFF);
            }
        }
    }
    out[outLen] = 0;
    return outLen;
}

// Pack 8-bit bytes into 20-bit POCSAG message words (LSB-first, continuous)
static uint32_t encodeBytes8(uint32_t offset,
                             const uint8_t *bytes,
                             size_t len,
                             uint32_t *out) {
    uint32_t words = 0;
    uint32_t cur   = 0;
    uint32_t bits  = 0;
    uint32_t pos   = offset;

    for (size_t i = 0; i < len; ++i) {
        uint8_t c = bytes[i];
        for (int b = 0; b < 8; ++b) {
            cur <<= 1;
            cur |= (c >> b) & 1U;
            bits++;
            if (bits == TEXT_BITS_PER_WORD) {
                *out++ = encodeCodeword(cur | FLAG_MESSAGE);
                ++words;
                cur  = 0;
                bits = 0;
                ++pos;
                if (pos == BATCH_SIZE) {
                    *out++ = SYNC;
                    ++words;
                    pos = 0;
                }
            }
        }
    }

    if (bits) {
        cur <<= TEXT_BITS_PER_WORD - bits;
        *out++ = encodeCodeword(cur | FLAG_MESSAGE);
        ++words;
        ++pos;
        if (pos == BATCH_SIZE) {
            *out++ = SYNC;
            ++words;
        }
    }
    return words;
}

// Build a complete 8-bit (Chinese) transmission for one repetition
static void encodeBytes8Transmission(int repeatIdx,
                                     long addr,
                                     int fb,
                                     const uint8_t *bytes,
                                     size_t byteLen,
                                     uint32_t *buf) {
    if (repeatIdx == 0) {
        for (int i = 0; i < PREAMBLE_LENGTH / 32; ++i)
            *buf++ = 0xAAAAAAAAU;
    }

    uint32_t *start = buf;

    *buf++ = SYNC;

    int prefix = addressOffset(addr);
    for (int i = 0; i < prefix; ++i)
        *buf++ = IDLE;

    *buf++ = encodeCodeword(((addr >> 3) << 2) | (fb & 0x3));

    if (byteLen == 0) {
        int idlesNeeded = BATCH_SIZE - prefix - 1;
        for (int i = 0; i < idlesNeeded; ++i)
            *buf++ = IDLE;
    } else {
        buf += encodeBytes8(prefix + 1, bytes, byteLen, buf);
    }

    *buf++ = IDLE;

    size_t written = buf - start;
    size_t padding = batchPadding(written);
    for (size_t i = 0; i < padding; ++i)
        *buf++ = IDLE;
}

// Estimate words for an 8-bit message
static size_t bytes8MessageLength(int repeatIdx,
                                  long addr,
                                  size_t byteLen) {
    size_t prefix = addressOffset(addr);

    if (byteLen == 0) {
        size_t words = 1 + prefix + 1 + (BATCH_SIZE - prefix - 1) + 1;
        words += batchPadding(words);
        if (repeatIdx == 0)
            words += PREAMBLE_LENGTH / 32;
        return words;
    }

    size_t messageWords =
        (byteLen * 8 + TEXT_BITS_PER_WORD - 1) / TEXT_BITS_PER_WORD;
    size_t syncWords = messageSyncCount(prefix + 1, messageWords);
    size_t words = 1 + prefix + 1 + messageWords + syncWords + 1;
    words += batchPadding(words);
    if (repeatIdx == 0)
        words += PREAMBLE_LENGTH / 32;
    return words;
}

/*-------------------------------------------------------------------
   encodeTransmission — 生成一次 repeat 的完整 32-bit 码字序列：
     [preamble 18×0xAAAAAAAA (只在 repeatIdx==0)] [SYNC]
     [IDLE×(addr&7)*2] [地址码字] [消息码字… 每16字插SYNC] [IDLE]
     [IDLE 补到 17 的倍数]
   numeric=false → 7 位字符 (encodeASCII)；true → 4 位数字 (encodeNumeric)。
   msg 为空 → tone page（只有地址码字）。
-------------------------------------------------------------------*/
static void encodeTransmission(int repeatIdx,
                               long addr,
                               int fb,
                               bool numeric,
                               const char *msg,
                               uint32_t *buf) {
    if (repeatIdx == 0) {
        for (int i = 0; i < PREAMBLE_LENGTH / 32; ++i)
            *buf++ = 0xAAAAAAAAU;
    }

    uint32_t *start = buf;

    *buf++ = SYNC;                                   // SYNC for every repeat

    int prefix = addressOffset(addr);
    for (int i = 0; i < prefix; ++i)
        *buf++ = IDLE;

    *buf++ = encodeCodeword(((addr >> 3) << 2) | (fb & 0x3));

    // Tone page: fill the rest of the batch with IDLE codewords
    if (!msg || !*msg) {
        // We've used: prefix IDLEs + 1 address codeword
        // Total in batch: BATCH_SIZE (16)
        // Remaining: BATCH_SIZE - prefix - 1
        int idlesNeeded = BATCH_SIZE - prefix - 1;
        for (int i = 0; i < idlesNeeded; ++i)
            *buf++ = IDLE;
    } else {
        // Text or numeric message: encode normally
        buf += numeric
                   ? encodeNumeric(prefix + 1, msg, buf)
                   : encodeASCII(prefix + 1, msg, buf);
    }

    *buf++ = IDLE;

    size_t written = buf - start;
    size_t padding = batchPadding(written);
    for (size_t i = 0; i < padding; ++i)
        *buf++ = IDLE;
}

/*-------------------------------------------------------------------
   Estimate how many 32‑bit words a text message will occupy
--------------------------------------------------------------------*/
/* textMessageLength — 预估 encodeTransmission 要写多少个 32 位字（malloc 用）*/
static size_t textMessageLength(int repeatIdx,
                                long addr,
                                int chars) {
    size_t prefix = addressOffset(addr);
    
    // Tone page (0 characters): SYNC + prefix + address + (BATCH_SIZE - prefix - 1) IDLEs + trailing IDLE
    if (chars == 0) {
        size_t words = 1 +                         // SYNC
                       prefix +                     // prefix IDLEs
                       1 +                          // address codeword
                       (BATCH_SIZE - prefix - 1) + // IDLEs to fill batch
                       1;                           // trailing IDLE
        words += batchPadding(words);
        if (repeatIdx == 0)
            words += PREAMBLE_LENGTH / 32;
        return words;
    }
    
    size_t messageWords =
        (chars * TEXT_BITS_PER_CHAR + TEXT_BITS_PER_WORD - 1) /
        TEXT_BITS_PER_WORD;
    size_t syncWords = messageSyncCount(prefix + 1, messageWords);
    size_t words = 1 +                 // SYNC (present each repeat)
                   prefix +
                   1 +                 // address codeword
                   messageWords +
                   syncWords +
                   1;                  // trailing IDLE
    words += batchPadding(words);
    if (repeatIdx == 0)
        words += PREAMBLE_LENGTH / 32;
    return words;
}

/*-------------------------------------------------------------------
   Estimate how many 32‑bit words a numeric message will occupy
--------------------------------------------------------------------*/
/* numericMessageLength — 同上，数字消息（5 数字/码字）的估算 */
static size_t numericMessageLength(int repeatIdx,
                                   long addr,
                                   int chars) {
    size_t prefix = addressOffset(addr);
    
    // Tone page (0 characters): SYNC + prefix + address + (BATCH_SIZE - prefix - 1) IDLEs + trailing IDLE
    if (chars == 0) {
        size_t words = 1 +                         // SYNC
                       prefix +                     // prefix IDLEs
                       1 +                          // address codeword
                       (BATCH_SIZE - prefix - 1) + // IDLEs to fill batch
                       1;                           // trailing IDLE
        words += batchPadding(words);
        if (repeatIdx == 0)
            words += PREAMBLE_LENGTH / 32;
        return words;
    }
    
    size_t messageWords =
        (chars + NUMERIC_DIGITS_PER_WORD - 1) /
        NUMERIC_DIGITS_PER_WORD;
    size_t syncWords = messageSyncCount(prefix + 1, messageWords);
    size_t words = 1 +                 // SYNC (present each repeat)
                   prefix +
                   1 +                 // address codeword
                   messageWords +
                   syncWords +
                   1;                  // trailing IDLE
    words += batchPadding(words);
    if (repeatIdx == 0)
        words += PREAMBLE_LENGTH / 32;
    return words;
}

/*-------------------------------------------------------------------
   Emit the bits for a single repetition, respecting inversion and
   the required bit delay (derived from the baud rate).
--------------------------------------------------------------------*/
/*-------------------------------------------------------------------
   sendRepetition — 把 words[] 的每个 32-bit 码字按 bit31→bit0 (MSB first)
   逐位 bit-bang 到 TX_PIN。bitDelay = 1e6/baud µs（1200bps → 833µs）。
   用 micros() 忙等到下一个 bit 时间点；调用方用 tx_guard_begin()/end()
   冻住 FreeRTOS 调度器，避免单核 ESP32-C3 上 WiFi 中断打断时序。
-------------------------------------------------------------------*/
static void sendRepetition(uint32_t *words,
                           size_t wordCount,
                           bool inverted,
                           unsigned long bitDelay) {
    unsigned long nextBitTime = micros();
    
    for (size_t i = 0; i < wordCount; ++i) {
        uint32_t word = words[i];
        if (inverted)
            word = ~word;
            
        for (int bit = 31; bit >= 0; --bit) {
            bool value = ((word >> bit) & 1U) != 0;
            gpio_set_level((gpio_num_t)TX_PIN, value ? 0 : 1);
            
            // Busy-wait until the next bit time (more stable than delayMicroseconds)
            nextBitTime += bitDelay;
            while (micros() < nextBitTime) {
                // Spin
            }
        }
    }
}

/*-------------------------------------------------------------------
   POCSAG Function – Encode/Transmit a POCSAG Page
     Parameters
     ----------
     address      : pager capcode (0 … 2^31‑1)
     message      : text or numeric payload (null‑terminated)
     functionBits : 2‑bit function code (0‑3)
     data_type    : alphanumeric(0), numeric(1), tone(2)
     inverted     : true ⇒ inverted signalling (idle = HIGH)
     repeatCount  : how many times the whole frame is sent
     baud         : transmission speed in bits‑per‑second
--------------------------------------------------------------------*/
bool txPOCSAGMessage(long address,
                     const char *message,
                     int baud,
                     int functionBits,
                     int data_type,
                     bool inverted,
                     int repeatCount) {
    bool numeric = false;
    bool chinese = false;
    if (data_type == 1) {
        numeric = true;
    } else if (data_type == 2) {
        numeric = false;
        message = "";
    } else if (data_type == 3) {
        chinese = true;            // GB2312 Chinese mode
        // Keep the function code chosen by the user (web form 功能码 0/1/2/3).
        // Chinese pagers differ: some decode Chinese under 01 (B, 汉字),
        // some under 11 (D, 字母数字) — so let the user select it.
    } else {
        numeric = false;
    }

    if (message == nullptr)
        message = "";

    if (baud <= 0)
        baud = 1200;

    unsigned long bitDelay = (1'000'000UL /
                              static_cast<unsigned long>(baud));

    gpio_reset_pin((gpio_num_t)TX_PIN);
    gpio_set_direction((gpio_num_t)TX_PIN, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)TX_PIN, 1);

    size_t messageLength = strlen(message);

    // Chinese: convert UTF-8 -> GB2312 bytes and send them in 7-bit
    // alphanumeric mode.  YD/T 1053-2000 A1.1(2): 汉字机编码 汉字 = 2×7比特,
    // 信息码字数据区 = 20 比特 (bit13-32), 字符 LSB-first, 字符可跨码字.
    // Mixed text: a 7-bit ASCII run is entered with SI (0x0F) and a 14-bit
    // 汉字 run with SO (0x0E).  The K1 pager (pager.bin 0x8017BF0) keeps the
    // mode in a state byte: in SO/汉字 state every 7-bit value >32 is stored
    // as val|0x80 (a GB2312 byte), in SI/ASCII state it is stored raw.
    // Without those switch codes ASCII in a Chinese page becomes 0xC1 0xC2...
    // (garbage) instead of 'A' 'B'.
    static uint8_t gb2312Buf[600];
    static char chineseMsg[900];
    if (chinese) {
        size_t gb2312Len =
            utf8ToGb2312Buf(message, gb2312Buf, sizeof(gb2312Buf));
        if (gb2312Len > 0) {
            size_t m = 0;
            int mode = -1;      // -1 unknown, 0 = 汉字(SO), 1 = ASCII(SI)
            for (size_t i = 0; i < gb2312Len; ++i) {
                uint8_t b = gb2312Buf[i];
                int want = (b < 0x80) ? 1 : 0;   // ASCII byte -> SI
                if (want != mode) {
                    if (m + 2 >= sizeof(chineseMsg)) break;
                    chineseMsg[m++] = (char)(want ? 0x0F : 0x0E);
                    mode = want;
                }
                if (m + 1 >= sizeof(chineseMsg)) break;
                chineseMsg[m++] = (char)b;
            }
            if (mode == 1 && m + 1 < sizeof(chineseMsg))
                chineseMsg[m++] = (char)0x0E;    // back to 汉字 state
            chineseMsg[m] = 0;
            message = chineseMsg;
            messageLength = m;
            chinese = false;    // send via 7-bit alphanumeric mode
        } else {
            chinese = false;    // nothing to send, fall back to alpha
        }
    }

    for (int rep = 0; rep < repeatCount; ++rep) {
        size_t bufWords = numeric
            ? numericMessageLength(rep, address, messageLength)
            : textMessageLength(rep, address, messageLength);

        uint32_t *txBuf = static_cast<uint32_t *>(
            malloc(bufWords * sizeof(uint32_t)));
        if (!txBuf)
            return false;

        encodeTransmission(rep,
                           address,
                           functionBits,
                           numeric,
                           message,
                           txBuf);

        // Freeze the scheduler so the WiFi task cannot corrupt the
        // bit timing on the single-core ESP32-C3 (see tx_guard.h).
        tx_guard_begin();
        sendRepetition(txBuf,
                       bufWords,
                       inverted,
                       bitDelay);
        tx_guard_end();

        free(txBuf);
    }

    gpio_set_level((gpio_num_t)TX_PIN, 1);   // restore idle HIGH
    return true;
}