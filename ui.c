/**
 * ui.c
 *
 * 三个页面：
 *   0. 时钟   —— 七段数码管风格的大时间 + 日期 + 秒进度条
 *   1. 传感器 —— MPU6050 六轴原始值 / 手势事件
 *   2. 关于   —— 工程信息、引脚表、版本
 *
 * 刷新策略：每个页面自己记录"上次画成什么样"，只重画变化的部分。
 * 240x240 全屏刷一次要 115200 字节，能局部刷就局部刷。
 */

#include "ui.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "clock.h"
#include "debug_uart.h"
#include "delay.h"
#include "imu.h"
#include "driverlib/sysctl.h"
#include "st7789.h"
#include "timer_tick.h"

/* 扩展功能包 */
#include "page_net.h"
#include "page_sync.h"
#include "page_calendar.h"
#include "page_2048.h"
#include "aquarium.h"


/*==============================================================================
 * 页面描述
 *============================================================================*/
typedef struct
{
    const char *name;
    void (*enter)(void);
    void (*update)(void);
    /*
     * 事件消费钩子：返回 true 表示本页已经处理了这个事件，
     * 框架不再执行默认动作（默认：左右翻页、确认切背光）。
     * 游戏页可以把上下左右全部吃掉，避免误翻页。
     */
    bool (*onEvent)(UiEvent event);
} UiPage;

static uint8_t s_pageIndex = 0U;

/* true = 正在显示首页（时钟）；false = 在应用环里 */
static bool s_atHome = true;

/* 当前应用注册的多视图组（NULL 表示该应用只有一屏） */
static const UiViewGroup *s_viewGroup = NULL;
static uint8_t s_viewIndex = 0U;

static void PageClock_Enter(void);
static void PageClock_Update(void);
static void PageAbout_Enter(void);
static void PageAbout_Update(void);
static bool PageAbout_OnEvent(UiEvent event);

/*
 * 页面表 —— 顺序就是翻页顺序，最后一个会绕回第一个。
 *
 * 约定：**ABOUT 永远是最后一页**。
 * 加新功能时，新页面插在 ABOUT 之前，不要追加到最后一行。
 */
static const UiPage s_pages[] =
{
    { "SYNC",    PageSync_Enter,     PageSync_Update,     NULL },
    { "WEATHER",  PageNet_Enter,      PageNet_Update,      PageNet_OnEvent },
    { "CALENDAR", PageCalendar_Enter, PageCalendar_Update, PageCalendar_OnEvent },
    { "2048",     Page2048_Enter,     Page2048_Update,     Page2048_OnEvent },
    { "AQUARIUM", Aq_Enter,          Aq_Update,           Aq_OnEvent },
    { "ABOUT",    PageAbout_Enter,    PageAbout_Update,    PageAbout_OnEvent }
};

#define PAGE_COUNT  ((uint8_t)(sizeof(s_pages) / sizeof(s_pages[0])))

/*==============================================================================
 * 小工具
 *============================================================================*/
static uint32_t TextWidth(const char *text, uint8_t scale)
{
    uint32_t length = 0U;

    while(text[length] != '\0')
    {
        length++;
    }
    return length * 6U * scale;
}

static void DrawTextCentered(uint16_t y, const char *text,
                             uint16_t color, uint16_t background,
                             uint8_t scale)
{
    uint32_t width = TextWidth(text, scale);
    uint16_t x;

    if(width >= ST7789_WIDTH)
    {
        x = 0U;
    }
    else
    {
        x = (uint16_t)((ST7789_WIDTH - width) / 2U);
    }

    (void)ST7789_DrawString(x, y, text, color, background, scale);
}

