/**
 * st7789.c
 *
 * ST7789 240x240 IPS 屏驱动。
 *
 * 本文件同时包含两种"传输层"，用 ST7789_USE_BITBANG 切换：
 *
 *   ST7789_USE_BITBANG = 1  软件模拟 SPI（逐位翻转 GPIO）
 *                           —— 完全照搬厂家例程 LCD_Writ_Bus 的时序，
 *                              每个字节一次片选，不依赖 TM4C 的 SSI 外设。
 *                              用来判断"到底是 SSI 配错了还是硬件有问题"。
 *
 *   ST7789_USE_BITBANG = 0  硬件 SSI（SPI3），速度快，通过后再切回来。
 *
 * 无论哪种模式，初始化序列都取自厂家 ZJY154T-PG04 例程，顺序一致。
 */

#include "st7789.h"

#include <stdbool.h>
#include <stddef.h>

#include "inc/hw_memmap.h"
#include "inc/hw_types.h"
#include "inc/hw_ssi.h"
#include "driverlib/gpio.h"
#include "driverlib/pin_map.h"
#include "driverlib/pwm.h"
#include "driverlib/ssi.h"
#include "driverlib/sysctl.h"

#include "delay.h"
#include "font5x7.h"

/*==============================================================================
 * 调试开关
 *============================================================================*/
/*
 * 传输层选择：
 *   1 = 软件模拟 SPI（逐位翻转 GPIO）。屏完全没反应、需要排除 SSI 时用。
 *   0 = 硬件 SSI（SPI3）。正常模式，速度快十倍。
 *
 * 如果切到 0 之后屏幕反而不亮，说明 SSI 配置有问题，切回 1 继续排查。
 */
#define ST7789_USE_BITBANG      0

/*
 * 硬件 SSI 时钟。
 * TM4C123 的 SSI 上限是 25 MHz；80 MHz 系统时钟下 20 MHz 是能稳定配出来的最高档
 * （CPSDVSR=2, SCR=1 -> 80/(2*2) = 20 MHz）。
 * 满帧 240*240*16 bit = 921600 bit，20 MHz 下约 46 ms。
 */
#define ST7789_SPI_HZ           20000000U

/*==============================================================================
 * 硬件连接
 *============================================================================*/
#define ST7789_PORTD_BASE       GPIO_PORTD_BASE
#define ST7789_SCLK_PIN         GPIO_PIN_0          /* PD0 */
#define ST7789_MOSI_PIN         GPIO_PIN_3          /* PD3 */

#define ST7789_CS_PERIPH        SYSCTL_PERIPH_GPIOB
#define ST7789_CS_BASE          GPIO_PORTB_BASE
#define ST7789_CS_PIN           GPIO_PIN_1          /* PB1 */

#define ST7789_DC_PERIPH        SYSCTL_PERIPH_GPIOC
#define ST7789_DC_BASE          GPIO_PORTC_BASE
#define ST7789_DC_PIN           GPIO_PIN_6          /* PC6 */

#define ST7789_RST_PERIPH       SYSCTL_PERIPH_GPIOE
#define ST7789_RST_BASE         GPIO_PORTE_BASE
#define ST7789_RST_PIN          GPIO_PIN_5          /* PE5 */

#define ST7789_BL_PERIPH        SYSCTL_PERIPH_GPIOE
#define ST7789_BL_BASE          GPIO_PORTE_BASE
#define ST7789_BL_PIN           GPIO_PIN_4          /* PE4 */
#define ST7789_BL_PWM_BASE      PWM0_BASE
#define ST7789_BL_PWM_GEN       PWM_GEN_2
#define ST7789_BL_PWM_OUT       PWM_OUT_4
#define ST7789_BL_PWM_BIT       PWM_OUT_4_BIT
#define ST7789_BL_PWM_PERIOD    1023U

/*==============================================================================
 * ST7789 指令
 *============================================================================*/
#define CMD_SLPOUT      0x11U
#define CMD_NORON       0x13U
#define CMD_INVON       0x21U
#define CMD_DISPON      0x29U
#define CMD_CASET       0x2AU
#define CMD_RASET       0x2BU
#define CMD_RAMWR       0x2CU
#define CMD_MADCTL      0x36U
#define CMD_COLMOD      0x3AU
#define CMD_PORCTRL     0xB2U
#define CMD_GCTRL       0xB7U
#define CMD_VCOMS       0xBBU
#define CMD_VDVVRHEN    0xC2U
#define CMD_VRHS        0xC3U
#define CMD_VDVS        0xC4U
#define CMD_FRCTRL2     0xC6U
#define CMD_PWCTRL1     0xD0U
#define CMD_PVGAMCTRL   0xE0U
#define CMD_NVGAMCTRL   0xE1U

