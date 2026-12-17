/**
 * buttons.c
 *
 * 板载按键：SW1 = PF4，SW2 = PF0。
 *
 * PF0 在 TM4C123 上默认是锁定的（NMI 引脚），必须先写 GPIOLOCK/GPIOCR
 * 才能当普通 GPIO 用。这一步漏了的话，PF0 永远读不到按键。
 */

#include "buttons.h"

#include <stdbool.h>
#include <stdint.h>

#include "inc/hw_gpio.h"
#include "inc/hw_memmap.h"
#include "inc/hw_types.h"
#include "driverlib/gpio.h"
#include "driverlib/sysctl.h"

#include "timer_tick.h"

#define BTN_PORT_BASE       GPIO_PORTF_BASE
#define BTN_SW1_PIN         GPIO_PIN_4
#define BTN_SW2_PIN         GPIO_PIN_0
#define BTN_BOTH_PINS       (BTN_SW1_PIN | BTN_SW2_PIN)

#define BTN_SAMPLE_MS       10U
#define BTN_STABLE_COUNT    3U

typedef struct
{
    bool pressed;          /* 消抖后的当前状态，true = 按住 */
    bool lastRaw;          /* 上一次采样值 */
    uint8_t stableCount;
} ButtonState;

static ButtonState s_sw1;
static ButtonState s_sw2;
static uint32_t s_lastSampleMillis = 0U;

static void Button_Reset(ButtonState *state)
{
    state->pressed = false;
    state->lastRaw = false;
    state->stableCount = 0U;
}

void Buttons_Init(void)
{
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOF);
    while(!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOF))
    {
    }

    /* 解锁 PF0 */
    HWREG(BTN_PORT_BASE + GPIO_O_LOCK) = GPIO_LOCK_KEY;
    HWREG(BTN_PORT_BASE + GPIO_O_CR) |= 0x01U;
    HWREG(BTN_PORT_BASE + GPIO_O_LOCK) = 0U;

    GPIOPinTypeGPIOInput(BTN_PORT_BASE, BTN_BOTH_PINS);
    GPIOPadConfigSet(BTN_PORT_BASE, BTN_BOTH_PINS,
                     GPIO_STRENGTH_2MA, GPIO_PIN_TYPE_STD_WPU);

    Button_Reset(&s_sw1);
    Button_Reset(&s_sw2);
    s_lastSampleMillis = TimerTick_Millis();
}

/*
 * 采样一个按键，返回 true 表示"刚刚按下"（上升沿）。
 * 注意按下是低电平，所以 raw = (读到 0)。
 */
static bool Button_Sample(ButtonState *state, uint32_t pin)
{
    bool raw;
    bool pressedEdge = false;

    raw = (GPIOPinRead(BTN_PORT_BASE, pin) == 0U);

    if(raw == state->lastRaw)
    {
        if(state->stableCount < BTN_STABLE_COUNT)
        {
            state->stableCount++;
        }
        else if(raw != state->pressed)
        {
            state->pressed = raw;
            if(raw)
            {
                pressedEdge = true;
            }
        }
    }
    else
    {
        state->lastRaw = raw;
        state->stableCount = 0U;
    }

    return pressedEdge;
}

bool Buttons_IsHeld(ButtonId id)
{
    if(id == BUTTON_SW1)
    {
        return s_sw1.pressed;
    }
    if(id == BUTTON_SW2)
    {
        return s_sw2.pressed;
    }
    return false;
}

ButtonId Buttons_Poll(void)
{
    ButtonId result = BUTTON_NONE;

    if(!TimerTick_Elapsed(s_lastSampleMillis, BTN_SAMPLE_MS))
    {
        return BUTTON_NONE;
    }
    s_lastSampleMillis = TimerTick_Millis();

    if(Button_Sample(&s_sw1, BTN_SW1_PIN))
    {
        result = BUTTON_SW1;
    }

    if(Button_Sample(&s_sw2, BTN_SW2_PIN))
    {
        /* SW1 和 SW2 同时按下时只报 SW1，避免一次触发两件事 */
        if(result == BUTTON_NONE)
        {
            result = BUTTON_SW2;
        }
    }

    return result;
}
