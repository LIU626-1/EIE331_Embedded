/**
 * page_2048.h
 *
 * 2048 页面。手势（两种都支持，甩动优先）：
 *   快速甩一下 -> 朝那个方向走一步
 *   保持倾斜   -> 朝那个方向连续移动（170 ms 自动重复）
 *   晃动       -> 重开一局
 *   短按 SW2   -> 也重开一局（确认键被本页消费，退出请扣屏或长按 SW2）
 */

#ifndef PAGE_2048_H_
#define PAGE_2048_H_

#include <stdbool.h>

#include "ui.h"

void Page2048_Enter(void);
void Page2048_Update(void);
bool Page2048_OnEvent(UiEvent event);

#endif /* PAGE_2048_H_ */
