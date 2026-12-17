/**
 * page_net.c
 *
 * 天气 + 校时应用。
 * 传输和取数在 net_fetch.c（内部用 LAB4 的 esp_at），这里只管显示。
 */

#include "page_net.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "config.h"
#include "net_fetch.h"
#include "st7789.h"
#include "ui.h"

/*
 * 二级的页数：今天 / 明天 / 后天。
 * 这里必须和数据天数一致（net_fetch 的 forecast_days=3），
 * 写成 2 就会永远翻不到"后天"那一页。
 */
#define NET_SUBPAGES    3U


/* 二级界面当前看的是第几天：0=今天 1=明天 2=后天 */
static uint8_t  s_day = 0U;

/*-------------------------------- 文字 --------------------------------*/
static void DrawCentered(uint16_t y, const char *text,
                         uint16_t color, uint8_t scale)
{
    uint16_t length = 0U;
    uint16_t width;
    uint16_t x;

    while((text[length] != '\0') && (length < 40U))
    {
        length++;
    }

    width = (uint16_t)(length * 6U * scale);
    x = (width >= ST7789_WIDTH) ? 0U
                                : (uint16_t)((ST7789_WIDTH - width) / 2U);

    (void)ST7789_DrawString(x, y, text, color, ST7789_BLACK, scale);
}

/*-------------------------------- 图标 --------------------------------*/
/*
 * 16x16 点阵图标，每个格子放大成 ICON_CELL x ICON_CELL 像素，整图 96x96。
 * 只用 FillRect 画，不占额外的显存/字库；改大小只要改 ICON_CELL。
 * bit15 = 最左边一格。
 */
#define ICON_CELL   8U

static const uint16_t kSunBody[16] =
{
    0x0000U, 0x0180U, 0x0180U, 0x2184U, 0x1188U, 0x0FF0U, 0x1FF8U, 0xDFFBU,
    0xDFFBU, 0x1FF8U, 0x0FF0U, 0x1188U, 0x2184U, 0x0180U, 0x0180U, 0x0000U
};

static const uint16_t kCloudBody[16] =
{
    0x0000U, 0x0700U, 0x1F9CU, 0x3FFCU, 0x7FFEU, 0xFFFFU, 0xFFFFU, 0xFFFFU,
    0x7FFEU, 0x3FFCU, 0x0FF0U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U
};

static const uint16_t kRainBody[16] =
{
    0x0000U, 0x0000U, 0x0700U, 0x1F9CU, 0x3FFCU, 0x7FFEU, 0xFFFFU, 0xFFFFU,
    0xFFFFU, 0x7FFEU, 0x3FFCU, 0x0FF0U, 0x0000U, 0x0000U, 0x0000U, 0x0000U
};

static const uint16_t kRainDrops[16] =
{
    0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U,
    0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x2220U, 0x2220U, 0x1110U, 0x0000U
};

static const uint16_t kSnowFlakes[16] =
{
    0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U,
    0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x318CU, 0x318CU, 0x0000U, 0x0000U
};

static const uint16_t kThunderBody[16] =
{
    0x0000U, 0x0700U, 0x1F9CU, 0x3FFCU, 0x7FFEU, 0xFFFFU, 0xFFFFU, 0xFFFFU,
    0x7FFEU, 0x3FFCU, 0x0FC0U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U
};

static const uint16_t kThunderBolt[16] =
{
    0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U, 0x0000U,
    0x0000U, 0x0000U, 0x0000U, 0x0180U, 0x0300U, 0x07E0U, 0x00C0U, 0x0180U
};

static const uint16_t kFogBody[16] =
{
    0x0000U, 0x0000U, 0x0000U, 0x3FFCU, 0x0000U, 0x0FFCU, 0x0000U, 0x3FFCU,
    0x0000U, 0x07F8U, 0x0000U, 0x3FF0U, 0x0000U, 0x0FF0U, 0x0000U, 0x0000U
};

/* 画一张 16x16 点阵；同一行里连续的点合成一个 FillRect，减少 SPI 次数。 */
static void DrawMask(const uint16_t *mask, uint16_t x, uint16_t y,
                     uint16_t color)
{
    uint8_t row;
    uint8_t col;

    for(row = 0U; row < 16U; row++)
    {
        uint16_t bits = mask[row];

        if(bits == 0U)
        {
            continue;
        }

        for(col = 0U; col < 16U; )
        {
            if((bits & (uint16_t)(0x8000U >> col)) != 0U)
            {
                uint8_t start = col;

                while((col < 16U) &&
                      ((bits & (uint16_t)(0x8000U >> col)) != 0U))
                {
                    col++;
                }

                ST7789_FillRect((uint16_t)(x + (start * ICON_CELL)),
                                (uint16_t)(y + (row * ICON_CELL)),
                                (uint16_t)((col - start) * ICON_CELL),
                                ICON_CELL, color);
            }
            else
            {
                col++;
            }
        }
    }
}

