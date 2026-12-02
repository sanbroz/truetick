/*
 * slowclk.h
 *
 * RTC slow clock source. The ULP's wake-up timer runs from RTC_SLOW_CLK, so its accuracy sets how
 * well the clock keeps time between network syncs:
 *   - internal 150 kHz RC (default): drifts by up to ~5% with temperature and voltage
 *   - external 32.768 kHz crystal on GPIO32 (XTAL_32K_P) / GPIO33 (XTAL_32K_N): ~20 ppm
 *
 * Build with -DRTC_XTAL32K and the linker flag -Wl,--wrap=esp_clk_init to use a crystal.
 *   - Cold boot: the crystal is started and checked (frequency within 1% of 32768 Hz). If it doesn't
 *     run, the clock carries on with the internal RC and says so in the log and on the settings page.
 *   - Every deep-sleep wake: this framework build is configured for the internal RC, and its start-up
 *     code (esp_clk_init) switches the slow clock back to RC on every boot. __wrap_esp_clk_init runs
 *     straight after it and selects the crystal again (the oscillator itself keeps running), so the
 *     ULP timer only runs from RC for the few milliseconds in between.
 *     The RC is never selected at all: __wrap_rtc_clk_slow_freq_set (linker: --wrap=rtc_clk_slow_freq_set)
 *     turns the framework's request for the RC into the crystal, so the RTC counter keeps counting
 *     crystal cycles through every wake.
 * Crystal lock: with the crystal selected, the ULP takes each second from the RTC counter (bit 15 flips
 * every 32768 cycles) instead of counting its own runs, whose length depends on the 8 MHz RC. No ULP timer
 * tuning is needed then; network syncs only correct the time and log the crystal's drift.
 * GPIO33 is then taken by the crystal: the battery divider moves to GPIO34 (see ulpdefs.h).
 *
 * Included from espclock4.cpp.
 */

#pragma once

#include "soc/rtc.h"
#include "esp_private/esp_clk.h"
#include "esp32/rom/rtc.h"

#define XTAL32K_HZ        32768
#define XTAL32K_CAL_CYCLES 1024     // 31 ms per calibration

// Slow clock frequency (Hz) from a calibration value (RTC_CLK_CAL_FRACT fixed point us per cycle)
static uint32_t slowclk_cal_to_hz(uint32_t cal) {
  return cal ? (uint32_t)((1000000ULL << RTC_CLK_CAL_FRACT) / cal) : 0;
}

static bool slowclk_is_xtal() { return rtc_clk_slow_freq_get() == RTC_SLOW_FREQ_32K_XTAL; }

// Should the ULP take its seconds from the RTC counter? (set when the ULP is loaded)
static bool slowclk_lock_wanted() {
#if defined(XLOCK_TEST_BIT)
  return true;
#elif defined(RTC_XTAL32K)
  return slowclk_is_xtal();
#else
  return false;
#endif
}

// Human readable source + measured frequency, for the log and status.json
static String slowclk_describe() {
  uint32_t hz = slowclk_cal_to_hz(esp_clk_slowclk_cal_get());
  char buf[48];
  int lock = RTC_SLOW_MEM[VAR_XLOCK] & 0xffff;
  snprintf(buf, sizeof(buf), "%s %u Hz%s", slowclk_is_xtal() ? "32 kHz crystal" : "internal RC", hz,
    lock == 2 ? ", seconds locked" : lock == 1 ? ", locking" : "");
  int resel = RTC_SLOW_MEM[VAR_XLOCK_RESEL] & 0xffff;
  if (resel) snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), ", %d RC wakes", resel);
  return String(buf);
}

#ifdef RTC_XTAL32K
static char slowclk_note[48] = "";   // why the crystal isn't used (cold-boot probe), for the log

// Calibrate the running 32 kHz oscillator and select it. Returns false if it isn't running at 32768 Hz +/- 1%.
static bool slowclk_select_xtal_running() {
  uint32_t cal = rtc_clk_cal(RTC_CAL_32K_XTAL, XTAL32K_CAL_CYCLES);
  uint32_t hz = slowclk_cal_to_hz(cal);
  if (hz < XTAL32K_HZ * 99 / 100 || hz > XTAL32K_HZ * 101 / 100) return false;
  rtc_clk_slow_freq_set(RTC_SLOW_FREQ_32K_XTAL);
  esp_clk_slowclk_cal_set(cal);
  return true;
}

