/**
 * aquarium.c
 *
 * 赛博鱼缸（最小版）。
 *
 * 设计要点（为什么不能照抄 S3 那版）：
 *   S3 用 LVGL 在 SRAM 里开一块 240x240 8bpp 画布（57.6KB）再整块刷出去；
 *   本板只有 32KB SRAM、20MHz SPI，所以改成：
 *     背景 240x240 4bpp 存 Flash（28.8KB），每帧逐行把背景展开到一行缓冲，
 *     再把 3 条鱼的像素精灵按行叠加进去，一行一行推给屏。
 *   一帧 = 240 行 x 240 像素，SPI 传输约 46ms，目标 15~20fps。
 *
 * 鱼：32x16 点阵（躯干 / 鳍 / 眼白 / 瞳孔），2 倍放大成 64x32 画到屏上。
 *     鱼身按列做垂直位移，相位从头传到尾，形成游动时的扭动。
 */

#include "aquarium.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "imu.h"
#include "st7789.h"
#include "timer_tick.h"
#include "ui.h"

#define AQ_W            240U
#define AQ_H            240U
#define AQ_FISH         3U
#define AQ_BUBBLES      8U

#define SPRITE_W        32U
#define SPRITE_H        16U
#define FISH_SCALE      2U
#define FISH_W          (SPRITE_W * FISH_SCALE)     /* 64 */
#define FISH_H          (SPRITE_H * FISH_SCALE)     /* 32 */
#define MAX_BEND        8

#define AQ_FRAME_MS     33U

extern const uint8_t  kAqBg[28800];
extern const uint16_t kAqPalette[16];

/*==============================================================================
 * 鱼的像素画（头朝右）
 *   '#' 躯干   '+' 鳍/尾巴   'o' 眼白   '@' 瞳孔   '.' 透明
 *============================================================================*/
static const char * const kFishArt[SPRITE_H] =
{
    "..................+.............",
    "..+..............+++............",
    "..++............+++++...........",
    "..+++..........+++#####.........",
    "..++++........+###########......",
    "..++++++.....##########+####....",
    "..+++++++...###########+#o@##...",
    "..++++++++..###########+#oo##...",
    "..+++++++++############+######..",
    "..++++++++..###########+#####...",
    "..+++++++...###########+#####...",
    "..++++++.....###############....",
    "..++++........+###########......",
    "..+++...........++#####.........",
    "..++............+++.............",
    "..+..............+.............."
};

/* 红 / 橙 / 黄：和深蓝背景拉开对比 */
static const uint16_t kBodyColor[AQ_FISH] = { 0xF9C6U, 0xFD05U, 0xFF07U };
static const uint16_t kFinColor[AQ_FISH]  = { 0x98A2U, 0xB2C0U, 0xB440U };

#define COLOR_EYE       0xFFFFU
#define COLOR_PUPIL     0x0841U

/*==============================================================================
 * 状态
 *============================================================================*/
typedef struct
{
    float    x;
    float    y;
    float    vx;
    float    vy;
    float    phase;
    float    amp;
    float    targetX;
    float    targetY;
    uint32_t nextTurn;
    int8_t   facing;
} AqFish;

typedef struct
{
    float x;
    float y;
    float speed;
    float phase;
} AqBubble;

static AqFish   s_fish[AQ_FISH];
static AqBubble s_bubbles[AQ_BUBBLES];

/* 0=透明 1=躯干 2=鳍 3=眼白 4=瞳孔 */
static uint8_t  s_mask[AQ_FISH][SPRITE_W][SPRITE_H];

/* 每列一个垂直位移，做出轻微的鱼身摆动 */
static int8_t   s_bend[AQ_FISH][FISH_W];

static uint16_t s_line[AQ_W];

static uint32_t s_rng = 0x1234ABCDU;
static uint32_t s_lastStep = 0U;

static float AqRandom(void)
{
    s_rng = (s_rng * 1103515245U) + 12345U;
    return (float)((s_rng >> 8) & 0xFFFFU) / 65535.0f;
}

/*==============================================================================
 * 模型
 *============================================================================*/
static void AqReset(void)
{
    uint8_t i;

    for(i = 0U; i < AQ_FISH; i++)
    {
        s_fish[i].x = 60.0f + ((float)i * 56.0f);
        s_fish[i].y = 74.0f + ((float)i * 34.0f);
        s_fish[i].vx = 12.0f;
        s_fish[i].vy = 0.0f;
        s_fish[i].phase = AqRandom() * 6.2831853f;
        s_fish[i].amp = 4.0f;
        s_fish[i].targetX = 40.0f + (AqRandom() * 160.0f);
        s_fish[i].targetY = 50.0f + (AqRandom() * 130.0f);
        s_fish[i].nextTurn = TimerTick_Millis();
        s_fish[i].facing = 1;
    }

    for(i = 0U; i < AQ_BUBBLES; i++)
    {
        s_bubbles[i].x = 8.0f + (AqRandom() * 224.0f);
        s_bubbles[i].y = 10.0f + (AqRandom() * 220.0f);
        s_bubbles[i].speed = 10.0f + (AqRandom() * 16.0f);
        s_bubbles[i].phase = AqRandom() * 6.2831853f;
    }
}

