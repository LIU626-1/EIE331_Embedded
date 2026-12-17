/**
 * clock.h
 *
 * 本地走时。以 1 ms 系统节拍为基准推算，不依赖网络。
 *
 * 时间表示：内部存"自 2000-01-01 00:00:00 起的总秒数"，
 * 取时间时用 基准秒 + 已过秒数 计算，避免每秒都做日期的进位运算。
 */

#ifndef CLOCK_H_
#define CLOCK_H_

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint16_t year;      /* 2000 - 2099 */
    uint8_t  month;     /* 1 - 12 */
    uint8_t  day;       /* 1 - 31 */
    uint8_t  hour;
    uint8_t  minute;
    uint8_t  second;
    uint8_t  weekday;   /* 0 = 周日, 1 = 周一 ... 6 = 周六 */
} ClockTime;

/** 用默认时间启动（2026-12-08 20:00:00，周二）。 */
void Clock_Init(void);

/** 按指定时间校准，并以此为新的基准点。 */
void Clock_Set(const ClockTime *time);

/** 取当前时间。 */
void Clock_Get(ClockTime *out);

/** 星期名（英文三字母，避免引入中文字库）。 */
const char *Clock_WeekdayName(uint8_t weekday);

#endif /* CLOCK_H_ */
