/**
 * page_calendar.c
 *
 * 布局（240x240）：
 *   y=  2  2026-12（公历年月）  TODAY 12-10（今天）  右上角 丙午年
 *   y= 26  日 一 二 三 四 五 六（星期表头）
 *   y= 44  月历网格 6 行 x 7 列，每格 32x26
 *   y=204  农历冬月初一
 *   y=224  节日名（没有节日时显示操作提示）
 *
 * 中文全部走 16x16 子集字库（ext_font_cn），一个字 32 字节。
 */

#include "page_calendar.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "clock.h"
#include "ext_cfg.h"
#include "ext_cn_text.h"
#include "ext_font_cn.h"
#include "ext_gesture.h"
#include "ext_lunar.h"
#include "st7789.h"
#include "timer_tick.h"
#include "ui.h"

/*==============================================================================
 * 布局常量
 *============================================================================*/
#define GRID_X      8U
#define GRID_Y      44U
#define CELL_W      32U
#define CELL_H      26U
#define GRID_ROWS   6U

/* 常用码点（都是常用字，直接从 Unicode 表查得） */
#define CN_YUE      0x6708U     /* 月 */
#define CN_NIAN     0x5E74U     /* 年 */
#define CN_RUN      0x95F0U     /* 闰 */
#define CN_CHU      0x521DU     /* 初 */
#define CN_SHI      0x5341U     /* 十 */
#define CN_NIAN20   0x5EFFU     /* 廿 */

/*==============================================================================
 * 中文绘制
 *============================================================================*/
static uint16_t s_cnPixels[256];    /* 一个 16x16 字 = 256 像素 = 512 B */

static void DrawCnChar(uint16_t x, uint16_t y, uint16_t codepoint,
                       uint16_t fg, uint16_t bg)
{
    const uint8_t *glyph = ExtCn_Lookup(codepoint);
    uint8_t row;
    uint8_t col;

    if(glyph == 0)
    {
        ST7789_FillRect(x, y, 16U, 16U, bg);    /* 字库没有：留白 */
        return;
    }

    for(row = 0U; row < 16U; row++)
    {
        uint16_t bits = (uint16_t)(((uint16_t)glyph[row * 2U] << 8U) |
                                   (uint16_t)glyph[row * 2U + 1U]);

        for(col = 0U; col < 16U; col++)
        {
            s_cnPixels[row * 16U + col] =
                ((bits >> (15U - col)) & 1U) ? fg : bg;
        }
    }

    ST7789_SetWindow(x, y, 16U, 16U);
    ST7789_PushPixels(s_cnPixels, 256U);
}

static void DrawCnText(uint16_t x, uint16_t y, const uint16_t *codes,
                       uint8_t count, uint16_t fg, uint16_t bg)
{
    uint8_t index;

    for(index = 0U; index < count; index++)
    {
        DrawCnChar((uint16_t)(x + (index * 16U)), y, codes[index], fg, bg);
    }
}

static void DrawCnTextCentered(uint16_t y, const uint16_t *codes,
                               uint8_t count, uint16_t fg, uint16_t bg)
{
    uint16_t width = (uint16_t)(count * 16U);
    uint16_t x = (width < ST7789_WIDTH) ? (uint16_t)((ST7789_WIDTH - width) / 2U)
                                        : 0U;

    DrawCnText(x, y, codes, count, fg, bg);
}

/*==============================================================================
 * 页面状态
 *============================================================================*/
static uint16_t s_viewYear = 2026U;
static uint8_t  s_viewMonth = 12U;
static uint8_t  s_lastDay = 0xFFU;
static uint8_t  s_lastMonth = 0xFFU;

/*==============================================================================
 * 绘制
 *============================================================================*/