/*
 * MADCTL：显示方向 / 镜像，由屏幕控制器硬件完成，CPU 和内存零开销。
 *
 *   bit7 MY = 0x80   垂直翻转（会顺带触发 80 行偏移，见下面的 ST7789_ROW_OFFSET）
 *   bit6 MX = 0x40   水平翻转
 *   bit5 MV = 0x20   行列交换（90°，会改变坐标空间，别乱用）
 *
 *   0x00  正常
 *   0x40  左右镜像
 *   0x80  上下镜像   ← 当前（分光玻璃单次反射）
 *   0xC0  180° 旋转 = 中心对称
 *
 * 翻转是异或关系：180°(MX+MY) 再叠一次水平翻转(MX) = 只剩 MY。
 */
#define ST7789_MADCTL_VALUE     0x80U

/*
 * 行地址偏移，只在开了 MY（垂直翻转）时生效。
 *
 * ST7789 的显存是 240x320，这块 1.54" 面板只露出前 240 行（0..239）。
 * MY 位让行地址"绕 320 行"翻转（物理行 = 319 - 地址），
 * 如果不补偏移，画面会整体下移 80 行，看起来就是"翻了一半"。
 *
 * 补 80 之后：地址 = y + 80 → 物理行 = 319 - (y+80) = 239 - y，
 * 正好是绕可见窗口中心翻转。
 *
 * MX（水平翻转）不需要偏移：列宽 240 和显存列数一致。
 */
#if ((ST7789_MADCTL_VALUE & 0x80U) != 0U)
#define ST7789_ROW_OFFSET       80U
#else
#define ST7789_ROW_OFFSET       0U
#endif

static uint8_t s_backlightPercent = 0xFFU;

/*==============================================================================
 * 传输层
 *============================================================================*/
#if ST7789_USE_BITBANG

/* 软件模拟 SPI 每一位之间的少量延时，给长杜邦线的上升沿留出裕量。 */
#define ST7789_BIT_DELAY_LOOPS  3U

static void ST7789_BitDelay(void)
{
    volatile uint32_t index;

    for(index = 0U; index < ST7789_BIT_DELAY_LOOPS; index++)
    {
    }
}

/* 软件模拟 SPI：拉低时钟 -> 摆数据 -> 拉高时钟（上升沿锁存），高位先出。 */
static void ST7789_BitBangByte(uint8_t value)
{
    uint8_t bit;

    for(bit = 0U; bit < 8U; bit++)
    {
        GPIOPinWrite(ST7789_PORTD_BASE, ST7789_SCLK_PIN, 0U);

        if((value & 0x80U) != 0U)
        {
            GPIOPinWrite(ST7789_PORTD_BASE, ST7789_MOSI_PIN, ST7789_MOSI_PIN);
        }
        else
        {
            GPIOPinWrite(ST7789_PORTD_BASE, ST7789_MOSI_PIN, 0U);
        }

        value = (uint8_t)(value << 1U);
        ST7789_BitDelay();

        GPIOPinWrite(ST7789_PORTD_BASE, ST7789_SCLK_PIN, ST7789_SCLK_PIN);
        ST7789_BitDelay();
    }
}

static void ST7789_TransportInit(uint32_t systemClockHz)
{
    (void)systemClockHz;

    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOD);
    while(!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOD))
    {
    }

    /* 两个脚都当普通输出用 —— 不发 SSI 功能复用，彻底绕开 SSI 外设 */
    GPIOPinTypeGPIOOutput(ST7789_PORTD_BASE,
                          ST7789_SCLK_PIN | ST7789_MOSI_PIN);
    GPIOPinWrite(ST7789_PORTD_BASE, ST7789_SCLK_PIN, 0U);
    GPIOPinWrite(ST7789_PORTD_BASE, ST7789_MOSI_PIN, 0U);
}

#else

