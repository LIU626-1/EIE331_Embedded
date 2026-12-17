/**
 * ext_gesture.c
 *
 * 晃动 + 持续倾斜。只调用 imu.h 里公开的 IMU_Read()，不改 imu.c。
 */

#include "ext_gesture.h"

#include <stdbool.h>
#include <stdint.h>

#include "ext_cfg.h"
#include "imu.h"
#include "timer_tick.h"

/*==============================================================================
 * 内部状态
 *============================================================================*/
static uint32_t s_lastSample = 0U;

static int32_t  s_prevAx = 0;
static int32_t  s_prevAy = 0;
static int32_t  s_prevAz = 0;

static uint8_t  s_shakeHits = 0U;
static uint32_t s_shakeWindowStart = 0U;
static uint32_t s_shakeDoneAt = 0U;
static bool     s_shakeFlag = false;

static ExtDir   s_held = EXT_DIR_NONE;
static ExtDir   s_pendingTilt = EXT_DIR_NONE;

/*
 * "一次倾斜只走一步"的核心状态。
 *
 *   触发一步之后 s_moveArmed 清零：只要还歪着，无论歪多久都不会再走；
 *   两个轴都回到 EXT_TILT_RELEASE 以内（回正）才重新置 1，
 *   下一次倾斜才会再走一步。
 */
static bool     s_moveArmed = true;

/* 当前认定的主轴：0 = X 轴（前后），1 = Y 轴（左右）。带滞回，见下方的轴选择。 */
static uint8_t  s_tiltAxis = 0U;

/*
 * 换方向的"候选"状态。
 *
 * 斜着拿设备时 |ax| 和 |ay| 很接近，噪声会让主方向在两轴之间来回跳。
 * 所以新方向必须先稳定保持 EXT_TILT_SWITCH_MS 才被承认。
 */
static ExtDir   s_candidate = EXT_DIR_NONE;
static uint32_t s_candidateSince = 0U;

/* 甩动相关 */
static int32_t  s_baseAx = 0;
static int32_t  s_baseAy = 0;
static bool     s_baseReady = false;
static bool     s_flickArmed = true;
static uint32_t s_flickDoneAt = 0U;
static uint32_t s_flickSuppressUntil = 0U;
static ExtDir   s_pendingFlick = EXT_DIR_NONE;

static int32_t Abs32(int32_t value)
{
    return (value >= 0) ? value : -value;
}

/* 环形时间比较：now 是否早于 deadline（处理 32 位回绕） */
static bool TimeBefore(uint32_t now, uint32_t deadline)
{
    return ((uint32_t)(now - deadline) >= 0x80000000U);
}

/*==============================================================================
 * 对外接口
 *============================================================================*/
void ExtGesture_Init(void)
{
    s_lastSample = TimerTick_Millis();
    s_prevAx = 0;
    s_prevAy = 0;
    s_prevAz = 0;
    s_shakeHits = 0U;
    s_shakeWindowStart = 0U;
    s_shakeDoneAt = 0U;
    s_shakeFlag = false;
    s_held = EXT_DIR_NONE;
    s_pendingTilt = EXT_DIR_NONE;
    s_moveArmed = true;
    s_tiltAxis = 0U;
    s_candidate = EXT_DIR_NONE;
    s_candidateSince = 0U;

    s_baseAx = 0;
    s_baseAy = 0;
    s_baseReady = false;
    s_flickArmed = true;
    s_flickDoneAt = 0U;
    s_flickSuppressUntil = 0U;
    s_pendingFlick = EXT_DIR_NONE;
}

void ExtGesture_Discard(void)
{
    s_pendingTilt = EXT_DIR_NONE;
    s_pendingFlick = EXT_DIR_NONE;
    s_shakeFlag = false;
    s_shakeHits = 0U;
    s_held = EXT_DIR_NONE;
    s_candidate = EXT_DIR_NONE;

    /*
     * 重开/倒计时刚结束时，手往往还歪着，先不武装：
     * 等玩家真的把设备放平（两轴回到释放阈值以内）才允许第一步。
     */
    s_moveArmed = false;

    /* 当前这一下动作不能立刻又被判成"甩动"，先回落到释放阈值以下再重新武装 */
    s_flickArmed = false;
}