static void AqStep(float dt)
{
    float tiltX = 0.0f;
    float tiltY = 0.0f;
    uint8_t i;

    if(IMU_IsPresent())
    {
        ImuRaw raw;

        IMU_Read(&raw);

        /*
         * 安装方向补偿，和 imu.c / ext_gesture.c 保持同一套约定：
         * 这块板子传感器倒装 + 轴交叉，实测右倾改变原始 ax、后仰改变原始 ay，
         * 所以先换成"新 ax = 前后、新 ay = 左右"再用。
         */
        tiltY = (float)raw.ax / 16384.0f;    /* 右倾为正 -> 鱼往右游 */
        tiltX = -(float)raw.ay / 16384.0f;   /* 后仰为正 -> 鱼往下游 */
    }

    for(i = 0U; i < AQ_FISH; i++)
    {
        AqFish *f = &s_fish[i];
        float dx = f->targetX - f->x;
        float dy = f->targetY - f->y;
        float dist = sqrtf((dx * dx) + (dy * dy));

        if((dist < 16.0f) ||
           TimerTick_Elapsed(f->nextTurn, 4000U + (uint32_t)(AqRandom() * 4000.0f)))
        {
            f->targetX = 44.0f + (AqRandom() * 152.0f);
            f->targetY = 50.0f + (AqRandom() * 132.0f);
            f->nextTurn = TimerTick_Millis();
            dx = f->targetX - f->x;
            dy = f->targetY - f->y;
            dist = sqrtf((dx * dx) + (dy * dy));
        }
        if(dist < 1.0f)
        {
            dist = 1.0f;
        }

        {
            float wantX = ((dx / dist) * 20.0f) + (tiltY * 72.0f);
            float wantY = ((dy / dist) * 20.0f) + (tiltX * 56.0f);

            f->vx += (wantX - f->vx) * (3.0f * dt);
            f->vy += (wantY - f->vy) * (3.0f * dt);
        }

        f->x += f->vx * dt;
        f->y += f->vy * dt;

        if(f->x < 36.0f)               { f->x = 36.0f;  f->vx = fabsf(f->vx); }
        if(f->x > (float)(AQ_W - 36U)) { f->x = (float)(AQ_W - 36U); f->vx = -fabsf(f->vx); }
        if(f->y < 40.0f)               { f->y = 40.0f;  f->vy = fabsf(f->vy); }
        if(f->y > 198.0f)              { f->y = 198.0f; f->vy = -fabsf(f->vy); }

        if(f->vx > 3.0f)
        {
            f->facing = 1;
        }
        else if(f->vx < -3.0f)
        {
            f->facing = -1;
        }

        {
            float speed = sqrtf((f->vx * f->vx) + (f->vy * f->vy));

            f->phase += (2.0f + (speed * 0.09f)) * dt * 6.2831853f;
            if(f->phase > 6.2831853f)
            {
                f->phase -= 6.2831853f;
            }

            /*
             * 摆动幅度必须小：64x32 的像素鱼一旦位移超过 3 像素，
             * 身体边缘就会被撕开，看起来像抽搐。这里控制在 1~3 像素。
             */
            f->amp = 1.2f + (speed * 0.06f);
            if(f->amp > 3.0f)
            {
                f->amp = 3.0f;
            }
        }
    }

    for(i = 0U; i < AQ_BUBBLES; i++)
    {
        AqBubble *b = &s_bubbles[i];

        b->phase += 2.0f * dt;
        b->y -= b->speed * dt;

        if(b->y < 6.0f)
        {
            b->y = 210.0f + (AqRandom() * 24.0f);
            b->x = 8.0f + (AqRandom() * 224.0f);
        }
    }
}

/*==============================================================================
 * 渲染
 *============================================================================*/
