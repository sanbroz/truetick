/*
 * ulpfuncs.h
 *
 * Copyright 2021 Victor Chew
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <driver/adc.h>
#include <driver/rtc_io.h>
#include <soc/adc_channel.h>
#include <soc/soc.h>
#include <soc/rtc.h>
#include <soc/rtc_wdt.h>
#include <soc/rtc_cntl_reg.h>
#include <esp32/ulp.h>
#include <esp_adc_cal.h>

// Workaround to enable loading of ULP code that is > 128 words
esp_err_t patched_ulp_process_macros_and_load(uint32_t load_addr, const ulp_insn_t* program, size_t* psize);

// Constants
// Clock movement profile: build with -DCLOCK_25CM for the 25cm clock, otherwise the 38cm profile is used
#ifdef CLOCK_25CM
  #include "clock25cm.h"
#else
  #include "clock38cm.h"
#endif
#define ULP_PROG_START          200                               // ULP code starts here; region before this reserved for variables and stack
#define ULP_CALL_PER_SEC        8                                 // Number of times ULP is called per sec
#ifdef BOARD_TBEAM
// LilyGO T-Beam T22 v1.1 (ESP32 + SX1276 LoRa + NEO-6M GPS + AXP192 power chip), LoRa kept working.
// The radio (5 19 27 18 23 26, DIO1 33, DIO2 32), the GPS (34 12), the AXP192 (I2C 21 22, IRQ 35), the
// middle button (38) and the board LED (4) keep their pins; TrueTick uses the header pins that are left.
// Board code: board_tbeam.h. Wiring: docs/truetick-min-board.html.
#define TICKPIN1_GPIO           GPIO_NUM_25
#define TICKPIN2_GPIO           GPIO_NUM_13
#define TICKPIN1                RTCIO_GPIO25_CHANNEL
#define TICKPIN2                RTCIO_GPIO13_CHANNEL
#define NO_RESETBTN                                               // No pause/reset button: pause is on the settings page,
#define RESETBTN_PIN_GPIO       GPIO_NUM_38                       //   factory reset = middle button held at power-on
#define LEDPIN_GPIO             GPIO_NUM_4                        // The board's LED (lit when low)
#define LEDPIN                  RTCIO_GPIO4_CHANNEL
#ifndef LED_ACTIVE_LOW
#define LED_ACTIVE_LOW          1
#endif
#define CFGBTN_PIN_GPIO         GPIO_NUM_38                       // The board's middle button (pull-up on the board)
#define CFGBTN_PIN              RTCIO_GPIO38_CHANNEL
#ifdef RETRO_CONTROLS
#define RETRO_SET_GPIO          GPIO_NUM_36                       // SET position (to GND). Input-only pin: needs an external pull-up
#define RETRO_SET_PIN           RTCIO_GPIO36_CHANNEL
#define RETRO_LADDER_CH         ADC1_CHANNEL_3                    // GPIO39: OFF and H10 H1 M10 M1 on one resistor ladder (retro.h)
#endif
#define CHIME_I2S_BCLK          14
#define CHIME_I2S_LRC           0                                 // Driven only while chiming; floats high at boot as GPIO0 must
#define CHIME_I2S_DIN           2
#define CHIME_AMP_EN            15
#define NO_DAC_CHIME                                              // GPIO26 is LoRa DIO0: MAX98357A (I2S) only
#define VDD_PMU                                                   // Battery voltage from the AXP192, not a divider
#define PMU_SDA                 21
#define PMU_SCL                 22
#define LORA_SCK                5
#define LORA_MISO               19
#define LORA_MOSI               27
#define LORA_CS                 18
#define LORA_RST                23
#define LORA_DIO0               26
#define LORA_DIO1               33
#define LORA_DIO2               32
#define HAS_GPS                                                   // NEO-6M: time from GPS when WiFi fails (gps.h)
#define PEK_IRQ_GPIO            GPIO_NUM_35                       // AXP192 IRQ (open drain, low while an enabled
#define PEK_IRQ_PIN             RTCIO_GPIO35_CHANNEL              //   IRQ is pending): only the power button's are enabled
#define GPS_RX_PIN              34                                // ESP32 receives on 34 (GPS TX)
#define GPS_TX_PIN              12                                // ESP32 sends on 12 (GPS RX)
#else
#define TICKPIN1_GPIO           GPIO_NUM_25 
#define TICKPIN2_GPIO           GPIO_NUM_27 
#define RESETBTN_PIN_GPIO       GPIO_NUM_4
#define TICKPIN1                RTCIO_GPIO25_CHANNEL 
#define TICKPIN2                RTCIO_GPIO27_CHANNEL
#define RESETBTN_PIN            RTCIO_GPIO4_CHANNEL
#ifdef RTC_XTAL32K
#define VDD_CHANNEL             ADC1_GPIO34_CHANNEL               // Battery divider on GPIO34 (GPIO32/33 hold the 32 kHz crystal)
#else
#define VDD_CHANNEL             ADC1_GPIO33_CHANNEL               // Maps to GPIO33
#endif
#define LEDPIN_GPIO             GPIO_NUM_2                        // Built-in LED (active high)
#define LEDPIN                  RTCIO_GPIO2_CHANNEL
#ifndef CFGBTN_PIN_GPIO                                           // Config button (active low): opens the settings page without pausing the clock.
#define CFGBTN_PIN_GPIO         GPIO_NUM_0                        //   Default: the board's BOOT button. Must be an RTC GPIO (0,2,4,12-15,25-27,32-39)
#define CFGBTN_PIN              RTCIO_GPIO0_CHANNEL               //   and CFGBTN_PIN its RTCIO_GPIOn_CHANNEL
#endif
#ifdef RETRO_CONTROLS                                             // Seiko-style controls: OFF/ON/SET switch + H10 H1 M10 M1 digit buttons
#define RETRO_SET_GPIO          GPIO_NUM_14                       //   SET position of the slide switch (to GND), watched by the ULP
#define RETRO_SET_PIN           RTCIO_GPIO14_CHANNEL
#define RETRO_OFF_PIN           23                                //   OFF position (to GND): chimes silent
#define RETRO_HP_PIN            18                                //   H10 (buttons to GND, read only while in SET)
#define RETRO_HM_PIN            19                                //   H1
#define RETRO_MP_PIN            21                                //   M10
#define RETRO_MM_PIN            22                                //   M1
#endif
// Chime amplifier. One pin map for every build (GPIO18/19/21 belong to the digit buttons):
//   MAX98357A I2S amp: BCLK, LRC, DIN. PAM8302 analog amp: input from the DAC on GPIO26 (the same pin as
//   BCLK: the two amps are alternatives). CHIME_AMP_EN drives the amp's shutdown pin (MAX98357A SD_MODE,
//   PAM8302 SD): high while chiming or beeping, held low in deep sleep. -1 = no enable line.
#ifndef CHIME_I2S_BCLK
#define CHIME_I2S_BCLK          26
#define CHIME_I2S_LRC           5
#define CHIME_I2S_DIN           12                                //   GPIO12 must be low at boot: the amp's DIN input doesn't pull it up
#endif
#ifndef CHIME_AMP_EN
#define CHIME_AMP_EN            15                                //   Must be an RTC GPIO so it stays low in deep sleep
#endif
#endif // BOARD_TBEAM
#define SUPPLY_VHIGH            (SUPPLY_VLOW + 200)               // By default 0.2v higher than SUPPLY_VLOW
#define TOLERANCE_SS            1                                 // Default: if diff(clock time, network time) < tolerance (secs), skip ffwd/stop (1-59); runtime setting
#ifndef LED_ACTIVE_LOW
#define LED_ACTIVE_LOW          0
#endif
#define LED_ON_LVL              (LED_ACTIVE_LOW ? 0 : 1)
#define LED_OFF_LVL             (LED_ACTIVE_LOW ? 1 : 0)
// Crystal lock: the RTC counter runs from the 32.768 kHz crystal, so its bit 15 flips exactly once a second.
// XLOCK_TEST_BIT (bench only) forces the lock on the internal RC with another bit, to exercise the ULP code.
#ifdef XLOCK_TEST_BIT
#define XLOCK_BIT               XLOCK_TEST_BIT
#else
#define XLOCK_BIT               15
#endif
#define CFG_LONG_RUNS           21                                // Config button held this many ULP runs (~3 s at 7 counted runs/s) = battery change
#define MAX_PULSE_MS            60                                // Each pulse should take exactly this long to execute (msecs)
#define NORM_TICK_FILLER_MS     (MAX_PULSE_MS-NORM_TICK_MS)       // Length to filler in msecs for rest of forward tick cycle
#define FWD_TICK_FILLER_MS      (MAX_PULSE_MS-FWD_TICK_MS)        // Length to filler in msecs for rest of forward tick cycle
#define REV_TICKA_FILLER_MS     (MAX_PULSE_MS-REV_TICKA_T1_MS-REV_TICKA_T2_MS-REV_TICKA_T3_MS) // Length to filler in msecs for rest of reverse tick cycle
#define REV_TICKB_FILLER_MS     (MAX_PULSE_MS-REV_TICKB_T1_MS-REV_TICKB_T2_MS-REV_TICKB_T3_MS) // Length to filler in msecs for rest of reverse tick cycle

// Branch labels
enum {
  LBL_STRESS_TEST, LBL_CHECK_VDD, LBL_CHECK_RESETBTN, LBL_CHECK_PAUSE_CLOCK, LBL_DO_TICK_ACTION, LBL_COMPUTE_TICK_ACTION, LBL_CHECK_TUNE_ULP_TIMER, 
  LBL_FN_NORM_TICK, LBL_FN_FWD_TICK, LBL_FN_REV_TICKA, LBL_FN_REV_TICKB, LBL_FN_INC_CLOCK, LBL_FN_DEC_CLOCK, LBL_FN_CALC_TIME_DIFF, LBL_FN_IS_DIFF_LESS_THAN,
  LBL_COMMON_RESTART_CLOCK, LBL_COMMON_HALT, LBL_COMMON_WAKE, LBL_MAILBOX, LBL_JOG, LBL_LED, LBL_PARK, LBL_CHECK_PARKED, LBL_CHIME, LBL_FAULT, LBL_CFGBTN, LBL_SETSW, LBL_XLOCK, LBL_TRIM, LBL_PEK,
  LBL_NEXT = 100, LBL_MARKER = 2000, LBL_MARKER_NEXT = 1000,
};

// Named indices into RTC_SLOW_MEM
enum {
  VAR_NET_HH,             // Net time hour
  VAR_NET_MM,             // Net time minute
  VAR_NET_SS,             // Net time second
  VAR_PAUSE_CLOCK,        // ULP code will check this flag at the start and halt if set to 1
  VAR_PREV_TACTION,       // Previous tick action
  VAR_TICK_ACTION,        // Action to take when ULP is next called
  VAR_TICK_DELAY,         // Number to ULP calls to delay before tick resumes (set to >0 when ticking direction changes)
  VAR_TICKPIN,            // Current tickpin: 0 or 1
  VAR_TUNE_LEVEL,         // 0 - 4; index into TUNE_INTERVALS to decide how often to tune ULP_TIMER
  VAR_SLEEP_COUNT,        // Sleep counter in seconds; main CPU is woken up with WAKE_TUNE_ULP_TIMER when this reaches SLEEP_INTERVAL
  VAR_SLEEP_INTERVAL,     // How long to sleep (secs) before waking main CPU with WAKE_TUNE_ULP_TIMER
  VAR_ULP_CALL_COUNT,     // Incremented every time ULP is called. When this reaches ULP_CALL_PER_SEC, it implies a second has passed
  VAR_ULP_TIMERL,         // Low word of ULP timer
  VAR_ULP_TIMERH,         // High word of ULP timer
  VAR_CLK_HH,             // Clock hour
  VAR_CLK_MM,             // Clock minute
  VAR_CLK_SS,             // Clock second
  VAR_ADC_VDD,            // ADC value of supply voltage
  VAR_ADC_VDDL,           // ADC value of SUPPLY_VLOW
  VAR_ADC_VDDH,           // ADC value of SUPPLY_VHIGH
  VAR_WAKE_REASON,        // Reason for waking up main CPU
  VAR_DIFF_HH,            // Used for storing difference between clock and net time computed by LBL_FN_TIME_DIFF
  VAR_DIFF_MM,
  VAR_DIFF_SS,
  VAR_DIFF_PACKED,        // Stores result from LBL_FN_TIME_DIFF in 16-bit HHHHMMMMMMSSSSSS packed format 
  VAR_UPDATE_PENDING,     // If >0, decrement every sec. When decremented to 0, wake main CPU with WAKE_UPDATE_NETTIME
  VAR_DEBUG,
  VAR_CLK_ADJ,            // Mailbox from main CPU: 1 = clock time +1s, 2 = clock time -1s; ULP clears it when applied
  VAR_JOG,                // If >0, ULP does fast-forward ticks (decrementing this) instead of anything else (hand alignment)
  VAR_LED_FAIL,           // LED on-time in ULP calls (1 call = 125ms) per second while sync is failing; 0 = off
  VAR_LED_CPU,            // 1 while the main CPU owns the LED (ULP leaves it alone)
  VAR_ADC_VBOOST,         // Below this ADC value, use the longer (boosted) pulses; 0 = boost disabled
  VAR_ADC_VPARK,          // Below this ADC value, finish at 12:00:00 and park; 0 = parking disabled
  VAR_PARK,               // 0 = normal, 1 = park pending (stop at next 12:00:00), 2 = parked at 12:00:00
  VAR_SYNC_FAILS,         // Consecutive failed network time syncs (main CPU)
  VAR_CHIME_EN,           // 1 = wake the main CPU at every quarter hour (net time) to chime
  VAR_FAULT_MM,           // Fault indication: hold the hands when they reach this minute (50/55); 0 = none
  VAR_FAULT_HELD,         // 1 = hands held at the fault minute (no ticks; time keeps counting)
  VAR_CFG_ARMED,          // Config button: ULP runs it has been held (0 = released); CPU woken on release
  VAR_SET_SW,             // ULP: 1 = SET switch position reported to the CPU
  VAR_RETRO_ACTIVE,       // 1 = in SET: hands stopped, buttons enter the time they show
  VAR_RETRO_H,            // entered hour (0-23)
  VAR_RETRO_M,            // entered minute (0-59)
  VAR_BATT_CHANGE,        // 1 = hands paused and saved for a battery change (cleared on resume)
  VAR_XLOCK,              // Seconds from the RTC counter (32 kHz crystal): 0 = off (count ULP runs), 1 = start, 2 = locked
  VAR_XLOCK_PH,           // Last seen value of RTC counter bit XLOCK_BIT (flips once a second)
  VAR_XLOCK_SECS,         // Seconds counted by the lock (16-bit, wraps): for checking it against the RTC counter
  VAR_XLOCK_RESEL,        // Deep-sleep wakes where the crystal had to be selected again (each adds an RC spell)
  VAR_PARK_WAKE,          // VDD_PMU: ULP runs since the last battery check while parked
  VAR_BRUN,               // T-Beam: 1 = running on the battery, charge counter counting since VAR_BRUN_T0
  VAR_BRUN_T0H,           // Start of that battery run, seconds of RTC time (high and low 16 bits)
  VAR_BRUN_T0L,
  VAR_BRUN_MIN,           // Result of the current or last battery run: minutes measured (low, high 16 bits),
  VAR_BRUN_MINH,
  VAR_BRUN_UAH_H,         //   and charge drawn in units of 10 uAh (high and low 16 bits)
  VAR_BRUN_UAH_L,
  VAR_BRUN_C0H,           //   charge counter (discharged - charged, signed 32 bits) when the run started
  VAR_BRUN_C0L,
  VAR_PEK_EN,             // T-Beam: 1 = the ULP watches the AXP192 IRQ line (power button)
  VAR_PEK_LATCH,          // ULP: 1 = power button reported, wait for the CPU to clear the AXP192's IRQ
  VAR_TIME_SRC,           // Where the time last came from: TIME_SRC_* (status page)
  VAR_TIME_SRV,           // NTP: which server answered (index into ntp_server_label())
  VAR_TIME_AT_H,          // When (Unix time, high and low 16 bits); the system clock runs on through deep sleep
  VAR_TIME_AT_L,
  VAR_TRIM_STEP,          // Crystal drift trim (main CPU sets these from the measured drift; 0 = off):
  VAR_TRIM_DIVN,          //   every TRIM_DIVN seconds add TRIM_STEP to TRIM_ACC; each 16-bit overflow is one
  VAR_TRIM_DIR,           //   second of drift: TRIM_DIR 1 = crystal slow, add a second; 0 = fast, drop one
  VAR_TRIM_DIV,           // ULP: seconds since the last TRIM_ACC step
  VAR_TRIM_ACC,           // ULP: drift accumulator
  VAR_TRIM_PEND,          // ULP: corrections waiting for a safe moment (net seconds 5-50, clear of the chimes)
  VAR_TRIM_DONE,          // ULP: corrections applied (16-bit, wraps; diagnostics)
  VAR_RETRO_EN,           // Main CPU: 1 = the SET switch and digit buttons are fitted (ULP watches the SET pin)
  VAR_SYNC_SKIP,          // Main CPU: 1 = the next scheduled sync is skipped (crystal trimmed: one sync a day)
  VAR_XA_RTC0,            // Main CPU, drift trim: anchor = RTC counter (48 bits, low word first)
  VAR_XA_RTC1,
  VAR_XA_RTC2,
  VAR_XA_SECH,            //   and UTC (seconds, high and low 16 bits, + ms) of the NTP reply it was taken at
  VAR_XA_SECL,
  VAR_XA_MS,
  VAR_XT_PPMH,            //   measured crystal error, ppm x 100 (signed 32 bits; + = fast)
  VAR_XT_PPML,
  VAR_XT_N,               //   number of measurements (0 = not trimmed yet)
  VAR_STACK_PTR,          // Pointer to stack that begins at VAR_LAST
  VAR_STACK_REGION,       // Start of stack
};

// Wake reasons
enum {
  WAKE_NONE,
  WAKE_RESET_BUTTON,
  WAKE_UPDATE_NETTIME,
  WAKE_TUNE_ULP_TIMER,
  WAKE_DEBUG,
  WAKE_PARKED,            // Hands parked at 12:00:00 on low battery; main CPU saves state
  WAKE_CHIME,             // Quarter hour reached (net time): main CPU plays the chime
  WAKE_CONFIG_BUTTON,     // Config button pressed and released: main CPU opens the settings page (clock keeps running)
  WAKE_BATTERY_CHANGE,    // Config button held ~3 s: pause the hands and save their position, safe to remove the battery
  WAKE_PARK_CHECK,        // VDD_PMU: parked; wake briefly so the CPU reads the battery (charged yet?)
  WAKE_SET_SWITCH,        // Slide switch moved into or out of SET
  WAKE_POWER_KEY,         // T-Beam: the AXP192 power button (PWR) was pressed; the CPU reads which press
};

// Time sources (VAR_TIME_SRC)
enum { TIME_SRC_NONE, TIME_SRC_NTP, TIME_SRC_HAND, TIME_SRC_GPS };

// Tick actions
enum {
  TICK_NONE,
  TICK_NORMAL,
  TICK_FWD,
  TICK_REV,
  TICK_STOP,              // Clock ahead: hands stopped, waiting for network time to catch up
};

/**
 * Alias for branching if R0 > 0
 */