static void ST7789_TransportInit(uint32_t systemClockHz)
{
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOD);
    SysCtlPeripheralEnable(SYSCTL_PERIPH_SSI3);

    while(!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOD))
    {
    }
    while(!SysCtlPeripheralReady(SYSCTL_PERIPH_SSI3))
    {
    }

    GPIOPinConfigure(GPIO_PD0_SSI3CLK);
    GPIOPinConfigure(GPIO_PD3_SSI3TX);
    GPIOPinTypeSSI(ST7789_PORTD_BASE, ST7789_SCLK_PIN | ST7789_MOSI_PIN);

    SSIDisable(SSI3_BASE);
    SSIConfigSetExpClk(SSI3_BASE, systemClockHz,
                       SSI_FRF_MOTO_MODE_0, SSI_MODE_MASTER,
                       ST7789_SPI_HZ, 8U);
    SSIEnable(SSI3_BASE);
}

/* 硬件模式下仍然是"一个字节一次片选"，和厂家例程的行为保持一致。 */
static void ST7789_BitBangByte(uint8_t value)
{
    uint32_t dummy;

    while(SSIDataPutNonBlocking(SSI3_BASE, (uint32_t)value) == 0)
    {
    }
    while(SSIBusy(SSI3_BASE))
    {
    }
    while(SSIDataGetNonBlocking(SSI3_BASE, &dummy))
    {
    }
}

#endif /* ST7789_USE_BITBANG */

/*==============================================================================
 * 片选 / 数据命令切换 / 写一个字节
 *============================================================================*/
static void ST7789_Select(void)
{
    GPIOPinWrite(ST7789_CS_BASE, ST7789_CS_PIN, 0U);
}

static void ST7789_Deselect(void)
{
    GPIOPinWrite(ST7789_CS_BASE, ST7789_CS_PIN, ST7789_CS_PIN);
}

static void ST7789_SetCommandMode(void)
{
    GPIOPinWrite(ST7789_DC_BASE, ST7789_DC_PIN, 0U);
}

static void ST7789_SetDataMode(void)
{
    GPIOPinWrite(ST7789_DC_BASE, ST7789_DC_PIN, ST7789_DC_PIN);
}

/* 一个字节 = 一次完整的片选（与厂家 LCD_Writ_Bus 一致，用于指令和少量参数）。 */
static void ST7789_WriteByte(uint8_t value)
{
    ST7789_Select();
    ST7789_BitBangByte(value);
    ST7789_Deselect();
}

/*
 * 像素数据快速通道
 * ---------------------------------------------------------------
 * 原来每发一个字节都要：拉低 CS → 塞 FIFO → 等发空 → 拉高 CS。
 * SSI 本身有 8 级 FIFO，这种写法一级都没用上，一帧要 ~75 ms。
 *
 * 改成：一次片选，连续往 FIFO 里灌，只有 FIFO 满时才等，最后统一收尾。
 * 时序完全一致（高位先发、字节在 SCLK 上升沿被锁存），只是不再"一字一停"。
 */
static void ST7789_BeginPixels(void)
{
    ST7789_Select();
    ST7789_SetDataMode();
}

static void ST7789_EndPixels(void)
{
#if !ST7789_USE_BITBANG
    {
        uint32_t dummy;

        while(SSIBusy(SSI3_BASE))
        {
        }
        while(SSIDataGetNonBlocking(SSI3_BASE, &dummy))
        {
        }
    }
#endif
    ST7789_Deselect();
}

static void ST7789_PutByte(uint8_t value)
{
#if ST7789_USE_BITBANG
    ST7789_BitBangByte(value);
#else
    static uint32_t drainCounter = 0U;

    /*
     * 直接读写 SSI 寄存器，绕开 driverlib 的函数调用。
     * 每字节省下 20-30 个周期，在 50 MHz 下就是每字节 0.5 us 的差别。
     */
    while((HWREG(SSI3_BASE + SSI_O_SR) & SSI_SR_TNF) == 0U)
    {
    }
    HWREG(SSI3_BASE + SSI_O_DR) = (uint32_t)value;

    /* 每 16 字节清一次接收 FIFO，避免它溢出（数据不需要，丢掉即可） */
    drainCounter++;
    if((drainCounter & 15U) == 0U)
    {
        while((HWREG(SSI3_BASE + SSI_O_SR) & SSI_SR_RNE) != 0U)
        {
            (void)HWREG(SSI3_BASE + SSI_O_DR);
        }
    }
#endif
}

static void ST7789_WriteCommand(uint8_t command)
{
    ST7789_SetCommandMode();
    ST7789_WriteByte(command);
    ST7789_SetDataMode();
}

static void ST7789_WriteData(const uint8_t *data, uint32_t length)
{
    uint32_t index;

    if(data == NULL)
    {
        return;
    }

    ST7789_SetDataMode();
    for(index = 0U; index < length; index++)
    {
        ST7789_WriteByte(data[index]);
    }
}

