/**
 * page_calendar.h
 *
 * 日历页面：公历月历 + 农历 + 干支 + 传统节日。
 *
 * 两级结构：
 *   封面（视图 0） —— 固定显示今天所在的月份
 *   翻月（视图 1） —— 后仰进入；左右倾斜翻月，晃动回本月，扣屏退回封面
 */

#ifndef PAGE_CALENDAR_H_
#define PAGE_CALENDAR_H_

#include <stdbool.h>

#include "ui.h"

void PageCalendar_Enter(void);
void PageCalendar_Update(void);

/** 翻月模式下消费左右倾斜；封面上返回 false，让框架去翻应用。 */
bool PageCalendar_OnEvent(UiEvent event);

#endif /* PAGE_CALENDAR_H_ */