/* 底部的三个页码圆点 */
static void DrawPageDots(void)
{
    uint8_t index;
    uint16_t centerX;

    for(index = 0U; index < PAGE_COUNT; index++)
    {
        uint16_t color = (index == s_pageIndex) ? ST7789_WHITE : ST7789_DARKGREY;

        centerX = (uint16_t)(ST7789_WIDTH / 2U - 16U + (index * 16U));
        ST7789_FillRect((uint16_t)(centerX - 2U), 230U, 5U, 5U, color);
    }
}

/*
 * 七段数码管的一位数字
 *   value 的位定义：bit0=A(上) bit1=B(右上) bit2=C(右下) bit3=D(下)
 *                  bit4=E(左下) bit5=F(左上) bit6=G(中)
 */
static const uint8_t kDigitSegments[10] =
{
    0x3FU,  /* 0 */
    0x06U,  /* 1 */
    0x5BU,  /* 2 */
    0x4FU,  /* 3 */
    0x66U,  /* 4 */
    0x6DU,  /* 5 */
    0x7DU,  /* 6 */
    0x07U,  /* 7 */
    0x7FU,  /* 8 */
    0x6FU   /* 9 */
};

/*
 * 七段数字。
 * SEG_GAP：段与段之间留 2 px 缝，否则笔画一粗就糊成一个方块。
 * 横段长度 = width - 2*(thickness+gap)，标准七段约占宽度 60%~70%。
 */
#define SEG_GAP     2U

static void DrawSegDigit(uint16_t x, uint16_t y,
                         uint16_t width, uint16_t height, uint16_t thickness,
                         uint8_t digit, uint16_t onColor, uint16_t offColor)
{
    uint32_t segments;
    uint16_t verticalLength;
    uint16_t halfHeight = (uint16_t)(height / 2U);
    uint16_t inset = (uint16_t)(thickness + SEG_GAP);
    uint16_t horizontalLength = (uint16_t)(width - (2U * inset));
    uint16_t barLength;

    if(digit > 9U)
    {
        digit = 0U;
    }
    segments = kDigitSegments[digit];

    verticalLength = (uint16_t)((height - (3U * thickness)) / 2U);
    barLength = (verticalLength > SEG_GAP) ? (uint16_t)(verticalLength - SEG_GAP)
                                          : verticalLength;

    /* 先铺底色，把上一次点亮的段擦掉 */
    ST7789_FillRect(x, y, width, height, offColor);

    if((segments & 0x01U) != 0U)                    /* A 上横 */
    {
        ST7789_FillRect((uint16_t)(x + inset), y,
                        horizontalLength, thickness, onColor);
    }
    if((segments & 0x02U) != 0U)                    /* B 右上竖 */
    {
        ST7789_FillRect((uint16_t)(x + width - thickness),
                        (uint16_t)(y + inset),
                        thickness, barLength, onColor);
    }
    if((segments & 0x04U) != 0U)                    /* C 右下竖 */
    {
        ST7789_FillRect((uint16_t)(x + width - thickness),
                        (uint16_t)(y + halfHeight + (thickness / 2U) + SEG_GAP),
                        thickness, barLength, onColor);
    }
    if((segments & 0x08U) != 0U)                    /* D 下横 */
    {
        ST7789_FillRect((uint16_t)(x + inset),
                        (uint16_t)(y + height - thickness),
                        horizontalLength, thickness, onColor);
    }
    if((segments & 0x10U) != 0U)                    /* E 左下竖 */
    {
        ST7789_FillRect(x,
                        (uint16_t)(y + halfHeight + (thickness / 2U) + SEG_GAP),
                        thickness, barLength, onColor);
    }
    if((segments & 0x20U) != 0U)                    /* F 左上竖 */
    {
        ST7789_FillRect(x, (uint16_t)(y + inset),
                        thickness, barLength, onColor);
    }
    if((segments & 0x40U) != 0U)                    /* G 中横 */
    {
        ST7789_FillRect((uint16_t)(x + inset),
                        (uint16_t)(y + halfHeight - (thickness / 2U)),
                        horizontalLength, thickness, onColor);
    }
}

