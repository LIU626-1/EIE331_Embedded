/**
 * imu.c
 *
 * MPU6050 驱动 + 手势判断。
 *
 * 与 HoloCubic 原版的对应关系：
 *   原版 imu.getMotion6(&ax,&ay,&az,&gx,&gy,&gz)  -> IMU_Read()
 *   原版 if(ay>3000 && flag) encoder_diff--       -> IMU_EVENT_NEXT
 *   原版 if(ay<-3000 && flag) encoder_diff++      -> IMU_EVENT_PREV
 *   原版 if(ax>10000) 编码器按下                  -> IMU_EVENT_PRESS/RELEASE
 *
 * 原版的 sample interval 用 millis() 计时，这里用 1 ms 的 TimerTick。
 */

#include "imu.h"

#include <stdbool.h>
#include <stddef.h>

#include "inc/hw_memmap.h"
#include "driverlib/gpio.h"
#include "driverlib/i2c.h"
#include "driverlib/pin_map.h"
#include "driverlib/sysctl.h"

#include "debug_uart.h"
#include "delay.h"
#include "timer_tick.h"

/*==============================================================================
 * 硬件连接
 *============================================================================*/
#define IMU_I2C_BASE        I2C1_BASE
#define IMU_I2C_PERIPH      SYSCTL_PERIPH_I2C1
#define IMU_GPIO_PERIPH     SYSCTL_PERIPH_GPIOA
#define IMU_GPIO_BASE       GPIO_PORTA_BASE
#define IMU_SCL_PIN         GPIO_PIN_6
#define IMU_SDA_PIN         GPIO_PIN_7

/* AD0 接地时为 0x68，接高电平为 0x69 */
#define IMU_I2C_ADDR        0x68U

/*==============================================================================
 * 寄存器
 *============================================================================*/
#define IMU_REG_SMPLRT_DIV      0x19U
#define IMU_REG_CONFIG          0x1AU
#define IMU_REG_GYRO_CONFIG     0x1BU
#define IMU_REG_ACCEL_CONFIG    0x1CU
#define IMU_REG_ACCEL_XOUT_H    0x3BU
#define IMU_REG_PWR_MGMT_1      0x6BU
#define IMU_REG_WHO_AM_I        0x75U

#define IMU_WHO_AM_I_VALUE      0x68U

/*==============================================================================
 * 手势参数
 *============================================================================*/
/* 方向阈值：3000 ≈ 10.5°，与 HoloCubic 原版一致。 */
#define IMU_TILT_THRESHOLD          3000
/* 回中阈值：2600 ≈ 9.1°，只留 1.4° 回差防止临界抖动（原版没有回差）。 */
#define IMU_TILT_REARM_THRESHOLD    2600
/*
 * 确认阈值：越过角度立即触发，不再要求保持时间。
 * 原版是 10000（≈37.6°），但实测这块板子后仰时 ax 只能到 7000 左右，
 * 10000 永远够不到 -> 后仰没反应。降到 6000（≈21°）。
 * 防误触改由 2048 的开局倒计时负责。
 */
#define IMU_CONFIRM_THRESHOLD       6000

/*------------------------------------------------------------------------------
 * 抗振动参数
 *
 * 传感器只是放在外壳里，没有刚性固定。翻转时器件撞击会产生几十毫秒的
 * 加速度尖峰，如果不处理就会被当成一次倾斜手势。
 *
 *   低通滤波：3 旧 + 1 新，等效时间常数约 200 ms，能把单次尖峰压掉大半
 *   保持判定：连续 3 次采样（50 ms × 3 = 150 ms）都超阈值才算数
 *   事件冷却：刚触发过一个事件，300 ms 内不再接受新的方向判定
 *---------------------------------------------------------------------------*/
#define IMU_FILTER_KEEP         3       /* 旧值权重：越大越平滑、越迟钝 */
#define IMU_TILT_HOLD_SAMPLES   3U      /* 连续超阈值的采样次数 */
#define IMU_EVENT_COOLDOWN_MS   300U    /* 事件后的静默期 */

