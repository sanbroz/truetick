/*
 * ulpcode.h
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

// Included once per pin map from espclock4.h (ULP_CODE_NAME, ulppins.h): no include guard.

const ulp_insn_t ULP_CODE_NAME[] = {
  /////////////////////////////////////////////////////////////////////////////////
  // Stress test logic. If this is included, normal code will not be executed.
  /////////////////////////////////////////////////////////////////////////////////
#ifdef STRESS_TEST
  M_LABEL(LBL_STRESS_TEST),
    // Check pause flag
    X_RTC_BEQI(LBL_STRESS_TEST+LBL_NEXT, VAR_PAUSE_CLOCK, 0),
    I_HALT(),
  M_LABEL(LBL_STRESS_TEST+LBL_NEXT),
    // Check current direction
    X_RTC_BEQI(LBL_STRESS_TEST+LBL_NEXT*2, VAR_TICK_ACTION, TICK_FWD),
    X_RTC_BEQI(LBL_STRESS_TEST+LBL_NEXT*3, VAR_TICK_ACTION, TICK_REV),
    // Normal tick
    X_RTC_GETR(VAR_TICK_DELAY, R0), I_MOVI(R1, NORM_COUNT_MASK), X_LSHIFT(R0, R1), X_STACK_PUSHR(R0),
    X_MASK_BNE(LBL_STRESS_TEST+LBL_NEXT*4, NORM_COUNT_MASK),
    X_CALL(LBL_FN_NORM_TICK),
    M_BX(LBL_STRESS_TEST+LBL_NEXT*5),
    // Forward tick
  M_LABEL(LBL_STRESS_TEST+LBL_NEXT*2),
    X_RTC_GETR(VAR_TICK_DELAY, R0), I_MOVI(R1, FWD_COUNT_MASK), X_LSHIFT(R0, R1), X_STACK_PUSHR(R0),
    X_MASK_BNE(LBL_STRESS_TEST+LBL_NEXT*4, FWD_COUNT_MASK),
    X_CALL(LBL_FN_FWD_TICK),
    M_BX(LBL_STRESS_TEST+LBL_NEXT*5),
    // Reverse tick A
  M_LABEL(LBL_STRESS_TEST+LBL_NEXT*3),
    X_RTC_BLI(LBL_STRESS_TEST+LBL_NEXT*7, VAR_CLK_SS, REV_TICKA_LO),
    X_RTC_BGEI(LBL_STRESS_TEST+LBL_NEXT*7, VAR_CLK_SS, REV_TICKA_HI),
    X_RTC_GETR(VAR_TICK_DELAY, R0), I_MOVI(R1, REV_COUNT_MASK), X_LSHIFT(R0, R1), X_STACK_PUSHR(R0),
    X_MASK_BNE(LBL_STRESS_TEST+LBL_NEXT*4, REV_COUNT_MASK),
    X_CALL(LBL_FN_REV_TICKA),
    M_BX(LBL_STRESS_TEST+LBL_NEXT*5),
    // Reverse tick B
  M_LABEL(LBL_STRESS_TEST+LBL_NEXT*7),
    X_RTC_GETR(VAR_TICK_DELAY, R0), I_MOVI(R1, REV_COUNT_MASK), X_LSHIFT(R0, R1), X_STACK_PUSHR(R0),
    X_MASK_BNE(LBL_STRESS_TEST+LBL_NEXT*4, REV_COUNT_MASK),
    X_CALL(LBL_FN_REV_TICKB),
    M_BX(LBL_STRESS_TEST+LBL_NEXT*5),
    // No-op - filler wait
  M_LABEL(LBL_STRESS_TEST+LBL_NEXT*4),
    X_DELAY_MS(MAX_PULSE_MS),
    // Pause when number of ticks in VAR_TICK_DELAY is done
  M_LABEL(LBL_STRESS_TEST+LBL_NEXT*5),
    X_STACK_POP(R1, 1),
    X_RTC_INC(VAR_ULP_CALL_COUNT),
    I_SUBR(R0, R1, R0),
    M_BXZ(LBL_STRESS_TEST+LBL_NEXT*6),
    I_HALT(),
  M_LABEL(LBL_STRESS_TEST+LBL_NEXT*6),
    // Wake up main core
    X_RTC_SETI(VAR_ULP_CALL_COUNT, 0),
    X_RTC_SETI(VAR_PAUSE_CLOCK, 1),
    X_WAKE(),
#else // !STRESS_TEST
#if U_HAS_XLOCK || defined(XLOCK_TEST_BIT)
  /////////////////////////////////////////////////////////////////////////////////
  // Crystal lock. The run that starts a new second (VAR_ULP_CALL_COUNT == 0: tick, net time + 1 s) is
  // chosen by the RTC counter, which counts the 32.768 kHz crystal: bit 15 flips every 32768 cycles = 1 s.
  // The ULP's own run length (pulse timing from the 8 MHz RC) then no longer affects timekeeping.
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_XLOCK),
    X_RTC_BEQI(LBL_XLOCK+LBL_NEXT*9, VAR_XLOCK, 0),               // Off: one second = ULP_CALL_PER_SEC runs
    I_WR_REG_BIT(RTC_CNTL_TIME_UPDATE_REG, RTC_CNTL_TIME_UPDATE_S, 1),   // Latch the RTC counter
    I_DELAY(400),                                                 // > 1 slow clock cycle
  M_LABEL(LBL_XLOCK+LBL_NEXT),
    I_RD_REG(RTC_CNTL_TIME_UPDATE_REG, RTC_CNTL_TIME_VALID_S, RTC_CNTL_TIME_VALID_S),
    M_BL(LBL_XLOCK+LBL_NEXT, 1),
    I_RD_REG(RTC_CNTL_TIME0_REG, XLOCK_BIT, XLOCK_BIT),           // R0 = second parity
    I_MOVR(R1, R0),
    X_RTC_BEQI(LBL_XLOCK+LBL_NEXT*3, VAR_XLOCK, 1),               // Just started: note the phase only
    X_RTC_GETR(VAR_XLOCK_PH, R0),
    I_SUBR(R0, R0, R1),
    M_BXZ(LBL_XLOCK+LBL_NEXT*2),
    X_RTC_SETR(VAR_XLOCK_PH, R1),                                 // New second: this is the once-a-second run
    X_RTC_SETI(VAR_ULP_CALL_COUNT, 0),
    X_RTC_INC(VAR_XLOCK_SECS),
    M_BX(LBL_XLOCK+LBL_NEXT*9),
  M_LABEL(LBL_XLOCK+LBL_NEXT*2),                                  // Same second: never the once-a-second run
    X_RTC_BNEI(LBL_XLOCK+LBL_NEXT*9, VAR_ULP_CALL_COUNT, 0),
    X_RTC_SETI(VAR_ULP_CALL_COUNT, 1),
    M_BX(LBL_XLOCK+LBL_NEXT*9),
  M_LABEL(LBL_XLOCK+LBL_NEXT*3),
    X_RTC_SETR(VAR_XLOCK_PH, R1),
    X_RTC_SETI(VAR_XLOCK, 2),
  M_LABEL(LBL_XLOCK+LBL_NEXT*9),
#endif
  /////////////////////////////////////////////////////////////////////////////////
  // Status LED: on for the first N ULP calls of each second (1 call = 125ms)
  //   hands stopped waiting for time: 1 call every 2nd second; failing syncs: 1 call every 4th second; else off
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_LED),
    X_RTC_BNEI(LBL_LED+LBL_NEXT*9, VAR_LED_CPU, 0),               // Main CPU owns the LED
    X_RTC_BEQI(LBL_LED+LBL_NEXT*4, VAR_PARK, 2),                  // Parked: LED off to save the battery
    X_RTC_GETR(VAR_LED_FAIL, R1),
    X_RTC_GETR(VAR_TICK_ACTION, R0),
    I_SUBI(R0, R0, TICK_STOP),
    M_BXZ(LBL_LED+LBL_NEXT),
    X_RTC_GETR(VAR_SLEEP_COUNT, R0),                              // Failing sync: flash every 4th second only
    I_ANDI(R0, R0, 3),                                            //   (a quarter of the LED current)
    M_BXZ(LBL_LED+LBL_NEXT*2),
    M_BX(LBL_LED+LBL_NEXT*4),
  M_LABEL(LBL_LED+LBL_NEXT),                                      // Hands waiting: short flash every 2nd second
    I_MOVI(R1, 1),
    X_RTC_GETR(VAR_SLEEP_COUNT, R0),
    I_ANDI(R0, R0, 1),
    M_BXZ(LBL_LED+LBL_NEXT*2),
    M_BX(LBL_LED+LBL_NEXT*4),
  M_LABEL(LBL_LED+LBL_NEXT*2),
    X_RTC_GETR(VAR_ULP_CALL_COUNT, R0),
    I_SUBR(R0, R0, R1),                                           // call_count < N => LED on
    M_BXF(LBL_LED+LBL_NEXT*3),
  M_LABEL(LBL_LED+LBL_NEXT*4),
    X_LED_SET(U_LED_OFF),
    M_BX(LBL_LED+LBL_NEXT*9),
  M_LABEL(LBL_LED+LBL_NEXT*3),
    X_LED_SET(U_LED_ON),
  M_LABEL(LBL_LED+LBL_NEXT*9),
#if U_HAS_DIVIDER // otherwise the CPU reads the battery from a power chip
  /////////////////////////////////////////////////////////////////////////////////
  // Check VDD every second via ADC on voltage divider
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_CHECK_VDD),
    // Only check VDD every sec, and only with a divider fitted (VAR_VDD_EN; else the supply counts as full)
    X_MASK_BNE(LBL_CHECK_VDD+LBL_NEXT*9, NORM_COUNT_MASK),
    X_RTC_BEQI(LBL_CHECK_VDD+LBL_NEXT*9, VAR_VDD_EN, 0),
    // Read VDD via ADC
    X_ADC_SUM(),                                                  // R0 = ADC_SUM                 
    I_RSHI(R0, R0, 3),                                            // R0 = ADC_SUM /  8
    X_STACK_PUSHR(R0),
    X_RTC_BLV(LBL_CHECK_VDD+LBL_NEXT, VAR_ADC_VDD, VAR_ADC_VDDL),
    // If (old ADC_VDD >= ADC_VDDL), check that we are going low and need to pause clock
    X_STACK_POP(R0, 1),
    X_RTC_SETR(VAR_ADC_VDD, R0),
    X_RTC_BGEV(LBL_CHECK_VDD+LBL_NEXT*9, VAR_ADC_VDD, VAR_ADC_VDDL),
    X_RTC_SETI(VAR_PAUSE_CLOCK, 1),
    M_BX(LBL_COMMON_HALT),
    // If (old ADC_VDD < ADC_VDDL), check that we are going high and need to start clock again
  M_LABEL(LBL_CHECK_VDD+LBL_NEXT),
    X_STACK_POP(R0, 1),
    X_RTC_SETR(VAR_ADC_VDD, R0),
    X_RTC_BGEV(LBL_CHECK_VDD+LBL_NEXT*2, VAR_ADC_VDD, VAR_ADC_VDDH),
    M_BX(LBL_COMMON_HALT),
    // Restart clock after power is restored
  M_LABEL(LBL_CHECK_VDD+LBL_NEXT*2),
    M_BX(LBL_COMMON_RESTART_CLOCK),
  M_LABEL(LBL_CHECK_VDD+LBL_NEXT*9),
#endif // NO_VDD_CHECK
  /////////////////////////////////////////////////////////////////////////////////
  // Parked at 12:00:00 on low battery: stay parked until the supply is restored
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_CHECK_PARKED),
    X_RTC_BNEI(LBL_CHECK_PARKED+LBL_NEXT*9, VAR_PARK, 2),
    X_RTC_BGEV(LBL_CHECK_PARKED+LBL_NEXT, VAR_ADC_VDD, VAR_ADC_VDDH),
#if U_HAS_PMU
    // Only the CPU can read the battery: wake it every 10 minutes, so a recharged clock starts again
    X_RTC_INC(VAR_PARK_WAKE),
    X_RTC_BLI(LBL_CHECK_PARKED+LBL_NEXT*2, VAR_PARK_WAKE, 600 * ULP_CALL_PER_SEC),
    X_RTC_SETI(VAR_PARK_WAKE, 0),
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_PARK_CHECK),
    I_WAKE(),
  M_LABEL(LBL_CHECK_PARKED+LBL_NEXT*2),
#endif
    M_BX(LBL_COMMON_HALT),
  M_LABEL(LBL_CHECK_PARKED+LBL_NEXT),
    X_RTC_SETI(VAR_PARK, 0),                                      // Supply restored: hands are at 12:00:00, catch up
    M_BX(LBL_COMMON_RESTART_CLOCK),
  M_LABEL(LBL_CHECK_PARKED+LBL_NEXT*9),
  /////////////////////////////////////////////////////////////////////////////////
  // Low battery: below VPARK, mark park pending (the clock keeps running until 12:00:00)
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_PARK),
    X_RTC_BEQI(LBL_PARK+LBL_NEXT*9, VAR_ADC_VPARK, 0),            // Parking disabled
    X_RTC_BEQI(LBL_PARK+LBL_NEXT, VAR_PARK, 1),
    X_RTC_BGEV(LBL_PARK+LBL_NEXT*9, VAR_ADC_VDD, VAR_ADC_VPARK),
    X_RTC_SETI(VAR_PARK, 1),
    M_BX(LBL_PARK+LBL_NEXT*9),
  M_LABEL(LBL_PARK+LBL_NEXT),
    X_RTC_BLV(LBL_PARK+LBL_NEXT*9, VAR_ADC_VDD, VAR_ADC_VDDH),    // Park pending: cancel if supply recovers
    X_RTC_SETI(VAR_PARK, 0),
  M_LABEL(LBL_PARK+LBL_NEXT*9),
  /////////////////////////////////////////////////////////////////////////////////
  // Check reset button
  /////////////////////////////////////////////////////////////////////////////////
#if U_HAS_RESETBTN
  M_LABEL(LBL_CHECK_RESETBTN),
    X_GPIO_GET(U_RESETBTN),                                     // Active LOW
    X_BGZ(LBL_CHECK_RESETBTN+LBL_NEXT*9),
    X_DELAY_MS(50),                                               // Debounce check
    X_GPIO_GET(U_RESETBTN),
    X_BGZ(LBL_CHECK_RESETBTN+LBL_NEXT*9),                         // At this point, we are certain reset button has been pressed
    X_RTC_BEQI(LBL_CHECK_RESETBTN+LBL_NEXT,   VAR_PAUSE_CLOCK, 0),// VAR_PAUSE_CLOCK == 0
    X_RTC_BEQI(LBL_CHECK_RESETBTN+LBL_NEXT*2, VAR_PAUSE_CLOCK, 2),// VAR_PAUSE_CLOCK == 2
    M_BX(LBL_COMMON_HALT),                                        // VAR_PAUSE_CLOCK == 1
    // Reset button press detected when VAR_PAUSE_CLOCK == 1; pause clock and inform main core
  M_LABEL(LBL_CHECK_RESETBTN+LBL_NEXT),
    X_RTC_SETI(VAR_PAUSE_CLOCK, 1),
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_RESET_BUTTON),
    M_BX(LBL_COMMON_WAKE), 
    // Reset button press detected when VAR_PAUSE_CLOCK == 2; restart clock
  M_LABEL(LBL_CHECK_RESETBTN+LBL_NEXT*2),
    X_DELAY_MS(50),
    X_GPIO_GET(U_RESETBTN),
    X_BZ(LBL_CHECK_RESETBTN+LBL_NEXT*2),                          // Wait for reset button to be released
    M_BX(LBL_COMMON_RESTART_CLOCK),
  M_LABEL(LBL_CHECK_RESETBTN+LBL_NEXT*9),
#endif
  /////////////////////////////////////////////////////////////////////////////////
  // Config button (before the pause check, so it also works while the hands are paused).
  // LED on while held; after CFG_LONG_RUNS (~3 s) it blinks: release = prepare for a battery change.
  // The CPU is woken on release (keeps GPIO0 high at the CPU restart). Skips the once-a-second
  // call, so it can't clash with the chime/update/tune wake reasons.
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_CFGBTN),
    X_MASK_BNE(LBL_CFGBTN+LBL_NEXT, NORM_COUNT_MASK),
    M_BX(LBL_CFGBTN+LBL_NEXT*9),
  M_LABEL(LBL_CFGBTN+LBL_NEXT),
    X_GPIO_GET(U_CFGBTN),                                       // Active LOW
    X_BGZ(LBL_CFGBTN+LBL_NEXT*3),
    X_RTC_BGEI(LBL_CFGBTN+LBL_NEXT*2, VAR_CFG_ARMED, 200),        // Held: count runs (saturating)
    X_RTC_INC(VAR_CFG_ARMED),
  M_LABEL(LBL_CFGBTN+LBL_NEXT*2),
    X_LED_SET(U_LED_ON),
    X_RTC_BLI(LBL_CFGBTN+LBL_NEXT*9, VAR_CFG_ARMED, CFG_LONG_RUNS),
    X_MASK_BNE(LBL_CFGBTN+LBL_NEXT*9, 2),                         // Long press: blink
    X_LED_SET(U_LED_OFF),
    M_BX(LBL_CFGBTN+LBL_NEXT*9),
  M_LABEL(LBL_CFGBTN+LBL_NEXT*3),                                 // Released
    X_RTC_BEQI(LBL_CFGBTN+LBL_NEXT*9, VAR_CFG_ARMED, 0),
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_CONFIG_BUTTON),
    X_RTC_BLI(LBL_CFGBTN+LBL_NEXT*4, VAR_CFG_ARMED, CFG_LONG_RUNS),
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_BATTERY_CHANGE),
  M_LABEL(LBL_CFGBTN+LBL_NEXT*4),
    X_RTC_SETI(VAR_CFG_ARMED, 0),
    I_WAKE(),
  M_LABEL(LBL_CFGBTN+LBL_NEXT*9),
#if U_HAS_PEK
  /////////////////////////////////////////////////////////////////////////////////
  // T-Beam power button: the AXP192 pulls its IRQ line low on a short or long press and holds it there until
  // the CPU clears the status over I2C (which the ULP can't reach). Report it once; the latch is cleared
  // by the CPU after it has cleared the AXP192. Not on the once-a-second call (other wake reasons).
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_PEK),
    X_MASK_BNE(LBL_PEK+LBL_NEXT, NORM_COUNT_MASK),
    M_BX(LBL_PEK+LBL_NEXT*9),
  M_LABEL(LBL_PEK+LBL_NEXT),
    X_RTC_BEQI(LBL_PEK+LBL_NEXT*9, VAR_PEK_EN, 0),
    X_RTC_BNEI(LBL_PEK+LBL_NEXT*9, VAR_PEK_LATCH, 0),
    X_GPIO_GET(U_PEK),                                      // Active LOW
    X_BGZ(LBL_PEK+LBL_NEXT*9),
    X_RTC_SETI(VAR_PEK_LATCH, 1),
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_POWER_KEY),
    I_WAKE(),
  M_LABEL(LBL_PEK+LBL_NEXT*9),
#endif
  /////////////////////////////////////////////////////////////////////////////////
  // SET switch: wake the main CPU when it moves into or out of SET (not on the once-a-second call)
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_SETSW),
    X_MASK_BNE(LBL_SETSW+LBL_NEXT, NORM_COUNT_MASK),
    M_BX(LBL_SETSW+LBL_NEXT*9),
  M_LABEL(LBL_SETSW+LBL_NEXT),
    X_RTC_BEQI(LBL_SETSW+LBL_NEXT*9, VAR_RETRO_EN, 0),           // not fitted: the pin may float
    X_GPIO_GET(U_SETSW),                                    // Active LOW
    X_BGZ(LBL_SETSW+LBL_NEXT*2),
    X_RTC_BNEI(LBL_SETSW+LBL_NEXT*9, VAR_SET_SW, 0),
    X_RTC_SETI(VAR_SET_SW, 1),
    M_BX(LBL_SETSW+LBL_NEXT*3),
  M_LABEL(LBL_SETSW+LBL_NEXT*2),
    X_RTC_BEQI(LBL_SETSW+LBL_NEXT*9, VAR_SET_SW, 0),
    X_RTC_SETI(VAR_SET_SW, 0),
  M_LABEL(LBL_SETSW+LBL_NEXT*3),
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_SET_SWITCH),
    I_WAKE(),
  M_LABEL(LBL_SETSW+LBL_NEXT*9),
  /////////////////////////////////////////////////////////////////////////////////
  // Mailbox from main CPU: adjust clock time by +/-1s (hand trim)
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_MAILBOX),
    X_RTC_BEQI(LBL_MAILBOX+LBL_NEXT, VAR_CLK_ADJ, 1),
    X_RTC_BEQI(LBL_MAILBOX+LBL_NEXT*2, VAR_CLK_ADJ, 2),
    M_BX(LBL_MAILBOX+LBL_NEXT*9),
  M_LABEL(LBL_MAILBOX+LBL_NEXT),
    X_STACK_PUSHI(VAR_CLK_SS), X_STACK_PUSHI(VAR_CLK_MM), X_STACK_PUSHI(VAR_CLK_HH), X_CALL(LBL_FN_INC_CLOCK),
    X_RTC_SETI(VAR_CLK_ADJ, 0),
    M_BX(LBL_MAILBOX+LBL_NEXT*9),
  M_LABEL(LBL_MAILBOX+LBL_NEXT*2),
    X_STACK_PUSHI(VAR_CLK_SS), X_STACK_PUSHI(VAR_CLK_MM), X_STACK_PUSHI(VAR_CLK_HH), X_CALL(LBL_FN_DEC_CLOCK),
    X_RTC_SETI(VAR_CLK_ADJ, 0),
  M_LABEL(LBL_MAILBOX+LBL_NEXT*9),
  /////////////////////////////////////////////////////////////////////////////////
  // Jog: run the second hand at fast-forward rate (hand alignment from settings page)
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_JOG),
    X_RTC_BEQI(LBL_JOG+LBL_NEXT*9, VAR_JOG, 0),
    X_MASK_BNE(LBL_JOG+LBL_NEXT, PS(ID_FWD_MASK)),
    X_RTC_DEC(VAR_JOG),
    X_CALL(LBL_FN_FWD_TICK),
    M_BX(LBL_COMMON_HALT),
  M_LABEL(LBL_JOG+LBL_NEXT),
    X_DELAY_MS(MAX_PULSE_MS),
    M_BX(LBL_COMMON_HALT),
  M_LABEL(LBL_JOG+LBL_NEXT*9),
  /////////////////////////////////////////////////////////////////////////////////
  // Check whether clock is paused
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_CHECK_PAUSE_CLOCK),
    X_RTC_BEQI(LBL_CHECK_PAUSE_CLOCK+LBL_NEXT*9, VAR_PAUSE_CLOCK, 0),
    M_BX(LBL_COMMON_HALT), 
  M_LABEL(LBL_CHECK_PAUSE_CLOCK+LBL_NEXT*9),
  /////////////////////////////////////////////////////////////////////////////////
  // Perform tick action
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_DO_TICK_ACTION),
    // Only tick if VAR_TICK_DELAY == 0; otherwise decrement delay counter and run the filler delay. The
    // second is still counted (a delay of 4-8 runs always spans the once-a-second run).
    X_RTC_BEQI(LBL_DO_TICK_ACTION+LBL_NEXT, VAR_TICK_DELAY, 0),
    X_RTC_DEC(VAR_TICK_DELAY),
    X_DELAY_MS(MAX_PULSE_MS),
    M_BX(LBL_DO_TICK_ACTION+LBL_NEXT*6),
    // Decide which tick action to perform
  M_LABEL(LBL_DO_TICK_ACTION+LBL_NEXT),
    X_RTC_BEQI(LBL_DO_TICK_ACTION+LBL_NEXT*5, VAR_FAULT_HELD, 1),   // Hands held to show a fault
    X_RTC_BEQI(LBL_DO_TICK_ACTION+LBL_NEXT*5, VAR_TICK_ACTION, TICK_STOP),
    X_RTC_BEQI(LBL_DO_TICK_ACTION+LBL_NEXT*3, VAR_TICK_ACTION, TICK_FWD),
    X_RTC_BEQI(LBL_DO_TICK_ACTION+LBL_NEXT*4, VAR_TICK_ACTION, TICK_REV),
    // TICK_NORMAL
  M_LABEL(LBL_DO_TICK_ACTION+LBL_NEXT*2),
    X_MASK_BNE(LBL_DO_TICK_ACTION+LBL_NEXT*5, NORM_COUNT_MASK),   // Do not proceed if (VAR_ULP_CALL_COUNT & NORM_COUNT_MASK) != 0
    X_CALL(LBL_FN_NORM_TICK),                                     // Generate tick pulse
    M_BX(LBL_DO_TICK_ACTION+LBL_NEXT*6),
    // TICK_FWD
  M_LABEL(LBL_DO_TICK_ACTION+LBL_NEXT*3),
    X_MASK_BNE(LBL_DO_TICK_ACTION+LBL_NEXT*5, PS(ID_FWD_MASK)),   // Do not proceed if (VAR_ULP_CALL_COUNT & fast-forward mask) != 0
    X_CALL(LBL_FN_FWD_TICK),                                      // Generate tick pulse
    M_BX(LBL_DO_TICK_ACTION+LBL_NEXT*6),
    // TICKA_REV
  M_LABEL(LBL_DO_TICK_ACTION+LBL_NEXT*4),
    X_RTC_BLI(LBL_DO_TICK_ACTION+LBL_NEXT*7, VAR_CLK_SS, REV_TICKA_LO),
    X_RTC_BGEI(LBL_DO_TICK_ACTION+LBL_NEXT*7, VAR_CLK_SS, REV_TICKA_HI),
    X_MASK_BNE(LBL_DO_TICK_ACTION+LBL_NEXT*5, REV_COUNT_MASK),    // Do not proceed if (VAR_ULP_CALL_COUNT & REV_COUNT_MASK) != 0
    X_CALL(LBL_FN_REV_TICKA),                                     // Generate tick pulse
    M_BX(LBL_DO_TICK_ACTION+LBL_NEXT*6),
    // TICKB_REV
  M_LABEL(LBL_DO_TICK_ACTION+LBL_NEXT*7),
    X_MASK_BNE(LBL_DO_TICK_ACTION+LBL_NEXT*5, REV_COUNT_MASK),    // Do not proceed if (VAR_ULP_CALL_COUNT & REV_COUNT_MASK) != 0
    X_CALL(LBL_FN_REV_TICKB),                                     // Generate tick pulse
    M_BX(LBL_DO_TICK_ACTION+LBL_NEXT*6),
    // Filler delay
  // (A busy wait: skipping it on idle runs and sleeping on a second, longer wake period instead made the clock run
  // about 1.65x fast on the T-Beam, 4.5.0-test2. The ULP timer evidently doesn't honour I_SLEEP_CYCLE_SEL as expected.)
  M_LABEL(LBL_DO_TICK_ACTION+LBL_NEXT*5),
    X_DELAY_MS(MAX_PULSE_MS),
    // If 1 second has passed, we need to update some counters and increment network time
  M_LABEL(LBL_DO_TICK_ACTION+LBL_NEXT*6),
#if U_HAS_XLOCK || defined(XLOCK_TEST_BIT)
    X_MASK_BNE(LBL_TRIM+LBL_NEXT*6, NORM_COUNT_MASK),             // Relative branch: reaches only +/-127 words,
    M_BX(LBL_TRIM),                                               //   so the jump past the trim and chime code
  M_LABEL(LBL_TRIM+LBL_NEXT*6),                                   //   goes through an absolute one
    M_BX(LBL_DO_TICK_ACTION+LBL_NEXT*9),
  /////////////////////////////////////////////////////////////////////////////////
  // Crystal drift trim: every TRIM_DIVN seconds add TRIM_STEP to a 16-bit accumulator. Each overflow is one
  // second of drift, applied while the net seconds are 5-50 (a quarter-hour chime is never doubled or missed):
  // crystal slow = one extra net second, crystal fast = one net second dropped.
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_TRIM),
    X_RTC_BEQI(LBL_TRIM+LBL_NEXT*3, VAR_TRIM_STEP, 0),
    X_RTC_INC(VAR_TRIM_DIV),                                      // R0 = seconds since the last step
    X_RTC_GETR(VAR_TRIM_DIVN, R1),
    I_SUBR(R0, R0, R1),
    M_BXF(LBL_TRIM+LBL_NEXT*3),                                   // Fewer than TRIM_DIVN
    X_RTC_SETI(VAR_TRIM_DIV, 0),
    X_RTC_GETR(VAR_TRIM_ACC, R0),
    X_RTC_GETR(VAR_TRIM_STEP, R1),
    I_ADDR(R0, R0, R1),
    M_BXF(LBL_TRIM+LBL_NEXT),
    X_RTC_SETR(VAR_TRIM_ACC, R0),
    M_BX(LBL_TRIM+LBL_NEXT*3),
  M_LABEL(LBL_TRIM+LBL_NEXT),                                     // Overflow: one second of drift
    X_RTC_SETR(VAR_TRIM_ACC, R0),
    X_RTC_INC(VAR_TRIM_PEND),
  M_LABEL(LBL_TRIM+LBL_NEXT*3),
    X_RTC_BEQI(LBL_TRIM+LBL_NEXT*9, VAR_TRIM_PEND, 0),
    X_RTC_BLI(LBL_TRIM+LBL_NEXT*9, VAR_NET_SS, 5),
    X_RTC_BGEI(LBL_TRIM+LBL_NEXT*9, VAR_NET_SS, 51),
    X_RTC_GETR(VAR_TRIM_PEND, R0),
    I_SUBI(R0, R0, 1),
    X_RTC_SETR(VAR_TRIM_PEND, R0),
    X_RTC_INC(VAR_TRIM_DONE),
    X_RTC_BEQI(LBL_TRIM+LBL_NEXT*8, VAR_TRIM_DIR, 0),
    X_STACK_PUSHI(VAR_NET_SS), X_STACK_PUSHI(VAR_NET_MM), X_STACK_PUSHI(VAR_NET_HH), X_CALL(LBL_FN_INC_CLOCK),
  M_LABEL(LBL_TRIM+LBL_NEXT*9),                                   // The second's own step
    X_STACK_PUSHI(VAR_NET_SS), X_STACK_PUSHI(VAR_NET_MM), X_STACK_PUSHI(VAR_NET_HH), X_CALL(LBL_FN_INC_CLOCK),
  M_LABEL(LBL_TRIM+LBL_NEXT*8),                                   // Crystal fast: this second's step dropped
#else
    X_MASK_BNE(LBL_TRIM+LBL_NEXT*6, NORM_COUNT_MASK),             // Relative branch: reaches only +/-127 words,
    M_BX(LBL_TRIM),                                               //   so the jump past the chime code goes
  M_LABEL(LBL_TRIM+LBL_NEXT*6),                                   //   through an absolute one (as above)
    M_BX(LBL_DO_TICK_ACTION+LBL_NEXT*9),
  M_LABEL(LBL_TRIM),
    X_STACK_PUSHI(VAR_NET_SS), X_STACK_PUSHI(VAR_NET_MM), X_STACK_PUSHI(VAR_NET_HH), X_CALL(LBL_FN_INC_CLOCK),
#endif
    X_RTC_INC(VAR_SLEEP_COUNT),
    // Sun-time announcement due (net time EVT_HH:EVT_MM:00): wake main CPU, which also plays a quarter due now
    X_RTC_BNEI(LBL_CHIME+LBL_NEXT*3, VAR_NET_SS, 0),
    X_RTC_BLV(LBL_CHIME+LBL_NEXT*3, VAR_NET_HH, VAR_EVT_HH),
    X_RTC_BLV(LBL_CHIME+LBL_NEXT*3, VAR_EVT_HH, VAR_NET_HH),
    X_RTC_BLV(LBL_CHIME+LBL_NEXT*3, VAR_NET_MM, VAR_EVT_MM),
    X_RTC_BLV(LBL_CHIME+LBL_NEXT*3, VAR_EVT_MM, VAR_NET_MM),
    M_BX(LBL_CHIME+LBL_NEXT),
  M_LABEL(LBL_CHIME+LBL_NEXT*3),
    // Quarter hour (net time mm:00 with mm in 0/15/30/45): wake main CPU to chime
    X_RTC_BEQI(LBL_CHIME+LBL_NEXT*9, VAR_CHIME_EN, 0),
    X_RTC_BNEI(LBL_CHIME+LBL_NEXT*9, VAR_NET_SS, 0),
    X_RTC_BEQI(LBL_CHIME+LBL_NEXT, VAR_NET_MM, 0),
    X_RTC_BEQI(LBL_CHIME+LBL_NEXT*9, VAR_CHIME_EN, CHIME_EVERY_HOUR),
    X_RTC_BEQI(LBL_CHIME+LBL_NEXT, VAR_NET_MM, 30),
    X_RTC_BEQI(LBL_CHIME+LBL_NEXT*9, VAR_CHIME_EN, CHIME_EVERY_HALF),
    X_RTC_BEQI(LBL_CHIME+LBL_NEXT, VAR_NET_MM, 15),
    X_RTC_BEQI(LBL_CHIME+LBL_NEXT, VAR_NET_MM, 45),
    M_BX(LBL_CHIME+LBL_NEXT*9),
  M_LABEL(LBL_CHIME+LBL_NEXT),
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_CHIME),
    I_WAKE(),
  M_LABEL(LBL_CHIME+LBL_NEXT*9),
    X_RTC_BEQI(LBL_DO_TICK_ACTION+LBL_NEXT*9, VAR_UPDATE_PENDING, 0),
    X_RTC_DEC(VAR_UPDATE_PENDING),
    X_RTC_BNEI(LBL_DO_TICK_ACTION+LBL_NEXT*9, VAR_UPDATE_PENDING, 0),
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_UPDATE_NETTIME),
    I_WAKE(),
  M_LABEL(LBL_DO_TICK_ACTION+LBL_NEXT*9),
    // Park pending and hands at 12:00:00: park and tell the main CPU to save state
    X_RTC_BNEI(LBL_PARK+LBL_NEXT*5, VAR_PARK, 1),
    X_RTC_BNEI(LBL_PARK+LBL_NEXT*5, VAR_CLK_HH, 0),
    X_RTC_BNEI(LBL_PARK+LBL_NEXT*5, VAR_CLK_MM, 0),
    X_RTC_BNEI(LBL_PARK+LBL_NEXT*5, VAR_CLK_SS, 0),
    X_RTC_SETI(VAR_PARK, 2),
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_PARKED),
    M_BX(LBL_COMMON_WAKE),
  M_LABEL(LBL_PARK+LBL_NEXT*5),
    // Fault indication: when the hands reach the fault minute (hh:50:00 / hh:55:00), hold them there
    X_RTC_BEQI(LBL_FAULT+LBL_NEXT*9, VAR_FAULT_MM, 0),
    X_RTC_BNEI(LBL_FAULT+LBL_NEXT*9, VAR_FAULT_HELD, 0),
    X_RTC_BNEI(LBL_FAULT+LBL_NEXT*9, VAR_CLK_SS, 0),
    X_RTC_GETR(VAR_CLK_MM, R0),
    X_RTC_GETR(VAR_FAULT_MM, R1),
    I_SUBR(R0, R0, R1),
    M_BXZ(LBL_FAULT+LBL_NEXT),
    M_BX(LBL_FAULT+LBL_NEXT*9),
  M_LABEL(LBL_FAULT+LBL_NEXT),
    X_RTC_SETI(VAR_FAULT_HELD, 1),
  M_LABEL(LBL_FAULT+LBL_NEXT*9),
  /////////////////////////////////////////////////////////////////////////////////
  // Based on clock and net time difference, decide on next tick action 
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_COMPUTE_TICK_ACTION),
    // Default next tick action is TICK_NORMAL
    X_RTC_SETV(VAR_PREV_TACTION, VAR_TICK_ACTION),
    X_RTC_SETI(VAR_TICK_ACTION, TICK_NORMAL),                     
    // If diff(clock, net) == 0 Then no change i.e. TICK_NORMAL
    X_CALL(LBL_FN_CALC_TIME_DIFF),                                
    X_BGZ(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*2),
    // Tick action - TICK_NORMAL
    X_RTC_BNEI(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*9, VAR_PREV_TACTION, TICK_REV),
    X_RTC_SETI(VAR_TICK_DELAY, ULP_CALL_PER_SEC/2),               // If previous tick action == TICK_REV, delay for 0.5sec
    M_BX(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*9),
  M_LABEL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*2),
    // If diff(clock, net) >= threshold, Then TICK_STOP (or TICK_REV if reverse is allowed)
    I_MOVI(R1, PS(ID_DIFF_THR)),
    I_SUBR(R0, R1, R0),
    M_BXZ(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*5),
    M_BXF(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*5),
    // Tick action = TICK_FWD
    X_RTC_BEQI(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*3, VAR_PREV_TACTION, TICK_FWD), // If previous tick action is TICK_FWD, then proceed
    X_RTC_GETR(VAR_DIFF_PACKED, R0),
    M_BL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*9, PS(ID_TOL)),                   // Do not start TICK_FWD if ABS(diff(clock, net)) < tolerance
    I_SUBI(R0, R0, PS(ID_TOL_HI)),                                          //   (diff in 11:59:(61-tol)..11:59:59 means clock is ahead by < tolerance)
    M_BL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*9, PS(ID_TOL_HI_N)),
    // Confirm tick action = TICK_FWD
  M_LABEL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*3),
    X_RTC_BNEI(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*4, VAR_PREV_TACTION, TICK_REV),        
    X_RTC_SETI(VAR_TICK_DELAY, ULP_CALL_PER_SEC),                 // If previous tick action is TICK_REV, we need to set a delay due to change in direction
  M_LABEL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*4),
    X_RTC_SETI(VAR_TICK_ACTION, TICK_FWD),
    X_RTC_SETI(VAR_DEBUG, TICK_FWD),
    M_BX(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*9),
    // Tick action = TICK_REV
  M_LABEL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*5),
    X_RTC_BEQI(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*6, VAR_PREV_TACTION, TICK_REV), // If previous tick action is TICK_REV, then proceed
    X_RTC_BEQI(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*6, VAR_PREV_TACTION, TICK_STOP),// If previous tick action is TICK_STOP, then proceed
    X_RTC_GETR(VAR_DIFF_PACKED, R0),
    M_BL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*9, PS(ID_TOL)),                   // Do not start TICK_STOP/TICK_REV if ABS(diff(clock, net)) < tolerance
    I_SUBI(R0, R0, PS(ID_TOL_HI)),
    M_BL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*9, PS(ID_TOL_HI_N)),
    // Confirm tick action = TICK_REV
  M_LABEL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*6),
    I_MOVI(R0, PS(ID_ALLOW_REV)),                                 // Reverse not allowed: stop and wait for net time instead
    I_ADDI(R0, R0, 0),
    M_BXZ(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*8),
    X_RTC_BNEI(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*7, VAR_PREV_TACTION, TICK_FWD),        
    X_RTC_SETI(VAR_TICK_DELAY, ULP_CALL_PER_SEC),                 // If previous tick action is TICK_FWD, we need to set a delay due to change in direction
  M_LABEL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*7),
    X_RTC_SETI(VAR_TICK_ACTION, TICK_REV),
    X_RTC_SETI(VAR_DEBUG, TICK_REV),
    M_BX(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*9),
  M_LABEL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*8),
    X_RTC_SETI(VAR_TICK_ACTION, TICK_STOP),
    X_RTC_SETI(VAR_DEBUG, TICK_STOP),
  M_LABEL(LBL_COMPUTE_TICK_ACTION+LBL_NEXT*9),
  /////////////////////////////////////////////////////////////////////////////////
  // Check whether we need to wake up MCU to tune the ULP timer
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_CHECK_TUNE_ULP_TIMER),
    X_RTC_BGEV(LBL_CHECK_TUNE_ULP_TIMER+LBL_NEXT, VAR_SLEEP_COUNT, VAR_SLEEP_INTERVAL),
    M_BX(LBL_COMMON_HALT),
  M_LABEL(LBL_CHECK_TUNE_ULP_TIMER+LBL_NEXT),
    X_RTC_BNEI(LBL_CHECK_TUNE_ULP_TIMER+LBL_NEXT*2, VAR_SYNC_FAILS, 0),  // Sync failing: always retry on schedule
    X_RTC_BEQI(LBL_CHECK_TUNE_ULP_TIMER+LBL_NEXT*2, VAR_TICK_ACTION, TICK_NORMAL),
    X_RTC_GETR(VAR_SLEEP_INTERVAL, R0),                           // If clock is still catching up, extend VAR_SLEEP_INTERVAL by 5 mins
    I_ADDI(R0, R0, 5*60),
    X_RTC_SETR(VAR_SLEEP_INTERVAL, R0),
    M_BX(LBL_COMMON_HALT),
  M_LABEL(LBL_CHECK_TUNE_ULP_TIMER+LBL_NEXT*2),
    X_RTC_SETI(VAR_SLEEP_COUNT, 0),
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_TUNE_ULP_TIMER),
    M_BX(LBL_COMMON_WAKE),
  /////////////////////////////////////////////////////////////////////////////////
  // Common exit point to reset counters and refresh network time
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_COMMON_RESTART_CLOCK),
    X_RTC_SETI(VAR_PAUSE_CLOCK, 0),
    X_RTC_SETI(VAR_ULP_CALL_COUNT, 0),
    X_RTC_SETI(VAR_SLEEP_COUNT, 0),                               
    X_RTC_SETI(VAR_WAKE_REASON, WAKE_UPDATE_NETTIME),
    X_WAKE(),
  /////////////////////////////////////////////////////////////////////////////////
  // Common exit point to update VAR_ULP_COUNT and halt
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_COMMON_HALT),
    X_INC_ULP_CALL_COUNT(),
    I_HALT(),
  /////////////////////////////////////////////////////////////////////////////////
  // Common exit point to update VAR_ULP_COUNT and wake main core
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_COMMON_WAKE),
    X_INC_ULP_CALL_COUNT(),
    X_WAKE(),
#endif // STRESS_TEST
  /////////////////////////////////////////////////////////////////////////////////
  // Subroutine - Generate a normal tick
  //   params - none
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_FN_NORM_TICK),
    X_PULSE_LOAD(ID_NORM_MS, ID_NORM_MS_B),                     // R0 = pulse length (ms)
    X_RTC_GETR(VAR_TICKPIN, R1),
    I_ANDI(R1, R1, 1),
    M_BXZ(LBL_FN_NORM_TICK+LBL_NEXT*3),
    // For tickpin 2
    X_TICKR(U_TICK2, ID_NORM_ON, ID_NORM_OFF),
    M_BX(LBL_FN_NORM_TICK+LBL_NEXT*2),
    // For tickpin 1
  M_LABEL(LBL_FN_NORM_TICK+LBL_NEXT*3),
    X_TICKR(U_TICK1, ID_NORM_ON, ID_NORM_OFF),
    // Flip tickpin
  M_LABEL(LBL_FN_NORM_TICK+LBL_NEXT*2),
    X_FLIP_TICKPIN(),
    // Filler delay until MAX_PULSE_MS has passed
    X_PULSE_LOAD(ID_NORM_FILL, ID_NORM_FILL_B),
    X_DELAY_R0(),
    // Increment clock time
    X_STACK_PUSHI(VAR_CLK_SS), X_STACK_PUSHI(VAR_CLK_MM), X_STACK_PUSHI(VAR_CLK_HH), X_CALL(LBL_FN_INC_CLOCK),
    X_RETURN(0),
  /////////////////////////////////////////////////////////////////////////////////
  // Subroutine - Generate a forward tick
  //   params - none
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_FN_FWD_TICK),
    X_PULSE_LOAD(ID_FWD_MS, ID_FWD_MS_B),                     // R0 = pulse length (ms)
    X_RTC_GETR(VAR_TICKPIN, R1),
    I_ANDI(R1, R1, 1),
    M_BXZ(LBL_FN_FWD_TICK+LBL_NEXT*3),
    // For tickpin 2
    X_TICKR(U_TICK2, ID_FWD_ON, ID_FWD_OFF),
    M_BX(LBL_FN_FWD_TICK+LBL_NEXT*2),
    // For tickpin 1
  M_LABEL(LBL_FN_FWD_TICK+LBL_NEXT*3),
    X_TICKR(U_TICK1, ID_FWD_ON, ID_FWD_OFF),
    // Flip tickpin
  M_LABEL(LBL_FN_FWD_TICK+LBL_NEXT*2),
    X_FLIP_TICKPIN(),
    // Filler delay until MAX_PULSE_MS has passed
    X_PULSE_LOAD(ID_FWD_FILL, ID_FWD_FILL_B),
    X_DELAY_R0(),
    // Increment clock time
    X_STACK_PUSHI(VAR_CLK_SS), X_STACK_PUSHI(VAR_CLK_MM), X_STACK_PUSHI(VAR_CLK_HH), X_CALL(LBL_FN_INC_CLOCK),
    X_RETURN(0),
  /////////////////////////////////////////////////////////////////////////////////
  // Subroutine - Generate a reverse tick (region A)
  //   params - none
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_FN_REV_TICKA),
    // Generate short pulse
    X_RTC_GETR(VAR_TICKPIN, R0),
    X_BGZ(LBL_FN_REV_TICKA+LBL_NEXT),
    // For tickpin 1
    X_TICK(U_TICK1, REV_TICKA_ON_US, REV_TICKA_T1_MS),
    M_BX(LBL_FN_REV_TICKA+LBL_NEXT*2),
    // For tickpin 2
  M_LABEL(LBL_FN_REV_TICKA+LBL_NEXT),
    X_TICK(U_TICK2, REV_TICKA_ON_US, REV_TICKA_T1_MS),
    // Delay and flip tickpin
  M_LABEL(LBL_FN_REV_TICKA+LBL_NEXT*2),
    X_DELAY_MS(REV_TICKA_T2_MS),
    X_FLIP_TICKPIN(),
    // Generate long pulse
    X_RTC_GETR(VAR_TICKPIN, R0),
    X_BGZ(LBL_FN_REV_TICKA+LBL_NEXT*3),
    // For tickpin 1
    X_TICK(U_TICK1, REV_TICKA_ON_US, REV_TICKA_T3_MS),
    M_BX(LBL_FN_REV_TICKA+LBL_NEXT*4),
    // For tickpin 2
  M_LABEL(LBL_FN_REV_TICKA+LBL_NEXT*3),
    X_TICK(U_TICK2, REV_TICKA_ON_US, REV_TICKA_T3_MS),
    // Filler delay until MAX_PULSE_MS has passed
  M_LABEL(LBL_FN_REV_TICKA+LBL_NEXT*4),
    X_DELAY_MS(REV_TICKA_FILLER_MS),
    // Decrement clock time
    X_STACK_PUSHI(VAR_CLK_SS), X_STACK_PUSHI(VAR_CLK_MM), X_STACK_PUSHI(VAR_CLK_HH), X_CALL(LBL_FN_DEC_CLOCK),
    X_RETURN(0),
  /////////////////////////////////////////////////////////////////////////////////
  // Subroutine - Generate a reverse tick (region B)
  //   params - none
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_FN_REV_TICKB),
    // Generate short pulse
    X_RTC_GETR(VAR_TICKPIN, R0),
    X_BGZ(LBL_FN_REV_TICKB+LBL_NEXT),
    // For tickpin 1
    X_TICK(U_TICK1, REV_TICKB_ON_US, REV_TICKB_T1_MS),
    M_BX(LBL_FN_REV_TICKB+LBL_NEXT*2),
    // For tickpin 2
  M_LABEL(LBL_FN_REV_TICKB+LBL_NEXT),
    X_TICK(U_TICK2, REV_TICKB_ON_US, REV_TICKB_T1_MS),
    // Delay and flip tickpin
  M_LABEL(LBL_FN_REV_TICKB+LBL_NEXT*2),
    X_DELAY_MS(REV_TICKB_T2_MS),
    X_FLIP_TICKPIN(),
    // Generate long pulse
    X_RTC_GETR(VAR_TICKPIN, R0),
    X_BGZ(LBL_FN_REV_TICKB+LBL_NEXT*3),
    // For tickpin 1
    X_TICK(U_TICK1, REV_TICKB_ON_US, REV_TICKB_T3_MS),
    M_BX(LBL_FN_REV_TICKB+LBL_NEXT*4),
    // For tickpin 2
  M_LABEL(LBL_FN_REV_TICKB+LBL_NEXT*3),
    X_TICK(U_TICK2, REV_TICKB_ON_US, REV_TICKB_T3_MS),
    // Filler delay until MAX_PULSE_MS has passed
  M_LABEL(LBL_FN_REV_TICKB+LBL_NEXT*4),
    X_DELAY_MS(REV_TICKB_FILLER_MS),
    // Decrement clock time
    X_STACK_PUSHI(VAR_CLK_SS), X_STACK_PUSHI(VAR_CLK_MM), X_STACK_PUSHI(VAR_CLK_HH), X_CALL(LBL_FN_DEC_CLOCK),
    X_RETURN(0),
  /////////////////////////////////////////////////////////////////////////////////
  // Subroutine - Increment HH:MM:SS
  //   params1 - VAR_CLOCK_HH or VAR_NET_SS
  //   params2 - VAR_CLOCK_MM or VAR_NET_MM
  //   params3 - VAR_CLOCK_SS or VAR_NET_SS
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_FN_INC_CLOCK),
    // Inc second
    X_STACK_PEEK(R0, 3),
    I_MOVR(R3, R0),
    I_LD(R0, R3, 0),
    I_ADDI(R0, R0, 1),
    M_BGE(LBL_FN_INC_CLOCK+LBL_NEXT, 60),
    I_ST(R0, R3, 0),
    M_BX(LBL_FN_INC_CLOCK+LBL_NEXT*3),
    // Inc minute
  M_LABEL(LBL_FN_INC_CLOCK+LBL_NEXT),
    I_MOVI(R0, 0),
    I_ST(R0, R3, 0),
    X_STACK_PEEK(R0, 2),
    I_MOVR(R3, R0),
    I_LD(R0, R3, 0),
    I_ADDI(R0, R0, 1),
    M_BGE(LBL_FN_INC_CLOCK+LBL_NEXT*2, 60),
    I_ST(R0, R3, 0),
    M_BX(LBL_FN_INC_CLOCK+LBL_NEXT*3),
    // Inc hour
  M_LABEL(LBL_FN_INC_CLOCK+LBL_NEXT*2),
    I_MOVI(R0, 0),
    I_ST(R0, R3, 0),
    X_STACK_PEEK(R0, 1),
    I_MOVR(R3, R0),
    I_LD(R0, R3, 0),
    I_ADDI(R0, R0, 1),
    M_BL(LBL_FN_INC_CLOCK+LBL_NEXT*3, 12),
    I_MOVI(R0, 0), 
  M_LABEL(LBL_FN_INC_CLOCK+LBL_NEXT*3),
    I_ST(R0, R3, 0),
    X_RETURN(3),
  /////////////////////////////////////////////////////////////////////////////////
  // Subroutine - Decrement HH:MM:SS
  //   params1 - VAR_CLOCK_HH or VAR_NET_SS
  //   params2 - VAR_CLOCK_MM or VAR_NET_MM
  //   params3 - VAR_CLOCK_SS or VAR_NET_SS
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_FN_DEC_CLOCK),
    // Dec second
    X_STACK_PEEK(R0, 3),
    I_MOVR(R3, R0),
    I_LD(R0, R3, 0),
    X_BZ(LBL_FN_DEC_CLOCK+LBL_NEXT),
    I_SUBI(R0, R0, 1),
    I_ST(R0, R3, 0),
    M_BX(LBL_FN_DEC_CLOCK+LBL_NEXT*4),
    // Dec minute
  M_LABEL(LBL_FN_DEC_CLOCK+LBL_NEXT),
    I_MOVI(R0, 59),
    I_ST(R0, R3, 0),
    X_STACK_PEEK(R0, 2),
    I_MOVR(R3, R0),
    I_LD(R0, R3, 0),
    X_BZ(LBL_FN_DEC_CLOCK+LBL_NEXT*2),
    I_SUBI(R0, R0, 1),
    I_ST(R0, R3, 0),
    M_BX(LBL_FN_DEC_CLOCK+LBL_NEXT*4),
    // Dec hour
  M_LABEL(LBL_FN_DEC_CLOCK+LBL_NEXT*2),
    I_MOVI(R0, 59),
    I_ST(R0, R3, 0),
    X_STACK_PEEK(R0, 1),
    I_MOVR(R3, R0),
    I_LD(R0, R3, 0),
    X_BZ(LBL_FN_DEC_CLOCK+LBL_NEXT*3),
    I_SUBI(R0, R0, 1),
    I_ST(R0, R3, 0),
    M_BX(LBL_FN_DEC_CLOCK+LBL_NEXT*4),
  M_LABEL(LBL_FN_DEC_CLOCK+LBL_NEXT*3),
    I_MOVI(R0, 11),
    I_ST(R0, R3, 0),
  M_LABEL(LBL_FN_DEC_CLOCK+LBL_NEXT*4),
    X_RETURN(3),
  /////////////////////////////////////////////////////////////////////////////////
  // Subroutine - Calculate time required to forward clock time to net time
  //   params - none
  //   result stored in VAR_DIFF_HH, VAR_DIFF_MNM, VAR_DIFF_SS, VAR_DIFF_PACKED
  //   R0 contains VAR_DIFF_PACKED on return
  /////////////////////////////////////////////////////////////////////////////////
  M_LABEL(LBL_FN_CALC_TIME_DIFF),
    // Copy VAR_CLK_HH => VAR_DIFF_HH, VAR_CLK_MM => VAR_DIFF_MM
    X_RTC_GETR(VAR_CLK_MM, R0), X_RTC_SETR(VAR_DIFF_MM, R0),
    X_RTC_GETR(VAR_CLK_HH, R0), X_RTC_SETR(VAR_DIFF_HH, R0),                                   
    // VAR_DIFF_SS = VAR_NET_SS - VAR_CLK_SS
    X_RTC_GETR(VAR_CLK_SS, R0),
    X_RTC_GETR(VAR_NET_SS, R1),
    I_SUBR(R0, R1, R0),
    // If VAR_DIFF_SS < 0 Then Branch
    M_BXF(LBL_FN_CALC_TIME_DIFF+LBL_NEXT),
    // Otherwise, update VAR_DIFF_SS 
    X_RTC_SETR(VAR_DIFF_SS, R0),
    M_BX(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*2),
    // Handle VAR_DIFF_SS < 0
  M_LABEL(LBL_FN_CALC_TIME_DIFF+LBL_NEXT),
    // VAR_DIFF_SS += 60
    I_ADDI(R0, R0, 60),
    X_RTC_SETR(VAR_DIFF_SS, R0),
    // VAR_CLK_MM += 1
    X_RTC_GETR(VAR_DIFF_MM, R0),
    I_ADDI(R0, R0, 1),
    X_RTC_SETR(VAR_DIFF_MM, R0),
    // If VAR_CLK_MM < 60 Then Branch
    M_BL(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*2, 60),
    // VAR_CLK_MM = 0
    X_RTC_SETI(VAR_DIFF_MM, 0),
    // VAR_CLK_HH += 1
    X_RTC_INC(VAR_DIFF_HH),
  M_LABEL(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*2),
    // VAR_DIFF_MM = VAR_NET_MM - VAR_CLK_MM
    X_RTC_GETR(VAR_DIFF_MM, R0),
    X_RTC_GETR(VAR_NET_MM, R1),
    I_SUBR(R0, R1, R0),
    // If VAR_DIFF_MM < 0 Then Branch
    M_BXF(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*3),
    // Otherwise, update VAR_DIFF_MM 
    X_RTC_SETR(VAR_DIFF_MM, R0),
    M_BX(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*4),
    // Handle VAR_DIFF_MM < 0
  M_LABEL(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*3),
    // VAR_DIFF_MM += 60
    I_ADDI(R0, R0, 60),
    X_RTC_SETR(VAR_DIFF_MM, R0),
    // VAR_DIFF_HH += 1
    X_RTC_INC(VAR_DIFF_HH),
  M_LABEL(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*4),
    // If VAR_CLK_HH >= 12 Then VAR_CLK_HH -= 12
    X_RTC_GETR(VAR_DIFF_HH, R0),
    M_BL(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*5, 12),
    I_SUBI(R0, R0, 12),
  M_LABEL(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*5),
    // VAR_DIFF_HH = VAR_NET_HH - VAR_CLK_HH
    X_RTC_GETR(VAR_NET_HH, R1),
    I_SUBR(R0, R1, R0),
    // If VAR_DIFF_HH < 0 Then VAR_DIFF_HH += 12
    M_BXF(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*6),
    M_BX(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*7),
  M_LABEL(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*6),
    I_ADDI(R0, R0, 12),
  M_LABEL(LBL_FN_CALC_TIME_DIFF+LBL_NEXT*7),
    X_RTC_SETR(VAR_DIFF_HH, R0),
    // Compute packed format
    X_RTC_GETR(VAR_DIFF_SS, R0), 
    X_RTC_GETR(VAR_DIFF_MM, R2),
    I_LSHI(R2, R2, 6), 
    I_ORR(R0, R0, R2), 
    X_RTC_GETR(VAR_DIFF_HH, R2), 
    I_LSHI(R2, R2, 12), 
    I_ORR(R0, R0, R2),
    X_RTC_SETR(VAR_DIFF_PACKED, R0),
    // All done
    X_RETURN(0),
};
