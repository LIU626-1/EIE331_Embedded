/**
 * page_sync.h
 *
 * 校时应用（应用环第一页）。
 *
 * 两级结构：
 *   封面（视图 0） —— 显示当前系统日期时间 + 上次校时结果
 *   校时（视图 1） —— 后仰进入，联网取一次时间（同时刷新天气数据）
 */

#ifndef PAGE_SYNC_H_
#define PAGE_SYNC_H_

#include <stdbool.h>

#include "ui.h"

void PageSync_Enter(void);
void PageSync_Update(void);

#endif /* PAGE_SYNC_H_ */
