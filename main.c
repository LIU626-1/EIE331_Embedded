/**
 * main.c
 *
 * HoloCubic MVP 鈥斺�� 涓荤▼搴�
 *
 * 缁撴瀯锛�
 *   搴曞眰   st7789.c锛堝睆锛�  imu.c锛圡PU6050锛�  buttons.c锛堟寜閿級  clock.c锛堣蛋鏃讹級
 *   鐣岄潰   ui.c锛堝惎鍔ㄥ櫒 + 椤甸潰琛� + 浜嬩欢鍒嗗彂锛�
 *   鎵╁睍   ext_net / ext_weather / ext_lunar / ext_gesture / page_* / game2048
 *   璋冨害   main.c 鍙仛鍒濆鍖栵紝鐒跺悗鍦ㄤ竴涓惊鐜噷鎶婂悇绉嶈緭鍏ュ綊涓�鎴� UiEvent
 *
 * 杈撳叆鏄犲皠锛�
 *   SW1                     -> RIGHT        涓荤晫闈笂涓嬩竴涓簲鐢�
 *   宸﹀彸鍊� / 鍓嶅悗鍊�          -> LEFT/RIGHT/UP/DOWN
 *   鍚庝话 37掳 淇濇寔 300 ms     -> CONFIRM      涓荤晫闈笂杩涘叆搴旂敤
 *   SW2 鐭寜                -> CONFIRM
 *   SW2 闀挎寜 700 ms         -> BACK         浠庡簲鐢ㄨ繑鍥炰富鐣岄潰
 *   鎵ｅ睆 800 ms             -> BACK
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "inc/hw_memmap.h"
#include "driverlib/sysctl.h"
#include "driverlib/gpio.h"

#include "buttons.h"
#include "clock.h"
#include "debug_uart.h"
#include "delay.h"
#include "imu.h"
#include "st7789.h"
#include "timer_tick.h"
#include "ui.h"

/* 寮�鏈轰竴娆℃�ц仈缃戯紙AT 鎸囦护锛� */
/* 1 = 寮曡剼閫氭柇娴嬭瘯妯″紡锛堜笉鑱旂綉锛夛紝娴嬪畬鏀规垚 0 */
#define PIN_TEST    0

/* 寮�鏈虹敾闈寒搴︼紙0-100锛� */
#define UI_BOOT_BRIGHTNESS  60U

#if PIN_TEST
static void PinTest(void)
{
    uint32_t value;
    char line[16];

    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOC);
    while(!SysCtlPeripheralReady(SYSCTL_PERIPH_GPIOC))
    {
    }

    GPIOPinTypeGPIOInput(GPIO_PORTC_BASE, GPIO_PIN_4 | GPIO_PIN_5);
    GPIOPadConfigSet(GPIO_PORTC_BASE, GPIO_PIN_4 | GPIO_PIN_5,
                     GPIO_STRENGTH_2MA, GPIO_PIN_TYPE_STD_WPU);

    ST7789_FillScreen(ST7789_BLACK);
    (void)ST7789_DrawString(18U, 26U, "PIN TEST", ST7789_CYAN, ST7789_BLACK, 3U);
    (void)ST7789_DrawString(10U, 74U, "TOUCH WIRE TO GND", ST7789_DARKGREY,
                            ST7789_BLACK, 1U);
    (void)ST7789_DrawString(10U, 210U, "GND = PC4/PC5 WIRE", ST7789_DARKGREY,
                            ST7789_BLACK, 1U);

    while(1)
    {
        value = GPIOPinRead(GPIO_PORTC_BASE, GPIO_PIN_4 | GPIO_PIN_5);

        (void)snprintf(line, sizeof(line), "PC4 = %u",
                       ((value & GPIO_PIN_4) != 0U) ? 1U : 0U);
        (void)ST7789_DrawString(18U, 120U, line, ST7789_WHITE, ST7789_BLACK, 3U);

        (void)snprintf(line, sizeof(line), "PC5 = %u",
                       ((value & GPIO_PIN_5) != 0U) ? 1U : 0U);
        (void)ST7789_DrawString(18U, 160U, line, ST7789_WHITE, ST7789_BLACK, 3U);

        Debug_Printf("[PIN] PC4=%u PC5=%u\r\n",
                     ((value & GPIO_PIN_4) != 0U) ? 1U : 0U,
                     ((value & GPIO_PIN_5) != 0U) ? 1U : 0U);

        Delay_Ms(250U);
    }
}
#endif