/*==============================================================================
 * 页 0：时钟
 *============================================================================*/
#define CLOCK_DIGIT_W       46U
#define CLOCK_DIGIT_H       78U
#define CLOCK_DIGIT_T       9U
#define CLOCK_TIME_Y        44U
#define CLOCK_D1_X          13U
#define CLOCK_D2_X          63U
#define CLOCK_D3_X          131U
#define CLOCK_D4_X          181U
#define CLOCK_COLON_X       113U

static uint8_t s_shownHour = 0xFFU;
static uint8_t s_shownMinute = 0xFFU;
static uint8_t s_shownSecond = 0xFFU;
static uint8_t s_shownDay = 0xFFU;

static void DrawColon(bool visible)
{
    uint16_t color = visible ? ST7789_WHITE : ST7789_BLACK;

    ST7789_FillRect(CLOCK_COLON_X, 66U, 8U, 8U, color);
    ST7789_FillRect(CLOCK_COLON_X, 96U, 8U, 8U, color);
}

static void DrawTwoDigits(uint16_t x, uint8_t value)
{
    DrawSegDigit(x, CLOCK_TIME_Y, CLOCK_DIGIT_W, CLOCK_DIGIT_H, CLOCK_DIGIT_T,
                 (uint8_t)((value / 10U) % 10U),
                 ST7789_WHITE, ST7789_BLACK);
    DrawSegDigit((uint16_t)(x + CLOCK_DIGIT_W + 4U),
                 CLOCK_TIME_Y, CLOCK_DIGIT_W, CLOCK_DIGIT_H, CLOCK_DIGIT_T,
                 (uint8_t)(value % 10U),
                 ST7789_WHITE, ST7789_BLACK);
}

static void PageClock_Enter(void)
{
    ClockTime now;
    char text[24];

    ST7789_FillScreen(ST7789_BLACK);

    DrawTextCentered(14U, "HOLO CUBIC", ST7789_DARKGREY, ST7789_BLACK, 1U);

    Clock_Get(&now);

    DrawTwoDigits(CLOCK_D1_X, now.hour);
    DrawTwoDigits(CLOCK_D3_X, now.minute);
    DrawColon(true);

    (void)snprintf(text, sizeof(text), "%04u-%02u-%02u",
                   (unsigned int)now.year,
                   (unsigned int)now.month,
                   (unsigned int)now.day);
    DrawTextCentered(142U, text, ST7789_GREY, ST7789_BLACK, 2U);

    DrawTextCentered(166U, Clock_WeekdayName(now.weekday),
                     ST7789_CYAN, ST7789_BLACK, 2U);

    /* 秒进度条 */
    ST7789_FillRect(16U, 196U, 208U, 6U, ST7789_DARKGREY);

    /* 首页不画页码点：时钟不是应用环里的一页 */

    s_shownHour = now.hour;
    s_shownMinute = now.minute;
    s_shownSecond = now.second;
    s_shownDay = now.day;
}