static void DrawDayCell(uint8_t column, uint8_t row, uint8_t day, bool today)
{
    uint16_t x = (uint16_t)(GRID_X + (column * CELL_W));
    uint16_t y = (uint16_t)(GRID_Y + (row * CELL_H));
    uint16_t boxColor = today ? ST7789_CYAN : EXT_UI_BG;
    uint16_t textColor = today ? ST7789_BLACK : EXT_UI_FG;
    char text[4];
    uint8_t length = (day < 10U) ? 1U : 2U;
    uint16_t width = (uint16_t)(length * 12U);      /* scale 2：每字符 12 px */

    ST7789_FillRect(x, (uint16_t)(y + 1U), CELL_W, (uint16_t)(CELL_H - 2U),
                    boxColor);

    (void)snprintf(text, sizeof(text), "%u", (unsigned int)day);
    (void)ST7789_DrawString((uint16_t)(x + ((CELL_W - width) / 2U)),
                            (uint16_t)(y + 5U),
                            text, textColor, boxColor, 2U);
}

static void DrawFull(void)
{
    ClockTime now;
    ExtLunarDate lunarFirst;
    ExtLunarDate lunarToday;
    uint8_t firstWeekday;
    uint8_t days;
    uint8_t day;
    char text[16];
    uint16_t codes[8];
    uint8_t count;

    Clock_Get(&now);

    ST7789_FillScreen(EXT_UI_BG);

    /* ---- 标题：公历年月 ---- */
    (void)snprintf(text, sizeof(text), "%04u-%02u",
                   (unsigned int)s_viewYear, (unsigned int)s_viewMonth);
    (void)ST7789_DrawString(12U, 2U, text, EXT_UI_FG, EXT_UI_BG, 3U);

    /* ---- 右上角：本月 1 号所属农历年的干支 ---- */
    ExtLunar_FromSolar(s_viewYear, s_viewMonth, 1U, &lunarFirst);
    if(lunarFirst.valid)
    {
        codes[0] = kCnGan[lunarFirst.ganzhi % 10U];
        codes[1] = kCnZhi[lunarFirst.ganzhi % 12U];
        codes[2] = CN_NIAN;
        DrawCnText(176U, 2U, codes, 3U, EXT_UI_DIM, EXT_UI_BG);
    }

    /* ---- 星期表头 ---- */
    for(day = 0U; day < 7U; day++)
    {
        DrawCnChar((uint16_t)(GRID_X + (day * CELL_W) + ((CELL_W - 16U) / 2U)),
                   26U,
                   kCnWeek[day],
                   (day == 0U || day == 6U) ? EXT_UI_DIM : EXT_UI_FG,
                   EXT_UI_BG);
    }

    /* ---- 月历网格 ---- */
    firstWeekday = ExtLunar_Weekday(s_viewYear, s_viewMonth, 1U);
    days = ExtLunar_DaysInMonth(s_viewYear, s_viewMonth);

    for(day = 1U; day <= days; day++)
    {
        uint8_t cell = (uint8_t)(firstWeekday + day - 1U);
        uint8_t row = (uint8_t)(cell / 7U);
        uint8_t column = (uint8_t)(cell % 7U);

        if(row >= GRID_ROWS)
        {
            continue;
        }

        DrawDayCell(column, row, day,
                    (s_viewYear == now.year) && (s_viewMonth == now.month) &&
                    (day == now.day));
    }

    /*
     * ---- 农历（按今天算）----
     *
     * 只在"正在看本月"时才显示。
     * 翻到别的月份时这一行如果还在，会让人误以为是那个月的农历日期，
     * 所以翻月就留空。
     */
    if((s_viewYear != now.year) || (s_viewMonth != now.month))
    {
        return;
    }

    ExtLunar_FromSolar(now.year, now.month, now.day, &lunarToday);
    if(lunarToday.valid)
    {
        count = 0U;
        codes[count++] = kCnLunar[0];
        codes[count++] = kCnLunar[1];

        if(lunarToday.leap)
        {
            codes[count++] = CN_RUN;
        }
        codes[count++] = kCnMonthName[lunarToday.month - 1U];
        codes[count++] = CN_YUE;

        if(lunarToday.day <= 10U)
        {
            codes[count++] = CN_CHU;
            codes[count++] = kCnDigits[lunarToday.day - 1U];
        }
        else if(lunarToday.day <= 19U)
        {
            codes[count++] = CN_SHI;
            codes[count++] = kCnDigits[lunarToday.day - 11U];
        }
        else if(lunarToday.day == 20U)
        {
            codes[count++] = kCnDigits[1];
            codes[count++] = CN_SHI;
        }
        else if(lunarToday.day <= 29U)
        {
            codes[count++] = CN_NIAN20;
            codes[count++] = kCnDigits[lunarToday.day - 21U];
        }
        else
        {
            codes[count++] = kCnDigits[2];
            codes[count++] = CN_SHI;
        }

        DrawCnTextCentered(204U, codes, count, EXT_UI_ACCENT, EXT_UI_BG);

        /* ---- 节日 或 操作提示 ---- */
        if(lunarToday.festival != EXT_FEST_NONE)
        {
            DrawCnTextCentered(222U, kCnFestival[lunarToday.festival - 1U], 2U,
                               ST7789_YELLOW, EXT_UI_BG);
        }
    }
    else
    {
        (void)ST7789_DrawString(30U, 204U, "LUNAR YEAR OUT OF RANGE",
                                EXT_UI_WARN, EXT_UI_BG, 1U);
    }
}

