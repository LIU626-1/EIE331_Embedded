/**
 * timer_tick.h
 *
 * 1 ms 系统节拍（Timer0A，32 位周期模式）。
 *
 * Lab3 用的是 1 Hz 节拍，只能表示"第几秒"，无法表示秒内的小数部分。
 * Lab4 需要把网络时间对齐到真实的整秒边界（误差 < 2 s），
 * 所以改成 1 ms 节拍，用它做单调递增的时间基准：
 * 墙上时间 = 校时时刻的毫秒数 + (当前节拍 - 校时时刻的节拍)。
 */

#ifndef TIMER_TICK_H_
#define TIMER_TICK_H_

#include <stdbool.h>
#include <stdint.h>

/* 配置 Timer0A 为 1 kHz 周期中断（systemClockHz 为 SysCtlClockGet() 的返回值）。 */
void TimerTick_Init(uint32_t systemClockHz);

/* 清零计数值、打开总中断并启动定时器。 */
void TimerTick_Start(void);

/* 开机以来经过的毫秒数（约 49 天回绕一次，用差值计算不受影响）。 */
uint32_t TimerTick_Millis(void);

/* 判断从 startMillis 开始是否已经过去 durationMs 毫秒（自动处理回绕）。 */
bool TimerTick_Elapsed(uint32_t startMillis, uint32_t durationMs);

#endif /* TIMER_TICK_H_ */