static void PageClock_Update(void)
{
    static uint32_t lastTick = 0U;
    ClockTime now;
    uint16_t barWidth;

    if(!TimerTick_Elapsed(lastTick, 100U))
    {
        return;
    }
    lastTick = TimerTick_Millis();

    Clock_Get(&now);

    /* 整分才重画四位数字，减少刷屏量 */
    if(now.minute != s_shownMinute)
    {
        if(now.hour != s_shownHour)
        {
            DrawTwoDigits(CLOCK_D1_X, now.hour);
            s_shownHour = now.hour;
        }
        DrawTwoDigits(CLOCK_D3_X, now.minute);
        s_shownMinute = now.minute;
    }

    /* 跨天时刷新日期和星期 */
    if(now.day != s_shownDay)
    {
        char text[24];

        (void)snprintf(text, sizeof(text), "%04u-%02u-%02u",
                       (unsigned int)now.year,
                       (unsigned int)now.month,
                       (unsigned int)now.day);
        DrawTextCentered(142U, text, ST7789_GREY, ST7789_BLACK, 2U);
        DrawTextCentered(166U, Clock_WeekdayName(now.weekday),
                         ST7789_CYAN, ST7789_BLACK, 2U);
        s_shownDay = now.day;
    }

    /* 秒进度条：每秒只改一小段，代价很低 */
    if(now.second != s_shownSecond)
    {
        barWidth = (uint16_t)(((uint32_t)now.second * 208U) / 60U);
        ST7789_FillRect(16U, 196U, barWidth, 6U, ST7789_GREEN);
        if(barWidth < 208U)
        {
            ST7789_FillRect((uint16_t)(16U + barWidth), 196U,
                            (uint16_t)(208U - barWidth), 6U, ST7789_DARKGREY);
        }
        s_shownSecond = now.second;

        /* 冒号每秒闪一次 */
        DrawColon(((now.second & 1U) == 0U));
    }
}

/*==============================================================================
 * 页 2：关于（三个子页，左右倾斜切换）
 *   0 工程信息   1 引脚表   2 传感器实时值
 * 在第一个子页继续左倾 / 最后一个子页继续右倾，就交给框架翻到相邻应用。
 *============================================================================*/
#define ABOUT_SUBPAGES      3U
#define ABOUT_SUB_PROJECT   1U
#define ABOUT_SUB_SENSOR    2U

/* 右下角的子页指示 "n/m" */
static void DrawSubpageIndex(void)
{
    char text[8];

    (void)snprintf(text, sizeof(text), "%u/%u",
                   (unsigned int)(Ui_ViewIndex() + 1U),
                   (unsigned int)ABOUT_SUBPAGES);
    (void)ST7789_DrawString(210U, 222U, text, ST7789_DARKGREY, ST7789_BLACK, 1U);
}

static void DrawAboutInfo(void)
{
    /* 大字号，只留三行；技术参数不在这里堆小字 */
    DrawTextCentered(36U, "HOLO", ST7789_WHITE, ST7789_BLACK, 5U);
    DrawTextCentered(92U, "CUBIC", ST7789_CYAN, ST7789_BLACK, 5U);

    DrawTextCentered(170U, "V1.0", ST7789_GREEN, ST7789_BLACK, 3U);
}

/* 视图 1：项目信息（课程 / 结题日期 / 作者） */
static void DrawAboutProject(void)
{
    DrawTextCentered(18U, "EMBEDDED", ST7789_WHITE, ST7789_BLACK, 3U);
    DrawTextCentered(46U, "SYSTEMS", ST7789_CYAN, ST7789_BLACK, 3U);

    ST7789_FillRect(40U, 82U, 160U, 1U, ST7789_DARKGREY);

    /* 结题时间 */
    DrawTextCentered(94U, "2026-12-12", ST7789_GREEN, ST7789_BLACK, 3U);

    ST7789_FillRect(40U, 128U, 160U, 1U, ST7789_DARKGREY);

    /* 作者 */
    DrawTextCentered(142U, "XIAO WEIXIANG", ST7789_WHITE, ST7789_BLACK, 2U);
    DrawTextCentered(172U, "LIU HAOXUAN", ST7789_GREY, ST7789_BLACK, 2U);
}

