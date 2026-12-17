/**
 * st7789.h
 *
 * ST7789 240x240 IPS 屏驱动（4 线 SPI）
 *
 * 接线（与结构件一致，改动前先改 st7789.c 顶部的宏）：
 *   SCL -> PD0 (SSI3CLK)     SDA -> PD3 (SSI3TX)
 *   CS  -> PB1               DC  -> PC6      RES -> PE5
 *   BLK -> PE4 (M0PWM4)      VCC -> 3.3V     GND -> GND
 */

#ifndef ST7789_H_
#define ST7789_H_

#include <stdbool.h>
#include <stdint.h>

#define ST7789_WIDTH    240U
#define ST7789_HEIGHT   240U

/* RGB565 常用颜色 */
#define ST7789_BLACK    0x0000U
#define ST7789_WHITE    0xFFFFU
#define ST7789_RED      0xF800U
#define ST7789_GREEN    0x07E0U
#define ST7789_BLUE     0x001FU
#define ST7789_YELLOW   0xFFE0U
#define ST7789_CYAN     0x07FFU
#define ST7789_MAGENTA  0xF81FU
#define ST7789_ORANGE   0xFD20U
#define ST7789_GREY     0x8410U
#define ST7789_DARKGREY 0x4208U
/* 界面的背景色：不用纯黑，留一点层次，暗环境下不发灰 */
#define ST7789_BG       0x0000U

/**
 * 初始化 SSI、GPIO 和屏幕。
 * systemClockHz 传入 SysCtlClockGet() 的返回值。
 */
void ST7789_Init(uint32_t systemClockHz);

/**
 * 设置写入窗口（后续 PushPixels 的像素按此窗口顺序填充）。
 * 坐标与尺寸自动裁剪到屏幕范围。
 */
void ST7789_SetWindow(uint16_t x, uint16_t y, uint16_t width, uint16_t height);

/** 向当前窗口推送 count 个像素，调用前必须先 SetWindow。 */
void ST7789_PushPixels(const uint16_t *pixels, uint32_t count);

/** 填充矩形，已做边界裁剪。 */
void ST7789_FillRect(uint16_t x, uint16_t y,
                     uint16_t width, uint16_t height,
                     uint16_t color);

/** 整屏填充。 */
void ST7789_FillScreen(uint16_t color);

/** 画一个像素。 */
void ST7789_DrawPixel(uint16_t x, uint16_t y, uint16_t color);

/**
 * 画一个 5x7 字符。
 * scale 为放大倍数（1 表示 6x8 像素，3 表示 18x24 像素）。
 */
void ST7789_DrawChar(uint16_t x, uint16_t y, char character,
                     uint16_t foreground, uint16_t background,
                     uint8_t scale);

/** 画一串字符，返回结束处的 x 坐标。 */
uint16_t ST7789_DrawString(uint16_t x, uint16_t y, const char *text,
                           uint16_t foreground, uint16_t background,
                           uint8_t scale);

/** 初始化背光 PWM（PE4）。 */
void ST7789_BacklightInit(void);

/** 设置背光亮度，0 熄灭，100 最亮。 */
void ST7789_SetBacklight(uint8_t percent);

/**
 * 面板睡眠控制（联网省电用）。
 *   true  = 0x10 SLPIN，显示关闭，驱动电流下降，GRAM 不丢
 *   false = 0x11 SLPOUT，约 120 ms 后恢复显示
 */
void ST7789_SetSleep(bool sleep);

#endif /* ST7789_H_ */
