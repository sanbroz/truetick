/*
 * ulppins.h
 *
 * Pins and features for one copy of the ULP program. The ULP's instructions carry their pin numbers,
 * so the firmware holds one copy of ulpcode.h per pin map and loads the copy for the board it finds
 * (board.h). espclock4.h sets ULP_MAP and includes this file before each copy:
 *
 *   ULP_MAP 1  ESP32 boards: DevKitC, DOIT DevKit V1, NodeMCU-32S, D1 Mini32 and the like. Coils 25 27,
 *              LED 2, config button 0 (BOOT), pause button 4, SET switch 14, battery divider on 33.
 *   ULP_MAP 2  Minimum board: the same pins with a 32.768 kHz crystal on 32 33, so the divider is on 34.
 *              The ULP takes its seconds from the crystal.
 *   ULP_MAP 3  LilyGO T-Beam T22 v1.1: coils 25 13, red LED 4 (lit low), middle button 38, SET switch 36 (100k pull-up),
 *              power button through the AXP192's IRQ on 35. The battery comes from the AXP192 (CPU only).
 *
 * The CPU-side pins (I2S, digit buttons, GPS, ...) are in board.h.
 */

#undef U_TICK1
#undef U_TICK2
#undef U_LED
#undef U_LED_ON
#undef U_LED_OFF
#undef U_LED_HOLD
#undef U_CFGBTN
#undef U_RESETBTN
#undef U_HAS_RESETBTN
#undef U_PEK
#undef U_HAS_PEK
#undef U_HAS_PMU
#undef U_HAS_DIVIDER
#undef U_VDD_CH
#undef U_SETSW
#undef U_HAS_XLOCK

#if ULP_MAP == 3
#define U_TICK1         RTCIO_GPIO25_CHANNEL
#define U_TICK2         RTCIO_GPIO13_CHANNEL
#define U_LED           RTCIO_GPIO4_CHANNEL
#define U_LED_ON        0
#define U_LED_OFF       1
#define U_LED_HOLD      RTC_CNTL_TOUCH_PAD0_HOLD_FORCE_S    // GPIO4 = RTC pad TOUCH0
#define U_CFGBTN        RTCIO_GPIO38_CHANNEL
#define U_RESETBTN      RTCIO_GPIO38_CHANNEL                // unused: pause is on the settings page
#define U_HAS_RESETBTN  0
#define U_PEK           RTCIO_GPIO35_CHANNEL
#define U_HAS_PEK       1
#define U_HAS_PMU       1
#define U_HAS_DIVIDER   0
#define U_VDD_CH        ADC1_CHANNEL_0                      // unused
#define U_SETSW         RTCIO_GPIO36_CHANNEL                // 100k pull-up (32/33 carry LoRa DIO2/DIO1)
#define U_HAS_XLOCK     0
#else
#define U_TICK1         RTCIO_GPIO25_CHANNEL
#define U_TICK2         RTCIO_GPIO27_CHANNEL
#define U_LED           RTCIO_GPIO2_CHANNEL
#define U_LED_ON        1
#define U_LED_OFF       0
#define U_LED_HOLD      RTC_CNTL_TOUCH_PAD2_HOLD_FORCE_S    // GPIO2 = RTC pad TOUCH2
#define U_CFGBTN        RTCIO_GPIO0_CHANNEL
#define U_RESETBTN      RTCIO_GPIO4_CHANNEL
#define U_HAS_RESETBTN  1
#define U_PEK           RTCIO_GPIO35_CHANNEL                // unused
#define U_HAS_PEK       0
#define U_HAS_PMU       0
#define U_HAS_DIVIDER   1
#define U_SETSW         RTCIO_GPIO14_CHANNEL
#if ULP_MAP == 2
#define U_VDD_CH        ADC1_GPIO34_CHANNEL
#define U_HAS_XLOCK     1
#else
#define U_VDD_CH        ADC1_GPIO33_CHANNEL
#define U_HAS_XLOCK     0
#endif
#endif