static void ST7789_CommandWithData(uint8_t command,
                                   const uint8_t *data,
                                   uint32_t length)
{
    ST7789_WriteCommand(command);
    ST7789_WriteData(data, length);
}

/* 连续写同一个颜色（像素数据走快速通道）。 */
static void ST7789_WriteColorRun(uint16_t color, uint32_t count)
{
    uint8_t highByte = (uint8_t)(color >> 8U);
    uint8_t lowByte = (uint8_t)color;

    ST7789_BeginPixels();

    while(count > 0U)
    {
        ST7789_PutByte(highByte);
        ST7789_PutByte(lowByte);
        count--;
    }

    ST7789_EndPixels();
}

/*==============================================================================
 * 复位与初始化
 *============================================================================*/
static void ST7789_HardwareReset(void)
{
    /* 厂家例程：RES 低 100 ms，高 100 ms */
    GPIOPinWrite(ST7789_RST_BASE, ST7789_RST_PIN, 0U);
    Delay_Ms(100U);
    GPIOPinWrite(ST7789_RST_BASE, ST7789_RST_PIN, ST7789_RST_PIN);
    Delay_Ms(100U);
}

void ST7789_BacklightInit(void)
{
    SysCtlPeripheralEnable(ST7789_BL_PERIPH);
    SysCtlPeripheralEnable(SYSCTL_PERIPH_PWM0);

    while(!SysCtlPeripheralReady(ST7789_BL_PERIPH))
    {
    }
    while(!SysCtlPeripheralReady(SYSCTL_PERIPH_PWM0))
    {
    }

    SysCtlPWMClockSet(SYSCTL_PWMDIV_1);

    GPIOPinConfigure(GPIO_PE4_M0PWM4);
    GPIOPinTypePWM(ST7789_BL_BASE, ST7789_BL_PIN);

    PWMGenConfigure(ST7789_BL_PWM_BASE, ST7789_BL_PWM_GEN,
                    PWM_GEN_MODE_DOWN | PWM_GEN_MODE_NO_SYNC);
    PWMGenPeriodSet(ST7789_BL_PWM_BASE, ST7789_BL_PWM_GEN,
                    ST7789_BL_PWM_PERIOD);
    PWMPulseWidthSet(ST7789_BL_PWM_BASE, ST7789_BL_PWM_OUT, 0U);
    PWMOutputState(ST7789_BL_PWM_BASE, ST7789_BL_PWM_BIT, true);
    PWMGenEnable(ST7789_BL_PWM_BASE, ST7789_BL_PWM_GEN);

    s_backlightPercent = 0U;
}

void ST7789_SetBacklight(uint8_t percent)
{
    uint32_t width;

    if(percent == s_backlightPercent)
    {
        return;
    }
    if(percent > 100U)
    {
        percent = 100U;
    }

    width = ((uint32_t)percent * (uint32_t)percent *
             ST7789_BL_PWM_PERIOD) / 10000U;

    PWMPulseWidthSet(ST7789_BL_PWM_BASE, ST7789_BL_PWM_OUT, width);
    s_backlightPercent = percent;
}

/*
 * 面板睡眠 / 唤醒。
 * SLPIN 之后显示驱动大部分电路关断，GRAM 内容保留，唤醒后不用重画。
 */
void ST7789_SetSleep(bool sleep)
{
    if(sleep)
    {
        ST7789_WriteCommand(0x10U);         /* SLPIN */
    }
    else
    {
        ST7789_WriteCommand(0x11U);         /* SLPOUT */
        Delay_Ms(120U);                     /* 手册要求 120 ms */
    }
}

