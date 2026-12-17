/**
 * ext_lunar.c
 *
 * 农历换算。锚点：公历 1900-01-31 == 农历 1900 年正月初一。
 *
 * 农历表 kLunarInfo 每一位的含义（与通行实现一致）：
 *   bit0..3   ：闰哪个月（0 表示本年无闰月）
 *   bit4..15  ：正月到腊月的大小月，1 = 30 天，0 = 29 天
 *               正月占 bit15，腊月占 bit4，即第 m 个月占 bit(16-m)
 *   bit16     ：闰月大小，1 = 30 天
 */

#include "ext_lunar.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LUNAR_YEAR_MIN  1900U
#define LUNAR_YEAR_MAX  2100U
#define ANCHOR_DAYS     30U     /* 1900-01-31 距 1900-01-01 的天数 */

static const uint32_t kLunarInfo[201] =
{
    0x04bd8UL, 0x04ae0UL, 0x0a570UL, 0x054d5UL, 0x0d260UL,
    0x0d950UL, 0x16554UL, 0x056a0UL, 0x09ad0UL, 0x055d2UL,
    0x04ae0UL, 0x0a5b6UL, 0x0a4d0UL, 0x0d250UL, 0x1d255UL,
    0x0b540UL, 0x0d6a0UL, 0x0ada2UL, 0x095b0UL, 0x14977UL,
    0x04970UL, 0x0a4b0UL, 0x0b4b5UL, 0x06a50UL, 0x06d40UL,
    0x1ab54UL, 0x02b60UL, 0x09570UL, 0x052f2UL, 0x04970UL,
    0x06566UL, 0x0d4a0UL, 0x0ea50UL, 0x06e95UL, 0x05ad0UL,
    0x02b60UL, 0x186e3UL, 0x092e0UL, 0x1c8d7UL, 0x0c950UL,
    0x0d4a0UL, 0x1d8a6UL, 0x0b550UL, 0x056a0UL, 0x1a5b4UL,
    0x025d0UL, 0x092d0UL, 0x0d2b2UL, 0x0a950UL, 0x0b557UL,
    0x06ca0UL, 0x0b550UL, 0x15355UL, 0x04da0UL, 0x0a5b0UL,
    0x14573UL, 0x052b0UL, 0x0a9a8UL, 0x0e950UL, 0x06aa0UL,
    0x0aea6UL, 0x0ab50UL, 0x04b60UL, 0x0aae4UL, 0x0a570UL,
    0x05260UL, 0x0f263UL, 0x0d950UL, 0x05b57UL, 0x056a0UL,
    0x096d0UL, 0x04dd5UL, 0x04ad0UL, 0x0a4d0UL, 0x0d4d4UL,
    0x0d250UL, 0x0d558UL, 0x0b540UL, 0x0b6a0UL, 0x195a6UL,
    0x095b0UL, 0x049b0UL, 0x0a974UL, 0x0a4b0UL, 0x0b27aUL,
    0x06a50UL, 0x06d40UL, 0x0af46UL, 0x0ab60UL, 0x09570UL,
    0x04af5UL, 0x04970UL, 0x064b0UL, 0x074a3UL, 0x0ea50UL,
    0x06b58UL, 0x055c0UL, 0x0ab60UL, 0x096d5UL, 0x092e0UL,
    0x0c960UL, 0x0d954UL, 0x0d4a0UL, 0x0da50UL, 0x07552UL,
    0x056a0UL, 0x0abb7UL, 0x025d0UL, 0x092d0UL, 0x0cab5UL,
    0x0a950UL, 0x0b4a0UL, 0x0baa4UL, 0x0ad50UL, 0x055d9UL,
    0x04ba0UL, 0x0a5b0UL, 0x15176UL, 0x052b0UL, 0x0a930UL,
    0x07954UL, 0x06aa0UL, 0x0ad50UL, 0x05b52UL, 0x04b60UL,
    0x0a6e6UL, 0x0a4e0UL, 0x0d260UL, 0x0ea65UL, 0x0d530UL,
    0x05aa0UL, 0x076a3UL, 0x096d0UL, 0x04afbUL, 0x04ad0UL,
    0x0a4d0UL, 0x1d0b6UL, 0x0d250UL, 0x0d520UL, 0x0dd45UL,
    0x0b5a0UL, 0x056d0UL, 0x055b2UL, 0x049b0UL, 0x0a577UL,
    0x0a4b0UL, 0x0aa50UL, 0x1b255UL, 0x06d20UL, 0x0ada0UL,
    0x14b63UL, 0x09370UL, 0x049f8UL, 0x04970UL, 0x064b0UL,
    0x168a6UL, 0x0ea50UL, 0x06b20UL, 0x1a6c4UL, 0x0aae0UL,
    0x0a2e0UL, 0x0d2e3UL, 0x0c960UL, 0x0d557UL, 0x0d4a0UL,
    0x0da50UL, 0x05d55UL, 0x056a0UL, 0x0a6d0UL, 0x055d4UL,
    0x052d0UL, 0x0a9b8UL, 0x0a950UL, 0x0b4a0UL, 0x0b6a6UL,
    0x0ad50UL, 0x055a0UL, 0x0aba4UL, 0x0a5b0UL, 0x052b0UL,
    0x0b273UL, 0x06930UL, 0x07337UL, 0x06aa0UL, 0x0ad50UL,
    0x14b55UL, 0x04b60UL, 0x0a570UL, 0x054e4UL, 0x0d160UL,
    0x0e968UL, 0x0d520UL, 0x0daa0UL, 0x16aa6UL, 0x056d0UL,
    0x04ae0UL, 0x0a9d4UL, 0x0a2d0UL, 0x0d150UL, 0x0f252UL,
    0x0d520UL
};

