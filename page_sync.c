/**
 * page_sync.c
 *
 * 校时（联网）应用。
 *
 * 三个画面共用一套版式：
 *
 *    ┌────────────────────────┐
 *    │                        │
 *    │       CONNECT?         │  ← 大字：状态（CONNECT? / connecting / connected）
 *    │                        │
 *    │  CONFIRM TO     ┌────┐ │  ← 左下：操作提示（两行）／校时时间
 *    │  START          │wifi│ │  ← 右下：白框灰底的扇形 wifi 图标
 *    │                 └────┘ │
 *    └────────────────────────┘
 *
 * 取数和写系统时钟都在 NetFetch_Run 里完成，这里只负责显示和触发。
 */

#include "page_sync.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>

#include "clock.h"
#include "delay.h"
#include "net_fetch.h"
#include "st7789.h"
#include "timer_tick.h"
#include "ui.h"

#define SYNC_SUBPAGES   2U

/* wifi 图标：扇形，无外框 */
#define WIFI_SIZE       64U
#define WIFI_X          162U
#define WIFI_Y          132U
#define WIFI_RADIUS_MAX 40U
#define WIFI_LINE       3U          /* 弧线粗细 */

static bool     s_lastOk = false;
static uint32_t s_lastTick = 0U;

/*
 * 同步成功之后把校时时间和"已同步"标志留下来。
 * 有了它，封面就不用再问 CONNECT?，而是直接显示上次的结果。
 */
static bool     s_synced = false;
static ClockTime s_syncTime;


/*-------------------------------- 文字 --------------------------------*/
static void DrawText(uint16_t x, uint16_t y, const char *text,
                     uint16_t color, uint8_t scale)
{
    (void)ST7789_DrawString(x, y, text, color, ST7789_BLACK, scale);
}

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

    DrawText(x, y, text, color, scale);
}

/*-------------------------------- wifi 图标 ----------------------------*/
/*
 * 白框灰底的扇形信号图标。
 *
 *   lit = 0      三格全暗（信号不足／还没连上）
 *   lit = 1..3   从内到外点亮前 lit 格
 *
 * 圆心在框内底部中间，三段同心弧往上张成扇形。
 */
static void DrawWifiArc(uint16_t cx, uint16_t cy, uint16_t radius,
                        uint16_t color)
{
    int16_t angle;

    for(angle = 40; angle <= 140; angle += 3)
    {
        float rad = (float)angle * 0.0174533f;
        int16_t px = (int16_t)cx + (int16_t)((float)radius *
                                             cosf(rad));
        int16_t py = (int16_t)cy - (int16_t)((float)radius *
                                             sinf(rad));

        ST7789_FillRect((uint16_t)(px - (WIFI_LINE / 2)),
                        (uint16_t)(py - (WIFI_LINE / 2)),
                        WIFI_LINE, WIFI_LINE, color);
    }
}

/*
 * 扇形外轮廓的白描边（只在没网时画）：
 * 外面一道圆弧 + 两条 40° 直边，把灰色扇形从黑底上勾出来。
 */
static void DrawFanOutline(uint16_t cx, uint16_t cy, uint16_t color)
{
    int16_t t;

    /* 外圆弧 */
    DrawWifiArc(cx, cy, WIFI_RADIUS_MAX, color);

    /* 两条斜边：从圆心沿 ±40° 拉到弧上 */
    for(t = 0; t < (int16_t)WIFI_RADIUS_MAX; t += 2)
    {
        float fx = (float)t * 0.7660f;      /* cos(40°) */
        float fy = (float)t * 0.6428f;      /* sin(40°) */

        ST7789_FillRect((uint16_t)((float)cx + fx - 1.0f),
                        (uint16_t)((float)cy - fy), 2U, 2U, color);
        ST7789_FillRect((uint16_t)((float)cx - fx - 1.0f),
                        (uint16_t)((float)cy - fy), 2U, 2U, color);
    }
}

static void DrawWifi(uint8_t lit)
{
    uint16_t cx = (uint16_t)(WIFI_X + (WIFI_SIZE / 2U));
    uint16_t cy = (uint16_t)(WIFI_Y + WIFI_SIZE - 4U);
    static const uint16_t kRadius[3] = { 12U, 24U, 36U };
    uint8_t i;

    /*
     * 灰底：把整个扇形填成实心灰。
     * 逐行填，每行的半宽取"圆弧边界"和"两条 40° 斜边"里小的那个。
     */
    for(i = 0U; i < (uint8_t)WIFI_RADIUS_MAX; i++)
    {
        float dy = (float)i;
        float half = sqrtf(((float)WIFI_RADIUS_MAX * (float)WIFI_RADIUS_MAX) -
                           (dy * dy));
        float edge = dy / 0.8391f;          /* tan(40°) */

        if(edge < half)
        {
            half = edge;
        }
        if(half < 1.0f)
        {
            break;
        }

        ST7789_FillRect((uint16_t)((float)cx - half),
                        (uint16_t)((float)cy - dy),
                        (uint16_t)(half * 2.0f), 1U, 0x4208U);
    }

    /*
     * 没网时给扇形勾一圈白边。
     * 灰扇形压在黑底上对比度太低，隔一层分光棱镜几乎看不见。
     */
    if(lit == 0U)
    {
        DrawFanOutline(cx, cy, ST7789_WHITE);
    }

    /* 三段弧，内圈算第 1 格 */
    for(i = 0U; i < 3U; i++)
    {
        DrawWifiArc(cx, cy, kRadius[i],
                    (i < lit) ? ST7789_WHITE : 0x2104U);
    }

    /* 圆心的小圆点 */
    ST7789_FillRect((uint16_t)(cx - 3U), (uint16_t)(cy - 3U), 6U, 6U,
                    (lit > 0U) ? ST7789_WHITE : 0x2104U);
}