static void DrawAboutSensor(void)
{
    ImuRaw raw;
    char text[20];

    DrawTextCentered(16U, "SENSOR", ST7789_WHITE, ST7789_BLACK, 2U);
    DrawTextCentered(42U, IMU_IsPresent() ? "MPU6050 OK" : "MPU6050 --",
                     IMU_IsPresent() ? ST7789_GREEN : ST7789_RED,
                     ST7789_BLACK, 2U);

    IMU_Read(&raw);

    (void)snprintf(text, sizeof(text), "AX %6d", (int)raw.ax);
    (void)ST7789_DrawString(28U, 88U, text, ST7789_WHITE, ST7789_BLACK, 3U);

    (void)snprintf(text, sizeof(text), "AY %6d", (int)raw.ay);
    (void)ST7789_DrawString(28U, 124U, text, ST7789_WHITE, ST7789_BLACK, 3U);

    (void)snprintf(text, sizeof(text), "AZ %6d", (int)raw.az);
    (void)ST7789_DrawString(28U, 160U, text, ST7789_WHITE, ST7789_BLACK, 3U);

    (void)snprintf(text, sizeof(text), "EVT %s", IMU_EventName(IMU_LastEvent()));
    DrawTextCentered(204U, text, ST7789_YELLOW, ST7789_BLACK, 1U);
}

/* 视图 0：工程信息；视图 1：项目信息；视图 2：传感器实时值 */
static void AboutDrawView(uint8_t index)
{
    ST7789_FillScreen(ST7789_BLACK);

    if(index == 0U)
    {
        DrawAboutInfo();
    }
    else if(index == ABOUT_SUB_PROJECT)
    {
        DrawAboutProject();
    }
    else
    {
        DrawAboutSensor();
    }

    DrawPageDots();
    DrawSubpageIndex();
}

static const UiViewGroup kAboutViews =
{
    ABOUT_SUBPAGES,
    AboutDrawView
};

static void PageAbout_Enter(void)
{
    Ui_SetViewGroup(&kAboutViews);
    AboutDrawView(0U);
}

static void PageAbout_Update(void)
{
    static uint32_t lastTick = 0U;
    ImuRaw raw;
    char text[20];

    if(Ui_ViewIndex() != ABOUT_SUB_SENSOR)
    {
        return;         /* 只有传感器视图需要刷新 */
    }

    if(!TimerTick_Elapsed(lastTick, 100U))
    {
        return;
    }
    lastTick = TimerTick_Millis();

    IMU_Read(&raw);

    (void)snprintf(text, sizeof(text), "AX %6d", (int)raw.ax);
    (void)ST7789_DrawString(28U, 88U, text, ST7789_WHITE, ST7789_BLACK, 3U);

    (void)snprintf(text, sizeof(text), "AY %6d", (int)raw.ay);
    (void)ST7789_DrawString(28U, 124U, text, ST7789_WHITE, ST7789_BLACK, 3U);

    (void)snprintf(text, sizeof(text), "AZ %6d", (int)raw.az);
    (void)ST7789_DrawString(28U, 160U, text, ST7789_WHITE, ST7789_BLACK, 3U);

    (void)snprintf(text, sizeof(text), "EVT %s", IMU_EventName(IMU_LastEvent()));
    DrawTextCentered(204U, text, ST7789_YELLOW, ST7789_BLACK, 1U);
}

/*
 * 关于页的多屏切换。
 *
 * 这里原来注册的是 NULL，框架在二级界面里会把左右倾直接吞掉
 * （那是留给应用自己翻视图用的），结果只能停在第一个子页，
 * 后面的传感器页永远看不到。现在补上翻页逻辑。
 */
static bool PageAbout_OnEvent(UiEvent event)
{
    uint8_t view = Ui_ViewIndex();

    if(view == 0U)
    {
        return false;       /* 封面：后仰进入、左右翻应用都交给框架 */
    }

    if(event == UI_EVENT_RIGHT)
    {
        if((uint8_t)(view + 1U) < ABOUT_SUBPAGES)
        {
            Ui_SetViewIndex((uint8_t)(view + 1U));
            Ui_RedrawView();
        }
        return true;
    }

    if(event == UI_EVENT_LEFT)
    {
        if(view > 0U)
        {
            Ui_SetViewIndex((uint8_t)(view - 1U));
            Ui_RedrawView();
        }
        return true;
    }

    if((event == UI_EVENT_CONFIRM) || (event == UI_EVENT_UP) ||
       (event == UI_EVENT_DOWN))
    {
        return true;        /* 二级里吞掉，避免触发别的动作 */
    }

    return false;           /* BACK 交给框架 */
}