/*==============================================================================
 * 对外接口
 *============================================================================*/

/*
 * 两级结构：
 *   视图 0（封面）  —— 固定显示"今天所在的月份"
 *   视图 1（翻月）  —— 左右倾翻月，扣屏退回封面
 */
static void CalendarDrawView(uint8_t index)
{
    ClockTime now;

    if(index == 0U)
    {
        /* 每次回封面都对齐到本月 */
        Clock_Get(&now);
        s_viewYear = now.year;
        s_viewMonth = now.month;
        s_lastDay = now.day;
        s_lastMonth = now.month;
    }

    DrawFull();
}

static const UiViewGroup kCalendarViews =
{
    2U,
    CalendarDrawView
};

bool PageCalendar_OnEvent(UiEvent event)
{
    ClockTime now;

    /* 只有在"翻月模式"里才处理左右；封面上交给框架翻应用 */
    if(Ui_ViewIndex() == 0U)
    {
        return false;
    }

    Clock_Get(&now);

    if(event == UI_EVENT_RIGHT)
    {
        if(s_viewMonth >= 12U)
        {
            s_viewMonth = 1U;
            if(s_viewYear < 2100U)
            {
                s_viewYear++;
            }
        }
        else
        {
            s_viewMonth++;
        }
        DrawFull();
        return true;
    }

    if(event == UI_EVENT_LEFT)
    {
        if(s_viewMonth <= 1U)
        {
            s_viewMonth = 12U;
            if(s_viewYear > 1900U)
            {
                s_viewYear--;
            }
        }
        else
        {
            s_viewMonth--;
        }
        DrawFull();
        return true;
    }

    (void)now;
    return false;
}

void PageCalendar_Enter(void)
{
    ExtGesture_Init();

    Ui_SetViewGroup(&kCalendarViews);
    CalendarDrawView(0U);
}

void PageCalendar_Update(void)
{
    ClockTime now;
    bool redraw = false;

    ExtGesture_Poll();
    Clock_Get(&now);

    /* 晃动：回到本月（只在翻月模式里有意义） */
    if(ExtGesture_Shake() && (Ui_ViewIndex() > 0U))
    {
        s_viewYear = now.year;
        s_viewMonth = now.month;
        redraw = true;
    }

    /* 跨天（或刚校时）时重画，让"今天"的高亮跟着走 */
    if((now.day != s_lastDay) || (now.month != s_lastMonth))
    {
        s_lastDay = now.day;
        s_lastMonth = now.month;
        if((s_viewYear == now.year) && (s_viewMonth == now.month))
        {
            redraw = true;
        }
    }

    if(redraw)
    {
        DrawFull();
    }
}