void ExtGesture_Poll(void)
{
    ImuRaw raw;
    uint32_t now;
    int32_t ax;
    int32_t ay;
    int32_t delta;
    ExtDir dir;

    now = TimerTick_Millis();
    if(!TimerTick_Elapsed(s_lastSample, EXT_SHAKE_SAMPLE_MS))
    {
        return;
    }
    s_lastSample = now;

    IMU_Read(&raw);

    /*
     * 安装方向补偿（和 imu.c 保持同一套约定）。
     *
     * 这块板子传感器是倒装 + 轴交叉的，实测：
     *   向右倾 -> 原始 ax 变大      向左倾 -> 原始 ax 变小
     *   向后仰 -> 原始 ay 变小
     *
     * 所以这里把 raw 里的两个轴就地重映射，后面的倾斜/甩动判定一行都不用改：
     *   新 ax（前后）= -原始 ay      后仰为正
     *   新 ay（左右）=  原始 ax      右倾为正
     */
    {
        int16_t rawAx = raw.ax;
        int16_t rawAy = raw.ay;

        raw.ax = (int16_t)(-rawAy);
        raw.ay = rawAx;
    }

    /*================ 晃动：三轴变化量之和超过阈值，短时间内累计若干次 ============*/
    delta = Abs32((int32_t)raw.ax - s_prevAx) +
            Abs32((int32_t)raw.ay - s_prevAy) +
            Abs32((int32_t)raw.az - s_prevAz);

    s_prevAx = raw.ax;
    s_prevAy = raw.ay;
    s_prevAz = raw.az;

    if(delta > EXT_SHAKE_DELTA)
    {
        if(s_shakeHits == 0U)
        {
            s_shakeWindowStart = now;
        }
        if(s_shakeHits < 0xFFU)
        {
            s_shakeHits++;
        }

        if((s_shakeHits >= EXT_SHAKE_COUNT) &&
           (!TimerTick_Elapsed(s_shakeWindowStart, EXT_SHAKE_WINDOW_MS)) &&
           TimerTick_Elapsed(s_shakeDoneAt, EXT_SHAKE_COOLDOWN_MS))
        {
            s_shakeFlag = true;
            s_shakeHits = 0U;
            s_shakeDoneAt = now;
        }
    }
    else if(TimerTick_Elapsed(s_shakeWindowStart, EXT_SHAKE_WINDOW_MS))
    {
        s_shakeHits = 0U;
    }

    /*================ 甩动：相对"慢基线"的瞬态偏离 ============*/
#if EXT_FLICK_ENABLE
    if(!s_baseReady)
    {
        s_baseAx = raw.ax;
        s_baseAy = raw.ay;
        s_baseReady = true;
    }
    else
    {
        /* 低通：时间常数约 8 个采样 = 160 ms，慢慢倾斜时基线会跟上去 */
        s_baseAx += ((int32_t)raw.ax - s_baseAx) / 8;
        s_baseAy += ((int32_t)raw.ay - s_baseAy) / 8;
    }

    {
        int32_t dx = (int32_t)raw.ax - s_baseAx;
        int32_t dy = (int32_t)raw.ay - s_baseAy;
        int32_t adx = Abs32(dx);
        int32_t ady = Abs32(dy);
        int32_t magnitude = adx + ady;

        if((magnitude > EXT_FLICK_DELTA) &&
           s_flickArmed &&
           s_moveArmed &&
           TimerTick_Elapsed(s_flickDoneAt, EXT_FLICK_COOLDOWN_MS))
        {
            s_flickArmed = false;
            s_moveArmed = false;        /* 甩一下也算一步，回正后才能再走 */
            s_flickDoneAt = now;
            s_flickSuppressUntil = now + EXT_FLICK_SUPPRESS_MS;

            if(adx > ady)
            {
                s_pendingFlick = (dx > 0) ? EXT_DIR_DOWN : EXT_DIR_UP;
            }
            else
            {
                s_pendingFlick = (dy > 0) ? EXT_DIR_RIGHT : EXT_DIR_LEFT;
            }
        }
        else if(magnitude < EXT_FLICK_RELEASE)
        {
            s_flickArmed = true;
        }
    }
#endif

    /*================ 倾斜：一次倾斜只走一步，必须回正才能走下一步 ============*/
    ax = raw.ax;
    ay = raw.ay;

    if(TimeBefore(now, s_flickSuppressUntil))
    {
        ax = 0;     /* 刚甩过：本周期不判倾斜，避免一次动作算两步 */
        ay = 0;
    }

    /*
     * 回正解锁。注意要用真实读数判断，不能用上面被清零的 ax/ay，
     * 否则刚甩完的那 400 ms 会被误判成"已经回正"，等于白送一步。
     */
    if((Abs32((int32_t)raw.ax) < EXT_TILT_RELEASE) &&
       (Abs32((int32_t)raw.ay) < EXT_TILT_RELEASE))
    {
        s_moveArmed = true;
        s_held = EXT_DIR_NONE;
        s_candidate = EXT_DIR_NONE;
    }

    dir = EXT_DIR_NONE;

    /*
     * 主轴选择带滞回：只有另一个轴明显更大才换轴。
     * 斜着拿（两轴都 45° 左右）时，纯比大小会被噪声带着来回切，
     * 结果要么方向随机、要么一直判不出稳定方向。
     */
    if(Abs32(ay) > (Abs32(ax) + EXT_TILT_AXIS_MARGIN))
    {
        s_tiltAxis = 1U;                /* 用 Y 轴：左右 */
    }
    else if(Abs32(ax) > (Abs32(ay) + EXT_TILT_AXIS_MARGIN))
    {
        s_tiltAxis = 0U;                /* 用 X 轴：前后 */
    }

    if(s_tiltAxis == 1U)
    {
        if(ay > EXT_TILT_THRESHOLD)
        {
            dir = EXT_DIR_RIGHT;
        }
        else if(ay < -EXT_TILT_THRESHOLD)
        {
            dir = EXT_DIR_LEFT;
        }
    }
    else
    {
        if(ax > EXT_TILT_THRESHOLD)
        {
            dir = EXT_DIR_DOWN;         /* 后仰 */
        }
        else if(ax < -EXT_TILT_THRESHOLD)
        {
            dir = EXT_DIR_UP;           /* 前倾 */
        }
    }

    if((dir == EXT_DIR_NONE) || (!s_moveArmed))
    {
        /* 没有明确方向，或者这一步已经走过（还歪着不放）—— 都当作没动作 */
        s_candidate = EXT_DIR_NONE;
    }
    else if(dir != s_candidate)
    {
        /* 新方向：先当候选，稳定保持 EXT_TILT_SWITCH_MS 才承认 */
        s_candidate = dir;
        s_candidateSince = now;
    }
    else if(TimerTick_Elapsed(s_candidateSince, EXT_TILT_SWITCH_MS))
    {
        s_held = dir;
        s_candidate = EXT_DIR_NONE;
        s_moveArmed = false;            /* 这一步用掉了，回正前不再触发 */
        s_pendingTilt = dir;
    }
}

bool ExtGesture_Shake(void)
{
    bool result = s_shakeFlag;

    s_shakeFlag = false;
    return result;
}

ExtDir ExtGesture_Tilt(void)
{
    ExtDir result = s_pendingTilt;

    s_pendingTilt = EXT_DIR_NONE;
    return result;
}

ExtDir ExtGesture_Flick(void)
{
    ExtDir result = s_pendingFlick;

    s_pendingFlick = EXT_DIR_NONE;
    return result;
}

ExtDir ExtGesture_Held(void)
{
    return s_held;
}