/*==============================================================================
 * 对外接口
 *============================================================================*/
/*==============================================================================
 * 转场与入口
 *============================================================================*/
#define UI_BRIGHTNESS   60U
#define UI_FADE_STEP    10U
#define UI_FADE_DELAY   6U

/* 1 = 开机做一次整屏刷屏测速并打印；交付前可以改成 0 */
#define UI_BENCH        0

static void Ui_FadeIn(void)
{
    uint8_t level;

    for(level = 0U; level < UI_BRIGHTNESS; level = (uint8_t)(level + UI_FADE_STEP))
    {
        ST7789_SetBacklight(level);
        Delay_Ms(UI_FADE_DELAY);
    }
    ST7789_SetBacklight(UI_BRIGHTNESS);
}

/* 带淡入淡出地进入当前页 */
/*
 * 注意：切页时不再淡出/淡入。
 * 整屏重画现在要 140 ms 左右，淡出之后这 140 ms 是纯黑，
 * 眼睛看到的就是"闪一下"。保留背光直接画，只会看到自上而下的擦除，
 * 观感比黑闪好得多。
 */
static void Ui_EnterPage(void)
{
    s_viewGroup = NULL;         /* 换页时清掉上一页注册的视图组 */
    s_viewIndex = 0U;

    s_pages[s_pageIndex].enter();
}

/* 带淡入淡出地切到第 index 页 */
static void Ui_GotoPage(uint8_t index)
{
    s_pageIndex = (uint8_t)(index % PAGE_COUNT);
    Ui_EnterPage();
}

/* 回到首页（时钟）。同样不做淡出淡入，直接画。 */
void Ui_ShowHome(void)
{
    s_atHome = true;
    s_viewGroup = NULL;
    s_viewIndex = 0U;

    PageClock_Enter();

    ST7789_SetBacklight(UI_BRIGHTNESS);
}

void Ui_Init(uint32_t systemClockHz)
{
    ST7789_Init(systemClockHz);

    /*
     * 刷屏带宽自测（放在显示初始化之后，安全）。
     * 连续整屏填充 5 次取平均，串口打印。
     * 交付前可以把 UI_BENCH 改成 0 关掉。
     */
#if UI_BENCH
    {
        uint32_t startMillis;
        uint32_t totalMillis;
        uint32_t bandMillis;
        uint8_t index;

        startMillis = TimerTick_Millis();
        for(index = 0U; index < 5U; index++)
        {
            ST7789_FillScreen(ST7789_BLACK);
        }
        totalMillis = TimerTick_Millis() - startMillis;
        if(totalMillis == 0U)
        {
            totalMillis = 1U;
        }

        /* 一条 240x16 的色带 = 3840 像素，用来看小传输的开销 */
        startMillis = TimerTick_Millis();
        for(index = 0U; index < 10U; index++)
        {
            ST7789_FillRect(0U, 0U, ST7789_WIDTH, 16U, ST7789_BLACK);
        }
        bandMillis = TimerTick_Millis() - startMillis;

        Debug_Printf("[BENCH] sysclk=%u/%u frame=%u ms band=%u ms\r\n",
                     (unsigned int)systemClockHz,
                     (unsigned int)SysCtlClockGet(),
                     (unsigned int)(totalMillis / 5U),
                     (unsigned int)bandMillis);
    }
#endif

    /*
     * 开机显示首页（时钟）。时钟不是"应用"，它是这个设备的主体；
     * 向右倾进入应用环，应用里扣屏回到这里。
     */
    s_pageIndex = 0U;
    s_atHome = true;

    /* 先画好时钟，再一次性点亮：开机只有一次"亮起来"，没有黑屏等待 */
    ST7789_SetBacklight(0U);
    PageClock_Enter();
    Ui_FadeIn();
}

