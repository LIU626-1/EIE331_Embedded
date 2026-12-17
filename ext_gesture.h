/**
 * ext_gesture.h
 *
 * 在原有 imu.c 之外，额外提供两种手势：
 *   1. 晃动（shake）      —— 原版没有，用于"重开一局 / 刷新 / 回本月"；
 *   2. 倾斜（tilt）       —— 一次倾斜只走一步，必须回正后才能走下一步。
 *
 * 为什么另起一套：
 *   原有的 IMU_Update() 每 50 ms 判一次，10° 触发、6° 解锁，负责主界面翻页；
 *   2048 要的是"一个动作走一步"，所以这里用更宽的阈值独立判定：
 *   歪过 21.5° 算倾斜、两轴都回到 12.4° 以内才算回正，中间这段死区当缓冲。
 *   两者并行运行互不干扰。
 *
 * 实现方式：直接调用公开的 IMU_Read()，不改 imu.c 任何一行。
 */

#ifndef EXT_GESTURE_H_
#define EXT_GESTURE_H_

#include <stdbool.h>

typedef enum
{
    EXT_DIR_NONE = 0,
    EXT_DIR_LEFT,
    EXT_DIR_RIGHT,
    EXT_DIR_UP,
    EXT_DIR_DOWN
} ExtDir;

/** 清空内部状态。可重复调用。 */
void ExtGesture_Init(void);

/**
 * 只丢弃"待处理事件"和"当前按住方向"，不动采样基线。
 *
 * 用在开局倒计时结束、重开一局之后：把这段时间里攒下的倾斜/甩动/晃动全部作废，
 * 否则会把倒计时期间的动作立刻算成一步棋。
 */
void ExtGesture_Discard(void);

/**
 * 在需要手势的页面里，每轮主循环调用一次即可（内部自己按 20 ms 节流）。
 * 不在自己的页面时不用调，避免无谓的 I2C 流量。
 */
void ExtGesture_Poll(void);

/** 取走一次"晃动"事件。返回 true 表示刚刚晃动过。 */
bool ExtGesture_Shake(void);

/** 取走一次方向事件（已含自动重复）。没有则返回 EXT_DIR_NONE。 */
ExtDir ExtGesture_Tilt(void);

/**
 * 取走一次"甩动"方向（快速甩一下）。
 * 甩动和倾斜是两套并行的判定：慢速倾斜只出倾斜事件，快速甩动只出甩动事件，
 * 甩动之后会短暂屏蔽倾斜，保证一次动作只算一步。
 */
ExtDir ExtGesture_Flick(void);

/** 当前是否正被明显倾斜（不取走事件，仅用于界面提示）。 */
ExtDir ExtGesture_Held(void);

#endif /* EXT_GESTURE_H_ */