/*-------------------------------- 画面 --------------------------------*/
/* 封面：没同步过就提示确认；同步过就直接显示结果页 */
/* ?????????????? */
static void DrawResultPage(uint8_t lit);
static void DrawCover(void)
{
    if(s_synced)
    {
        DrawResultPage(3U);
        return;
    }

    ST7789_FillScreen(ST7789_BLACK);

    DrawCentered(64U, "CONNECT?", ST7789_WHITE, 4U);

    /* 左下：两行操作提示 */
    DrawText(14U, 150U, "Confirm to", ST7789_CYAN, 2U);
    DrawText(14U, 178U, "start", ST7789_CYAN, 2U);

    /* 右下：三格全暗 = 信号不足 */
    DrawWifi(0U);
}

/* 联网中 */
static void DrawConnecting(void)
{
    ST7789_FillScreen(ST7789_BLACK);

    DrawCentered(64U, "CONNECTING", ST7789_WHITE, 4U);

    DrawText(14U, 150U, "Confirm to", ST7789_DARKGREY, 2U);
    DrawText(14U, 178U, "start", ST7789_DARKGREY, 2U);

    DrawWifi(0U);
}

/*
 * 校时结果页。
 *
 * 同步成功之后，这一页就是本应用的"首页"：
 * 下次进 SYNC 看到的不是 CONNECT?，而是上次的校时结果。
 * lit 用来做满格动画：0 -> 3。
 */
static void DrawResultPage(uint8_t lit)
{
    char text[24];

    ST7789_FillScreen(ST7789_BLACK);

    DrawCentered(64U, "CONNECTED", ST7789_GREEN, 4U);

    /* 左下：上次校时的时间（不跟系统时钟走，就是校时那一刻） */
    (void)snprintf(text, sizeof(text), "%02u:%02u:%02u",
                   (unsigned int)s_syncTime.hour,
                   (unsigned int)s_syncTime.minute,
                   (unsigned int)s_syncTime.second);
    DrawText(14U, 150U, text, ST7789_WHITE, 2U);

    (void)snprintf(text, sizeof(text), "%04u-%02u-%02u",
                   (unsigned int)s_syncTime.year,
                   (unsigned int)s_syncTime.month,
                   (unsigned int)s_syncTime.day);
    DrawText(14U, 178U, text, ST7789_GREY, 1U);

    DrawWifi(lit);
}

/* 联网成功：记下时间，然后满格动画 */
static void DrawConnected(void)
{
    uint8_t step;

    Clock_Get(&s_syncTime);
    s_synced = true;

    DrawResultPage(0U);

    /* 逐渐满格：0 -> 3，每 180 ms 亮一格 */
    for(step = 1U; step <= 3U; step++)
    {
        DrawWifi(step);
        Delay_Ms(180U);
    }
}

/* 失败 */
static void DrawFailed(void)
{
    ST7789_FillScreen(ST7789_BLACK);

    DrawCentered(64U, "FAILED", ST7789_RED, 4U);

    DrawText(14U, 150U, "Check ESP", ST7789_GREY, 2U);
    DrawText(14U, 178U, "and WiFi", ST7789_GREY, 2U);

    DrawWifi(0U);
}

/*-------------------------------- 心跳 --------------------------------*/
/* 背光很暗，画了也看不见，空实现只为满足 esp_at 的回调接口 */
static void SyncPump(void)
{
    (void)s_lastTick;
}

/*-------------------------------- 视图 --------------------------------*/
/* 前置声明：两组视图要引用它 */
static void SyncDrawView(uint8_t index);

/* 未同步：封面 + 联网页两屏 */
static const UiViewGroup kSyncViews =
{
    SYNC_SUBPAGES,
    SyncDrawView
};

/* 已同步：只剩一屏，后仰与扣屏都不再有动作 */
static const UiViewGroup kSyncViewsDone =
{
    1U,
    SyncDrawView
};

static void SyncDrawView(uint8_t index)
{
    if(index == 0U)
    {
        DrawCover();
        return;
    }

    DrawConnecting();

    /*
     * 联网期间不动背光。
     * 之前这里调 SetBacklight(0) 想省电，但实机上 connecting 期间屏幕一直亮着
     * ——说明这块屏的 BLK 没接到 PWM（常亮），那个调用本来就是空操作。
     * 既然如此就不要假装在省电，保持原样即可。
     */
    s_lastOk = NetFetch_Run(SyncPump);

    if(s_lastOk)
    {
        DrawConnected();

        /* 成功了就把二级界面撤掉，避免误触再联网 */
        Ui_SetViewGroup(&kSyncViewsDone);
    }
    else
    {
        DrawFailed();
    }
}

/*
 * 同步成功之后只保留一屏。
 * count = 1 意味着后仰（CONFIRM）什么也不做、
 * 扣屏（BACK）也没有上一级可退 —— 成功页就是终点，防止误触又触发一次联网。
 * 想重新联网只能左右翻走再翻回来（那时会重新进这个应用）。
 */
void PageSync_Enter(void)
{
    if(s_synced)
    {
        Ui_SetViewGroup(&kSyncViewsDone);
    }
    else
    {
        Ui_SetViewGroup(&kSyncViews);
    }

    SyncDrawView(0U);
}

void PageSync_Update(void)
{
    /* 画面都是静态的，取数结果在 draw 里已经画好 */
}
