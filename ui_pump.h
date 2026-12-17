/**
 * ui_pump.h
 *
 * 网络层在等待 ESP 响应时会长时间占用 CPU，为了让秒针在网络请求期间
 * 仍能正常走动，网络层通过这个回调函数"顺便"刷新一次表盘。
 */

#ifndef UI_PUMP_H_
#define UI_PUMP_H_

/* 表盘刷新回调：由 main.c 提供，内部只做"时间变了就重画"的轻量操作。 */
typedef void (*Ui_PumpFn)(void);

#endif /* UI_PUMP_H_ */
