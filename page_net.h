/**
 * page_net.h
 *
 * 天气应用。
 *
 * 两级结构：
 *   一级（视图 0） —— 今天的天气（当前温度/湿度/时间）
 *   二级（视图 1） —— 同样是今天的天气（和一级一模一样），
 *                     右倾依次切到 明天 → 后天 → 今天 循环
 *
 * 联网同步不占视图：进入应用时自动同步（没数据或超过 10 分钟），
 * 二级界面里晃动可以手动重新同步。
 */

#ifndef PAGE_NET_H_
#define PAGE_NET_H_

#include <stdbool.h>

#include "ui.h"

void PageNet_Enter(void);
void PageNet_Update(void);
bool PageNet_OnEvent(UiEvent event);

#endif /* PAGE_NET_H_ */