void ST7789_Init(uint32_t systemClockHz)
{
    /* ---- 厂家 ZJY154T-PG04 初始化参数 ---- */
    static const uint8_t porch[] = {0x0CU, 0x0CU, 0x00U, 0x33U, 0x33U};
    static const uint8_t gate[] = {0x35U};
    static const uint8_t vcom[] = {0x32U};
    static const uint8_t vdvVrhEn[] = {0x01U};
    static const uint8_t vrh[] = {0x15U};
    static const uint8_t vdv[] = {0x20U};
    static const uint8_t frameRate[] = {0x0FU};
    static const uint8_t power[] = {0xA4U, 0xA1U};
    static const uint8_t colorMode[] = {0x05U};
    static const uint8_t memoryAccess[] = {ST7789_MADCTL_VALUE};
    static const uint8_t gammaP[] =
    {
        0xD0U, 0x08U, 0x0EU, 0x09U, 0x09U, 0x05U, 0x31U,
        0x33U, 0x48U, 0x17U, 0x14U, 0x15U, 0x31U, 0x34U
    };
    static const uint8_t gammaN[] =
    {
        0xD0U, 0x08U, 0x0EU, 0x09U, 0x09U, 0x15U, 0x31U,
        0x33U, 0x48U, 0x17U, 0x14U, 0x15U, 0x31U, 0x34U
    };

    /* ---- GPIO ---- */
    SysCtlPeripheralEnable(ST7789_CS_PERIPH);
    SysCtlPeripheralEnable(ST7789_DC_PERIPH);
    SysCtlPeripheralEnable(ST7789_RST_PERIPH);

    while(!SysCtlPeripheralReady(ST7789_CS_PERIPH))
    {
    }
    while(!SysCtlPeripheralReady(ST7789_DC_PERIPH))
    {
    }
    while(!SysCtlPeripheralReady(ST7789_RST_PERIPH))
    {
    }

    ST7789_TransportInit(systemClockHz);

    GPIOPinTypeGPIOOutput(ST7789_CS_BASE, ST7789_CS_PIN);
    GPIOPinTypeGPIOOutput(ST7789_DC_BASE, ST7789_DC_PIN);
    GPIOPinTypeGPIOOutput(ST7789_RST_BASE, ST7789_RST_PIN);

    ST7789_Deselect();
    ST7789_SetDataMode();
    GPIOPinWrite(ST7789_RST_BASE, ST7789_RST_PIN, ST7789_RST_PIN);

    /* ---- 背光先关着，避免初始化途中闪白 ---- */
    ST7789_BacklightInit();

    ST7789_HardwareReset();

    /* ---- 初始化序列（顺序与厂家例程完全一致） ---- */
    ST7789_WriteCommand(CMD_SLPOUT);
    Delay_Ms(120U);

    ST7789_CommandWithData(CMD_MADCTL, memoryAccess, 1U);
    ST7789_CommandWithData(CMD_COLMOD, colorMode, 1U);

    ST7789_CommandWithData(CMD_PORCTRL, porch, (uint32_t)sizeof(porch));
    ST7789_CommandWithData(CMD_GCTRL, gate, (uint32_t)sizeof(gate));
    ST7789_CommandWithData(CMD_VCOMS, vcom, (uint32_t)sizeof(vcom));
    ST7789_CommandWithData(CMD_VDVVRHEN, vdvVrhEn, (uint32_t)sizeof(vdvVrhEn));
    ST7789_CommandWithData(CMD_VRHS, vrh, (uint32_t)sizeof(vrh));
    ST7789_CommandWithData(CMD_VDVS, vdv, (uint32_t)sizeof(vdv));
    ST7789_CommandWithData(CMD_FRCTRL2, frameRate, (uint32_t)sizeof(frameRate));
    ST7789_CommandWithData(CMD_PWCTRL1, power, (uint32_t)sizeof(power));

    ST7789_CommandWithData(CMD_PVGAMCTRL, gammaP, (uint32_t)sizeof(gammaP));
    ST7789_CommandWithData(CMD_NVGAMCTRL, gammaN, (uint32_t)sizeof(gammaN));

    ST7789_WriteCommand(CMD_INVON);
    ST7789_WriteCommand(CMD_NORON);
    Delay_Ms(10U);
    ST7789_WriteCommand(CMD_DISPON);
    Delay_Ms(20U);

    ST7789_SetBacklight(60U);
}

/*==============================================================================
 * 绘图
 *============================================================================*/
void ST7789_SetWindow(uint16_t x, uint16_t y,
                      uint16_t width, uint16_t height)
{
    uint8_t coordinates[4];
    uint16_t xEnd;
    uint16_t yEnd;

    if((width == 0U) || (height == 0U))
    {
        return;
    }
    if((x >= ST7789_WIDTH) || (y >= ST7789_HEIGHT))
    {
        return;
    }

    if(((uint32_t)x + width) > ST7789_WIDTH)
    {
        width = (uint16_t)(ST7789_WIDTH - x);
    }
    if(((uint32_t)y + height) > ST7789_HEIGHT)
    {
        height = (uint16_t)(ST7789_HEIGHT - y);
    }

    xEnd = (uint16_t)(x + width - 1U);
    y += ST7789_ROW_OFFSET;             /* 垂直翻转时把窗口下移 80 行 */
    yEnd = (uint16_t)(y + height - 1U);

    coordinates[0] = (uint8_t)(x >> 8U);
    coordinates[1] = (uint8_t)x;
    coordinates[2] = (uint8_t)(xEnd >> 8U);
    coordinates[3] = (uint8_t)xEnd;
    ST7789_CommandWithData(CMD_CASET, coordinates, 4U);

    coordinates[0] = (uint8_t)(y >> 8U);
    coordinates[1] = (uint8_t)y;
    coordinates[2] = (uint8_t)(yEnd >> 8U);
    coordinates[3] = (uint8_t)yEnd;
    ST7789_CommandWithData(CMD_RASET, coordinates, 4U);

    ST7789_WriteCommand(CMD_RAMWR);
}

