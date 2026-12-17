/**
 * page_2048.c
 *
 * 2048 页面。
 *
 * 输入完全走框架的 UiEvent —— 不再依赖 ext_gesture，
 * 方向和防抖都由 imu.c 统一处理，全机只有一套手势判定。
 *
 * 方向映射（按用户习惯，前仰 = 向下）：
 *   前仰 (UP)    -> 方块向下滑
 *   后仰 (DOWN)  -> 方块向上滑
 *   右倾 (RIGHT) -> 向右滑
 *   左倾 (LEFT)  -> 向左滑
 *   后仰 (CONFIRM) 只在 GAME OVER 之后才会重开一局
 *
 * 重绘策略：只重画内容变了的那几个格子。
 * 全盘 16 格 = 80 KB，一次移动通常只变 2~6 格。
 */

#include "page_2048.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "font5x7.h"
#include "game2048.h"
#include "imu.h"
#include "st7789.h"
#include "timer_tick.h"
#include "ui.h"

/*==============================================================================
 * 布局
 *============================================================================*/
#define TILE_CELL       50U
#define TILE_GAP        2U          /* 2 px 黑缝 */
#define BOARD_X         17U
#define BOARD_Y         30U

#define GRID_COLOR      0xC618U     /* 浅灰网格 */

/* 失败画面最短停留：这段时间内连后仰也吞掉，避免一闪而过 */
#define LOSE_HOLD_MS    1500U

#define COUNTDOWN_MS    3000U
#define COUNTDOWN_X     96U
#define COUNTDOWN_Y     88U

/* 0 = 空格，1 = 2 … 12 = 4096；亮度单调递增，64 以上换黑字 */
static const uint16_t kTileColor[13] =
{
    0x18E3U, 0x39E7U, 0x4A69U, 0x5AEBU, 0x6B4DU, 0x8410U, 0x9CD3U,
    0xB5B6U, 0xCE59U, 0xE71CU, 0x07FFU, 0xFFE0U, 0xF800U
};

static uint8_t  s_shown[16];
static uint32_t s_shownScore = 0xFFFFFFFFU;
static bool     s_lost = false;         /* true = 正在显示失败画面 */
static uint32_t s_lostAt = 0U;          /* 失败画面出现的时间，用来做最短停留 */
static bool     s_wonDrawn = false;

/*
 * 开局倒计时：确认是"过角度立刻触发"，没有保持时间做缓冲，
 * 所以进入游戏后先给 3 秒，让人把设备放平、手离开。
 */
static bool     s_counting = false;
static uint32_t s_countStart = 0U;
static uint8_t  s_countShown = 0xFFU;

/*==============================================================================
 * 绘图
 *============================================================================*/