/*
 * 回正门限：az 大于这个值才算"设备摆正了"。
 *
 * 平放时 az ≈ +16000（IMU_SIGN_AZ 已按倒装取反）。
 * 扣屏或翻转过程中 az 会经过 0，直到摆回水平才重新变大。
 * 10000 ≈ 0.61g：与水平面夹角 52° 以内都算摆正，
 * 正常倾斜（10°~20°）时 az 仍有 15000 以上，不受影响。
 */
#define IMU_TILT_LEVEL_AZ       10000

/*
 * 摆正后要连续保持这么久才解锁。
 * 翻转过程中的过渡姿态撑不住这个时间，所以半路不会被误解锁。
 */
#define IMU_LEVEL_STABLE_MS     300U

/* 判定周期 */
#define IMU_JUDGE_INTERVAL_MS       50U

/*
 * 正反判定：屏幕朝下退出应用。
 *   az < -8000  (约 -0.49g，设备翻转超过约 120°) 持续 800 ms -> FACE_DOWN
 *   az > -6000  才算翻回来（2000 回差），避免临界抖动
 */
#define IMU_FACE_DOWN_THRESHOLD     (-8000)
#define IMU_FACE_UP_THRESHOLD       (-6000)
#define IMU_FACE_DOWN_HOLD_MS       800U

/*
 * 安装方向补偿。
 * 装进外壳后如果发现方向反了，把对应的符号改成 -1 即可，不用改逻辑。
 */
#define IMU_SIGN_AX     (+1)
#define IMU_SIGN_AY     (+1)
/* 倒装：正常摆放时 raw.az ≈ -16000，取 -1 翻回来 */
#define IMU_SIGN_AZ     (-1)

/*
 * 轴交换 + ax 取反。
 *
 * 实测（分光玻璃 + 倒装之后）：
 *   向后仰 -> 旧 ay 变负      向前仰 -> 旧 ay 变正
 *   向右仰 -> 旧 ax 变正
 *
 * 也就是说 ay 测的是"前后"、ax 测的是"左右"，两个轴交叉。
 * 目标：后仰 = CONFIRM（ax 为正），右仰 = RIGHT（ay 为正）。
 *
 * 所以新 ax = -旧 ay（后仰时旧 ay 为负，取反变正 -> 触发 CONFIRM）
 *       新 ay = +旧 ax（右仰时 ax 为正 -> RIGHT）
 */
#define IMU_AXIS_SWAP   (1)
#define IMU_SWAP_NEGATE_AX  1   /* 交换的同时把 ax 取反 */

/*==============================================================================
 * 内部状态
 *============================================================================*/
static bool s_present = false;
static bool s_dirArmed = true;          /* 回中后才允许再次触发方向 */
static uint8_t s_lastAxis = 0U;         /* 上次触发用的是哪根轴：0=Y 1=X */

/*
 * 抗振动三件套。
 * 传感器没有刚性固定，翻转落地时的冲击会让加速度计瞬间冲高，
 * 被当成一次手势。下面三个机制一起把这类尖峰挡掉。
 */
static bool     s_filterStarted = false;    /* 低通滤波器是否已初始化 */
static int32_t  s_axFiltered = 0;
static int32_t  s_ayFiltered = 0;
static uint8_t  s_holdAxis = 0U;            /* 当前正在累计的轴：0=无 1=Y 2=X */
static uint8_t  s_holdCount = 0U;           /* 连续超阈值的采样次数 */
static uint32_t s_cooldownMillis = 0U;      /* 上一个事件的时间，用于冷却 */
static uint8_t  s_confirmCount = 0U;        /* 后仰超阈值的连续采样次数 */
static bool     s_needLevel = false;        /* true = 必须回正才允许下一次触发 */
static uint32_t s_levelStart = 0U;          /* 连续满足水平门限的起始时刻，0 = 不满足 */

/*
 * 零位偏移。传感器焊在板子上很难完全水平，平放时 ax/ay 可能已经是几百。
 * 开机标定一次，之后所有读数都减掉这个偏移，判定的中点才是真正水平的。
 */