int main(void)
{
    uint32_t systemClockHz;

    /* 80 MHz锛歅LL + 16 MHz 澶栭儴鏅舵尟 */
    SysCtlClockSet(SYSCTL_SYSDIV_4 |
                   SYSCTL_USE_PLL |
                   SYSCTL_OSC_MAIN |
                   SYSCTL_XTAL_16MHZ);
    systemClockHz = SysCtlClockGet();

    Delay_Init(systemClockHz);
    TimerTick_Init(systemClockHz);
    TimerTick_Start();

    Debug_Init(systemClockHz);
    Debug_Write("\r\n=== HoloCubic MVP v0.1 ===\r\n");

    /*
     * 澶嶄綅鍘熷洜锛氱敤鏉ュ垽鏂笂娆℃槸涓嶆槸娆犲帇澶嶄綅銆�
     *   0x02 = BOR锛堟帀鐢�/娆犲帇锛�
     *   0x04 = 澶栭儴澶嶄綅寮曡剼
     *   0x08 = 鐪嬮棬鐙�
     *   0x10 = 杞欢澶嶄綅
     */
    Debug_Printf("[SYS] reset cause = 0x%02x\r\n",
                 (unsigned int)SysCtlResetCauseGet());
    SysCtlResetCauseClear(SYSCTL_CAUSE_SW | SYSCTL_CAUSE_WDOG |
                          SYSCTL_CAUSE_BOR | SYSCTL_CAUSE_POR |
                          SYSCTL_CAUSE_EXT);

    Buttons_Init();
    Clock_Init();

    if(IMU_Init(systemClockHz))
    {
        Debug_Write("[IMU] MPU6050 OK\r\n");

        /*
         * 闆朵綅鏍囧畾锛氫紶鎰熷櫒鐒婂湪鏉垮瓙涓婂緢闅惧畬鍏ㄦ按骞筹紝
         * 闈欐�侀噰 64 涓偣锛堢害 640 ms锛変綔涓烘按骞冲熀鍑嗭紝涔嬪悗璇绘暟閮藉噺鎺夎繖涓亸绉汇��
         * 涓婄數鏃跺鏋滆澶囨鍦ㄨ鎷跨潃鍔紝鏍囧畾浼氳鏀惧純锛岀敤榛樿鐨� 0 鍋忕Щ銆�
         */
        Delay_Ms(800U);
        if(IMU_Calibrate(64U))
        {
            Debug_Write("[IMU] zero calibrated\r\n");
        }
        else
        {
            Debug_Write("[IMU] calibration skipped (device moving?)\r\n");
        }
    }
    else
    {
        Debug_Write("[IMU] MPU6050 NOT FOUND\r\n");
    }

    Debug_Write("[UI] init\r\n");


    Ui_Init(systemClockHz);
    Debug_Write("[UI] ready, enter loop\r\n");

#if PIN_TEST
    PinTest();      /* 寮曡剼娴嬭瘯妯″紡锛氫笉浼氱户缁線涓嬭蛋 */
#endif

    /*
     * Ui_Init 閲屽凡缁忔妸鏃堕挓鐢诲ソ骞剁偣浜簡锛岃繖閲屼笉瑕佸啀璋� Ui_ShowHome()銆�
     * 涔嬪墠澶氳皟涓�娆′細鏁村睆閲嶇敾涓�閬嶏紝寮�鏈虹湅璧锋潵灏辨槸"榛戜竴涓嬪啀闂竴涓�"銆�
     */

    while(1)
    {
        /*
         * 鎸夐敭妯℃嫙鎵嬪娍锛堣皟璇曠敤锛夛紝鍥涗釜鍔ㄤ綔閮借兘鐢ㄦ寜閿Е鍙戯細
         *   SW1 鐭寜 = 宸︿话    SW2 鐭寜 = 鍙充话
         *   SW1 闀挎寜 = 鍚庝话    SW2 闀挎寜 = 鍊掓墸
         *
         * 鐭寜鍦�"鏉惧紑"鏃跺垽瀹氾紝闀挎寜鍦�"鎸変綇婊� 700 ms"鏃剁珛鍗宠Е鍙戯紝
         * 涓よ�呬簰鏂ワ紝涓嶄細鍚屼竴娆℃寜涓嬪彂涓や釜浜嬩欢銆�
         */
        static bool     sw1WasHeld = false;
        static uint32_t sw1PressedAt = 0U;
        static bool     sw1LongSent = false;
        static bool     sw2WasHeld = false;
        static uint32_t sw2PressedAt = 0U;
        static bool     sw2LongSent = false;

        bool sw1Held;
        bool sw2Held;
        uint32_t nowMillis;

        (void)Buttons_Poll();
        ImuEvent imuEvent = IMU_Update();

        nowMillis = TimerTick_Millis();
        sw1Held = Buttons_IsHeld(BUTTON_SW1);
        sw2Held = Buttons_IsHeld(BUTTON_SW2);

        /* ---- SW1锛氱煭鎸夊乏浠帮紝闀挎寜鍚庝话 ---- */
        if(sw1Held && !sw1WasHeld)
        {
            sw1PressedAt = nowMillis;
            sw1LongSent = false;
        }
        else if(sw1Held && !sw1LongSent &&
                TimerTick_Elapsed(sw1PressedAt, 700U))
        {
            sw1LongSent = true;
            Debug_Write("[KEY] SW1 HOLD -> CONFIRM\r\n");
            Ui_Dispatch(UI_EVENT_CONFIRM);
        }
        else if(!sw1Held && sw1WasHeld)
        {
            if(!sw1LongSent)
            {
                Debug_Write("[KEY] SW1 -> LEFT\r\n");
                Ui_Dispatch(UI_EVENT_LEFT);
            }
            sw1PressedAt = 0U;
        }
        sw1WasHeld = sw1Held;

        /* ---- SW2锛氱煭鎸夊彸浠帮紝闀挎寜鍊掓墸 ---- */
        if(sw2Held && !sw2WasHeld)
        {
            sw2PressedAt = nowMillis;
            sw2LongSent = false;
        }
        else if(sw2Held && !sw2LongSent &&
                TimerTick_Elapsed(sw2PressedAt, 700U))
        {
            sw2LongSent = true;
            Debug_Write("[KEY] SW2 HOLD -> BACK\r\n");
            Ui_Dispatch(UI_EVENT_BACK);
        }
        else if(!sw2Held && sw2WasHeld)
        {
            if(!sw2LongSent)
            {
                Debug_Write("[KEY] SW2 -> RIGHT\r\n");
                Ui_Dispatch(UI_EVENT_RIGHT);
            }
            sw2PressedAt = 0U;
        }
        sw2WasHeld = sw2Held;

        /* ---- 鎵嬪娍锛氬洓鏂瑰悜 + 纭 ---- */
        if(imuEvent != IMU_EVENT_NONE)
        {
            UiEvent uiEvent = UI_EVENT_NONE;

            switch(imuEvent)
            {
                case IMU_EVENT_LEFT:    uiEvent = UI_EVENT_LEFT;    break;
                case IMU_EVENT_RIGHT:   uiEvent = UI_EVENT_RIGHT;   break;
                case IMU_EVENT_UP:      uiEvent = UI_EVENT_UP;      break;
                case IMU_EVENT_DOWN:    uiEvent = UI_EVENT_DOWN;    break;
                case IMU_EVENT_CONFIRM:   uiEvent = UI_EVENT_CONFIRM;   break;
                case IMU_EVENT_FACE_DOWN: uiEvent = UI_EVENT_BACK;      break;
                default:                break;
            }

            if(uiEvent != UI_EVENT_NONE)
            {
                Debug_Printf("[IMU] %s\r\n", IMU_EventName(imuEvent));
                Ui_Dispatch(uiEvent);
            }
        }


        Ui_Update();
    }
}