static void DrawTextCentered(uint16_t y, const char *text,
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

static uint16_t TileTextColor(uint8_t exponent)
{
    if((exponent >= 6U) && (exponent <= 11U))
    {
        return ST7789_BLACK;        /* 浅底用黑字 */
    }
    return ST7789_WHITE;
}

static void DrawTile(uint8_t index, uint8_t exponent)
{
    uint16_t x = (uint16_t)(BOARD_X + ((index % 4U) * (TILE_CELL + TILE_GAP)));
    uint16_t y = (uint16_t)(BOARD_Y + ((index / 4U) * (TILE_CELL + TILE_GAP)));
    uint16_t background = kTileColor[(exponent > 12U) ? 12U : exponent];

    ST7789_FillRect(x, y, TILE_CELL, TILE_CELL, background);

    if(exponent == 0U)
    {
        return;
    }

    {
        char text[8];
        uint8_t length = 0U;
        uint8_t scale = 2U;
        uint16_t width;
        uint16_t height;

        (void)snprintf(text, sizeof(text), "%lu",
                       (unsigned long)(1UL << exponent));

        while((text[length] != '\0') && (length < 7U))
        {
            length++;
        }

        width = (uint16_t)(length * 6U * scale);
        height = (uint16_t)(8U * scale);

        (void)ST7789_DrawString((uint16_t)(x + ((TILE_CELL - width) / 2U)),
                                (uint16_t)(y + ((TILE_CELL - height) / 2U)),
                                text, TileTextColor(exponent), background,
                                scale);
    }
}

static void DrawBoard(void)
{
    uint8_t index;

    for(index = 0U; index < 16U; index++)
    {
        DrawTile(index, Game2048_Board()[index]);
        s_shown[index] = Game2048_Board()[index];
    }
}

/* 网格：10 条独立细线，画在格子之后，不依赖任何底色 */
static void DrawGrid(void)
{
    uint8_t index;

    ST7789_FillRect(15U,  28U,  2U, 210U, GRID_COLOR);      /* 左 */
    ST7789_FillRect(223U, 28U,  2U, 210U, GRID_COLOR);      /* 右 */
    ST7789_FillRect(15U,  28U, 210U, 2U, GRID_COLOR);       /* 上 */
    ST7789_FillRect(15U, 236U, 210U, 2U, GRID_COLOR);       /* 下 */

    for(index = 0U; index < 3U; index++)
    {
        uint16_t x = (uint16_t)(67U + (index * 52U));
        uint16_t y = (uint16_t)(80U + (index * 52U));

        ST7789_FillRect(x,   30U,  2U, 206U, GRID_COLOR);   /* 竖线 */
        ST7789_FillRect(17U,  y, 206U,  2U, GRID_COLOR);    /* 横线 */
    }
}

static void DrawScore(void)
{
    char text[24];

    ST7789_FillRect(14U, 4U, 212U, 14U, ST7789_BLACK);

    (void)snprintf(text, sizeof(text), "SCORE %lu",
                   (unsigned long)Game2048_Score());
    (void)ST7789_DrawString(14U, 6U, text, ST7789_GREY, ST7789_BLACK, 1U);

    if(Game2048_Won() && (!s_wonDrawn))
    {
        (void)ST7789_DrawString(188U, 6U, "WIN", ST7789_GREEN,
                                ST7789_BLACK, 1U);
        s_wonDrawn = true;
    }

    s_shownScore = Game2048_Score();
}

/*
 * 描边文字：只画字形的"点亮像素"，不铺任何底色。
 *
 * 我们的 ST7789_DrawString 会把每个字符格子的背景也填掉，
 * 盖在棋盘上就是一片黑框。失败画面要求"红字直接压在棋盘上"，
 * 所以这里按 5x7 字模逐点画，每个点亮像素放大成 scale×scale 的方块。
 *
 * pad > 0 时把方块向四周各扩 pad 像素，用来先画一层黑描边：
 * 两遍下来（先黑后红）字在彩色棋盘上也能看清，而棋盘只被笔画本身挡住。
 */
static void DrawOutlinePass(uint16_t x, uint16_t y, const char *text,
                            uint16_t color, uint8_t scale, uint8_t pad)
{
    uint8_t glyph[5];
    int32_t cursorX = (int32_t)x;
    int32_t posX;
    int32_t posY;
    uint8_t col;
    uint8_t row;

    while((*text != '\0') && (cursorX < (int32_t)ST7789_WIDTH))
    {
        (void)Font5x7_GetGlyph(*text, glyph);

        for(col = 0U; col < 5U; col++)
        {
            for(row = 0U; row < 7U; row++)
            {
                if(((glyph[col] >> row) & 1U) != 0U)
                {
                    posX = cursorX + ((int32_t)col * scale) - (int32_t)pad;
                    posY = (int32_t)y + ((int32_t)row * scale) - (int32_t)pad;

                    if(posX < 0)
                    {
                        posX = 0;
                    }
                    if(posY < 0)
                    {
                        posY = 0;
                    }

                    ST7789_FillRect((uint16_t)posX, (uint16_t)posY,
                                    (uint16_t)(scale + (2U * pad)),
                                    (uint16_t)(scale + (2U * pad)),
                                    color);
                }
            }
        }

        cursorX += (int32_t)(6U * scale);
        text++;
    }
}

static void DrawOutlinedTextCentered(uint16_t y, const char *text,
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
    x = (uint16_t)((ST7789_WIDTH - width) / 2U);

    /* 第一遍：黑描边；第二遍：正文 */
    DrawOutlinePass(x, y, text, ST7789_BLACK, scale, 2U);
    DrawOutlinePass(x, y, text, color, scale, 0U);
}

/*
 * 失败画面：不清屏，直接把红字压在棋盘上。
 * 字是透明的（只画笔画），棋盘仍然可见。
 */
static void DrawLoseScreen(void)
{
    char text[24];

    DrawOutlinedTextCentered(80U, "LOSER", ST7789_RED, 7U);

    (void)snprintf(text, sizeof(text), "SCORE %lu",
                   (unsigned long)Game2048_Score());
    DrawOutlinedTextCentered(152U, text, ST7789_RED, 2U);
}

static void DrawCountdown(uint8_t seconds)
{
    char text[2];

    ST7789_FillRect(COUNTDOWN_X, COUNTDOWN_Y, 48U, 64U, ST7789_BLACK);

    text[0] = (char)('0' + seconds);
    text[1] = '\0';

    (void)ST7789_DrawString(102U, 96U, text, ST7789_CYAN, ST7789_BLACK, 6U);
}

/* 只重画变化的格子，一次移动通常只有 2~8 格 */
static void RedrawChanged(void)
{
    const uint8_t *board = Game2048_Board();
    uint8_t index;

    for(index = 0U; index < 16U; index++)
    {
        if(board[index] != s_shown[index])
        {
            DrawTile(index, board[index]);
            s_shown[index] = board[index];
        }
    }

    if(Game2048_Score() != s_shownScore)
    {
        DrawScore();
    }
}

/*==============================================================================
 * 封面与开局
 *============================================================================*/
/*
 * 封面背景棋盘：4x4 大格子、细灰线、越靠边越暗。
 *
 * 亮度按"离屏幕中心的距离"查表，所以四条边会自然淡进黑底，
 * 不会出现一个生硬的方框。
 */
#define COVER_BOARD_X   20U
#define COVER_BOARD_Y   20U
#define COVER_CELL      50U
#define COVER_SPAN      (COVER_CELL * 4U)       /* 200 */
#define COVER_SEG       10U                     /* 每段 10 px，段内亮度一致 */

/*
 * 从"浅灰"到"纯白" 9 档。
 * 早先用的是深灰表，低亮度背光下几乎看不见；改成白系之后，
 * 中心是纯白、边角是浅灰，既醒目又保留了边缘渐淡的感觉。
 */
static const uint16_t kCoverFade[9] =
{
    0x9CF3U, 0xA514U, 0xAD55U, 0xB5B6U, 0xBDD7U,
    0xC618U, 0xCE59U, 0xE71CU, 0xFFFFU
};

static uint16_t CoverFadeColor(uint16_t segCenterX, uint16_t segCenterY)
{
    int32_t dx = (int32_t)segCenterX - 120;
    int32_t dy = (int32_t)segCenterY - 120;
    int32_t dist;
    int32_t level;

    if(dx < 0)
    {
        dx = -dx;
    }
    if(dy < 0)
    {
        dy = -dy;
    }

    dist = (dx > dy) ? dx : dy;             /* 切比雪夫距离，够用且不用开方 */
    level = 8 - ((dist * 8) / 120);

    if(level < 0)
    {
        level = 0;
    }
    if(level > 8)
    {
        level = 8;
    }

    return kCoverFade[level];
}

static void DrawCoverLine(bool vertical, uint16_t fixed,
                          uint16_t from, uint16_t to)
{
    uint16_t pos = from;

    while(pos < to)
    {
        uint16_t length = (uint16_t)((to - pos > COVER_SEG) ? COVER_SEG
                                                            : (to - pos));
        uint16_t center = (uint16_t)(pos + (length / 2U));
        uint16_t color = vertical ? CoverFadeColor(fixed, center)
                                  : CoverFadeColor(center, fixed);

        ST7789_FillRect(vertical ? fixed : pos,
                        vertical ? pos : fixed,
                        vertical ? 1U : length,
                        vertical ? length : 1U,
                        color);

        pos = (uint16_t)(pos + length);
    }
}

static void DrawCoverGrid(void)
{
    uint8_t i;

    for(i = 0U; i < 5U; i++)
    {
        uint16_t line = (uint16_t)(COVER_BOARD_X + (i * COVER_CELL));

        DrawCoverLine(true, line, COVER_BOARD_Y,
                      (uint16_t)(COVER_BOARD_Y + COVER_SPAN));
        DrawCoverLine(false, line, COVER_BOARD_X,
                      (uint16_t)(COVER_BOARD_X + COVER_SPAN));
    }
}

static void DrawCover(void)
{
    ST7789_FillScreen(ST7789_BLACK);

    /* 先画背景棋盘，再画字：字自带黑底，会把身后的线挡掉，看起来像一块牌子 */
    DrawCoverGrid();

    DrawTextCentered(92U, "2048", ST7789_WHITE, 7U);

    if(!IMU_IsPresent())
    {
        DrawTextCentered(214U, "NO IMU", ST7789_RED, 1U);
    }
}

static void StartGame(void)
{
    Game2048_Reset();

    s_wonDrawn = false;
    s_lost = false;             /* 新一局，清掉失败状态 */

    ST7789_FillScreen(ST7789_BLACK);
    DrawBoard();
    DrawGrid();
    DrawScore();

    if(!IMU_IsPresent())
    {
        (void)ST7789_DrawString(118U, 6U, "NO IMU", ST7789_RED,
                                ST7789_BLACK, 1U);
    }

    s_counting = true;
    s_countStart = TimerTick_Millis();
    s_countShown = 3U;
    DrawCountdown(3U);
}

static void Page2048_DrawView(uint8_t index)
{
    if(index == 0U)
    {
        DrawCover();
    }
    else
    {
        StartGame();
    }
}

static const UiViewGroup kGame2048Views =
{
    2U,
    Page2048_DrawView
};

/*==============================================================================
 * 对外接口
 *============================================================================*/
void Page2048_Enter(void)
{
    Ui_SetViewGroup(&kGame2048Views);
    Page2048_DrawView(0U);
}

void Page2048_Update(void)
{
    /* 只处理开局倒计时；移动全部由 UiEvent 驱动 */
    if(!s_counting)
    {
        return;
    }

    {
        uint32_t elapsed = TimerTick_Millis() - s_countStart;

        if(elapsed < COUNTDOWN_MS)
        {
            uint8_t remain = (uint8_t)(3U - (elapsed / 1000U));

            if(remain != s_countShown)
            {
                s_countShown = remain;
                DrawCountdown(remain);
            }
            return;
        }
    }

    s_counting = false;

    /* 倒计时期间被数字盖住的格子，这时补画回来 */
    DrawBoard();
    DrawGrid();
    DrawScore();
}

bool Page2048_OnEvent(UiEvent event)
{
    G2048Dir dir;

    /* 封面：交给框架处理左右翻页和后仰进入 */
    if(Ui_ViewIndex() == 0U)
    {
        return false;
    }

    /* 倒计时期间不接受任何操作，但要吞掉事件，避免框架翻页 */
    if(s_counting)
    {
        return true;
    }

    /*
     * 失败画面：
     *   1) 最短停留 LOSE_HOLD_MS，期间连后仰也吞掉，防止一闪而过；
     *   2) 停留够久后，后仰（CONFIRM）才生效 —— 退回 2048 封面，
     *      不直接重开新局（用户要求：确认之后回主界面）。
     *   3) 其它输入一律吞掉，避免误翻页。
     */
    if(s_lost)
    {
        if((event == UI_EVENT_CONFIRM) &&
           TimerTick_Elapsed(s_lostAt, LOSE_HOLD_MS))
        {
            s_lost = false;
            Ui_SetViewIndex(0U);
            DrawCover();
        }
        return true;
    }

    switch(event)
    {
        case UI_EVENT_LEFT:
            dir = G2048_LEFT;
            break;

        case UI_EVENT_RIGHT:
            dir = G2048_RIGHT;
            break;

        /*
         * 前仰 = 向下，后仰 = 向上（用户要求）。
         * 后仰同时兼任 CONFIRM，游戏过程中必须吃掉，
         * 否则一压就把棋盘重置了。
         */
        case UI_EVENT_UP:
            dir = G2048_DOWN;       /* 前仰 -> 向下 */
            break;

        case UI_EVENT_DOWN:
            dir = G2048_UP;         /* 后仰 -> 向上 */
            break;

        case UI_EVENT_CONFIRM:
            return true;            /* 玩的时候后仰只是"向上"，不重开 */

        default:
            return false;
    }

    if(Game2048_Move(dir))
    {
        RedrawChanged();
    }

    /* 走完这一步如果没路可走了，切到失败画面 */
    if(Game2048_Over() && (!s_lost))
    {
        s_lost = true;
        s_lostAt = TimerTick_Millis();
        DrawLoseScreen();
    }

    return true;
}