static int32_t s_offsetAx = 0;
static int32_t s_offsetAy = 0;
static uint32_t s_lastJudgeMillis = 0U;
static ImuEvent s_lastEvent = IMU_EVENT_NONE;
static bool s_confirmReported = false;
static uint32_t s_faceDownStart = 0U;
static bool s_faceDownReported = false;

/*==============================================================================
 * I2C 底层
 *============================================================================*/
static void IMU_I2CInit(uint32_t systemClockHz)
{
    SysCtlPeripheralEnable(IMU_I2C_PERIPH);
    SysCtlPeripheralEnable(IMU_GPIO_PERIPH);

    while(!SysCtlPeripheralReady(IMU_I2C_PERIPH))
    {
    }
    while(!SysCtlPeripheralReady(IMU_GPIO_PERIPH))
    {
    }

    GPIOPinConfigure(GPIO_PA6_I2C1SCL);
    GPIOPinConfigure(GPIO_PA7_I2C1SDA);
    GPIOPinTypeI2CSCL(IMU_GPIO_BASE, IMU_SCL_PIN);
    GPIOPinTypeI2C(IMU_GPIO_BASE, IMU_SDA_PIN);

    /* true = 400 kHz 快速模式 */
    I2CMasterInitExpClk(IMU_I2C_BASE, systemClockHz, true);
}

static bool IMU_WriteReg(uint8_t reg, uint8_t value)
{
    uint32_t guard;

    I2CMasterSlaveAddrSet(IMU_I2C_BASE, IMU_I2C_ADDR, false);

    I2CMasterDataPut(IMU_I2C_BASE, reg);
    I2CMasterControl(IMU_I2C_BASE, I2C_MASTER_CMD_BURST_SEND_START);

    guard = 0U;
    while(I2CMasterBusy(IMU_I2C_BASE) && (guard < 100000U))
    {
        guard++;
    }
    if(guard >= 100000U)
    {
        return false;
    }

    I2CMasterDataPut(IMU_I2C_BASE, value);
    I2CMasterControl(IMU_I2C_BASE, I2C_MASTER_CMD_BURST_SEND_FINISH);

    guard = 0U;
    while(I2CMasterBusy(IMU_I2C_BASE) && (guard < 100000U))
    {
        guard++;
    }

    return (guard < 100000U);
}

static bool IMU_ReadRegs(uint8_t reg, uint8_t *buffer, uint32_t length)
{
    uint32_t index;
    uint32_t guard;

    if((buffer == NULL) || (length == 0U))
    {
        return false;
    }

    /* 先写寄存器地址 */
    I2CMasterSlaveAddrSet(IMU_I2C_BASE, IMU_I2C_ADDR, false);
    I2CMasterDataPut(IMU_I2C_BASE, reg);
    I2CMasterControl(IMU_I2C_BASE, I2C_MASTER_CMD_SINGLE_SEND);

    guard = 0U;
    while(I2CMasterBusy(IMU_I2C_BASE) && (guard < 100000U))
    {
        guard++;
    }
    if(guard >= 100000U)
    {
        return false;
    }

    if(length == 1U)
    {
        I2CMasterSlaveAddrSet(IMU_I2C_BASE, IMU_I2C_ADDR, true);
        I2CMasterControl(IMU_I2C_BASE, I2C_MASTER_CMD_SINGLE_RECEIVE);

        guard = 0U;
        while(I2CMasterBusy(IMU_I2C_BASE) && (guard < 100000U))
        {
            guard++;
        }
        if(guard >= 100000U)
        {
            return false;
        }

        buffer[0] = (uint8_t)I2CMasterDataGet(IMU_I2C_BASE);
        return true;
    }

    I2CMasterSlaveAddrSet(IMU_I2C_BASE, IMU_I2C_ADDR, true);
    I2CMasterControl(IMU_I2C_BASE, I2C_MASTER_CMD_BURST_RECEIVE_START);

    for(index = 0U; index < length; index++)
    {
        if(index > 0U)
        {
            if((index + 1U) == length)
            {
                I2CMasterControl(IMU_I2C_BASE,
                                 I2C_MASTER_CMD_BURST_RECEIVE_FINISH);
            }
            else
            {
                I2CMasterControl(IMU_I2C_BASE,
                                 I2C_MASTER_CMD_BURST_RECEIVE_CONT);
            }
        }

        guard = 0U;
        while(I2CMasterBusy(IMU_I2C_BASE) && (guard < 100000U))
        {
            guard++;
        }
        if(guard >= 100000U)
        {
            return false;
        }

        buffer[index] = (uint8_t)I2CMasterDataGet(IMU_I2C_BASE);
    }

    return true;
}