#define X_BGZ(label) \
    M_BGE(label, 1)

/**
 * Alias for branching if R0 == 0
 */
#define X_BZ(label) \
    M_BL(label, 1)

/**
 * Branch to label if reg == value
 * Uses R3 for operation
 */
#define X_BEQ(label, reg, value) \
    I_MOVR(R3, reg), \
    I_SUBI(R3, R3, value), \
    M_BXZ(label)

/**
 * Helper function for X_BNE()
 */
#define __X_BNE(label, reg, value, marker) \
    I_MOVR(R3, reg), \
    I_SUBI(R3, R3, value), \
    M_BXZ(marker), \
    M_BX(label), \
  M_LABEL(marker)

/**
 * Branch to label if reg != value
 * Uses R3 for operation
 */
#define X_BNE(label, reg, value) \
    __X_BNE(label, reg, value,  LBL_MARKER+__LINE__)

/**
 *  Load RTCMEM[var] into register (R0 - R2).
 */
#define X_RTC_GETR(var, reg) \
    I_MOVI(R3, var), \
    I_LD(reg, R3, 0)

/**
 * Save register value (R0 - R2) into RTCMEM[var].
 */
#define X_RTC_SETR(var, reg) \
    I_MOVI(R3, var), \
    I_ST(reg, R3, 0)