void Ui_Dispatch(UiEvent event)
{
    const UiPage *page = &s_pages[s_pageIndex];

    /*================ 首页（时钟）================*/
    if(s_atHome)
    {
        if((event == UI_EVENT_RIGHT) || (event == UI_EVENT_LEFT))
        {
            /* 首页进入应用环：右倾进第一个，左倾进最后一个 */
            s_atHome = false;
            s_pageIndex = (event == UI_EVENT_RIGHT) ? 0U
                                                    : (uint8_t)(PAGE_COUNT - 1U);
            Ui_EnterPage();
        }
        return;     /* 首页上忽略确认、返回、上下 */
    }

    /*
     * 先给页面机会消费。
     * 2048 会把左右上下全部吃掉（那是游戏操作），所以玩 2048 时倾斜不翻页。
     */
    if((page->onEvent != NULL) && page->onEvent(event))
    {
        return;
    }

    /*
     * 两级结构：
     *   封面层（view 0）：左右翻应用，后仰进入本应用的二级界面
     *   二级层（view 1+）：扣屏退回封面，左右留给应用自己
     */
    if(event == UI_EVENT_CONFIRM)
    {
        if((s_viewGroup != NULL) && (s_viewGroup->count > 1U) &&
           (s_viewIndex == 0U))
        {
            s_viewIndex = 1U;
            Ui_RedrawView();
        }
        return;
    }

    /* 长按 SW2 与扣屏同义：二级退回封面，封面不动作 */
    if(event == UI_EVENT_BACK)
    {
        if((s_viewGroup != NULL) && (s_viewIndex > 0U))
        {
            s_viewIndex = 0U;       /* 二级 → 封面 */
            Ui_RedrawView();
        }

        return;
    }

    if((event == UI_EVENT_LEFT) || (event == UI_EVENT_RIGHT))
    {
        if((s_viewGroup != NULL) && (s_viewIndex > 0U))
        {
            /* 已经在二级界面里：左右属于应用，绝不翻页 */
            return;
        }

        if(event == UI_EVENT_RIGHT)
        {
            if((uint8_t)(s_pageIndex + 1U) >= PAGE_COUNT)
            {
                Ui_ShowHome();      /* 最后一个应用再右倾：回首页 */
                return;
            }
            Ui_GotoPage((uint8_t)(s_pageIndex + 1U));
        }
        else
        {
            if(s_pageIndex == 0U)
            {
                Ui_ShowHome();      /* 第一个应用再左倾：回首页 */
                return;
            }
            Ui_GotoPage((uint8_t)(s_pageIndex - 1U));
        }
        return;
    }

    /* UP / DOWN 默认丢弃 */
}

void Ui_Update(void)
{
    if(s_atHome)
    {
        PageClock_Update();         /* 首页就是时钟，单独驱动 */
        return;
    }

    s_pages[s_pageIndex].update();
}

bool Ui_IsInApp(void)
{
    return !s_atHome;
}

/*==============================================================================
 * 多视图支持
 *============================================================================*/
void Ui_SetViewGroup(const UiViewGroup *group)
{
    s_viewGroup = group;
    s_viewIndex = 0U;
}

uint8_t Ui_ViewIndex(void)
{
    return s_viewIndex;
}

void Ui_SetViewIndex(uint8_t index)
{
    if((s_viewGroup == NULL) || (index >= s_viewGroup->count))
    {
        return;
    }
    s_viewIndex = index;
}

void Ui_RedrawView(void)
{
    if((s_viewGroup == NULL) || (s_viewGroup->draw == NULL))
    {
        return;
    }

    /* 同切页：不淡出，直接画。避免"暗下去 -> 黑 140ms -> 亮起来"的闪 */
    s_viewGroup->draw(s_viewIndex);
}

uint8_t Ui_PageIndex(void)
{
    return s_pageIndex;
}
