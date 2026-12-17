/**
 * ext_font_cn.h
 *
 * 16x16 单色中文子集（只含日历/天气用到的字）。
 * 用 ExtCn_Lookup() 按 Unicode 码点取字形，找不到返回 0。
 *
 * 为什么不用 GB2312 全集：6763 个字要 216 KB，几乎吃光 256 KB 的 Flash。
 */

#ifndef EXT_FONT_CN_H_
#define EXT_FONT_CN_H_

#include <stdbool.h>
#include <stdint.h>

/** 返回 32 字节的点阵（16 行 x 2 字节，MSB 在左），没有该字则返回 0。 */
const uint8_t *ExtCn_Lookup(uint16_t codepoint);

#endif /* EXT_FONT_CN_H_ */