/**
 * Save constant value into RTCMEM[var].
 * Uses R2 - R3 for operation
 */ 
#define X_RTC_SETI(var, value) \
    I_MOVI(R3, var), \
    I_MOVI(R2, value), \
    I_ST(R2, R3, 0)

/**
 * Set RTCMEM[dest_var] = RTCMEM[src_var]
 * Uses R2 - R3 for operation
 */
#define X_RTC_SETV(dest_var, src_var) \
    X_RTC_GETR(src_var, R2), \
    X_RTC_SETR(dest_var, R2)

/**
 * Increment RTCMEM[var] by 1.
 * Uses R3 for operation
 * R0 holds the final value of the variable.
 */
#define X_RTC_INC(var) \
    X_RTC_GETR(var, R0), \
    I_ADDI(R0, R0, 1), \
    X_RTC_SETR(var, R0)

/**
 * Decrement RTCMEM[var] by 1.
 * Uses R3 for operation
 * R0 holds the final value of the variable.
 */
#define X_RTC_DEC(var) \
    X_RTC_GETR(var, R0), \
    I_SUBI(R0, R0, 1), \
    X_RTC_SETR(var, R0)

/**
 * Branch to given label if RTCMEM[var1] < RTCMEM[var2]
 * Uses R1 - R3 for operation
 */
