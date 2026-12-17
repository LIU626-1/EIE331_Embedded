/**
 * clock.c
 *
 * 本地走时。
 *
 * 做法：
 *   1. 内部维护"自 2000-01-01 起的总秒数" s_baseSeconds
 *   2. 校准时记下当时的节拍 s_baseMillis
 *   3. 取时间时：总秒数 = s_baseSeconds + (当前节拍 - s_baseMillis) / 1000
 *   4. 把总秒数拆成 年月日时分秒
 *
 * 这样即使一次取时间时隔了很久（比如程序被打断几十秒），也不会漏掉进位。
 */

#include "clock.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "timer_tick.h"

#define SECONDS_PER_DAY     86400U
#define EPOCH_YEAR          2000U

/* 自 2000-01-01 起的基准秒数 */
static uint32_t s_baseSeconds = 0U;
/* 设定基准时的节拍值 */
static uint32_t s_baseMillis = 0U;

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

static uint8_t DaysInMonth(uint16_t year, uint8_t month)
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

/* 把 年月日 转成"自 2000-01-01 起的天数" */
static uint32_t DateToDays(uint16_t year, uint8_t month, uint8_t day)
{
    uint32_t days = 0U;
    uint16_t y;
    uint8_t m;

    for(y = EPOCH_YEAR; y < year; y++)
    {
        days += IsLeapYear(y) ? 366U : 365U;
    }
    for(m = 1U; m < month; m++)
    {
        days += DaysInMonth(year, m);
    }
    if(day > 0U)
    {
        days += (uint32_t)(day - 1U);
    }

    return days;
}

/* 反过来：天数 -> 年月日 */
static void DaysToDate(uint32_t days, uint16_t *year,
                       uint8_t *month, uint8_t *day)
{
    uint16_t y = EPOCH_YEAR;
    uint8_t m = 1U;

    while(days >= (IsLeapYear(y) ? 366U : 365U))
    {
        days -= IsLeapYear(y) ? 366U : 365U;
        y++;
    }
    while(days >= (uint32_t)DaysInMonth(y, m))
    {
        days -= (uint32_t)DaysInMonth(y, m);
        m++;
        if(m > 12U)
        {
            m = 1U;
            y++;
        }
    }

    *year = y;
    *month = m;
    *day = (uint8_t)(days + 1U);
}

void Clock_Set(const ClockTime *time)
{
    uint32_t days;
    uint32_t secondsOfDay;

    if(time == NULL)
    {
        return;
    }

    days = DateToDays(time->year, time->month, time->day);
    secondsOfDay = ((uint32_t)time->hour * 3600U) +
                   ((uint32_t)time->minute * 60U) +
                   (uint32_t)time->second;

    s_baseSeconds = (days * SECONDS_PER_DAY) + secondsOfDay;
    s_baseMillis = TimerTick_Millis();
}

void Clock_Init(void)
{
    ClockTime initial;

    initial.year = 2026U;
    initial.month = 12U;
    initial.day = 8U;
    initial.hour = 20U;
    initial.minute = 0U;
    initial.second = 0U;
    initial.weekday = 2U;   /* 2026-12-08 是周二 */

    Clock_Set(&initial);
}

void Clock_Get(ClockTime *out)
{
    uint32_t elapsedMillis;
    uint32_t total;
    uint32_t days;
    uint32_t secondsOfDay;

    if(out == NULL)
    {
        return;
    }

    elapsedMillis = TimerTick_Millis() - s_baseMillis;
    total = s_baseSeconds + (elapsedMillis / 1000U);

    days = total / SECONDS_PER_DAY;
    secondsOfDay = total % SECONDS_PER_DAY;

    DaysToDate(days, &out->year, &out->month, &out->day);

    out->hour = (uint8_t)(secondsOfDay / 3600U);
    secondsOfDay %= 3600U;
    out->minute = (uint8_t)(secondsOfDay / 60U);
    out->second = (uint8_t)(secondsOfDay % 60U);

    /* 2000-01-01 是周六，所以偏移 6 */
    out->weekday = (uint8_t)((days + 6U) % 7U);
}

const char *Clock_WeekdayName(uint8_t weekday)
{
    static const char *const kNames[7] =
    {
        "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"
    };

    if(weekday > 6U)
    {
        return "---";
    }
    return kNames[weekday];
}