/*==============================================================================
 * 对外接口
 *============================================================================*/
bool IMU_Init(uint32_t systemClockHz)
{
    uint8_t identity = 0U;
    uint8_t powerManagement = 0U;

    s_present = false;
    s_dirArmed = true;
    s_lastJudgeMillis = 0U;
    s_lastEvent = IMU_EVENT_NONE;
    s_confirmReported = false;
    s_faceDownStart = 0U;
    s_faceDownReported = false;

    IMU_I2CInit(systemClockHz);
    Delay_Ms(50U);

    /* 先读 WHO_AM_I，确认总线上真的有芯片，避免后面一路超时 */
    if(!IMU_ReadRegs(IMU_REG_WHO_AM_I, &identity, 1U))
    {
        return false;
    }
    /*
     * 放宽到整个同系列：MPU6050=0x68、MPU6500=0x70、MPU9250=0x71/0x73。
     * 这些芯片的 ACCEL_XOUT_H 起始地址和 ID 之外的寄存器布局与 6050 兼容，
     * 手势逻辑可以直接用。原来只认 0x68，买到兼容片会静默失败、无从排查。
     */
    Debug_Printf("[IMU] WHO_AM_I=0x%02X\r\n", (unsigned int)identity);

    if((identity != 0x68U) && (identity != 0x70U) &&
       (identity != 0x71U) && (identity != 0x73U))
    {
        Debug_Write("[IMU] unsupported chip id\r\n");
        return false;
    }

    /* 唤醒：退出休眠，时钟源用 X 轴陀螺 PLL */
    if(!IMU_ReadRegs(IMU_REG_PWR_MGMT_1, &powerManagement, 1U))
    {
        return false;
    }
    powerManagement = (uint8_t)((powerManagement & 0xF8U) | 0x01U);
    (void)IMU_WriteReg(IMU_REG_PWR_MGMT_1, powerManagement);
    Delay_Ms(50U);

    /* 采样率 1 kHz / (1+9) = 100 Hz；DLPF 44 Hz */
    (void)IMU_WriteReg(IMU_REG_SMPLRT_DIV, 9U);
    (void)IMU_WriteReg(IMU_REG_CONFIG, 0x03U);

    /* 陀螺 ±250 dps，加速度 ±2g（与原版手势阈值对应） */
    (void)IMU_WriteReg(IMU_REG_GYRO_CONFIG, 0x00U);
    (void)IMU_WriteReg(IMU_REG_ACCEL_CONFIG, 0x00U);

    Delay_Ms(20U);

    s_present = true;
    s_lastJudgeMillis = TimerTick_Millis();

    return true;
}

bool IMU_IsPresent(void)
{
    return s_present;
}

/*
 * 睡眠 / 唤醒：给"联网省电"用。
 * MPU6050 睡眠后电流从约 3.9 mA 降到 5 uA。
 */
void IMU_Sleep(void)
{
    uint8_t value;

    if(!s_present)
    {
        return;
    }

    if(IMU_ReadRegs(IMU_REG_PWR_MGMT_1, &value, 1U))
    {
        value |= 0x40U;                 /* bit6 = SLEEP */
        (void)IMU_WriteReg(IMU_REG_PWR_MGMT_1, value);
    }
}