#define X_RTC_BLV(label, var1, var2) \
    X_RTC_GETR(var1, R1), \
    X_RTC_GETR(var2, R2), \
    I_SUBR(R1, R1, R2), \
    M_BXF(label)

/**
 * Branch to given label if RTCMEM[var1] >= RTCMEM[var2]
 * Uses R1 - R3 for operation
 */
#define X_RTC_BGEV(label, var1, var2) \
    X_RTC_GETR(var1, R1), \
    X_RTC_GETR(var2, R2), \
    I_SUBR(R1, R2, R1), \
    M_BXZ(label), \
    M_BXF(label)

/**
 * Branch to given label if RTCMEM[var] < value
 * Uses R0, R3 for operation
 */
#define X_RTC_BLI(label, var, value) \
    X_RTC_GETR(var, R0), \
    M_BL(label, value)

/**
 * Branch to given label if RTCMEM[var] >= value
 * Uses R0, R3 for operation
 */
#define X_RTC_BGEI(label, var, value) \
    X_RTC_GETR(var, R0), \
    M_BGE(label, value)

/**
 * Branch to given label if RTCMEM[var1] == value
 * Uses R1 - R3 for operation
 */
#define X_RTC_BEQI(label, var, value) \
    X_RTC_GETR(var, R2), \
    X_BEQ(label, R2, value)