static void AqBuildFish(uint8_t index)
{
    uint8_t y;
    uint8_t x;

    for(y = 0U; y < SPRITE_H; y++)
    {
        for(x = 0U; x < SPRITE_W; x++)
        {
            char ch = kFishArt[y][x];
            uint8_t ink = 0U;

            if(ch == '#')
            {
                ink = 1U;
            }
            else if(ch == '+')
            {
                ink = 2U;
            }
            else if(ch == 'o')
            {
                ink = 3U;
            }
            else if(ch == '@')
            {
                ink = 4U;
            }

            s_mask[index][x][y] = ink;
        }
    }

    /*
     * 鱼身轻微行进波：相位沿身体逐渐延迟，幅度从头到尾变大。
     * 头在右侧（facing > 0），尾巴在左，所以 t 从右往左增加。
     */
    for(x = 0U; x < FISH_W; x++)
    {
        float t = (float)x / (float)(FISH_W - 1U);
        float value;

        if(s_fish[index].facing > 0)
        {
            t = 1.0f - t;
        }

        value = s_fish[index].amp * t *
                sinf(s_fish[index].phase - ((float)x * 0.28f));
        s_bend[index][x] = (int8_t)value;
    }
}

static void AqBlendFish(uint8_t index, int16_t rowY)
{
    const AqFish *f = &s_fish[index];
    int16_t baseX = (int16_t)(f->x) - (int16_t)(FISH_W / 2U);
    int16_t baseY = (int16_t)(f->y) - (int16_t)(FISH_H / 2U);
    uint8_t mx;

    if((rowY < (int16_t)(baseY - MAX_BEND)) ||
       (rowY > (int16_t)(baseY + (int16_t)FISH_H + MAX_BEND)))
    {
        return;
    }

    for(mx = 0U; mx < FISH_W; mx++)
    {
        int16_t sy = (int16_t)(rowY - baseY - s_bend[index][mx]);
        uint8_t artX;
        uint8_t artY;
        uint8_t ink;
        int16_t px;

        if((sy < 0) || (sy >= (int16_t)FISH_H))
        {
            continue;
        }

        artX = (uint8_t)((uint8_t)mx / FISH_SCALE);
        artY = (uint8_t)((uint8_t)sy / FISH_SCALE);

        if(f->facing < 0)
        {
            artX = (uint8_t)(SPRITE_W - 1U - artX);
        }

        ink = s_mask[index][artX][artY];
        if(ink == 0U)
        {
            continue;
        }

        px = (int16_t)(baseX + (int16_t)mx);
        if((px < 0) || (px >= (int16_t)AQ_W))
        {
            continue;
        }

        switch(ink)
        {
            case 1U: s_line[px] = kBodyColor[index]; break;
            case 2U: s_line[px] = kFinColor[index];  break;
            case 3U: s_line[px] = COLOR_EYE;         break;
            default: s_line[px] = COLOR_PUPIL;       break;
        }
    }
}

static void AqDrawFrame(void)
{
    uint16_t rowY;
    uint8_t i;

    for(i = 0U; i < AQ_FISH; i++)
    {
        AqBuildFish(i);
    }

    /* 整屏只设一次窗口，之后每行都往同一个 RAMWR 里续写 */
    ST7789_SetWindow(0U, 0U, AQ_W, AQ_H);

    for(rowY = 0U; rowY < AQ_H; rowY++)
    {
        const uint8_t *bg = &kAqBg[rowY * (AQ_W / 2U)];
        uint16_t x;

        for(x = 0U; x < AQ_W; x = (uint16_t)(x + 2U))
        {
            uint8_t v = *bg;

            bg++;
            s_line[x] = kAqPalette[v & 0x0FU];
            s_line[x + 1U] = kAqPalette[(uint8_t)(v >> 4)];
        }

        for(i = 0U; i < AQ_FISH; i++)
        {
            AqBlendFish(i, (int16_t)rowY);
        }

        for(i = 0U; i < AQ_BUBBLES; i++)
        {
            int16_t bx = (int16_t)s_bubbles[i].x;
            int16_t by = (int16_t)s_bubbles[i].y;

            if(((int16_t)rowY >= by) && ((int16_t)rowY <= (int16_t)(by + 1)))
            {
                if((bx >= 0) && ((int16_t)(bx + 1) < (int16_t)AQ_W))
                {
                    s_line[bx] = 0xFFFFU;
                    s_line[bx + 1] = 0x9FFFU;
                }
            }
        }

        ST7789_PushPixels(s_line, AQ_W);
    }
}

/*==============================================================================
 * 页面
 *============================================================================*/
static void AqDrawCentered(uint16_t y, const char *text,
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
    x = (width >= AQ_W) ? 0U : (uint16_t)((AQ_W - width) / 2U);

    (void)ST7789_DrawString(x, y, text, color, ST7789_BLACK, scale);
}

/*
 * 封面上的静态气泡（像素风）。
 *
 * 画的是"环"而不是两条边：每行取外半径和"外半径-2"两段弧之间那一条，
 * 于是得到 2 px 粗的圆环；再在左上方点两粒高光，就是一颗气泡。
 * 之前每行只点两个像素，小半径时看起来像一对括号。
 */