/* WMO 代码分成 0=晴 1=云 2=雨 3=雪 4=雷 5=雾 */
static uint8_t WeatherGroup(uint8_t code)
{
    if(code == 0U)  { return 0U; }
    if(code <= 3U)  { return 1U; }
    if(code <= 48U) { return 5U; }
    if(code <= 67U) { return 2U; }
    if(code <= 77U) { return 3U; }
    if(code <= 82U) { return 2U; }
    if(code <= 86U) { return 3U; }
    if(code >= 95U) { return 4U; }
    return 1U;
}

/*
 * 每种天气配一句话。
 * 用 scale 3 绘制（每个字符 18 px），所以最多 13 个字符 = 234 px，不会超出屏幕。
 */
static const char *WeatherTip(uint8_t code)
{
    switch(WeatherGroup(code))
    {
        case 0U:    return "Nice day";
        case 2U:    return "Take umbrella";
        case 3U:    return "Watch step";
        case 4U:    return "Stay indoors";
        case 5U:    return "Drive safely";
        default:    return "Stay comfy";
    }
}

static void DrawIcon(uint8_t code, uint16_t x, uint16_t y)
{
    switch(WeatherGroup(code))
    {
        case 0U:                        /* 晴 */
            DrawMask(kSunBody, x, y, ST7789_YELLOW);
            break;

        case 1U:                        /* 多云 */
            DrawMask(kCloudBody, x, y, ST7789_WHITE);
            break;

        case 2U:                        /* 雨 */
            DrawMask(kRainBody, x, y, ST7789_WHITE);
            DrawMask(kRainDrops, x, y, ST7789_CYAN);
            break;

        case 3U:                        /* 雪 */
            DrawMask(kRainBody, x, y, ST7789_WHITE);
            DrawMask(kSnowFlakes, x, y, ST7789_WHITE);
            break;

        case 4U:                        /* 雷 */
            DrawMask(kThunderBody, x, y, ST7789_WHITE);
            DrawMask(kThunderBolt, x, y, ST7789_YELLOW);
            break;

        default:                        /* 雾 */
            DrawMask(kFogBody, x, y, ST7789_GREY);
            break;
    }
}

/*-------------------------------- 三个画面 --------------------------------*/
static void DrawCover(void)
{
    const NetFetchResult *r = NetFetch_Get();
    char text[24];

    ST7789_FillScreen(ST7789_BLACK);

    if(!r->valid)
    {
        /*
         * 这个应用不联网，数据由 SYNC（校时）应用统一取。
         * 所以提示不是"检查 ESP"，而是引导用户先去 SYNC 跑一次。
         */
        DrawCentered(70U, "No data", ST7789_RED, 4U);
        DrawCentered(140U, "Run Sync first", ST7789_WHITE, 2U);
        return;
    }

    DrawIcon(r->code, 2U, 2U);         /* 128x128，占满左上角 */

    /*
     * 温度：大号，右对齐。
     * 位数会变（17 / -4 / -17），用固定 x 的话 "-17" 会撞到右边的单位。
     */
    (void)snprintf(text, sizeof(text), "%d", (int)r->tempC);
    {
        uint16_t width = (uint16_t)(strlen(text) * 6U * 6U);
        uint16_t x = (uint16_t)(212U - width);

        (void)ST7789_DrawString(x, 34U, text, ST7789_WHITE, ST7789_BLACK, 6U);
        (void)ST7789_DrawString(214U, 58U, "C", ST7789_GREY, ST7789_BLACK, 3U);
    }

    /* 湿度 */
    (void)snprintf(text, sizeof(text), "H %u%%", (unsigned int)r->humidity);
    (void)ST7789_DrawString(140U, 92U, text, ST7789_CYAN, ST7789_BLACK, 3U);

    ST7789_FillRect(16U, 132U, 208U, 2U, ST7789_DARKGREY);

    /* 祝语：大字，放在分隔线下面 */
    DrawCentered(148U, WeatherTip(r->code), ST7789_YELLOW, 3U);

    /* 日期：只到"月-日"，小字，贴近屏幕最下面 */
    (void)snprintf(text, sizeof(text), "%02u-%02u",
                   (unsigned int)r->month, (unsigned int)r->day);
    DrawCentered(212U, text, ST7789_GREY, 2U);
}