/**
 * Branch to given label if RTCMEM[var1] != value
 * Uses R1 - R3 for operation
 */
#define X_RTC_BNEI(label, var, value) \
    X_RTC_GETR(var, R2), \
    X_BNE(label, R2, value)

/**
 * Branch to given label VAR_ULP_CALL_COUNT & mask != 0
 * Uses R0 for operation
 */
#define X_MASK_BNE(label, mask) \
    X_RTC_GETR(VAR_ULP_CALL_COUNT, R0), \
    I_ANDI(R0, R0, mask), \
    X_BGZ(label)


/**
 * Push register onto stack.
 * Uses R2 - R3 for operation
 */
#define X_STACK_PUSHR(reg) \
    I_MOVI(R3, VAR_STACK_PTR), \
    I_LD(R2, R3, 0), \
    I_ST(reg, R2, 0), \
    I_ADDI(R2, R2, 1), \
    I_ST(R2, R3, 0)

/**
 * Push constant onto stack.
 * Uses R2 - R3 for operation
 */
#define X_STACK_PUSHI(value) \
    I_MOVI(R2, value), \
    I_MOVI(R3, VAR_STACK_PTR), \
    I_LD(R3, R3, 0), \
    I_ST(R2, R3, 0), \
    I_ADDI(R3, R3, 1), \
    I_MOVI(R2, VAR_STACK_PTR), \
    I_ST(R3, R2, 0)

