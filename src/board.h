/*
 * board.h
 *
 * One firmware for every TrueTick board. At power-on (and after a restart into new firmware) the board is
 * found by what answers, before any pin is driven:
 *   1. an AXP192 power chip on I2C 21/22                 -> LilyGO T-Beam T22 v1.1
 *   2. a 32.768 kHz crystal running on GPIO32/33         -> minimum board (crystal, divider on GPIO34)
 *   3. neither                                           -> ESP32 board (DevKitC, DOIT DevKit V1, NodeMCU-32S,
 *                                                           D1 Mini32, ...: divider on GPIO33)
 * The result is kept in RTC memory (VAR_BOARD) for deep-sleep wakes: the ULP is already running that
 * board's copy of its program (ulppins.h).
 *
 * Fitted parts that can't be found by probing (the I2S amplifier, SET switch and digit buttons) stay
 * settings. A battery divider on GPIO33 is found by a pull-down test; GPIO34 has no pull resistors, so the
 * minimum board's divider is taken as fitted.
 *
 * ESP32-C3, S2 and S3 boards can't run this firmware: the hands are driven in deep sleep by the original
 * ESP32's ULP co-processor.
 */

#pragma once

enum { BOARD_ESP32 = 1, BOARD_XTAL = 2, BOARD_TBEAM = 3 };
#define BOARD_MAGIC 0xB0A2

struct Board {
  int type;
  const char* id;              // status.json "board"
  const char* name;            // shown on the settings page
  gpio_num_t tick1, tick2;     // coil pins
  gpio_num_t led;              // status LED
  bool led_low;                // LED lit when low
  gpio_num_t cfgbtn;           // config button (opens the settings page; held 3 s = battery change)
  int resetbtn;                // pause / factory-reset button, -1 = none (T-Beam: config button held at power-on)
  int vdd_gpio;                // battery divider pin, -1 = battery from the power chip
  adc1_channel_t vdd_ch;
  bool pmu;                    // AXP192 power chip (battery, power button, GPS power)
  gpio_num_t retro_set;        // SET position of the slide switch (to GND)
  int retro_ladder_gpio;       // OFF and digit buttons on one resistor ladder (-1 = one pin each, below)
  adc1_channel_t retro_ladder_ch;
  int retro_off, retro_hp, retro_hm, retro_mp, retro_mm;
  int i2s_bclk, i2s_lrc, i2s_din;
  int amp_en;                  // chime amplifier enable pin (RTC GPIO, held at its off level in deep sleep)
  bool amp_low;                // amp on when amp_en is low (minimum board: P-FET Q4 switches the amp power)
  bool dac;                    // GPIO26 free for the built-in DAC (analog amplifier)
  bool gps;                    // GPS module with its power switched by the board
  int gps_rx, gps_tx;
  int awake_pin;               // stay-awake jumper to GND (internal pull-up): never sleep, settings page always up
  int supply_vlow;             // default low-battery thresholds (mV): boost below +200, park below +150
  const ulp_insn_t* ulp;
  size_t ulp_words;
};

#define ULP_WORDS(a) (sizeof(a) / sizeof(ulp_insn_t))

static const Board BOARDS[] = {
  { BOARD_ESP32, "esp32", "ESP32 board",
    GPIO_NUM_25, GPIO_NUM_27, GPIO_NUM_2, false, GPIO_NUM_0, 4, 33, ADC1_GPIO33_CHANNEL, false,
    GPIO_NUM_14, -1, ADC1_CHANNEL_0, 23, 18, 19, 21, 22,
    26, 5, 12, 15, false, true, false, -1, -1, 13, SUPPLY_VLOW, ulp_code_esp32, ULP_WORDS(ulp_code_esp32) },
  { BOARD_XTAL, "xtal", "Minimum board with crystal",
    GPIO_NUM_25, GPIO_NUM_27, GPIO_NUM_2, false, GPIO_NUM_0, 4, 34, ADC1_GPIO34_CHANNEL, false,
    GPIO_NUM_14, -1, ADC1_CHANNEL_0, 23, 18, 19, 21, 22,
    26, 5, 12, 15, true, true, false, -1, -1, 13, 3300, ulp_code_xtal, ULP_WORDS(ulp_code_xtal) },     // Li-ion cell through the HT7833
    // (LiFePO4 straight on 3V3, JP1 closed: set Boost below 3100 and Park below 3050 on the settings page)
  { BOARD_TBEAM, "tbeam", "LilyGO T-Beam",
    GPIO_NUM_25, GPIO_NUM_13, GPIO_NUM_4, true, GPIO_NUM_38, -1, -1, ADC1_CHANNEL_0, true,
    GPIO_NUM_36, 39, ADC1_CHANNEL_3, -1, -1, -1, -1, -1,     // SET on 36: input-only, needs a 100k pull-up
    14, 0, 2, 15, false, false, true, 34, 12, -1, 3300, ulp_code_tbeam, ULP_WORDS(ulp_code_tbeam) },    // 18650 through the AXP192
};

static Board bd = BOARDS[0];
static bool bd_divider = true;        // battery divider fitted (VAR_VDD_EN)

static void board_set(int type) {
  for (const Board& b : BOARDS) if (b.type == type) bd = b;
}

#define LED_ON_LVL  (bd.led_low ? 0 : 1)
#define LED_OFF_LVL (bd.led_low ? 1 : 0)