// Cold boot: start the crystal oscillator (up to ~1-2 s to settle) and switch to it
static bool slowclk_start_xtal() {
  rtc_clk_32k_enable(true);
  uint32_t hz = 0;
  for (int i = 0; i < 25; i++) {           // up to ~2.5 s
    delay(100);
    if (slowclk_select_xtal_running()) return true;
    hz = slowclk_cal_to_hz(rtc_clk_cal(RTC_CAL_32K_XTAL, XTAL32K_CAL_CYCLES));
  }
  rtc_clk_32k_enable(false);               // not fitted or not oscillating: stay on the internal RC
  snprintf(slowclk_note, sizeof(slowclk_note), hz ? "crystal at %u Hz, not used" : "no crystal found", hz);
  return false;
}

// The framework (configured for the internal RC) selects the RC slow clock in esp_clk_init on every boot.
// After a deep-sleep wake with the crystal running, select the crystal instead, so the RTC counter never
// counts RC cycles (each RC spell would add tens of ms to the crystal-locked time). If the crystal has
// died, the framework's calibration fails and asks again: then the RC is allowed.
// (linker: --wrap=rtc_clk_slow_freq_set)
extern "C" void __real_rtc_clk_slow_freq_set(rtc_slow_freq_t slow_freq);
extern "C" void __wrap_rtc_clk_slow_freq_set(rtc_slow_freq_t slow_freq) {
  static bool tried = false;
  if (slow_freq == RTC_SLOW_FREQ_RTC && !tried && rtc_get_reset_reason(0) == DEEPSLEEP_RESET &&
      rtc_clk_32k_enabled() && rtc_clk_slow_freq_get() == RTC_SLOW_FREQ_32K_XTAL) {
    tried = true;
    slow_freq = RTC_SLOW_FREQ_32K_XTAL;
  }
  __real_rtc_clk_slow_freq_set(slow_freq);
}

// Called by the framework's start-up code on every boot (linker: --wrap=esp_clk_init)
extern "C" void __real_esp_clk_init(void);
extern "C" void __wrap_esp_clk_init(void) {
  __real_esp_clk_init();                   // normally keeps the crystal (see above)
  if (rtc_get_reset_reason(0) != DEEPSLEEP_RESET) return;   // cold boot: setup() probes the crystal
  if (slowclk_is_xtal()) return;
  if (rtc_clk_32k_enabled() && slowclk_select_xtal_running()) {
    // Crystal had been deselected before this point (not expected): it ran on RC for a moment. Count it.
    RTC_SLOW_MEM[VAR_XLOCK_RESEL] = (RTC_SLOW_MEM[VAR_XLOCK_RESEL] + 1) & 0xffff;
    return;
  }
  // Crystal stopped: stay on RC, count seconds from ULP runs again, and convert the ULP timer period
  // to RC cycles so the clock keeps time
  RTC_SLOW_MEM[VAR_XLOCK] = 0;
  ulp_set_wakeup_period(0, MAKE_INT(RTC_SLOW_MEM[VAR_ULP_TIMERH] & 0xffff, RTC_SLOW_MEM[VAR_ULP_TIMERL] & 0xffff));
}
#endif

// Cold boot: choose the slow clock source before the ULP timer is programmed.
// Returns true if the source differs from the one the saved ULP tuning was made with.
static bool slowclk_setup(int saved_source) {
#ifdef RTC_XTAL32K
  bool xtal = slowclk_start_xtal();
#else
  bool xtal = false;
#endif
  debug("slowclk_setup(): %s%s%s", slowclk_describe().c_str(),
#ifdef RTC_XTAL32K
    slowclk_note[0] ? ", " : "", slowclk_note
#else
    "", ""
#endif
  );
  return saved_source >= 0 && saved_source != (xtal ? 1 : 0);
}