/**
 * Push content of RTCMEM[var] onto stack.
 * Uses R1 - R3 for operation
 */
#define X_STACK_PUSHV(var) \
    X_RTC_GETR(var, R1), \
    X_STACK_PUSHR(R1)

/**
 * Push element at given position from top of stack onto the stack.
 * Uses R2 - R3 for operation
 */
#define X_STACK_PUSHE(count) \
    I_MOVI(R3, VAR_STACK_PTR), \
    I_LD(R2, R3, 0), \
    I_SUBI(R2, R2, count+1), \
    I_LD(R3, R2, 0), \
    I_ADDI(R2, R2, count+1), \
    I_ST(R3, R2, 0), \
    I_MOVI(R3, VAR_STACK_PTR), \
    I_ADDI(R2, R2, 1), \
    I_ST(R2, R3, 0)

/**
 * Peek at an element from the top of the stack.
 * Uses R2 - R3 for operation
 */
#define X_STACK_PEEK(reg, count) \
    I_MOVI(R3, VAR_STACK_PTR), \
    I_LD(R2, R3, 0), \
    I_SUBI(R2, R2, count+1), \
    I_LD(reg, R2, 0)
  
/**
 * Update a specific element from the top of the stack.
 * Uses R2 - R3 for operation
 */
#define X_STACK_POKE(reg, count) \
    I_MOVI(R3, VAR_STACK_PTR), \
    I_LD(R2, R3, 0), \
    I_SUBI(R2, R2, count+1), \
    I_ST(reg, R2, 0)


/**
 * Pop a given number of elements off the top of the stack.
 * Uses R2 - R3 for operation
 */
#define X_STACK_POPI(count) \
    I_MOVI(R3, VAR_STACK_PTR), \
    I_LD(R2, R3, 0), \
    I_SUBI(R2, R2, count), \
    I_ST(R2, R3, 0)

/**
 * Pop a given number of elements off the top of the stack, returning last element in reg
 * Uses R2 - R3 for operation
 */
#define X_STACK_POP(reg, count) \
    X_STACK_POPI(count), \
    I_LD(reg, R2, 0)

/**
 * Helper for X_CALL() that auto-generates return address marker.
 * Uses R2 - R3 for operation
 */
#define __X_CALL(label, marker) \
    M_MOVL(R1, marker), \
    X_STACK_PUSHR(R1), \
    M_BX(label), \
  M_LABEL(marker) 

/**
 * Call subroutine addressed by label.
 * Uses R2 - R3 for operation
 */
