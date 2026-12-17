/**
 * buttons.h
 *
 * 板载两个用户按键（低电平有效）。
 *   SW1 = PF4
 *   SW2 = PF0（需要解锁 PF0 的锁定，见 buttons.c）
 *
 * 消抖方式：每 10 ms 采样一次，连续 3 次一致才认为状态改变，再取"按下"沿。
 */

#ifndef BUTTONS_H_
#define BUTTONS_H_

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    BUTTON_NONE = 0,
    BUTTON_SW1,
    BUTTON_SW2
} ButtonId;

void Buttons_Init(void);

/** 轮询一次，返回本次产生的"按下"事件（没有则返回 BUTTON_NONE）。 */
ButtonId Buttons_Poll(void);

/** 该按键当前是否被按住（用于实现长按）。 */
bool Buttons_IsHeld(ButtonId id);

#endif /* BUTTONS_H_ */