/*==============================================================================
 * 小工具
 *============================================================================*/
static bool IsLeapYear(uint16_t year)
{
    if((year % 400U) == 0U)
    {
        return true;
    }
    if((year % 100U) == 0U)
    {
        return false;
    }
    return ((year % 4U) == 0U);
}

uint8_t ExtLunar_DaysInMonth(uint16_t year, uint8_t month)
{
    static const uint8_t kDays[12] =
    {
        31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U
    };

    if((month < 1U) || (month > 12U))
    {
        return 31U;
    }
    if((month == 2U) && IsLeapYear(year))
    {
        return 29U;
    }
    return kDays[month - 1U];
}

uint8_t ExtLunar_Weekday(uint16_t year, uint8_t month, uint8_t day)
{
    /* 坂本算法，返回 0 = 周日 */
    static const uint8_t kOffset[12] =
    {
        0U, 3U, 2U, 5U, 0U, 3U, 5U, 1U, 4U, 6U, 2U, 4U
    };
    uint16_t y = year;

    if(month < 3U)
    {
        y--;
    }

    return (uint8_t)((y + (y / 4U) - (y / 100U) + (y / 400U) +
                      kOffset[month - 1U] + day) % 7U);
}

/* 公历 -> 距 1900-01-01 的天数 */
static uint32_t GregorianToDays(uint16_t year, uint8_t month, uint8_t day)
{
    uint32_t days = 0U;
    uint16_t y;
    uint8_t m;

    for(y = LUNAR_YEAR_MIN; y < year; y++)
    {
        days += IsLeapYear(y) ? 366U : 365U;
    }
    for(m = 1U; m < month; m++)
    {
        days += ExtLunar_DaysInMonth(year, m);
    }
    days += (uint32_t)(day - 1U);

    return days;
}

/*==============================================================================
 * 农历表解读
 *============================================================================*/
static uint8_t LeapMonth(uint16_t year)
{
    return (uint8_t)(kLunarInfo[year - LUNAR_YEAR_MIN] & 0x0FUL);
}