#define X_CALL(label) \
    __X_CALL(label, LBL_MARKER+__LINE__)

/**
 * Return from subroutine.
 * Uses R1 - R3 for operation
 * - num_args: number of parameters for the target subroutine so the macro knows how to adjust the stack.
 */
#define X_RETURN(num_args) \
    X_STACK_PEEK(R1, 0), \
    X_STACK_POPI(num_args+1), \
    I_BXR(R1)

/**
 * Read GPIO pin value into R0.
 */
#define X_GPIO_GET(pin) \
    I_RD_REG(RTC_GPIO_IN_REG, RTC_GPIO_IN_NEXT_S+pin, RTC_GPIO_IN_NEXT_S+pin)

/**
 * Set GPIO pin value to target level
 */
#define X_GPIO_SET(pin, level) \
    I_WR_REG_BIT(RTC_GPIO_OUT_REG, RTC_GPIO_IN_NEXT_S+pin, level)

/**
 * Wait for MCU to become ready for wakeup
 */
#define __X_WAKE_WAIT(marker) \
  M_LABEL(marker), \
    I_RD_REG(RTC_CNTL_LOW_POWER_ST_REG, RTC_CNTL_RDY_FOR_WAKEUP_S, RTC_CNTL_RDY_FOR_WAKEUP_S), \
    M_BL(marker, 1), \

/**
 * Wake up MCU and halt ULP
 * 
 * Ideally, should call:
 * 
 *    __X_WAKE_WAIT(LBL_MARKER+__LINE__),
 * 
 * before I_WAKE(), but doing that causes WDT reset every few hours.
 * 
 * So removing this until there is more clarity.
 */
#define X_WAKE() \
    I_WAKE(), \
    I_HALT()

/**
 * R0 = R0 + ADC reading from GPIO32
 */
#define __X_ADC_SUM() \
    I_ADC(R1, 0, VDD_CHANNEL), \
    I_ADDR(R0, R0, R1)

/**
 * Sum 8 x ADC readings from GPIO32 and store result in R0
 * Uses R1 for operation
 */
#define X_ADC_SUM() \
    I_MOVI(R0, 0), \
    __X_ADC_SUM(), \
    __X_ADC_SUM(), \
    __X_ADC_SUM(), \
    __X_ADC_SUM(), \
    __X_ADC_SUM(), \
    __X_ADC_SUM(), \
    __X_ADC_SUM(), \
    __X_ADC_SUM()

/*
 * Toggle value of VAR_TICKPIN between 0 and 1
 * Uses R2 - R3 for operation
 */
#define X_FLIP_TICKPIN() \
    X_RTC_GETR(VAR_TICKPIN, R2), \
    I_ADDI(R2, R2, 1), \
    I_ANDI(R2, R2, 1), \
    X_RTC_SETR(VAR_TICKPIN, R2)

/**
 *  Helper function for __X_TICK()
 */
#define __X_TICK2(tickpin, duty) \
    X_GPIO_SET(tickpin, 1), \
    I_DELAY(duty*8), \
    X_GPIO_SET(tickpin, 0), \
    I_DELAY((100-duty)*8)

/**
 * Helper function for X_TICK() 
 */
#define __X_TICK(tickpin, duty, time, marker) \
    I_MOVI(R0, time), \
  M_LABEL(marker), \
    I_STAGE_RST(), \
  M_LABEL(marker+LBL_MARKER_NEXT), \
    __X_TICK2(tickpin, duty), \
    I_STAGE_INC(1), \
    M_BSLT(marker+LBL_MARKER_NEXT, 10), \
    I_SUBI(R0, R0, 1), \
    M_BGE(marker, 1)

/**
 * Generate a PWM waveform of a certain length of time.
 * Uses R0 for operation
 * - tickpin: TICKPIN1, TICKPIN2
 * - duty: NORM_TICK_ON_US, FWD_TICK_ON_US, REV_TICK_ON_US etc.
 * - time: length in msecs
 */
#define X_TICK(tickpin, duty, time) \
    __X_TICK(tickpin, duty, time, LBL_MARKER+__LINE__)

/**
 * Helper function for X_DELAY_MS() 
 */
#define __X_DELAY_MS(time, marker) \
    I_STAGE_RST(), \
  M_LABEL(marker), \
    I_STAGE_INC(1), \
    M_BSGE(marker+LBL_MARKER_NEXT, time), \
    I_DELAY(8000), \
    M_BX(marker), \
  M_LABEL(marker+LBL_MARKER_NEXT)

/**
 * Delay for given length of time in msecs.
 */
#define X_DELAY_MS(time) \
    __X_DELAY_MS(time, LBL_MARKER+__LINE__)