void ST7789_PushPixels(const uint16_t *pixels, uint32_t count)
{
    uint32_t index;

    if((pixels == NULL) || (count == 0U))
    {
        return;
    }

    ST7789_BeginPixels();

    for(index = 0U; index < count; index++)
    {
        uint16_t color = pixels[index];

        ST7789_PutByte((uint8_t)(color >> 8U));
        ST7789_PutByte((uint8_t)(color & 0xFFU));
    }

    ST7789_EndPixels();
}

void ST7789_FillRect(uint16_t x, uint16_t y,
                     uint16_t width, uint16_t height,
                     uint16_t color)
{
    uint16_t clippedWidth = width;
    uint16_t clippedHeight = height;

    if((width == 0U) || (height == 0U))
    {
        return;
    }
    if((x >= ST7789_WIDTH) || (y >= ST7789_HEIGHT))
    {
        return;
    }

    if(((uint32_t)x + width) > ST7789_WIDTH)
    {
        clippedWidth = (uint16_t)(ST7789_WIDTH - x);
    }
    if(((uint32_t)y + height) > ST7789_HEIGHT)
    {
        clippedHeight = (uint16_t)(ST7789_HEIGHT - y);
    }

    ST7789_SetWindow(x, y, clippedWidth, clippedHeight);
    ST7789_WriteColorRun(color, (uint32_t)clippedWidth * clippedHeight);
}

void ST7789_FillScreen(uint16_t color)
{
    ST7789_FillRect(0U, 0U, ST7789_WIDTH, ST7789_HEIGHT, color);
}

void ST7789_DrawPixel(uint16_t x, uint16_t y, uint16_t color)
{
    ST7789_FillRect(x, y, 1U, 1U, color);
}

void ST7789_DrawChar(uint16_t x, uint16_t y, char character,
                     uint16_t foreground, uint16_t background,
                     uint8_t scale)
{
    uint8_t glyph[5];
    uint32_t pixelX;
    uint32_t pixelY;
    uint16_t characterWidth;
    uint16_t characterHeight;

    if(scale == 0U)
    {
        return;
    }

    characterWidth = (uint16_t)(6U * scale);
    characterHeight = (uint16_t)(8U * scale);

    if(((uint32_t)x + characterWidth > ST7789_WIDTH) ||
       ((uint32_t)y + characterHeight > ST7789_HEIGHT))
    {
        return;
    }

    (void)Font5x7_GetGlyph(character, glyph);

    ST7789_SetWindow(x, y, characterWidth, characterHeight);
    ST7789_BeginPixels();

    for(pixelY = 0U; pixelY < characterHeight; pixelY++)
    {
        uint8_t sourceRow = (uint8_t)(pixelY / scale);

        for(pixelX = 0U; pixelX < characterWidth; pixelX++)
        {
            uint8_t sourceColumn = (uint8_t)(pixelX / scale);
            uint16_t color = background;

            if((sourceColumn < 5U) &&
               ((glyph[sourceColumn] & (1U << sourceRow)) != 0U))
            {
                color = foreground;
            }

            ST7789_PutByte((uint8_t)(color >> 8U));
            ST7789_PutByte((uint8_t)(color & 0xFFU));
        }
    }

    ST7789_EndPixels();
}

uint16_t ST7789_DrawString(uint16_t x, uint16_t y, const char *text,
                           uint16_t foreground, uint16_t background,
                           uint8_t scale)
{
    uint16_t cursorX = x;

    if((text == NULL) || (scale == 0U))
    {
        return x;
    }

    while(*text != '\0')
    {
        if(((uint32_t)cursorX + (6U * scale)) > ST7789_WIDTH)
        {
            break;
        }

        ST7789_DrawChar(cursorX, y, *text, foreground, background, scale);
        cursorX = (uint16_t)(cursorX + (6U * scale));
        text++;
    }

    return cursorX;
}