static uint8_t LeapDays(uint16_t year)
{
    if(LeapMonth(year) == 0U)
    {
        return 0U;
    }
    return ((kLunarInfo[year - LUNAR_YEAR_MIN] & 0x10000UL) != 0UL) ? 30U : 29U;
}

static uint8_t MonthDays(uint16_t year, uint8_t month)
{
    uint32_t info = kLunarInfo[year - LUNAR_YEAR_MIN];

    return (((info >> (16U - month)) & 1UL) != 0UL) ? 30U : 29U;
}

static uint16_t YearDays(uint16_t year)
{
    uint16_t total = 0U;
    uint8_t month;

    for(month = 1U; month <= 12U; month++)
    {
        total = (uint16_t)(total + MonthDays(year, month));
    }
    return (uint16_t)(total + LeapDays(year));
}

/*==============================================================================
 * 对外接口
 *============================================================================*/
void ExtLunar_FromSolar(uint16_t year, uint8_t month, uint8_t day,
                        ExtLunarDate *out)
{
    uint32_t offset;
    uint16_t lunarYear;
    uint8_t lunarMonth;
    uint8_t leap;
    bool isLeap;

    if(out == NULL)
    {
        return;
    }

    out->valid = false;
    if((year < LUNAR_YEAR_MIN) || (year > LUNAR_YEAR_MAX))
    {
        return;
    }

    offset = GregorianToDays(year, month, day) - ANCHOR_DAYS;

    lunarYear = LUNAR_YEAR_MIN;
    while((lunarYear < LUNAR_YEAR_MAX) && (offset >= YearDays(lunarYear)))
    {
        offset -= YearDays(lunarYear);
        lunarYear++;
    }

    leap = LeapMonth(lunarYear);
    lunarMonth = 1U;
    isLeap = false;

    for(;;)
    {
        uint8_t length = isLeap ? LeapDays(lunarYear)
                                : MonthDays(lunarYear, lunarMonth);

        if(offset < (uint32_t)length)
        {
            break;
        }
        offset -= (uint32_t)length;

        if(isLeap)
        {
            isLeap = false;
            lunarMonth++;
        }
        else if((leap != 0U) && (lunarMonth == leap))
        {
            isLeap = true;          /* 同一个月再来一次，就是闰月 */
        }
        else
        {
            lunarMonth++;
        }
    }

    out->year = lunarYear;
    out->month = lunarMonth;
    out->day = (uint8_t)(offset + 1U);
    out->leap = isLeap;
    out->ganzhi = (uint8_t)((lunarYear - 4U) % 60U);    /* 1900 = 庚子 = 36 */
    out->zodiac = (uint8_t)((lunarYear - 4U) % 12U);
    out->valid = true;

    /* 传统节日 */
    out->festival = EXT_FEST_NONE;
    if(!isLeap)
    {
        if((lunarMonth == 1U) && (out->day == 1U))
        {
            out->festival = EXT_FEST_SPRING;
        }
        else if((lunarMonth == 1U) && (out->day == 15U))
        {
            out->festival = EXT_FEST_LANTERN;
        }
        else if((lunarMonth == 5U) && (out->day == 5U))
        {
            out->festival = EXT_FEST_DUANWU;
        }
        else if((lunarMonth == 7U) && (out->day == 7U))
        {
            out->festival = EXT_FEST_QIXI;
        }
        else if((lunarMonth == 8U) && (out->day == 15U))
        {
            out->festival = EXT_FEST_MID;
        }
        else if((lunarMonth == 9U) && (out->day == 9U))
        {
            out->festival = EXT_FEST_CHONGYANG;
        }
        else if((lunarMonth == 12U) && (out->day == 8U))
        {
            out->festival = EXT_FEST_LABA;
        }
        else if((lunarMonth == 12U) &&
                (out->day == MonthDays(lunarYear, 12U)))
        {
            out->festival = EXT_FEST_CHUXI;
        }
        else
        {
            /* 没有节日 */
        }
    }
}
