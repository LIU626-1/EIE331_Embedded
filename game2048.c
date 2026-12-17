/**
 * game2048.c
 *
 * 只有在棋盘真的发生变化时才生成新方块；"推不动"的方向不会白送一个格子。
 *
 * 这里有个容易写错的地方（第一版就踩了）：
 *   "棋盘变了" 不等于 "发生了合并"。
 *   纯滑动（比如把最右边的方块推到最左边）也是有效移动，
 *   也应该生成新方块；而游戏结束的判定则跟有没有移动无关，
 *   只要棋盘满了且四个方向都推不动就该结束。
 */

#include "game2048.h"

#include <stdbool.h>
#include <stdint.h>

#include "timer_tick.h"

#define G2048_CELLS     16U

static uint8_t  s_board[G2048_CELLS];
static uint32_t s_score = 0U;
static bool     s_won = false;
static bool     s_over = false;
static uint32_t s_rng = 0x12345678U;

/*==============================================================================
 * 随机数：够用就行，不追求质量
 *============================================================================*/
static uint32_t NextRandom(void)
{
    s_rng = (s_rng * 1103515245U) + 12345U;
    return (s_rng >> 16);
}

static void SpawnTile(void)
{
    uint8_t empty[G2048_CELLS];
    uint8_t count = 0U;
    uint8_t index;

    for(index = 0U; index < G2048_CELLS; index++)
    {
        if(s_board[index] == 0U)
        {
            empty[count] = index;
            count++;
        }
    }

    if(count == 0U)
    {
        return;
    }

    index = empty[NextRandom() % count];
    s_board[index] = ((NextRandom() % 10U) < 9U) ? 1U : 2U;
}

/*==============================================================================
 * 单行处理
 *============================================================================*/
static void CompactLine(uint8_t *line)
{
    uint8_t packed[4];
    uint8_t write = 0U;
    uint8_t index;

    for(index = 0U; index < 4U; index++)
    {
        if(line[index] != 0U)
        {
            packed[write] = line[index];
            write++;
        }
    }
    while(write < 4U)
    {
        packed[write] = 0U;
        write++;
    }
    for(index = 0U; index < 4U; index++)
    {
        line[index] = packed[index];
    }
}

/*
 * 处理一行：先压缩、再合并相邻的相同值、再压缩。
 * 返回值表示"这一行变了没有" —— 滑动和合并都算，不只是合并。
 */
static bool MergeLine(uint8_t *line)
{
    uint8_t before[4];
    uint8_t index;
    bool moved = false;

    for(index = 0U; index < 4U; index++)
    {
        before[index] = line[index];
    }

    CompactLine(line);

    for(index = 0U; index < 3U; index++)
    {
        if((line[index] != 0U) && (line[index] == line[index + 1U]))
        {
            line[index]++;
            line[index + 1U] = 0U;
            s_score += (uint32_t)1U << line[index];
            if(line[index] >= 11U)
            {
                s_won = true;
            }
        }
    }

    CompactLine(line);

    for(index = 0U; index < 4U; index++)
    {
        if(before[index] != line[index])
        {
            moved = true;
        }
    }

    return moved;
}

/*==============================================================================
 * 把某一方向上的 4 条线依次交给 MergeLine
 *============================================================================*/
static bool ApplyDirection(G2048Dir dir)
{
    uint8_t line[4];
    uint8_t lineIndex;
    uint8_t step;
    bool moved = false;

    for(lineIndex = 0U; lineIndex < 4U; lineIndex++)
    {
        for(step = 0U; step < 4U; step++)
        {
            switch(dir)
            {
                case G2048_LEFT:
                    line[step] = s_board[(lineIndex * 4U) + step];
                    break;

                case G2048_RIGHT:
                    line[step] = s_board[(lineIndex * 4U) + (3U - step)];
                    break;

                case G2048_UP:
                    line[step] = s_board[(step * 4U) + lineIndex];
                    break;

                default:        /* G2048_DOWN */
                    line[step] = s_board[((3U - step) * 4U) + lineIndex];
                    break;
            }
        }

        if(MergeLine(line))
        {
            moved = true;
        }

        for(step = 0U; step < 4U; step++)
        {
            switch(dir)
            {
                case G2048_LEFT:
                    s_board[(lineIndex * 4U) + step] = line[step];
                    break;

                case G2048_RIGHT:
                    s_board[(lineIndex * 4U) + (3U - step)] = line[step];
                    break;

                case G2048_UP:
                    s_board[(step * 4U) + lineIndex] = line[step];
                    break;

                default:        /* G2048_DOWN */
                    s_board[((3U - step) * 4U) + lineIndex] = line[step];
                    break;
            }
        }
    }

    return moved;
}

/*==============================================================================
 * 结束判定
 *============================================================================*/
static bool CheckOver(void)
{
    uint8_t row;
    uint8_t column;

    for(row = 0U; row < 4U; row++)
    {
        for(column = 0U; column < 4U; column++)
        {
            if(s_board[(row * 4U) + column] == 0U)
            {
                return false;
            }
            if((column < 3U) &&
               (s_board[(row * 4U) + column] ==
                s_board[(row * 4U) + column + 1U]))
            {
                return false;
            }
            if((row < 3U) &&
               (s_board[(row * 4U) + column] ==
                s_board[((row + 1U) * 4U) + column]))
            {
                return false;
            }
        }
    }
    return true;
}

/*==============================================================================
 * 对外接口
 *============================================================================*/
void Game2048_Reset(void)
{
    uint8_t index;

    for(index = 0U; index < G2048_CELLS; index++)
    {
        s_board[index] = 0U;
    }

    s_score = 0U;
    s_won = false;
    s_over = false;

    s_rng ^= TimerTick_Millis() | 1U;

    SpawnTile();
    SpawnTile();
}

bool Game2048_Move(G2048Dir dir)
{
    bool moved;

    if(s_over)
    {
        return false;
    }

    moved = ApplyDirection(dir);

    if(moved)
    {
        SpawnTile();
    }

    /*
     * 不管这一步有没有推动，都要重新判一次结束：
     * 棋盘满了、四个方向都推不动的时候，玩家下一步是无效的，
     * 但 GAME OVER 必须在那一刻就显示出来。
     */
    s_over = CheckOver();

    return moved;
}

const uint8_t *Game2048_Board(void)
{
    return s_board;
}

uint32_t Game2048_Score(void)
{
    return s_score;
}

bool Game2048_Won(void)
{
    return s_won;
}

bool Game2048_Over(void)
{
    return s_over;
}
