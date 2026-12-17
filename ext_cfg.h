/**
 * ext_cfg.h
 *
 * 扩展功能包（天气 / 日历 / 2048）的全部可调参数集中在这里。
 *
 * 设计原则：
 *   1. 不改动原有工程的任何逻辑，只通过公开 API（IMU_Read / ST7789_* /
 *      TimerTick_* / Clock_Set）与之交互；
 *   2. 缓冲区一律用 static —— 栈现在虽然已修正为 2048 字节
 *      （tm4c123gh6pm.cmd 里 __STACK_TOP = __stack + __STACK_SIZE），
 *      但仍不足以放大数组，用 static 是稳妥做法；
 *   3. 网口用 UART1 并改到 PC4/PC5 —— UART1 默认的 PB0/PB1 里
 *      PB1 已经被 LCD 的 CS 占用。
 */

#ifndef EXT_CFG_H_
#define EXT_CFG_H_

#include <stdbool.h>
#include <stdint.h>

#include "st7789.h"

/*==============================================================================
 * 一、ESP8266 串口（UART1 → PC4/PC5）
 *============================================================================*/
#define EXT_NET_UART_BASE       UART1_BASE
#define EXT_NET_UART_PERIPH     SYSCTL_PERIPH_UART1
#define EXT_NET_UART_INT        INT_UART1

#define EXT_NET_GPIO_PERIPH     SYSCTL_PERIPH_GPIOC
#define EXT_NET_GPIO_BASE       GPIO_PORTC_BASE
#define EXT_NET_RX_PIN          GPIO_PIN_4      /* PC4 = U1RX  <- ESP 的 TX */
#define EXT_NET_TX_PIN          GPIO_PIN_5      /* PC5 = U1TX  -> ESP 的 RX */

#define EXT_NET_BAUD            115200U
#define EXT_NET_RX_RING         256U            /* 必须是 2 的幂 */
#define EXT_NET_LINE_MAX        96U             /* 一整行最长长度（含 '\0'） */

/* 超过这个时间没收到任何一行，就认为 ESP 掉线 */
#define EXT_NET_TIMEOUT_MS      180000U

/*==============================================================================
 * 二、晃动检测（自己读 IMU，不碰 imu.c）
 *============================================================================*/
#define EXT_SHAKE_SAMPLE_MS     20U     /* 采样周期 */
#define EXT_SHAKE_DELTA         4500    /* 相邻样本三轴变化绝对值之和 > 此值算一次抖 */
#define EXT_SHAKE_COUNT         4U      /* 窗口内累计这么多次抖动才算一次晃动 */
#define EXT_SHAKE_WINDOW_MS     400U    /* 抖动统计窗口 */
#define EXT_SHAKE_COOLDOWN_MS   800U    /* 两次晃动之间的冷却，防止连续触发 */

/*==============================================================================
 * 三、倾斜（给 2048 用）：一次倾斜只走一步，必须回正才能走下一步
 *
 *   歪过 EXT_TILT_THRESHOLD 算"倾斜"，两轴都回到 EXT_TILT_RELEASE 以内算"回正"。
 *   两者之间 9 度左右的死区就是手感缓冲：不会歪着歪着连续触发，
 *   也不会因为手抖一下就要重新摆平。
 *============================================================================*/
#define EXT_TILT_THRESHOLD      6000    /* 约 21.5°：歪过这个角度才算倾斜 */
#define EXT_TILT_RELEASE        3500    /* 约 12.4°：两轴都回到这里以内才算回正 */
#define EXT_TILT_SWITCH_MS      140U    /* 新方向要稳定保持这么久才承认（防抖） */
#define EXT_TILT_AXIS_MARGIN    1200    /* 主轴滞回：另一轴要明显更大才换轴 */

/*==============================================================================
 * 三-B、甩动（"快速甩一下 = 走一步"）
 *
 * 原理：对加速度做一个慢速低通基线（约 160 ms），看当前值偏离基线多少。
 *   慢慢倾斜 -> 基线跟着走，偏离一直很小 -> 不判甩动，交给倾斜逻辑
 *   快速甩动 -> 基线跟不上，偏离瞬间冲高 -> 判一次甩动，取主导轴的正负
 * 甩动之后的一小段时间内屏蔽倾斜判定，避免"甩一次算两步"。
 *============================================================================*/
#define EXT_FLICK_ENABLE        1       /* 0 = 只用倾斜；1 = 甩动 + 倾斜 */
#define EXT_FLICK_DELTA         7000    /* 偏离慢基线多少算一次甩动（约 0.43 g） */
#define EXT_FLICK_RELEASE       3500    /* 回落到这个值以内才重新武装 */
#define EXT_FLICK_COOLDOWN_MS   500U    /* 两次甩动之间的最小间隔 */
#define EXT_FLICK_SUPPRESS_MS   400U    /* 甩完之后这段时间内不判倾斜 */

/*==============================================================================
 * 四、界面
 *============================================================================*/
#define EXT_UI_BG               ST7789_BLACK
#define EXT_UI_FG               ST7789_WHITE
#define EXT_UI_DIM              ST7789_GREY
#define EXT_UI_HINT             ST7789_DARKGREY
#define EXT_UI_ACCENT           ST7789_CYAN
#define EXT_UI_WARN             ST7789_RED

#endif /* EXT_CFG_H_ */
