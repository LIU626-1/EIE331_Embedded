/**
 * game2048.h
 *
 * 纯逻辑，不含任何绘图。棋盘用"指数"存储：0 = 空格，1 = 2，2 = 4 … 11 = 2048。
 * 这样一格只占 1 字节，整盘 16 字节。
 */

#ifndef GAME2048_H_
#define GAME2048_H_

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    G2048_LEFT = 0,
    G2048_RIGHT,
    G2048_UP,
    G2048_DOWN
} G2048Dir;

/** 重开一局，随机放两个 2。 */
void Game2048_Reset(void);

/** 朝某个方向移动一次。返回 true 表示棋盘有变化。 */
bool Game2048_Move(G2048Dir dir);

/** 16 个格子的只读指针，索引 = 行 * 4 + 列。 */
const uint8_t *Game2048_Board(void);

uint32_t Game2048_Score(void);
bool Game2048_Won(void);
bool Game2048_Over(void);

#endif /* GAME2048_H_ */