static void AqDrawCoverBubble(uint16_t cx, uint16_t cy, uint16_t radius,
                              uint16_t ring, uint16_t highlight)
{
    int16_t dy;

    for(dy = -(int16_t)radius; dy <= (int16_t)radius; dy++)
    {
        int32_t outerSq = ((int32_t)radius * (int32_t)radius) -
                          ((int32_t)dy * (int32_t)dy);
        int32_t innerSq;
        int16_t outer;
        int16_t inner = 0;
        int16_t thickness;

        if(outerSq <= 0)
        {
            continue;
        }

        outer = (int16_t)sqrtf((float)outerSq);

        if(radius > 2U)
        {
            innerSq = (((int32_t)radius - 2) * ((int32_t)radius - 2)) -
                      ((int32_t)dy * (int32_t)dy);
            if(innerSq > 0)
            {
                inner = (int16_t)sqrtf((float)innerSq);
            }
        }

        thickness = (int16_t)(outer - inner);

        if(thickness <= 0)
        {
            thickness = 1;              /* 顶部/底部收口，别留缝 */
        }

        /* 左半环 */
        ST7789_FillRect((uint16_t)((int16_t)cx - outer),
                        (uint16_t)((int16_t)cy + dy),
                        (uint16_t)thickness, 1U, ring);

        /* 右半环 */
        ST7789_FillRect((uint16_t)((int16_t)cx + inner + 1),
                        (uint16_t)((int16_t)cy + dy),
                        (uint16_t)thickness, 1U, ring);
    }

    /* 左上高光：两颗像素，一眼就是玻璃泡 */
    ST7789_FillRect((uint16_t)((int16_t)cx - (int16_t)(radius / 2U) - 1),
                    (uint16_t)((int16_t)cy - (int16_t)(radius / 2U)),
                    2U, 2U, highlight);
    ST7789_FillRect((uint16_t)((int16_t)cx - (int16_t)(radius / 2U) + 2),
                    (uint16_t)((int16_t)cy - (int16_t)(radius / 2U) - 2),
                    1U, 1U, highlight);
}

static void AqDrawCover(void)
{
    ST7789_FillScreen(ST7789_BLACK);

    /* 大小不一的气泡，避开中间标题那一条 */
    AqDrawCoverBubble(34U, 44U, 11U, 0x5D9FU, 0xE7FFU);
    AqDrawCoverBubble(198U, 36U, 7U, 0x4D3FU, 0xE7FFU);
    AqDrawCoverBubble(206U, 158U, 15U, 0x5D9FU, 0xE7FFU);
    AqDrawCoverBubble(44U, 172U, 9U, 0x4D3FU, 0xE7FFU);
    AqDrawCoverBubble(120U, 20U, 6U, 0x6E5FU, 0xE7FFU);
    AqDrawCoverBubble(170U, 208U, 8U, 0x4D3FU, 0xE7FFU);

    /* 标题：蓝色、上下左右都居中（scale 4 = 192x32） */
    AqDrawCentered(104U, "AQUARIUM", 0x04FFU, 4U);
}

static void AqDrawView(uint8_t index)
{
    if(index == 0U)
    {
        AqDrawCover();
        return;
    }

    AqReset();
    s_lastStep = TimerTick_Millis();
    AqStep(0.016f);
    AqDrawFrame();
}

static const UiViewGroup kAqViews =
{
    2U,
    AqDrawView
};

void Aq_Enter(void)
{
    Ui_SetViewGroup(&kAqViews);
    AqDrawView(0U);
}

void Aq_Update(void)
{
    uint32_t now;

    if(Ui_ViewIndex() == 0U)
    {
        return;
    }

    now = TimerTick_Millis();
    if(!TimerTick_Elapsed(s_lastStep, AQ_FRAME_MS))
    {
        return;
    }

    {
        float dt = (float)((uint32_t)(now - s_lastStep)) / 1000.0f;

        s_lastStep = now;

        if(dt > 0.1f)
        {
            dt = 0.1f;
        }

        AqStep(dt);
        AqDrawFrame();
    }
}

bool Aq_OnEvent(UiEvent event)
{
    if(Ui_ViewIndex() == 0U)
    {
        return false;           /* 封面：左右翻应用、后仰进入交给框架 */
    }

    switch(event)
    {
        case UI_EVENT_LEFT:
        case UI_EVENT_RIGHT:
        case UI_EVENT_UP:
        case UI_EVENT_DOWN:
        case UI_EVENT_CONFIRM:
            return true;        /* 鱼缸里不翻页，全部吃掉 */

        default:
            return false;       /* BACK：退回封面 */
    }
}