void IMU_Wake(void)
{
    uint8_t value;

    if(!s_present)
    {
        return;
    }

    if(IMU_ReadRegs(IMU_REG_PWR_MGMT_1, &value, 1U))
    {
        value &= (uint8_t)(~0x40U);
        (void)IMU_WriteReg(IMU_REG_PWR_MGMT_1, value);
    }

    Delay_Ms(60U);                      /* 唤醒后等输出稳定 */
}

void IMU_Read(ImuRaw *raw)
{
    uint8_t data[14];

    if(raw == NULL)
    {
        return;
    }

    raw->ax = 0;
    raw->ay = 0;
    raw->az = 0;
    raw->gx = 0;
    raw->gy = 0;
    raw->gz = 0;

    if(!s_present)
    {
        return;
    }

    if(!IMU_ReadRegs(IMU_REG_ACCEL_XOUT_H, data, 14U))
    {
        return;
    }

    raw->ax = (int16_t)((((uint16_t)data[0] << 8U) | (uint16_t)data[1]));
    raw->ay = (int16_t)((((uint16_t)data[2] << 8U) | (uint16_t)data[3]));
    raw->az = (int16_t)((((uint16_t)data[4] << 8U) | (uint16_t)data[5]));
    raw->gx = (int16_t)((((uint16_t)data[8] << 8U) | (uint16_t)data[9]));
    raw->gy = (int16_t)((((uint16_t)data[10] << 8U) | (uint16_t)data[11]));
    raw->gz = (int16_t)((((uint16_t)data[12] << 8U) | (uint16_t)data[13]));

    /* 减掉零位偏移，让"平放"对应 ax=0 / ay=0 */
    raw->ax = (int16_t)((int32_t)raw->ax - s_offsetAx);
    raw->ay = (int16_t)((int32_t)raw->ay - s_offsetAy);
}

bool IMU_Calibrate(uint16_t samples)
{
    int32_t sumAx = 0;
    int32_t sumAy = 0;
    int32_t minAx = 32767;
    int32_t maxAx = -32768;
    int32_t minAy = 32767;
    int32_t maxAy = -32768;
    uint16_t index;
    uint8_t data[14];

    if(!s_present || (samples < 8U))
    {
        return false;
    }

    /* 直接读原始寄存器，不经过 IMU_Read 的偏移补偿 */
    for(index = 0U; index < samples; index++)
    {
        if(!IMU_ReadRegs(IMU_REG_ACCEL_XOUT_H, data, 14U))
        {
            return false;
        }

        {
            int32_t ax = (int16_t)((((uint16_t)data[0] << 8U) | (uint16_t)data[1]));
            int32_t ay = (int16_t)((((uint16_t)data[2] << 8U) | (uint16_t)data[3]));

            sumAx += ax;
            sumAy += ay;
            if(ax < minAx) { minAx = ax; }
            if(ax > maxAx) { maxAx = ax; }
            if(ay < minAy) { minAy = ay; }
            if(ay > maxAy) { maxAy = ay; }
        }

        Delay_Ms(10U);
    }

    /* 采样期间设备在动的话，跨度会很大，这次标定作废 */
    if(((maxAx - minAx) > 3000) || ((maxAy - minAy) > 3000))
    {
        return false;
    }

    s_offsetAx = sumAx / (int32_t)samples;
    s_offsetAy = sumAy / (int32_t)samples;

    Debug_Printf("[IMU] zero offset ax=%d ay=%d\r\n",
                 (int)s_offsetAx, (int)s_offsetAy);

    return true;
}

void IMU_GetOffsets(int16_t *ax, int16_t *ay)
{
    if(ax != NULL)
    {
        *ax = (int16_t)s_offsetAx;
    }
    if(ay != NULL)
    {
        *ay = (int16_t)s_offsetAy;
    }
}

