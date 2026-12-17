/**
 * imu.h
 *
 * MPU6050 六轴传感器（I2C1 / PA6=SCL / PA7=SDA）+ 通用方向手势。
 *
 * 判定规则（阈值均基于 ±2g 量程，16384 LSB/g）：
 *   倾斜阈值 4000  (≈0.24g，约 14°)，取绝对值较大的那个轴作为主方向
 *     ay > +4000  右倾  -> IMU_EVENT_RIGHT
 *     ay < -4000  左倾  -> IMU_EVENT_LEFT
 *     ax < -4000  前倾  -> IMU_EVENT_UP
 *     ax > +4000  后仰  -> IMU_EVENT_DOWN
 *   确认阈值 10000 (≈0.61g，约 37°) 且需要保持 300 ms -> IMU_EVENT_CONFIRM
 *
 * 零位：开机用 IMU_Calibrate() 测一次水平基准并全程减掉，
 *       避免传感器安装倾斜导致某个方向特别难触发。
 *
 * "回中解锁"：触发过一次方向后，触发过的那一根轴回到中位才能再次触发，
 * 否则把板子歪着放会每 50 ms 触发一次（原版用 flag 变量解决的就是这个问题）。
 */

#ifndef IMU_H_
#define IMU_H_

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    IMU_EVENT_NONE = 0,
    IMU_EVENT_LEFT,      /* 向左倾 */
    IMU_EVENT_RIGHT,     /* 向右倾 */
    IMU_EVENT_UP,        /* 向前倾（远端下压） */
    IMU_EVENT_DOWN,      /* 向后仰 */
    IMU_EVENT_CONFIRM,   /* 明显后仰并保持 300 ms */
    IMU_EVENT_FACE_DOWN  /* 屏幕朝下并保持 800 ms —— 退出应用 */
} ImuEvent;

typedef struct
{
    int16_t ax;
    int16_t ay;
    int16_t az;
    int16_t gx;
    int16_t gy;
    int16_t gz;
} ImuRaw;

/**
 * 初始化 I2C 和 MPU6050。
 * 返回 true 表示 WHO_AM_I 读到 0x68，芯片在线。
 */
bool IMU_Init(uint32_t systemClockHz);

/** 上一次 IMU_Init 是否成功。 */
bool IMU_IsPresent(void);

/** 读一次六轴原始值（不做任何判断）。 */
void IMU_Read(ImuRaw *raw);

/**
 * 周期性调用（建议 5-10 ms 一次）。
 * 内部每 50 ms 判定一次，返回本周期产生的方向事件。
 */
ImuEvent IMU_Update(void);

/** 最近一次产生的事件（供界面显示用，不会被清除）。 */
ImuEvent IMU_LastEvent(void);

/** 事件名（用于串口日志）。 */
const char *IMU_EventName(ImuEvent event);

/**
 * 零位标定：设备静置时调用，采样若干个点取平均，作为 ax/ay 的水平基准。
 * samples 建议 64（每次间隔 10 ms，共约 640 ms）。
 * 返回 false 表示采样期间设备在动，或传感器不在线 —— 此时不采用这次结果。
 */
bool IMU_Calibrate(uint16_t samples);

/** 读取当前零位偏移（调试用）。 */
void IMU_GetOffsets(int16_t *ax, int16_t *ay);

/** 进入睡眠（电流降到约 5 uA），联网省电用。 */
void IMU_Sleep(void);

/** 唤醒（约 60 ms 后输出稳定）。 */
void IMU_Wake(void);

#endif /* IMU_H_ */
