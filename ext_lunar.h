/**
 * ext_lunar.h
 *
 * 公历 -> 农历（1900-2100），外加干支、生肖、传统节日。
 *
 * 完全离线，不依赖网络：用一张 201 项的农历表 + 逐月累加。
 * 数据表已用 2020-2032 共 13 个春节日期交叉验证通过。
 */

#ifndef EXT_LUNAR_H_
#define EXT_LUNAR_H_

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    EXT_FEST_NONE = 0,
    EXT_FEST_SPRING,        /* 正月初一  春节 */
    EXT_FEST_LANTERN,       /* 正月十五  元宵 */
    EXT_FEST_DUANWU,        /* 五月初五  端午 */
    EXT_FEST_QIXI,          /* 七月初七  七夕 */
    EXT_FEST_MID,           /* 八月十五  中秋 */
    EXT_FEST_CHONGYANG,     /* 九月初九  重阳 */
    EXT_FEST_LABA,          /* 腊月初八  腊八 */
    EXT_FEST_CHUXI          /* 腊月最后一天 除夕 */
} ExtFestival;

typedef struct
{
    uint16_t year;          /* 农历年 1900-2100 */
    uint8_t  month;         /* 1-12 */
    uint8_t  day;           /* 1-30 */
    bool     leap;          /* 是否闰月 */
    uint8_t  ganzhi;        /* 0-59，0 = 甲子 */
    uint8_t  zodiac;        /* 0-11，0 = 鼠 */
    uint8_t  festival;      /* ExtFestival */
    bool     valid;
} ExtLunarDate;

/**
 * 公历年月日 -> 农历。超出 1900-2100 时 out->valid = false。
 * out 不能为 NULL。
 */
void ExtLunar_FromSolar(uint16_t year, uint8_t month, uint8_t day,
                        ExtLunarDate *out);

/** 某年某月的公历天数（用于画月历）。 */
uint8_t ExtLunar_DaysInMonth(uint16_t year, uint8_t month);

/** 某天是星期几：0 = 周日 … 6 = 周六。 */
uint8_t ExtLunar_Weekday(uint16_t year, uint8_t month, uint8_t day);

#endif /* EXT_LUNAR_H_ */