/**
 * VAR_ULP_CALL_COUNT = (VAR_ULP_CALL_COUNT + 1) % 8
 * Uses R3 for operation
 * R0 holds the final value of the variable.
 */
#define X_INC_ULP_CALL_COUNT() \
    X_RTC_INC(VAR_ULP_CALL_COUNT), \
    I_ANDI(R0, R0, 7), \
    X_RTC_SETR(VAR_ULP_CALL_COUNT, R0)

/**
 * Left-shift reg1 by the number of 1s in lower 4-bits of reg2
 * Uses R3 for operation
 */
#define X_LSHIFT(reg1, reg2) \
    I_MOVR(R3, reg2), \
    I_ANDI(reg2, reg2, 0x1), \
    I_LSHR(reg1, reg1, reg2), \
    I_MOVR(reg2, R3), \
    I_ANDI(reg2, reg2, 0x2), \
    I_RSHI(reg2, reg2, 1), \
    I_LSHR(reg1, reg1, reg2), \
    I_MOVR(reg2, R3), \
    I_ANDI(reg2, reg2, 0x4), \
    I_RSHI(reg2, reg2, 2), \
    I_LSHR(reg1, reg1, reg2), \
    I_MOVR(reg2, R3), \
    I_ANDI(reg2, reg2, 0x8), \
    I_RSHI(reg2, reg2, 3), \
    I_LSHR(reg1, reg1, reg2)


/////////////////////////////////////////////////////////////////////////////////
// Runtime parameters
//
// The ULP program uses placeholder immediates PS(id) for values that come from the
// settings page. After loading, the main CPU finds each placeholder (in MOVI/ANDI/SUBI
// immediates, DELAY cycles and relative-branch compare values) and writes the real value.
/////////////////////////////////////////////////////////////////////////////////
enum {
  ID_NORM_ON, ID_NORM_OFF, ID_NORM_MS, ID_NORM_MS_B, ID_NORM_FILL, ID_NORM_FILL_B,
  ID_FWD_ON, ID_FWD_OFF, ID_FWD_MS, ID_FWD_MS_B, ID_FWD_FILL, ID_FWD_FILL_B,
  ID_FWD_MASK, ID_DIFF_THR, ID_TOL, ID_TOL_HI, ID_TOL_HI_N, ID_ALLOW_REV,
  ID_COUNT
};
#define PS_BASE                 0xFF00
#define PS(id)                  (PS_BASE + (id))

/**
 * Helper for X_PULSE_LOAD()
 */
#define __X_PULSE_LOAD(id, id_boost, marker) \
    I_MOVI(R0, PS(id)), \
    X_RTC_BGEV(marker, VAR_ADC_VDD, VAR_ADC_VBOOST), \
    I_MOVI(R0, PS(id_boost)), \
  M_LABEL(marker)

/**
 * R0 = runtime parameter id, or id_boost when supply voltage is below the boost threshold.
 * Uses R1 - R3 for comparison.
 */
#define X_PULSE_LOAD(id, id_boost) \
    __X_PULSE_LOAD(id, id_boost, LBL_MARKER+__LINE__)

/**
 * Helper for X_TICKR()
 */
#define __X_TICKR(tickpin, id_on, id_off, marker) \
  M_LABEL(marker), \
    I_STAGE_RST(), \
  M_LABEL(marker+LBL_MARKER_NEXT), \
    X_GPIO_SET(tickpin, 1), \
    I_DELAY(PS(id_on)), \
    X_GPIO_SET(tickpin, 0), \
    I_DELAY(PS(id_off)), \
    I_STAGE_INC(1), \
    M_BSLT(marker+LBL_MARKER_NEXT, 10), \
    I_SUBI(R0, R0, 1), \
    M_BGE(marker, 1)

/**
 * PWM tick pulse lasting R0 msecs (R0 must be >= 1); on/off times are runtime parameters (100us period).
 */
#define X_TICKR(tickpin, id_on, id_off) \
    __X_TICKR(tickpin, id_on, id_off, LBL_MARKER+__LINE__)

/**
 * Helper for X_DELAY_R0()
 */
#define __X_DELAY_R0(marker) \
  M_LABEL(marker), \
    M_BL(marker+LBL_MARKER_NEXT, 1), \
    I_DELAY(8000), \
    I_SUBI(R0, R0, 1), \
    M_BX(marker), \
  M_LABEL(marker+LBL_MARKER_NEXT)

/**
 * Delay for R0 msecs (R0 may be 0).
 */
#define X_DELAY_R0() \
    __X_DELAY_R0(LBL_MARKER+__LINE__)