/* 日期往后推几天（只用于明天/后天，跨月跨年都处理） */
static void AddDays(uint16_t year, uint8_t month, uint8_t day, uint8_t add,
                    uint8_t *outMonth, uint8_t *outDay)
{
    static const uint8_t kMonthDays[12] =
    {
        31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U
    };
    uint16_t y = year;
    uint8_t m = month;
    uint8_t d = (uint8_t)(day + add);
    uint8_t dim;

    for(;;)
    {
        dim = kMonthDays[m - 1U];

        if((m == 2U) &&
           (((y % 4U) == 0U) && (((y % 100U) != 0U) || ((y % 400U) == 0U))))
        {
            dim = 29U;
        }

        if(d <= dim)
        {
            break;
        }

        d = (uint8_t)(d - dim);
        m++;

        if(m > 12U)
        {
            m = 1U;
            y++;
        }
    }

    *outMonth = m;
    *outDay = d;
}

/*-------------------------------- 视图 ----------------------------------*/
/*
 * 二级界面：第 0 天（今天）直接用一级界面的画法，保证和一级"一模一样"；
 * 第 1/2 天显示日预报（图标 + 最高温 + 最低温 + TOMORROW / DAY AFTER）。
 */
static void DrawDay(uint8_t index)
{
    const NetFetchResult *r = NetFetch_Get();
    char text[24];

    if(index == 0U)
    {
        DrawCover();
        return;
    }

    ST7789_FillScreen(ST7789_BLACK);

    if((!r->valid) || (index >= r->dayCount))
    {
        DrawCentered(96U, "No data", ST7789_RED, 3U);
        return;
    }

    DrawIcon(r->dayCode[index], 2U, 2U);

    /*
     * 最高温：加一个 MAX 小标签。
     * 封面这个位置是"H 86%"（湿度），不加标签的话大数字到底是什么看不出来。
     */
    (void)ST7789_DrawString(140U, 18U, "MAX", ST7789_DARKGREY,
                            ST7789_BLACK, 1U);

    (void)snprintf(text, sizeof(text), "%d", (int)r->dayMax[index]);
    {
        uint16_t width = (uint16_t)(strlen(text) * 6U * 6U);
        uint16_t x = (uint16_t)(212U - width);

        (void)ST7789_DrawString(x, 34U, text, ST7789_WHITE, ST7789_BLACK, 6U);
        (void)ST7789_DrawString(214U, 58U, "C", ST7789_GREY, ST7789_BLACK, 3U);
    }

    ST7789_FillRect(16U, 132U, 208U, 2U, ST7789_DARKGREY);

    /* 祝语：和封面同一种排版 */
    DrawCentered(148U, WeatherTip(r->dayCode[index]), ST7789_YELLOW, 3U);

    /* 具体日期（不再写 TOMORROW / DAY AFTER），小字放最下面 */
    {
        uint8_t month = r->month;
        uint8_t day = r->day;

        AddDays(r->year, r->month, r->day, index, &month, &day);

        (void)snprintf(text, sizeof(text), "%02u-%02u",
                       (unsigned int)month, (unsigned int)day);
        DrawCentered(212U, text, ST7789_GREY, 2U);
    }
}

/*------------------------------------------------------------------------------
 * 视图与事件
 *
 * 这个应用只管显示。联网取数统一由 SYNC（校时）应用负责，
 * 数据存在 net_fetch.c 的静态结果里，两个应用读的是同一份。
 *---------------------------------------------------------------------------*/
static void NetDrawView(uint8_t index)
{
    if(index == 0U)
    {
        DrawCover();
        return;
    }

    DrawDay(s_day);
}

static const UiViewGroup kNetViews =
{
    NET_SUBPAGES,
    NetDrawView
};

void PageNet_Enter(void)
{
    Ui_SetViewGroup(&kNetViews);
    s_day = 0U;

    NetDrawView(0U);
}

void PageNet_Update(void)
{
    /* 没有联网、没有轮询：画面只由事件驱动 */
}

bool PageNet_OnEvent(UiEvent event)
{
    if(Ui_ViewIndex() == 0U)
    {
        return false;           /* 一级：后仰进入、左右翻应用都交给框架 */
    }

    switch(event)
    {
        case UI_EVENT_RIGHT:
            s_day = (uint8_t)((s_day + 1U) % (uint8_t)NET_SUBPAGES);
            Ui_RedrawView();
            return true;

        case UI_EVENT_LEFT:
            s_day = (uint8_t)((s_day + (uint8_t)(NET_SUBPAGES - 1U)) %
                              (uint8_t)NET_SUBPAGES);
            Ui_RedrawView();
            return true;

        case UI_EVENT_CONFIRM:
        case UI_EVENT_UP:
        case UI_EVENT_DOWN:
            return true;        /* 二级里吞掉，避免触发别的动作 */

        default:
            return false;       /* BACK 交给框架：退回一级 */
    }
}