ImuEvent IMU_Update(void)
{
    ImuRaw raw;
    ImuEvent event = IMU_EVENT_NONE;
    int32_t ax;
    int32_t ay;
    int32_t az;
    int32_t absAx;
    int32_t absAy;
    uint32_t now;

    if(!s_present)
    {
        return IMU_EVENT_NONE;
    }

    if(!TimerTick_Elapsed(s_lastJudgeMillis, IMU_JUDGE_INTERVAL_MS))
    {
        return IMU_EVENT_NONE;
    }
    now = TimerTick_Millis();
    s_lastJudgeMillis = now;

    IMU_Read(&raw);

    ax = (int32_t)raw.ax * IMU_SIGN_AX;
    ay = (int32_t)raw.ay * IMU_SIGN_AY;

#if (IMU_AXIS_SWAP != 0)
    {
        int32_t tmp = ax;

#if (IMU_SWAP_NEGATE_AX != 0)
        ax = -ay;           /* 新前后轴 = -旧左右轴（后仰为正 -> CONFIRM） */
#else
        ax = ay;
#endif
        ay = tmp;           /* 新左右轴 = 旧前后轴（右仰为正 -> RIGHT） */
    }
#endif

    /*
     * 姿态门禁用的 az。
     * 平放时约 ±16000，翻转过程中会经过 0 —— 用它判断"设备是不是基本放平了"。
     */
    az = (int32_t)raw.az * IMU_SIGN_AZ;

    /* ---- 一阶低通：把振动尖峰压掉（3 旧 + 1 新） ---- */
    if(!s_filterStarted)
    {
        s_axFiltered = ax;
        s_ayFiltered = ay;
        s_filterStarted = true;
    }
    else
    {
        s_axFiltered = ((s_axFiltered * IMU_FILTER_KEEP) + ax) /
                       (IMU_FILTER_KEEP + 1);
        s_ayFiltered = ((s_ayFiltered * IMU_FILTER_KEEP) + ay) /
                       (IMU_FILTER_KEEP + 1);
    }
    ax = s_axFiltered;
    ay = s_ayFiltered;

    absAx = (ax >= 0) ? ax : -ax;
    absAy = (ay >= 0) ? ay : -ay;

    /*
     * 回正解锁：触发过动作之后，必须"摆正并保持一段时间"才允许下一次触发。
     *
     * 只判断 az 门限还不够：翻转过程中 az 可能瞬间冲过门限，
     * 于是加了稳定时间 —— 连续满足门限 500 ms 才真正解锁。
     * 翻转的过渡姿态撑不住 500 ms，所以半路不会被解锁。
     * 正常翻页时设备一直水平，az 始终满足，锁在下一次采样就解开，不影响手感。
     */
    if(az > IMU_TILT_LEVEL_AZ)
    {
        if(s_levelStart == 0U)
        {
            s_levelStart = now;         /* 刚开始摆正，开始计时 */
        }
        else if(s_needLevel &&
                TimerTick_Elapsed(s_levelStart, IMU_LEVEL_STABLE_MS))
        {
            s_needLevel = false;        /* 摆正且稳住够久 -> 解锁 */
        }
    }
    else
    {
        s_levelStart = 0U;              /* 又歪了，计时作废 */
    }

    /*
     * ---- 四方向 ----------------------------------------------------------
     * 三个前提同时满足才算手势：
     *   1) 上一次动作之后已经回正（s_needLevel 为假）
     *   2) 不在事件冷却期内
     *   3) 连续 150 ms 都超阈值
     */
    if((!s_needLevel) && s_dirArmed &&
       TimerTick_Elapsed(s_cooldownMillis, IMU_EVENT_COOLDOWN_MS))
    {
        uint8_t axis = 0U;

        if((absAy > IMU_TILT_THRESHOLD) && (absAy >= absAx))
        {
            axis = 1U;                          /* Y 轴：左右 */
        }
        else if((absAx > IMU_TILT_THRESHOLD) && (absAx > absAy))
        {
            axis = 2U;                          /* X 轴：前后 */
        }

        if(axis == 0U)
        {
            s_holdAxis = 0U;                    /* 回中：清零累计 */
            s_holdCount = 0U;
        }
        else if(axis == s_holdAxis)
        {
            if(s_holdCount < 255U)
            {
                s_holdCount++;
            }
        }
        else
        {
            s_holdAxis = axis;                  /* 换了一根轴，重新累计 */
            s_holdCount = 1U;
        }

        if((s_holdAxis != 0U) && (s_holdCount >= IMU_TILT_HOLD_SAMPLES))
        {
            s_holdAxis = 0U;
            s_holdCount = 0U;
            s_dirArmed = false;
            s_cooldownMillis = now;

            if(axis == 1U)
            {
                s_lastAxis = 0U;
                event = (ay > 0) ? IMU_EVENT_RIGHT : IMU_EVENT_LEFT;
            }
            else
            {
                s_lastAxis = 1U;
                event = (ax > 0) ? IMU_EVENT_DOWN : IMU_EVENT_UP;
            }

            Debug_Printf("[IMU] %s ay=%d ax=%d\r\n",
                         IMU_EventName(event), (int)ay, (int)ax);
        }
    }
    else
    {
        /* 冷却期内：不要累计，避免冷却一结束立刻误触发 */
        s_holdAxis = 0U;
        s_holdCount = 0U;
    }

    /*
     * 只需"触发过的那一根轴"回到中位即可解锁。
     * 原来是两轴都要回中，稍微歪着就永远解锁不了 —— 这是"一直不翻页"的主因。
     */
    if(s_lastAxis == 0)
    {
        if(absAy < IMU_TILT_REARM_THRESHOLD)
        {
            s_dirArmed = true;
        }
    }
    else
    {
        if(absAx < IMU_TILT_REARM_THRESHOLD)
        {
            s_dirArmed = true;
        }
    }

    /* ---- 确认：后仰超过阈值并保持 2 次采样（100 ms）才触发 ---- */
    if(ax > IMU_CONFIRM_THRESHOLD)
    {
        if(s_confirmCount < 255U)
        {
            s_confirmCount++;
        }

        if((s_confirmCount >= 2U) && (!s_confirmReported))
        {
            s_confirmReported = true;
            s_cooldownMillis = now;
            if(event == IMU_EVENT_NONE)
            {
                event = IMU_EVENT_CONFIRM;
            }
        }
    }
    else
    {
        s_confirmCount = 0U;
        s_confirmReported = false;
    }

    /* ---- 屏幕朝下：保持 800 ms 触发一次，用于退出应用 ---- */
    /* az 在函数开头已经按安装方向取过号，这里直接用 */
    if(az < IMU_FACE_DOWN_THRESHOLD)
    {
        if(s_faceDownStart == 0U)
        {
            s_faceDownStart = now;
        }
        else if(!s_faceDownReported &&
                TimerTick_Elapsed(s_faceDownStart, IMU_FACE_DOWN_HOLD_MS))
        {
            s_faceDownReported = true;
            s_cooldownMillis = now;         /* 扣屏之后静默一段时间，避免落地震动误触发 */
            s_needLevel = true;
            s_levelStart = 0U;
            if(event == IMU_EVENT_NONE)
            {
                event = IMU_EVENT_FACE_DOWN;
            }
        }
    }
    else if(az > IMU_FACE_UP_THRESHOLD)
    {
        /* 翻回来（带回差）才复位，避免临界抖动反复触发 */
        s_faceDownStart = 0U;
        s_faceDownReported = false;
    }

    if(event != IMU_EVENT_NONE)
    {
        s_lastEvent = event;
    }

    return event;
}

const char *IMU_EventName(ImuEvent event)
{
    switch(event)
    {
        case IMU_EVENT_LEFT:    return "LEFT";
        case IMU_EVENT_RIGHT:   return "RIGHT";
        case IMU_EVENT_UP:      return "UP";
        case IMU_EVENT_DOWN:    return "DOWN";
        case IMU_EVENT_CONFIRM: return "CONFIRM";
        case IMU_EVENT_FACE_DOWN: return "FACE_DOWN";
        default:                return "NONE";
    }
}

ImuEvent IMU_LastEvent(void)
{
    return s_lastEvent;
}
