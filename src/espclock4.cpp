/*
 * espclock4.cpp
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

#include "espclock4.h"
#include "board.h"
#include "voice_clips.h"
void voice_say(int id, bool first_setup = false);   // spoken help (voice.h)
void voice_say2(int a, int b);                      // two clips in one audio session (voice.h)
static bool voice_poweron = false;                   // power-on: say how the first sync went
static bool voice_button = false;                    // config button: say the settings page is open (or why not)
#include <rom/ets_sys.h>

// Deep-sleep wake stub: runs from RTC fast memory before the ROM reads flash.
// On this board the flash isn't ready at the ROM's first read after a deep-sleep wake
// ("flash read err, 1000" -> watchdog reset -> wake cause lost, clock restarted from scratch).
// Waiting here first fixes it: 3ms was measured to work, 20ms leaves margin.
// Requires RTC fast memory to stay powered during deep sleep (see setup()).
#ifndef WAKE_STUB_DELAY_US
#define WAKE_STUB_DELAY_US 20000
#endif
void RTC_IRAM_ATTR esp_wake_deep_sleep(void) {
  esp_default_wake_deep_sleep();
  ets_update_cpu_frequency_rom(ets_get_detected_xtal_freq() / 1000000);
  ets_delay_us(WAKE_STUB_DELAY_US);
}

// Ordinary variables - not persisted across deep sleep
static bool shouldSaveConfig = false;
static char param_tz[48] = "Asia/Kolkata",   // until set: a clock set by hand offline never learns it
             param_url[128] = DEFAULT_NTP_SERVER;
static char buf_timezone[48] = "", buf_clock_time[10] = "", buf_script_url[128] = DEFAULT_NTP_SERVER;
static esp_sleep_wakeup_cause_t wake_cause;
static int saved_slowclk = -1;   // slow clock source the saved ULP tuning was made with (0 = RC, 1 = crystal, -1 = unknown)
#ifndef GITHUB_REPO
#define GITHUB_REPO ""
#endif
#define GITHUB_REPO_DEFAULT GITHUB_REPO

// Movement / behaviour settings (settings page). Defaults come from the clock profile header.
struct ClockParams {
  int norm_ms   = NORM_TICK_MS;        // normal tick pulse length (ms)
  int norm_duty = NORM_TICK_ON_US;     // normal tick PWM duty (% of 100us)
  int fwd_ms    = FWD_TICK_MS;         // fast-forward pulse length (ms)
  int fwd_duty  = FWD_TICK_ON_US;      // fast-forward PWM duty (%)
  int fwd_rate  = 8 / (FWD_COUNT_MASK + 1); // fast-forward ticks per second: 2, 4 or 8
  int tol       = TOLERANCE_SS;        // correct the hands when they are off by at least this many seconds (1-59)
  bool allow_rev = false;              // false: when ahead, stop and wait (Silicon Chip style); true: run backwards
  int boost_pct = 24;                  // low-battery pulse lengthening (%)
  int boost_mv  = SUPPLY_VLOW + 200;   // supply voltage below which pulses are lengthened (mV); 0 = off
  int park_mv   = SUPPLY_VLOW + 150;   // supply voltage below which the hands finish at 12:00:00 and stop (mV); 0 = off
  // Chimes
  int chime_out = 0;                   // 0 = off, 1 = MAX98357A I2S amp, 2 = DAC GPIO26 (PAM8302)
  int chime_tune = 0;                  // 0 = Westminster, 1 = Whittington
  int chime_vol = 60;                  // %
  int chime_mode = CHIME_EVERY_QUARTER; // when to chime: never (announcements only), every quarter, half hour or hour (VAR_CHIME_EN)
  bool chime_strike = true;            // strike the hours (melody style)
  int chime_style = 0;                 // 0 = melody, 1 = strike only (quarter strokes, hour count), 2 = spoken
  int spoken_music = 0;                // spoken style, before the hour: 0 = Westminster phrase, 1 = bell signature
  int spoken_q = 0;                    // spoken style, at :15 :30 :45: 0 = speak the time, 1 = quarter strokes, 2 = silent
  bool voice = true;                   // spoken help through the chime speaker when buttons are pressed
  int quiet_from = 22;                 // silent from this hour (0-23) ...
  int quiet_to = 7;                    // ... until this hour; equal = never silent
  bool qmarks = true;                  // melody style: tell the quarters apart (longer pauses, then 1-3 quarter strokes)
  // Voice and sun times (sun.h, voice_pack.h)
  int lang = 0;                        // spoken time: 0 = English, 1 = Punjabi, 2 = Gurmukhi (voice pack)
  bool sun_en = false;                 // English: "The sun has risen" / "The sun has set"
  bool pehars = true;                  // Punjabi, Gurmukhi: announce each pehar as it begins
  bool amrit = true;                   // Gurmukhi: amrit vela (start of the last night pehar), even in quiet hours
  bool rehras = true;                  // Gurmukhi: So Dar Rehras at sunset
  bool sohila = true;                  // Gurmukhi: Kirtan Sohila at bedtime
  int sohila_min = 21 * 60 + 30;       //   bedtime, minutes after midnight
  float lat = 0, lon = 0;              // location for the sun times (0, 0 = not set)
  // Status shown with the hands
  int fault_hours = 24;                // hold hands at :55 (no WiFi) / :50 (no time server) after this long without a sync; 0 = off
  bool sweep = true;                   // startup self-test: step the second hand 5 times at power-on
  bool wiggle = true;                  // two quick ticks + pause after a successful manual sync
  // Firmware updates
  bool auto_update = true;             // check GitHub once a day after a successful sync and install newer releases
  // No WiFi here (offline): no sync attempts, no :55 hold. Set by hand: SET switch and digit buttons, or a phone on
  // the clock's own hotspot. Switched off when first setup finds no network.
  bool wifi = true;
  // Boards with a power chip and GPS (T-Beam)
  int gps_mode = 1;                    // 0 = off, 1 = when WiFi or the time server fails, 2 = GPS only (no WiFi syncs)
  int batt_mah = 2600;                 // battery capacity for the days-left estimate (mAh)
  // SET switch and digit buttons. Off on the T-Beam until they're wired (board_defaults()): its ladder pin
  // (39) has no pull-up, and floating it reads as OFF. SET (36) needs its 100k pull-up.
  bool retro = true;
  // Minimum board built without Q4 (JP4 and JP5 set the other way): AMP_EN drives the amp SD pin, high = on
  bool amp_hi = false;
};
static char param_repo[64] = GITHUB_REPO_DEFAULT;   // GitHub "owner/repo" with the releases
static char param_host[32] = "";                     // network name (mDNS / DHCP); empty = truetick-xxxx from the chip ID
static long upd_checked = 0;                         // time of the last automatic update check (epoch)
static ClockParams cparams;
static AsyncWebServer server(80);
static DNSServer dns;
static AsyncWiFiManager wifimgr(&server, &dns);
AsyncWiFiManagerParameter form_clockTime("clockTime", "Time on clock (12-hr HHMMSS)", buf_clock_time, sizeof(buf_clock_time)-1,
  "type=\"number\" autocomplete=\"off\"");
AsyncWiFiManagerParameter form_timezone("timezone", "TZ database timezone code", buf_timezone, sizeof(buf_timezone)-1);
AsyncWiFiManagerParameter form_scriptUrl("scriptUrl", "NTP server", buf_script_url, sizeof(buf_script_url)-1);

#ifdef DEBUG 
  void debug_vars(const char* prefix) {
    debug("%s: wcause=%d, wreason=%d, ct=%02d:%02d:%02d, nt=%02d:%02d:%02d, pause_clock=%d, tickpin=%d, tick_action=%d, "
      "tick_delay=%d, sleep_count=%05d, sleep_interval=%05d, adc_vdd=%d, adc_vddl=%d, adc_vddh=%d, tune_level=%d, ulp_timer=%d, ulp_call_count=%d, dbg=%d",
      prefix, wake_cause, _get(VAR_WAKE_REASON), _get(VAR_CLK_HH), _get(VAR_CLK_MM), _get(VAR_CLK_SS), _get(VAR_NET_HH), _get(VAR_NET_MM), _get(VAR_NET_SS), 
      _get(VAR_PAUSE_CLOCK), _get(VAR_TICKPIN), _get(VAR_TICK_ACTION), _get(VAR_TICK_DELAY), _get(VAR_SLEEP_COUNT), _get(VAR_SLEEP_INTERVAL),
      _get(VAR_ADC_VDD), _get(VAR_ADC_VDDL), _get(VAR_ADC_VDDH), _get(VAR_TUNE_LEVEL), VAR_ULP_TIMER(), _get(VAR_ULP_CALL_COUNT), _get(VAR_DEBUG)
    );
  }
#else // !DEBUG
  void debug_vars(const char* prefix) {}
#endif // DEBUG

// Application Javascript to be injected into WiFiManager's config page
#define QUOTE(...) #__VA_ARGS__
const char* jscript = QUOTE(
  <script>
    document.addEventListener('DOMContentLoaded', tzinit, false); 
    function tzinit() {
      document.getElementById("timezone").value = Intl.DateTimeFormat().resolvedOptions().timeZone;
    }
  </script>
);

/*
 * Network time comes from NTP (default server: pool.ntp.org). The timezone is an IANA
 * name (e.g. Asia/Kolkata), looked up in tzdb.h to get the POSIX rule that handles
 * daylight saving. A raw POSIX TZ string (e.g. IST-5:30) is also accepted.
 *
 * List of timezones can be found here: https://en.wikipedia.org/wiki/List_of_tz_database_time_zones
 */

// ESP.restart() is a software-level reset which occasionally causes the ULP to malfunction after restart.
// See: https://esp32.com/viewtopic.php?t=9298
// This function uses the RTC WDT functionality to induce a hardware-level reset that is akin to pulsing the EN pin low.
void rtc_reset() {
  delay(100);
  rtc_wdt_protect_off();
  rtc_wdt_disable();
  rtc_wdt_set_length_of_reset_signal(RTC_WDT_SYS_RESET_SIG, RTC_WDT_LENGTH_3_2us);
  rtc_wdt_set_stage(RTC_WDT_STAGE0, RTC_WDT_STAGE_ACTION_RESET_RTC);
  rtc_wdt_set_time(RTC_WDT_STAGE0, 500);
  rtc_wdt_enable();
  rtc_wdt_protect_on();
  while(true);
}

// Convert ADC reading to voltage using calibrated Vref
// Source: https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/adc.html
uint32_t adc_to_voltage(uint16_t adc) {
  esp_adc_cal_characteristics_t adc_chars;
  esp_adc_cal_characterize(ADC_UNIT_1, ADC_ATTEN_DB_11, ADC_WIDTH_BIT_12, 1100, &adc_chars);
  return esp_adc_cal_raw_to_voltage(adc, &adc_chars);
}

// Fatal error encountered eg. filesystem cannot be initialized etc.
// Just stop everything.
void fatal_error() {
  esp_deep_sleep_start();
}

#include "slowclk.h"
#include "board_tbeam.h"
#include "powerlog.h"

// Defaults that depend on the board (before the saved settings are loaded over them)
static void board_defaults(ClockParams& c) {
  c.boost_mv = bd.supply_vlow + 200;
  c.park_mv = bd.supply_vlow + 150;
  c.retro = bd.type != BOARD_TBEAM;
}

static bool divider_present();
static void board_store();

// Which board is this? (board.h) Probed at power-on and after a restart; deep-sleep wakes reuse the result.
static void board_detect() {
  if (wake_cause == ESP_SLEEP_WAKEUP_ULP && _get(VAR_BOARD_MAGIC) == BOARD_MAGIC) {
    board_set(_get(VAR_BOARD));
    bd_divider = _get(VAR_VDD_EN);
  } else {
    int type = BOARD_ESP32;
    if (tbeam_probe()) type = BOARD_TBEAM;           // first: nothing else touches the T-Beam's radio pins
    else if (slowclk_start_xtal()) type = BOARD_XTAL;
    board_set(type);
    bd_divider = divider_present();
    board_store();
    debug("board_detect(): %s%s", bd.name, bd.pmu ? "" : bd_divider ? ", battery divider" : ", no battery divider");
  }
  board_defaults(cparams);
}

// Detected board into RTC memory, for deep-sleep wakes (board.h)
static void board_store() {
  _set(VAR_BOARD, bd.type);
  _set(VAR_BOARD_MAGIC, BOARD_MAGIC);
  _set(VAR_VDD_EN, bd_divider ? 1 : 0);
}

void init_vars() {
  memset((void*)RTC_SLOW_MEM, 0, 8192);
  _set(VAR_SLEEP_INTERVAL, TUNE_INTERVALS[_get(VAR_TUNE_LEVEL)]);
  _set(VAR_ULP_TIMERH, HI_WORD(DEF_ULP_TIMER));
  _set(VAR_ULP_TIMERL, LO_WORD(DEF_ULP_TIMER));
  _set(VAR_STACK_PTR, VAR_STACK_REGION);
  _set(VAR_EVT_HH, EVT_NONE);
  _set(VAR_ADC_VDDH, 4095);
  for (uint16_t adc=1000; adc<4096; adc++) {
    uint32_t v = adc_to_voltage(adc);
    if (_get(VAR_ADC_VDDL) == 0 && v >= bd.supply_vlow/2) _set(VAR_ADC_VDDL, adc);
    if (_get(VAR_ADC_VDDH) == 4095 && v >= (bd.supply_vlow + 200)/2) _set(VAR_ADC_VDDH, adc);
  }
  board_store();
}

void init_gpio_pin(gpio_num_t pin, rtc_gpio_mode_t state, int level) {
  rtc_gpio_hold_dis(pin);                  // the LED and amp pins are held through deep sleep
  rtc_gpio_init(pin);
  rtc_gpio_set_direction(pin, state);
  rtc_gpio_set_drive_capability(pin, GPIO_DRIVE_CAP_3);
  rtc_gpio_set_level(pin, level); 
}

// Status LED, driven as an RTC GPIO so the ULP can flash status codes during deep sleep
// The ULP latches it with the pad hold (see X_LED_SET), so drop the hold before writing.
void led_set(bool on) { rtc_gpio_hold_dis(bd.led); rtc_gpio_set_level(bd.led, on ? LED_ON_LVL : LED_OFF_LVL); }

// Button input with a pull-up. GPIO34-39 are input-only with no internal pulls: those need an external one.
static void rtc_input_pullup(gpio_num_t pin) {
  rtc_gpio_init(pin);
  rtc_gpio_set_direction(pin, RTC_GPIO_MODE_INPUT_ONLY);
  if (pin < GPIO_NUM_34) { rtc_gpio_pulldown_dis(pin); rtc_gpio_pullup_en(pin); }
}
static void input_pullup(int pin) { pinMode(pin, pin < 34 ? INPUT_PULLUP : INPUT); }

// Main CPU takes the LED over from the ULP (e.g. while connecting)
// 0 = ULP owns LED, 1 = fast blink (searching), 2 = solid (setup portal), 3 = double blink every second (settings page open)
static volatile int led_cpu_mode = 0;
static bool led_attended = false;   // someone is at the clock (power-on, button, settings page): show WiFi progress on the LED
static TimerHandle_t led_timer = NULL;
static void led_timer_cb(TimerHandle_t) {
  static bool on = false;
  static uint8_t n = 0;
  n = (n + 1) & 7;
  if (led_cpu_mode == 1) { on = !on; led_set(on); }
  else if (led_cpu_mode == 3) led_set(n == 0 || n == 2);
}
void led_cpu(int mode) {
  led_cpu_mode = mode;
  _set(VAR_LED_CPU, mode ? 1 : 0);
  if (led_timer == NULL) led_timer = xTimerCreate("led", pdMS_TO_TICKS(125), pdTRUE, NULL, led_timer_cb);
  if (mode == 1 || mode == 3) xTimerStart(led_timer, 0);
  else xTimerStop(led_timer, 0);
  led_set(mode == 2);
}

void led_flash(int count) {
  for (int i = 0; i < count; i++) { led_set(true); delay(150); led_set(false); delay(250); }
}

// AMP_EN level that keeps the chime amp off
static int amp_off_level() { return bd.amp_low && !cparams.amp_hi ? HIGH : LOW; }

void init_gpio() {
#ifndef KEEP_ROM_LOG
  esp_deep_sleep_disable_rom_logging(); // Suppress boot messages
#endif
  rtc_gpio_isolate(GPIO_NUM_12); // Reduce current drain through pullups/pulldowns
  if (bd.amp_en >= 0) init_gpio_pin((gpio_num_t)bd.amp_en, RTC_GPIO_MODE_OUTPUT_ONLY, amp_off_level());   // chime amp off
  init_gpio_pin(bd.tick1, RTC_GPIO_MODE_OUTPUT_ONLY, LOW);
  init_gpio_pin(bd.tick2, RTC_GPIO_MODE_OUTPUT_ONLY, LOW);
  if (bd.resetbtn >= 0) init_gpio_pin((gpio_num_t)bd.resetbtn, RTC_GPIO_MODE_INPUT_OUTPUT, HIGH);
  init_gpio_pin(bd.led, RTC_GPIO_MODE_OUTPUT_ONLY, LED_OFF_LVL);
  rtc_input_pullup(bd.cfgbtn);             // Config button, read by the ULP during deep sleep
  if (bd.pmu) rtc_input_pullup(PEK_IRQ_GPIO);   // AXP192 IRQ (power button), read by the ULP; pulled up on the board
  rtc_input_pullup(bd.retro_set);          // SET position of the slide switch, read by the ULP
}

void init_adc() {
  if (bd.pmu) {
    pmu_update_vdd();                      // battery voltage from the power chip; the ULP doesn't use the ADC
    debug("init_adc(): battery from the power chip, VDD adc equivalent = %d", _get(VAR_ADC_VDD));
    return;
  }
  adc1_config_width(ADC_WIDTH_BIT_12);
  adc1_config_channel_atten(bd.vdd_ch, ADC_ATTEN_DB_11);
  int sum = 0;
  for (int i=0; i<8; i++) sum += adc1_get_raw(bd.vdd_ch);
  _set(VAR_ADC_VDD, sum/8);
  debug("init_adc(): raw VDD adc (GPIO%d) = %d%s", bd.vdd_gpio, sum/8, bd_divider ? "" : ", no divider: supply counts as full");
  adc1_ulp_enable(); // This has to be done _after_ using adc1_get_raw(], otherwise I_ADC() will block
}

// Is a battery divider fitted on GPIO33? A divider holds the pin up against the internal pull-down; a free
// pin falls to 0 V. (GPIO34-39 have no pull resistors: there the divider is taken as fitted.)
// Is a battery divider fitted on GPIO33? The internal pulls (~45k) would overpower a 1M/1M divider, so they are
// only used to charge the pin: pulled low, released, read; then pulled high, released, read. A bare pin keeps
// the charge it was given (near 0, then near full scale); a divider drags it to half the cell voltage within
// microseconds both times (1.4-2.1 V for 2.8-4.2 V cells).
static int divider_read_after(bool high) {
  if (high) { rtc_gpio_pulldown_dis(GPIO_NUM_33); rtc_gpio_pullup_en(GPIO_NUM_33); }
  else      { rtc_gpio_pullup_dis(GPIO_NUM_33); rtc_gpio_pulldown_en(GPIO_NUM_33); }
  delayMicroseconds(200);              // charges a bare pin (~10 pF); moves a divider's 100 nF by only ~4%
  rtc_gpio_pullup_dis(GPIO_NUM_33);
  rtc_gpio_pulldown_dis(GPIO_NUM_33);
  delayMicroseconds(500);
  int sum = 0;
  for (int i = 0; i < 4; i++) sum += adc1_get_raw(bd.vdd_ch);
  return sum / 4;
}
static bool divider_present() {
  if (bd.vdd_gpio != 33) return bd.vdd_gpio >= 0;
  adc1_config_width(ADC_WIDTH_BIT_12);
  adc1_config_channel_atten(bd.vdd_ch, ADC_ATTEN_DB_11);
  int lo = divider_read_after(false), hi = divider_read_after(true);
  debug("divider_present(): GPIO33 reads %d after a pull-down, %d after a pull-up", lo, hi);
  return lo > 1000 && hi < 3000;
}

// Supply voltage (mV, before the 1:2 divider) -> ADC reading; 0 if mv <= 0
uint16_t supply_mv_to_adc(int mv) {
  if (mv <= 0) return 0;
  esp_adc_cal_characteristics_t adc_chars;
  esp_adc_cal_characterize(ADC_UNIT_1, ADC_ATTEN_DB_11, ADC_WIDTH_BIT_12, 1100, &adc_chars);
  for (uint16_t adc = 0; adc < 4096; adc++) {
    if (esp_adc_cal_raw_to_voltage(adc, &adc_chars) * 2 >= (uint32_t)mv) return adc;
  }
  return 4095;
}

// Keep settings in safe ranges
void clamp_params(ClockParams& c) {
  c.norm_ms = constrain(c.norm_ms, 1, MAX_PULSE_MS - 1);
  c.fwd_ms = constrain(c.fwd_ms, 1, MAX_PULSE_MS - 1);
  c.norm_duty = constrain(c.norm_duty, 10, 95);
  c.fwd_duty = constrain(c.fwd_duty, 10, 95);
  if (c.fwd_rate != 2 && c.fwd_rate != 4 && c.fwd_rate != 8) c.fwd_rate = 4;
  c.tol = constrain(c.tol, 1, 59);
  c.boost_pct = constrain(c.boost_pct, 0, 50);
  c.boost_mv = constrain(c.boost_mv, 0, 6000);
  c.park_mv = constrain(c.park_mv, 0, 6000);
  c.chime_out = constrain(c.chime_out, 0, 2);
  if (!bd.dac && c.chime_out == 2) c.chime_out = 1;   // no DAC pin on this board: the I2S amp
  c.chime_tune = constrain(c.chime_tune, 0, 1);
  c.chime_vol = constrain(c.chime_vol, 0, 100);
  c.chime_mode = constrain(c.chime_mode, CHIME_NEVER, CHIME_EVERY_HOUR);   // never: announcements only
  c.chime_style = constrain(c.chime_style, 0, 2);
  c.spoken_music = constrain(c.spoken_music, 0, 1);
  c.spoken_q = constrain(c.spoken_q, 0, 2);
  c.quiet_from = constrain(c.quiet_from, 0, 23);
  c.quiet_to = constrain(c.quiet_to, 0, 23);
  c.lang = constrain(c.lang, 0, 2);
  c.sohila_min = constrain(c.sohila_min, 0, 1439);
  if (!(c.lat >= -66 && c.lat <= 66) || !(c.lon >= -180 && c.lon <= 180)) c.lat = c.lon = 0;   // NaN too; no pehars past the polar circles
  if (c.fault_hours != 0 && c.fault_hours != 12 && c.fault_hours != 24 && c.fault_hours != 48) c.fault_hours = 24;
  c.gps_mode = constrain(c.gps_mode, 0, 2);
  c.batt_mah = constrain(c.batt_mah, 100, 20000);
}

// Value for each ULP placeholder PS(id), given calibrated ULP cycles per ms
static uint32_t ps_values[ID_COUNT];
void compute_ps_values(uint32_t ulp_cycles_1ms) {
  const ClockParams& c = cparams;
  double cyc_us = ulp_cycles_1ms / 1000.0;
  int norm_b = min(c.norm_ms * (100 + c.boost_pct) / 100, MAX_PULSE_MS - 1);
  int fwd_b = min(c.fwd_ms * (100 + c.boost_pct) / 100, MAX_PULSE_MS - 1);
  ps_values[ID_NORM_ON] = round(c.norm_duty * cyc_us);
  ps_values[ID_NORM_OFF] = round((100 - c.norm_duty) * cyc_us);
  ps_values[ID_NORM_MS] = c.norm_ms;
  ps_values[ID_NORM_MS_B] = norm_b;
  ps_values[ID_NORM_FILL] = MAX_PULSE_MS - c.norm_ms;
  ps_values[ID_NORM_FILL_B] = MAX_PULSE_MS - norm_b;
  ps_values[ID_FWD_ON] = round(c.fwd_duty * cyc_us);
  ps_values[ID_FWD_OFF] = round((100 - c.fwd_duty) * cyc_us);
  ps_values[ID_FWD_MS] = c.fwd_ms;
  ps_values[ID_FWD_MS_B] = fwd_b;
  ps_values[ID_FWD_FILL] = MAX_PULSE_MS - c.fwd_ms;
  ps_values[ID_FWD_FILL_B] = MAX_PULSE_MS - fwd_b;
  ps_values[ID_FWD_MASK] = 8 / c.fwd_rate - 1;
  // Hands behind by >= threshold: catching up by fast-forward would take longer than the alternative.
  // Stop-and-wait: forward takes diff/(rate-1), stopping takes (12h-diff)  => threshold = 12h*(rate-1)/rate
  // Reverse: use the movement profile's threshold
  uint32_t thr = c.allow_rev ? (DIFF_THRESHOLD_HH*3600 + DIFF_THRESHOLD_MM*60 + DIFF_THRESHOLD_SS)
                             : 43200UL * (c.fwd_rate - 1) / c.fwd_rate;
  ps_values[ID_DIFF_THR] = ((thr / 3600) << 12) | (((thr / 60) % 60) << 6) | (thr % 60);
  ps_values[ID_TOL] = c.tol;
  ps_values[ID_TOL_HI] = (11 << 12) | (59 << 6) | (61 - c.tol);
  ps_values[ID_TOL_HI_N] = c.tol - 1;
  ps_values[ID_ALLOW_REV] = c.allow_rev ? 1 : 0;
}

// Replace placeholders in the loaded ULP program. Returns false if any placeholder is missing.
bool patch_ulp_placeholders(size_t size) {
  int found[ID_COUNT] = {0};
  for (size_t i = 0; i < size; i++) {
    ulp_insn_t* insn = (ulp_insn_t*)&RTC_SLOW_MEM[ULP_PROG_START + i];
    uint32_t v;
    int kind;
    if (insn->delay.opcode == OPCODE_DELAY) { v = insn->delay.cycles; kind = 0; }
    else if (insn->alu_imm.opcode == OPCODE_ALU && insn->alu_imm.sub_opcode == SUB_OPCODE_ALU_IMM) { v = insn->alu_imm.imm; kind = 1; }
    else if (insn->b.opcode == OPCODE_BRANCH && insn->b.sub_opcode == SUB_OPCODE_B) { v = insn->b.imm; kind = 2; }
    else continue;
    if (v < PS_BASE || v >= PS_BASE + ID_COUNT) continue;
    int id = v - PS_BASE;
    found[id]++;
    if (kind == 0) insn->delay.cycles = ps_values[id];
    else if (kind == 1) insn->alu_imm.imm = ps_values[id];
    else insn->b.imm = ps_values[id];
  }
  bool ok = true;
  for (int id = 0; id < ID_COUNT; id++) {
    if (found[id] == 0) { debug("patch_ulp_placeholders(): placeholder %d not found", id); ok = false; }
  }
  return ok;
}

// When the ULP wakes the CPU for chimes (VAR_CHIME_EN): spoken chimes with silent quarters need only the hours
static int chime_when() {
  if (cparams.chime_out == 0) return 0;
  return cparams.chime_mode != CHIME_NEVER && cparams.chime_style == 2 && cparams.spoken_q == 2 ? CHIME_EVERY_HOUR : cparams.chime_mode;
}
static void chime_arm();   // after sun.h

void load_and_run_ulp() {
  clamp_params(cparams);
  _set(VAR_ADC_VBOOST, supply_mv_to_adc(cparams.boost_mv));
  _set(VAR_ADC_VPARK, supply_mv_to_adc(cparams.park_mv));
  chime_arm();
  _set(VAR_RETRO_EN, cparams.retro);
  if (!cparams.retro) _set(VAR_SET_SW, 0);
  // Seconds from the crystal: a fresh lock notes the phase first; a running lock (ULP reload) carries on,
  // so a second that passes during the reload is still counted
  if (!slowclk_lock_wanted()) _set(VAR_XLOCK, 0);
  else if (_get(VAR_XLOCK) == 0) _set(VAR_XLOCK, 1);
  ULP_SET_PERIODS(VAR_ULP_TIMER());
  size_t size = bd.ulp_words;
  int rc = patched_ulp_process_macros_and_load(ULP_PROG_START, bd.ulp, &size);
  if (rc != ESP_OK) {
    debug("patched_ulp_process_macros_and_load() error: %d", rc);
    fatal_error();
  }
  debug("load_and_run_ulp: ULP code size=%d", size);
  // Calibrate 8M/256 clock against XTAL and patch up I_DELAY() instructions with recalibrated values
  uint32_t rtc_8md256_period;
  rtc_clk_8m_enable(true, true); // 8MD256 calibration needs the 8M clock and its /256 divider on; not guaranteed after a warm reset
  while(true) {
    rtc_8md256_period = rtc_clk_cal(RTC_CAL_8MD256, 100);
    if (rtc_8md256_period > 0) break;
    debug("load_and_run_ulp: rtc_clk_cal() timed out");
    delay(500);
  }
  uint32_t rtc_fast_freq_hz = 1000000ULL * (1 << RTC_CLK_CAL_FRACT) * 256 / rtc_8md256_period;
  uint32_t ulp_cycles_1ms = round((1.0/1000)/(1.0/rtc_fast_freq_hz));
  // Scale fixed delays first (placeholders are skipped: their cycles are >= PS_BASE), then fill placeholders
  for (int i=0; i<size; i++) {
    int old_inst = RTC_SLOW_MEM[ULP_PROG_START+i];
    if ((old_inst & 0xffff0000) == 0x40000000) {
      int interval = old_inst & 0x0000ffff;
      if (interval >= PS_BASE) continue;
      interval *= ulp_cycles_1ms / 8000.0;
      RTC_SLOW_MEM[ULP_PROG_START+i] = 0x40000000 | interval;
    }
  }
  compute_ps_values(ulp_cycles_1ms);
  if (!patch_ulp_placeholders(size)) fatal_error();
  debug("load_and_run_ulp: norm=%dms/%d%%, fwd=%dms/%d%% @%d/s, tol=%ds, reverse=%d, boost=%d%% below %dmV, park below %dmV",
    cparams.norm_ms, cparams.norm_duty, cparams.fwd_ms, cparams.fwd_duty, cparams.fwd_rate, cparams.tol, cparams.allow_rev,
    cparams.boost_pct, cparams.boost_mv, cparams.park_mv);
  ulp_run(ULP_PROG_START);
}

// Reload the ULP program with new parameters while keeping clock state (RTC variables below ULP_PROG_START)
void reload_ulp() {
  CLEAR_PERI_REG_MASK(RTC_CNTL_STATE0_REG, RTC_CNTL_ULP_CP_SLP_TIMER_EN); // stop ULP wakeup timer
  delay(300);                                                             // let any running ULP pass finish (max ~150ms)
  rtc_gpio_set_level(bd.tick1, LOW);                                 // never leave the coil energised
  rtc_gpio_set_level(bd.tick2, LOW);
  load_and_run_ulp();
}

bool lookup_posix_tz(const char* name, char* out, size_t outlen);
void apply_timezone() {
  char posix_tz[64];
  lookup_posix_tz(param_tz, posix_tz, sizeof(posix_tz));
  setenv("TZ", posix_tz, 1);
  tzset();
}

// Read config parameters from flash
#define SKIP_RTC_VARS 1
#define CONFIG_JSON_SIZE 3072            // all settings with room to spare: an overflow drops the keys saved last (time zone, hands)
static bool config_has_hands = true;     // false: the settings file has no hand position (load_config)
static bool config_bad = false;          // the settings file couldn't be read: don't write defaults over it
static bool config_loaded = false;       // cparams hold the saved settings on this wake (not the defaults)
void load_config(int whichvars = 0) {
  // Read JSON as string
  if (!FILESYS.exists(CONFIG_FILE)) { config_loaded = true; return; }
  File file = FILESYS.open(CONFIG_FILE, FILE_READ);
  if (!file) fatal_error();
  String json; 
  while(file.available()) json += (char)file.read();
  file.close();
  // debug("load_config(): json = %s", json.c_str());
  if (json.length() == 0) return;
  // Parse JSON
  DynamicJsonDocument dict(CONFIG_JSON_SIZE);
  DeserializationError err = deserializeJson(dict, json);
  if (err) {
    debug("load_config(): settings file unreadable (%s), %u bytes", err.c_str(), (unsigned)json.length());
    config_bad = true;
    config_has_hands = false;
    return;
  }
  config_loaded = true;
  if (dict.containsKey("norm_ms")) cparams.norm_ms = dict["norm_ms"];
  if (dict.containsKey("norm_duty")) cparams.norm_duty = dict["norm_duty"];
  if (dict.containsKey("fwd_ms")) cparams.fwd_ms = dict["fwd_ms"];
  if (dict.containsKey("fwd_duty")) cparams.fwd_duty = dict["fwd_duty"];
  if (dict.containsKey("fwd_rate")) cparams.fwd_rate = dict["fwd_rate"];
  if (dict.containsKey("tol")) cparams.tol = dict["tol"];
  if (dict.containsKey("allow_rev")) cparams.allow_rev = dict["allow_rev"];
  if (dict.containsKey("boost_pct")) cparams.boost_pct = dict["boost_pct"];
  if (dict.containsKey("boost_mv")) cparams.boost_mv = dict["boost_mv"];
  if (dict.containsKey("park_mv")) cparams.park_mv = dict["park_mv"];
  if (dict.containsKey("chime_out")) cparams.chime_out = dict["chime_out"];
  if (dict.containsKey("chime_tune")) cparams.chime_tune = dict["chime_tune"];
  if (dict.containsKey("chime_vol")) cparams.chime_vol = dict["chime_vol"];
  if (dict.containsKey("chime_mode")) cparams.chime_mode = dict["chime_mode"];
  else if (dict.containsKey("chime_quarters")) cparams.chime_mode = dict["chime_quarters"] ? CHIME_EVERY_QUARTER : CHIME_EVERY_HOUR;   // older firmware
  if (dict.containsKey("chime_strike")) cparams.chime_strike = dict["chime_strike"];
  if (dict.containsKey("chime_style")) cparams.chime_style = dict["chime_style"];
  if (dict.containsKey("spoken_music")) cparams.spoken_music = dict["spoken_music"];
  if (dict.containsKey("spoken_q")) cparams.spoken_q = dict["spoken_q"];
  if (dict.containsKey("voice")) cparams.voice = dict["voice"];
  if (dict.containsKey("amp_hi")) cparams.amp_hi = dict["amp_hi"];
  if (dict.containsKey("quiet_from")) cparams.quiet_from = dict["quiet_from"];
  if (dict.containsKey("quiet_to")) cparams.quiet_to = dict["quiet_to"];
  if (dict.containsKey("qmarks")) cparams.qmarks = dict["qmarks"];
  if (dict.containsKey("lang")) cparams.lang = dict["lang"];
  if (dict.containsKey("sun_en")) cparams.sun_en = dict["sun_en"];
  if (dict.containsKey("pehars")) cparams.pehars = dict["pehars"];
  if (dict.containsKey("amrit")) cparams.amrit = dict["amrit"];
  if (dict.containsKey("rehras")) cparams.rehras = dict["rehras"];
  if (dict.containsKey("sohila")) cparams.sohila = dict["sohila"];
  if (dict.containsKey("sohila_min")) cparams.sohila_min = dict["sohila_min"];
  if (dict.containsKey("lat")) cparams.lat = dict["lat"];
  if (dict.containsKey("lon")) cparams.lon = dict["lon"];
  if (dict.containsKey("fault_hours")) cparams.fault_hours = dict["fault_hours"];
  if (dict.containsKey("gps_mode")) cparams.gps_mode = dict["gps_mode"];
  if (dict.containsKey("batt_mah")) cparams.batt_mah = dict["batt_mah"];
  if (dict.containsKey("retro")) cparams.retro = dict["retro"];
  if (dict.containsKey("sweep")) cparams.sweep = dict["sweep"];
  if (dict.containsKey("wiggle")) cparams.wiggle = dict["wiggle"];
  if (dict.containsKey("auto_update")) cparams.auto_update = dict["auto_update"];
  if (dict.containsKey("wifi")) cparams.wifi = dict["wifi"];
#ifdef FORCE_WIFI
  cparams.wifi = true;                      // bench builds: back onto the router whatever was saved
#endif
  if (dict.containsKey("repo")) strlcpy(param_repo, dict["repo"] | "", sizeof(param_repo));
  if (dict.containsKey("host")) strlcpy(param_host, dict["host"] | "", sizeof(param_host));
  if (dict.containsKey("upd_checked")) upd_checked = dict["upd_checked"];
  if (dict.containsKey("slowclk")) saved_slowclk = dict["slowclk"];
  clamp_params(cparams);
  if (dict.containsKey("tz")) strlcpy(param_tz, dict["tz"] | "", sizeof(param_tz));
  if (dict.containsKey("url")) strlcpy(param_url, dict["url"] | "", sizeof(param_url));
  config_has_hands = dict.containsKey("hh") && dict.containsKey("mm") && dict.containsKey("ss");
  // Configs saved by older firmware hold an HTTP time-script URL; NTP replaced it
  if (param_url[0] == 0 || strncmp(param_url, "http", 4) == 0) strlcpy(param_url, DEFAULT_NTP_SERVER, sizeof(param_url));
  if (whichvars != SKIP_RTC_VARS) {
    if (dict.containsKey("hh")) {
      _set(VAR_CLK_HH, dict["hh"]);  
      _set(VAR_NET_HH, dict["hh"]);  
    }
    if (dict.containsKey("mm")) {
      _set(VAR_CLK_MM, dict["mm"]);  
      _set(VAR_NET_MM, dict["mm"]);  
    }
    if (dict.containsKey("ss")) {
      _set(VAR_CLK_SS, dict["ss"]);  
      _set(VAR_NET_SS, dict["ss"]);  
    }
    // The date survives a power cut only here (the system clock restarts in 1970): a starting point offline
    if (dict.containsKey("t") && time(NULL) < 1600000000L) {
      struct timeval tv = { (time_t)(uint32_t)dict["t"], 0 };
      settimeofday(&tv, NULL);
    }
    if (dict.containsKey("tickpin")) {
      _set(VAR_TICKPIN, dict["tickpin"]);
    }
    if (dict.containsKey("tune_level")) {
      _set(VAR_TUNE_LEVEL, dict["tune_level"]);
      _set(VAR_SLEEP_INTERVAL, TUNE_INTERVALS[_get(VAR_TUNE_LEVEL)]);
    }
    if (dict.containsKey("xt_ppm") && !_get(VAR_XT_N)) {
      int32_t v = dict["xt_ppm"];
      _set(VAR_XT_PPMH, ((uint32_t)v >> 16) & 0xffff);
      _set(VAR_XT_PPML, (uint32_t)v & 0xffff);
      _set(VAR_XT_N, (int)(dict["xt_n"] | 1));
    }
    if (dict.containsKey("ulp_timer")) {
      int ulp_timer = dict["ulp_timer"];
      _set(VAR_ULP_TIMERH, HI_WORD(ulp_timer));
      _set(VAR_ULP_TIMERL, LO_WORD(ulp_timer));
    }
  }
//  debug("load_config(): ctime=%02d:%02d:%02d, ntime=%02d:%02d:%02d, tz=%s", 
//    _get(VAR_CLK_HH), _get(VAR_CLK_MM), _get(VAR_CLK_SS), _get(VAR_NET_HH), _get(VAR_NET_MM), _get(VAR_NET_SS), param_tz);
  apply_timezone(); // local time is valid straight after a deep-sleep wake, not only after a sync
}

// Write config parameters to flash
void save_config() {
  DynamicJsonDocument dict(CONFIG_JSON_SIZE);
  dict["norm_ms"] = cparams.norm_ms;
  dict["norm_duty"] = cparams.norm_duty;
  dict["fwd_ms"] = cparams.fwd_ms;
  dict["fwd_duty"] = cparams.fwd_duty;
  dict["fwd_rate"] = cparams.fwd_rate;
  dict["tol"] = cparams.tol;
  dict["allow_rev"] = cparams.allow_rev;
  dict["boost_pct"] = cparams.boost_pct;
  dict["boost_mv"] = cparams.boost_mv;
  dict["park_mv"] = cparams.park_mv;
  dict["chime_out"] = cparams.chime_out;
  dict["chime_tune"] = cparams.chime_tune;
  dict["chime_vol"] = cparams.chime_vol;
  dict["chime_mode"] = cparams.chime_mode;
  dict["chime_strike"] = cparams.chime_strike;
  dict["chime_style"] = cparams.chime_style;
  dict["spoken_music"] = cparams.spoken_music;
  dict["spoken_q"] = cparams.spoken_q;
  dict["voice"] = cparams.voice;
  dict["quiet_from"] = cparams.quiet_from;
  dict["quiet_to"] = cparams.quiet_to;
  dict["qmarks"] = cparams.qmarks;
  dict["lang"] = cparams.lang;
  dict["sun_en"] = cparams.sun_en;
  dict["pehars"] = cparams.pehars;
  dict["amrit"] = cparams.amrit;
  dict["rehras"] = cparams.rehras;
  dict["sohila"] = cparams.sohila;
  dict["sohila_min"] = cparams.sohila_min;
  dict["lat"] = cparams.lat;
  dict["lon"] = cparams.lon;
  dict["fault_hours"] = cparams.fault_hours;
  dict["gps_mode"] = cparams.gps_mode;
  dict["batt_mah"] = cparams.batt_mah;
  dict["retro"] = cparams.retro;
  dict["amp_hi"] = cparams.amp_hi;
  dict["sweep"] = cparams.sweep;
  dict["wiggle"] = cparams.wiggle;
  dict["auto_update"] = cparams.auto_update;
  dict["wifi"] = cparams.wifi;
  dict["repo"] = param_repo;
  dict["host"] = param_host;
  dict["upd_checked"] = upd_checked;
  if (time(NULL) >= 1600000000L) dict["t"] = (uint32_t)time(NULL);   // the date, for after a power cut
  dict["parked"] = _get(VAR_PARK) == 2;
  dict["tz"] = param_tz;
  dict["url"] = param_url;
  dict["hh"] = _get(VAR_CLK_HH);
  dict["mm"] = _get(VAR_CLK_MM);
  dict["ss"] = _get(VAR_CLK_SS);
  dict["tickpin"] = _get(VAR_TICKPIN);
  dict["tune_level"] = _get(VAR_TUNE_LEVEL);
  dict["ulp_timer"] = VAR_ULP_TIMER();
  dict["slowclk"] = slowclk_is_xtal() ? 1 : 0;
  if (_get(VAR_XT_N)) {                     // the crystal's measured error: kept through a battery change
    dict["xt_ppm"] = (int32_t)((((uint32_t)_get(VAR_XT_PPMH) & 0xffff) << 16) | ((uint32_t)_get(VAR_XT_PPML) & 0xffff));
    dict["xt_n"] = _get(VAR_XT_N);
  }
  File file = FILESYS.open(CONFIG_FILE, FILE_WRITE);
  if (!file) fatal_error();
  if (dict.overflowed()) debug("save_config(): JSON document overflowed");
  serializeJson(dict, file);
  file.close();
  debug("save_config(): ctime=%02d:%02d:%02d, ntime=%02d:%02d:%02d, tz=%s", 
    _get(VAR_CLK_HH), _get(VAR_CLK_MM), _get(VAR_CLK_SS), _get(VAR_NET_HH), _get(VAR_NET_MM), _get(VAR_NET_SS), param_tz);
}

// Parse config values entered in WifiManager's form
void parse_config() {
  char clocktime[7] = {0};
  strncpy(param_tz, form_timezone.getValue(), sizeof(param_tz) - 1);
  strncpy(param_url, form_scriptUrl.getValue(), sizeof(param_url) - 1);
  strncpy(clocktime, form_clockTime.getValue(), sizeof(clocktime) - 1); 
  int clock = atoi(clocktime);
  if (clock < 10000) clock *= 100;
  int ss = clock % 100; if (ss >= 60) ss = 0;
  int mm = (clock / 100) % 100; if (mm >= 60) mm = 0;
  int hh = clock / 10000; while(hh >= 12) hh -= 12;
  _set(VAR_CLK_HH, hh); _set(VAR_CLK_MM, mm); _set(VAR_CLK_SS, ss); 
  _set(VAR_NET_HH, hh); _set(VAR_NET_MM, mm); _set(VAR_NET_SS, ss); 
}

// Source: https://github.com/espressif/arduino-esp32/issues/400
void clear_wifi_credentials() { 
  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  esp_wifi_init(&cfg); //initiate and allocate wifi resources (does not matter if connection fails)
  delay(2000); //wait a bit
  esp_wifi_restore();
  delay(1000);
}

char* getClockName() {
  static char clockname[64];
  uint64_t chipid = ESP.getEfuseMac();
  uint16_t chip = (uint16_t)(chipid >> 32);
  snprintf(clockname, sizeof(clockname), "TrueTick-%04X%08X", chip, (uint32_t)chipid);
  return clockname;
}

// This clock's network name: http://<name>.local/ and the name the router shows. Each clock in the
// house needs its own, so the default carries the last 4 hex digits of the chip ID (truetick-0a24).
const char* clock_host() {
  static char host[32];
  if (param_host[0]) return param_host;
  snprintf(host, sizeof(host), "truetick-%04x", (unsigned)(ESP.getEfuseMac() & 0xffff));
  return host;
}

// Connect to WiFi using WiFiManager
// The access point last joined (kept in RTC memory through deep sleep): a scheduled sync goes straight to its
// channel and BSSID instead of scanning every channel, about a second less with the radio on.
RTC_DATA_ATTR static uint8_t wifi_bssid[6];
RTC_DATA_ATTR static uint8_t wifi_channel = 0;   // 0 = not known

static bool wifi_fast_connect() {
  if (!wifi_channel) return false;
  wifi_config_t conf;
  WiFi.mode(WIFI_STA);
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK || !conf.sta.ssid[0]) return false;
  char ssid[33], pass[65];
  strlcpy(ssid, (const char*)conf.sta.ssid, sizeof(ssid));
  strlcpy(pass, (const char*)conf.sta.password, sizeof(pass));
  // The channel and BSSID go into RAM only: saved, they would tie every later connect to this one access point
  esp_wifi_set_storage(WIFI_STORAGE_RAM);
  uint32_t t0 = millis();
  WiFi.begin(ssid, pass[0] ? pass : nullptr, wifi_channel, wifi_bssid);
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 4000) delay(20);
  bool ok = WiFi.status() == WL_CONNECTED;
  if (ok) debug("wifi_fast_connect(): %lu ms on channel %d", (unsigned long)(millis() - t0), wifi_channel);
  else {
    debug("wifi_fast_connect(): no connection on channel %d, scanning", wifi_channel);
    wifi_channel = 0;
    WiFi.disconnect(false);
    esp_wifi_set_config(WIFI_IF_STA, &conf);         // back to the saved settings (any channel) for the normal connect
  }
  esp_wifi_set_storage(WIFI_STORAGE_FLASH);
  return ok;
}

bool init_wifi(int timeout = 10) {
  WiFi.setHostname(clock_host());   // DHCP name (applies when the station interface starts)
  if (!led_attended && FILESYS.exists(CONFIG_FILE) && wifi_fast_connect()) {   // a background sync: nobody watching
    WiFi.setAutoReconnect(true);
    return true;
  }
  wifimgr.setDebugOutput(false);
  wifimgr.setCustomHeadElement(jscript);
  wifimgr.addParameter(&form_clockTime);
  wifimgr.addParameter(&form_timezone);
  wifimgr.addParameter(&form_scriptUrl);
	
  bool success = false;
  if (FILESYS.exists(CONFIG_FILE)) {
    if (led_attended) led_cpu(1); // fast blink: connecting (background time checks stay dark to save the battery)
//    debug("wifimgr.autoConnect()");
    wifimgr.setConfigPortalTimeout(timeout);
    success = wifimgr.autoConnect(getClockName());
    debug("wifimgr.autoConnect(); success = %d", success);
  } else {
    debug("wifimgr.startConfigPortal()");
    led_cpu(2); // solid: WiFi setup portal
    voice_say(VOICE_SETUP, true);   // before the hotspot (~10 s): it's up by the time the phone's WiFi list is open
    wifimgr.setConfigPortalTimeout(180);   // nobody joins: carry on without WiFi (startup()) instead of waiting forever
    success = wifimgr.startConfigPortal(getClockName());
    if (success) parse_config();     // timed out: the form is empty (keep the default time zone)
    save_config();
    debug("wifimgr.startConfigPortal(); success = %d", success);
  }
  
  led_cpu(0);

  if (!success) return false;

  debug("init_wifi(): ssid=%s, ip=%s, gw=%s, rssi=%d dBm, mac=%s", WiFi.SSID().c_str(),
    WiFi.localIP().toString().c_str(), WiFi.gatewayIP().toString().c_str(), WiFi.RSSI(), WiFi.macAddress().c_str());
  if (const uint8_t* b = WiFi.BSSID()) { memcpy(wifi_bssid, b, 6); wifi_channel = WiFi.channel(); }
  WiFi.setAutoReconnect(true);
  WiFi.persistent(true);

  return true; 
}

// Resolve an IANA timezone name (or a raw POSIX TZ string) to a POSIX TZ string.
// Falls back to UTC if the name is unknown.
bool lookup_posix_tz(const char* name, char* out, size_t outlen) {
  // Raw POSIX string, e.g. "IST-5:30" or "CET-1CEST,M3.5.0,M10.5.0/3"
  if (strchr(name, '/') == NULL && strpbrk(name, "0123456789") != NULL) {
    strlcpy(out, name, outlen);
    return true;
  }
  size_t namelen = strlen(name);
  for (const char* p = TZ_DB; *p; ) {
    const char* tab = strchr(p, '\t');
    const char* eol = strchr(tab, '\n');
    if ((size_t)(tab - p) == namelen && strncmp(p, name, namelen) == 0) {
      size_t len = eol - tab - 1;
      if (len >= outlen) len = outlen - 1;
      memcpy(out, tab + 1, len);
      out[len] = 0;
      return true;
    }
    p = eol + 1;
  }
  strlcpy(out, "UTC0", outlen);
  return false;
}

// Result of the most recent NTP sync attempt (shown on the settings page)
static uint32_t last_sync_ms = 0;
static bool last_sync_ok = false;

// Single SNTP (RFC 4330) request. On success, utc = current UTC time (rounded to nearest second,
// compensated for half the round-trip time).
// The last NTP reply as an exact pair: RTC counter (slow clock cycles) and UTC in ms at the moment it arrived.
// The crystal drift trim compares two such pairs (xtal_trim_update()).
static bool ntp_rx_fresh = false;
static uint64_t ntp_rx_rtc = 0;
static int64_t ntp_rx_utc_ms = 0;
static uint32_t ntp_rx_millis = 0;   // millis() when ntp_rx_utc_ms was the time

// One NTP server: up to 4 exchanges, keeping the one with the shortest round trip. The time is taken as
// the server's send time plus half the round trip, which is only right when both directions take as long:
// the quickest exchange leaves the least room for one direction being held up (busy WiFi, a slow hop).
struct NtpSample { int64_t utc_ms; uint32_t at_millis, rtt; uint64_t rtc; };   // UTC in ms at millis() == at_millis
bool ntp_query(const char* host, uint32_t timeout_ms, NtpSample& out) {
  IPAddress ip;
  if (!WiFi.hostByName(host, ip)) return false;
  WiFiUDP udp;
  if (!udp.begin(0)) return false;
  uint32_t best_rtt = UINT32_MAX, best_millis = 0;
  int64_t best_ms = 0;
  uint64_t best_rtc = 0;
  for (uint8_t k = 1; k <= 4 && best_rtt > 25; k++) {
    uint8_t pkt[48] = {0};
    pkt[0] = 0x23;                      // LI=0, VN=4, Mode=3 (client)
    pkt[47] = k;                        // our transmit time: the server echoes it, so a late reply isn't taken for this one
    uint32_t t0 = millis();
    if (!udp.beginPacket(ip, 123) || udp.write(pkt, sizeof(pkt)) != sizeof(pkt) || !udp.endPacket()) break;
    uint32_t wait = k == 1 ? timeout_ms : 500;
    while (millis() - t0 < wait) {
      if (udp.parsePacket() >= 48) {
        uint32_t t1 = millis();
        uint64_t rtc1 = rtc_time_get();
        udp.read(pkt, sizeof(pkt));
        uint8_t mode = pkt[0] & 0x07, stratum = pkt[1];
        if (pkt[31] != k) continue;     // a reply to an earlier exchange
        uint32_t secs = ((uint32_t)pkt[40] << 24) | ((uint32_t)pkt[41] << 16) | ((uint32_t)pkt[42] << 8) | pkt[43];
        uint32_t frac = ((uint32_t)pkt[44] << 24) | ((uint32_t)pkt[45] << 16) | ((uint32_t)pkt[46] << 8) | pkt[47];
        if (mode == 4 && stratum >= 1 && stratum <= 15 && secs != 0 && t1 - t0 < best_rtt) {
          uint32_t frac_ms = (uint32_t)(((uint64_t)frac * 1000) >> 32);
          best_rtt = t1 - t0;
          best_millis = t1;
          best_rtc = rtc1;
          best_ms = (int64_t)(secs - 2208988800UL) * 1000 + frac_ms + best_rtt / 2;   // NTP epoch (1900) -> Unix epoch
        }
        break;
      }
      delay(1);
    }
    if (best_rtt == UINT32_MAX) break;  // no reply to the first: try the next server
  }
  udp.stop();
  if (best_rtt == UINT32_MAX) return false;
  out.utc_ms = best_ms;
  out.at_millis = best_millis;
  out.rtt = best_rtt;
  out.rtc = best_rtc;
  debug("ntp_query(): %s, round trip %u ms", host, (unsigned)best_rtt);
  return true;
}

bool get_nettime_ntp();
void apply_utc(time_t utc, int64_t utc_ms = -1, uint32_t at_ms = 0);
// System time (UTC) when the network time was last set from a time source: the stretch the next tune
// measures over. The ULP's interval count isn't it: a failed sync restarts the count, and syncs from the
// settings page come between scheduled ones. Kept in RTC memory through deep sleep; 0 = not known.
RTC_DATA_ATTR static time_t net_set_at = 0;
static void xtal_trim_update(long min_s = -1);   // -1: XTRIM_MIN_S

// Record where the time came from, for the status page
void note_time_source(int src, int server = 0) {
  time_t now = time(NULL);
  _set(VAR_TIME_SRC, src);
  _set(VAR_TIME_SRV, server);
  _set(VAR_TIME_AT_H, (uint32_t)now >> 16);
  _set(VAR_TIME_AT_L, (uint32_t)now & 0xffff);
}

static const char* const NTP_FALLBACKS[] = { "time.google.com", "time.cloudflare.com", "pool.ntp.org" };

// The configured NTP server (configs saved by older firmware hold an HTTP script URL here: use the default)
static const char* ntp_configured() {
  return (param_url[0] && strncmp(param_url, "http", 4) != 0) ? param_url : DEFAULT_NTP_SERVER;
}

// Name of NTP server number i: 0 = the configured one, then the fallbacks
const char* ntp_server_label(int i) {
  return i <= 0 ? ntp_configured() : i <= 3 ? NTP_FALLBACKS[i - 1] : "?";
}
// Get current local time via NTP and store it as the network time (12-hr)
bool get_nettime() {
  last_sync_ok = get_nettime_ntp();
  last_sync_ms = millis();
  return last_sync_ok;
}

bool get_nettime_ntp() {
  // Configs saved by older firmware hold an HTTP script URL here; use the default NTP server instead
  static char ntp_server[sizeof(param_url)];
  strlcpy(ntp_server, ntp_configured(), sizeof(ntp_server));

  char posix_tz[64];
  if (!lookup_posix_tz(param_tz, posix_tz, sizeof(posix_tz))) {
    debug("get_nettime(): unknown timezone '%s', using UTC", param_tz);
  }

  // Query servers directly with short timeouts. (lwIP's SNTP client waits ~15s before
  // retrying a lost packet, which made syncs fail whenever one UDP reply was dropped.)
  // Two servers must agree within a second: pool.ntp.org hands out volunteer servers, and now and then
  // one is seconds off (a T-Beam once set its hands 10 s fast from one). On a disagreement the next
  // server decides; with no two agreeing the sync fails rather than set a wrong time. A lone answer
  // (only one server reachable) is still used, as before.
  const char* servers[] = { ntp_server, NTP_FALLBACKS[0], NTP_FALLBACKS[1], NTP_FALLBACKS[2] };
  const int NS = sizeof(servers) / sizeof(servers[0]);
  NtpSample got[NS];
  bool have[NS] = {};
  int pick = -1, answers = 0;
  for (int attempt = 0; attempt < 2 && pick < 0; attempt++) {
    for (int i = 0; i < NS && pick < 0; i++) {
      if (have[i] || (i > 0 && strcmp(servers[i], ntp_server) == 0)) continue;
      if (!ntp_query(servers[i], 2000, got[i])) { debug("get_nettime(): no reply from %s (attempt %d)", servers[i], attempt + 1); continue; }
      have[i] = true;
      answers++;
      for (int k = 0; k < NS && pick < 0; k++) {
        if (k == i || !have[k]) continue;
        int64_t d = (got[i].utc_ms - (int64_t)got[i].at_millis) - (got[k].utc_ms - (int64_t)got[k].at_millis);
        if (d < 0) d = -d;
        if (d <= 1000) pick = got[i].rtt <= got[k].rtt ? i : k;          // agree: the quicker exchange is the better one
        else debug("get_nettime(): %s and %s differ by %lld ms", servers[i], servers[k], (long long)d);
      }
    }
  }
  if (pick < 0 && answers == 1) for (int i = 0; i < NS; i++) if (have[i]) pick = i;
  if (pick < 0) {
    debug(answers ? "get_nettime(): the servers disagree, time not set" : "get_nettime(): NTP sync failed on all servers");
    return false;
  }
  const char* used = servers[pick];
  int used_i = pick;
  ntp_rx_utc_ms = got[pick].utc_ms;
  ntp_rx_millis = got[pick].at_millis;
  ntp_rx_rtc = got[pick].rtc;
  ntp_rx_fresh = true;
  time_t utc = (time_t)((got[pick].utc_ms + (int32_t)(millis() - got[pick].at_millis) + 500) / 1000);

  apply_utc(utc, ntp_rx_utc_ms, ntp_rx_millis);
  debug("get_nettime(): server=%s, tz=%s (%s)", used, param_tz, posix_tz);
  xtal_trim_update();     // crystal drift: from the RTC counter and this NTP reply alone
  note_time_source(TIME_SRC_NTP, used_i);
  return true;
}

// Line the ULP's second up with the real one. The ULP counts a second every 8 runs (125 ms apart); the
// run that starts a second ticks the hand and steps the network time. A sync used to set whole seconds
// only, so the hands could tick anywhere within the real second: up to about a second off, different
// after every sync. Here: wait for the ULP's own second step, then (in the gap before its next run)
// choose which of the next 8 runs starts the second, and set the network time to match.
// utc_ms is the UTC time in ms at millis() == at_ms. Internal RC timing only: with the crystal lock the
// seconds come from the RTC counter, which this doesn't move.
#define ALIGN_STEP_MS 60        // the network second steps this long into its run, after the tick pulse
static bool align_ulp_second(int64_t utc_ms, uint32_t at_ms) {
  if (_get(VAR_XLOCK) || _get(VAR_PAUSE_CLOCK) || _get(VAR_JOG)) return false;
  for (int attempt = 0; attempt < 3; attempt++) {
    int s0 = _get(VAR_NET_SS);
    uint32_t start = millis(), last = start, te = 0, gap = 0;
    while (millis() - start < 1300) {
      uint32_t now = millis();
      gap = now - last;
      last = now;
      if (_get(VAR_NET_SS) != s0) { te = now; break; }
    }
    if (!te) { debug("align_ulp_second(): the ULP isn't counting seconds"); return false; }
    if (gap > 2) continue;                       // this task was held up: the step time isn't exact
    delay(10);                                   // let the run finish (it ends by advancing its run count)
    // Real time when the run that just stepped the second started, and which next run lands on a whole second
    int64_t run0 = utc_ms + (int32_t)(te - at_ms) - ALIGN_STEP_MS;
    int best = 8, bestd = 1000;
    for (int j = 1; j <= 8; j++) {
      int f = (int)((run0 + 125 * j) % 1000);
      int d = f < 500 ? f : 1000 - f;
      if (d < bestd) { bestd = d; best = j; }
    }
    if (millis() - te > 40) continue;            // missed the gap before the next run
    time_t sec = (time_t)((run0 + 125 * best + 500) / 1000);   // the second run `best` begins
    time_t before = sec - 1;
    struct tm lt;
    localtime_r(&before, &lt);
    _set(VAR_ULP_CALL_COUNT, (1 - best) & 7);    // run `best` sees count 0: it starts the next second
    _set(VAR_NET_HH, lt.tm_hour % 12);
    _set(VAR_NET_MM, lt.tm_min);
    _set(VAR_NET_SS, lt.tm_sec);
    debug("align_ulp_second(): second starts %d run(s) ahead, %d ms from the real second", best, bestd);
    return true;
  }
  debug("align_ulp_second(): no clean measurement, whole seconds only");
  return false;
}

// Crystal lock: the ULP steps the second when RTC counter bit XLOCK_BIT flips, at some point in the real
// second. Set the network time so the second it steps to at the next flip is the real one then (within
// half a second, less the ULP's run latency), and clear the drift trim's leftovers: this sync has already
// corrected the drift they hold. Written well clear of the flip, while the ULP leaves these alone.
#define XLOCK_STEP_MS 62        // the flip is seen by the next run (0-125 ms later)
static bool xlock_align_second(int64_t utc_ms, uint32_t at_ms) {
  if (XLOCK_BIT != 15 || !_get(VAR_XLOCK) || _get(VAR_PAUSE_CLOCK) || _get(VAR_JOG)) return false;
  const uint32_t period = 1UL << XLOCK_BIT;      // 32768 cycles of the 32.768 kHz crystal: one second
  for (int attempt = 0; attempt < 4; attempt++) {
    uint64_t rtc = rtc_time_get();
    uint32_t m = millis();
    int to_flip = (int)((uint64_t)(period - (uint32_t)(rtc & (period - 1))) * 1000 / period);   // ms
    if (to_flip < 250 || to_flip > 800) { delay(to_flip < 250 ? to_flip + 250 : to_flip - 700); continue; }   // clear of the once-a-second run
    int64_t flip = utc_ms + (int32_t)(m - at_ms) + to_flip + XLOCK_STEP_MS;   // real time the second steps
    time_t before = (time_t)((flip + 500) / 1000) - 1;
    struct tm lt;
    localtime_r(&before, &lt);
    _set(VAR_NET_HH, lt.tm_hour % 12);
    _set(VAR_NET_MM, lt.tm_min);
    _set(VAR_NET_SS, lt.tm_sec);
    _set(VAR_TRIM_DIV, 0);
    _set(VAR_TRIM_ACC, 0x8000);
    _set(VAR_TRIM_PEND, 0);
    debug("xlock_align_second(): next flip in %d ms, %d ms from the real second", to_flip, (int)((flip % 1000 + 1500) % 1000) - 500);
    return true;
  }
  return false;
}

// Set the system clock to a UTC time (from NTP or GPS) and make the local time the network time (12-hr).
// With utc_ms (the time in ms at millis() == at_ms, from NTP) the ULP's second is lined up as well.
void apply_utc(time_t utc, int64_t utc_ms, uint32_t at_ms) {
  char posix_tz[64];
  if (!lookup_posix_tz(param_tz, posix_tz, sizeof(posix_tz))) strlcpy(posix_tz, "UTC0", sizeof(posix_tz));
  struct timeval tv = { utc, 0 };
  if (utc_ms >= 0) {
    int64_t now_ms = utc_ms + (int32_t)(millis() - at_ms);
    tv.tv_sec = (time_t)(now_ms / 1000);
    tv.tv_usec = (suseconds_t)(now_ms % 1000) * 1000;
  }
  settimeofday(&tv, NULL);
  setenv("TZ", posix_tz, 1);
  tzset();
  struct tm now;
  localtime_r(&utc, &now);
  debug("apply_utc(): local=%02d:%02d:%02d", now.tm_hour, now.tm_min, now.tm_sec);
  _set(VAR_DEBUG, 0);
  net_set_at = utc;
  if (utc_ms >= 0 && (align_ulp_second(utc_ms, at_ms) || xlock_align_second(utc_ms, at_ms))) return;
  _set(VAR_NET_HH, now.tm_hour % 12);
  _set(VAR_NET_MM, now.tm_min);
  _set(VAR_NET_SS, now.tm_sec);
}

#include "gps.h"

// No WiFi here (cparams.wifi off) and no GPS to ask: the time comes only from the user (SET switch, phone)
#define OFFLINE_WAKE_S (12*60*60)   // offline: a wake every 12 h keeps the date and the half of the day (clock_reanchor)
static bool offline_no_source() { return !cparams.wifi && !(bd.gps && cparams.gps_mode); }
// No WiFi here and the time isn't known (power cut): hands stopped until it's set (SET switch, phone, GPS)
RTC_DATA_ATTR static bool time_waiting = false;

// The firmware's build date: the earliest the date can be when nothing better is known
static time_t build_epoch() {
  static const char* M = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char mon[4] = { __DATE__[0], __DATE__[1], __DATE__[2], 0 };
  struct tm t = {};
  t.tm_mon = (strstr(M, mon) - M) / 3;
  t.tm_mday = atoi(__DATE__ + 4);
  t.tm_year = atoi(__DATE__ + 7) - 1900;
  t.tm_hour = 12; t.tm_isdst = -1;
  return mktime(&t);
}

// Get the time: WiFi and NTP first, GPS (where fitted) when that fails
bool sync_time() {
  if (!cparams.wifi) {                               // no WiFi here: GPS where fitted, else nothing to try
    if (!(bd.gps && cparams.gps_mode)) return false;
    last_sync_ok = gps_get_time();
    last_sync_ms = millis();
    return last_sync_ok;
  }
  if (bd.gps && cparams.gps_mode == 2) {             // GPS only: no WiFi (the settings page still brings WiFi up)
    last_sync_ok = gps_get_time();
    last_sync_ms = millis();
    return last_sync_ok;
  }
  bool ok = init_wifi() && get_nettime();
  if (!ok && bd.gps && cparams.gps_mode == 1) {
    debug("sync_time(): no network time, trying GPS");
    last_sync_ok = ok = gps_get_time();
    last_sync_ms = millis();
  }
  return ok;
}

// Get network time and match against internal network time to adjust ULP interval so that we get as close as possible to 1sec
// After a sync attempt: count failures, set the LED code and the retry interval.
// Failing: retry every 5 minutes for 30 minutes, then every 12 hours (16-bit second counters limit
// this to ~18h). Success: back to the normal tuning schedule.
enum { SYNC_FAIL_WIFI = 1, SYNC_FAIL_TIME = 2 };
void note_sync_result(bool ok, int kind = SYNC_FAIL_TIME) {
  if (ok) {
    _set(VAR_SYNC_FAILS, 0);
    _set(VAR_LED_FAIL, 0);
    if (_get(VAR_FAULT_MM)) debug("note_sync_result(): time is back, releasing the hands");
    _set(VAR_FAULT_MM, 0);    // hands resume and catch up
    _set(VAR_FAULT_HELD, 0);
    return;
  }
  int fails = _get(VAR_SYNC_FAILS) + 1;
  _set(VAR_SYNC_FAILS, fails);
  _set(VAR_LED_FAIL, 1); // short flash every second
  int interval = fails <= 6 ? 5*60 : 12*60*60;
  _set(VAR_SLEEP_INTERVAL, interval);
  _set(VAR_SLEEP_COUNT, 0);
  debug("note_sync_result(): sync failed (%s) %d time(s) in a row; next try in %d s",
    kind == SYNC_FAIL_WIFI ? "no WiFi" : "no time server", fails, interval);
  // Long outage: show it with the hands, like Geoff Graham's GPS clocks. Retries are 5 min x 6, then every 12 h.
  if (cparams.fault_hours && fails >= 6 + cparams.fault_hours / 12) {
    _set(VAR_FAULT_MM, kind == SYNC_FAIL_WIFI ? 55 : 50);
  }
}

static char xlock_drift[48] = "";   // last crystal-lock drift measurement (status.json)

// Crystal drift trim. The RTC counter counts the crystal through deep sleep, and NTP gives the time to a few
// ms, so two syncs an hour or more apart measure the crystal's error to about 1 ppm (the ULP's net time is
// only whole seconds). The ULP then adds or drops a second at the measured rate (LBL_TRIM). Kept in RTC
// memory: survives deep sleep, starts again after a power cut.
#ifndef XTRIM_MIN_S
#define XTRIM_MIN_S 3600                    // shortest baseline for a drift measurement (bench builds: shorter)
#endif
static_assert(VAR_STACK_REGION + 24 <= ULP_PROG_START, "ULP variables and stack overlap the ULP program");
#define W16(v) ((uint32_t)_get(v) & 0xffff)

float xtal_trim_ppm_get() { return (int32_t)((W16(VAR_XT_PPMH) << 16) | W16(VAR_XT_PPML)) / 100.0f; }
static void xtal_trim_ppm_set(float ppm) {
  int32_t v = (int32_t)lroundf(ppm * 100.0f);
  _set(VAR_XT_PPMH, ((uint32_t)v >> 16) & 0xffff);
  _set(VAR_XT_PPML, (uint32_t)v & 0xffff);
}

static void xtal_trim_apply() {
  float ppm = xtal_trim_ppm_get();
  double r = fabs(ppm) / 1e6;               // seconds of drift per second
  int divn = 64;
  while (divn > 1 && r * 65536.0 * divn > 65535.0) divn /= 2;
  uint32_t step = (uint32_t)(r * 65536.0 * divn + 0.5);
  if (step > 65535) step = 65535;
  if (fabs(ppm) < 0.5) step = 0;
  _set(VAR_TRIM_DIVN, divn);
  _set(VAR_TRIM_DIR, ppm < 0 ? 1 : 0);
  _set(VAR_TRIM_STEP, step);
  debug("xtal_trim_apply(): %+.2f ppm: step %u every %d s, %s", ppm, step, divn,
    ppm < 0 ? "adds a second (crystal slow)" : "drops a second (crystal fast)");
}

static void xtal_trim_update(long min_s) {
  if (!ntp_rx_fresh || !_get(VAR_XLOCK)) return;
  ntp_rx_fresh = false;
  bool manual = min_s >= 0;                 // set by hand (phone, SET switch): a long baseline, a small error only
  if (!manual) min_s = XTRIM_MIN_S;
  uint64_t a_rtc = ((uint64_t)W16(VAR_XA_RTC2) << 32) | (W16(VAR_XA_RTC1) << 16) | W16(VAR_XA_RTC0);
  int64_t a_ms = (int64_t)((W16(VAR_XA_SECH) << 16) | W16(VAR_XA_SECL)) * 1000 + W16(VAR_XA_MS);
  if (a_rtc && ntp_rx_rtc > a_rtc) {
    double dt = (ntp_rx_utc_ms - a_ms) / 1000.0;
    if (dt < min_s) return;                 // keep the older anchor: a longer baseline measures better
    double xs = (double)(ntp_rx_rtc - a_rtc) / (double)(1ULL << XLOCK_BIT);
    double ppm = (xs - dt) / dt * 1e6;
    debug("xtal_trim_update(): crystal %+.2f ppm over %.0f s%s", ppm, dt, manual ? " (set by hand)" : "");
    // A crystal is within ~50 ppm: anything bigger is a bad reading. Set by hand, over 10 minutes out is a
    // new setting (wrong time before, another time zone), not drift.
    if (fabs(ppm) < (manual ? 100 : 200) && (!manual || fabs(xs - dt) < 600)) {
      int n = _get(VAR_XT_N);
      xtal_trim_ppm_set(n ? (xtal_trim_ppm_get() + ppm) / 2 : ppm);   // follows temperature changes, damps noise
      _set(VAR_XT_N, min(n + 1, 1000));
      xtal_trim_apply();
    }
  }
  _set(VAR_XA_RTC0, ntp_rx_rtc & 0xffff);
  _set(VAR_XA_RTC1, (ntp_rx_rtc >> 16) & 0xffff);
  _set(VAR_XA_RTC2, (ntp_rx_rtc >> 32) & 0xffff);
  uint32_t secs = (uint32_t)(ntp_rx_utc_ms / 1000);
  _set(VAR_XA_SECH, secs >> 16);
  _set(VAR_XA_SECL, secs & 0xffff);
  _set(VAR_XA_MS, (uint32_t)(ntp_rx_utc_ms % 1000));
}

// The time was set by hand to utc_ms (real time, now): learn the crystal's rate from it, like from NTP, when the
// last known time is at least min_s ago. Offline clocks get their drift trimmed by their owners' corrections.
void xtal_learn_manual(int64_t utc_ms, long min_s) {
  if (!_get(VAR_XLOCK)) return;
  ntp_rx_rtc = rtc_time_get();
  ntp_rx_utc_ms = utc_ms;
  ntp_rx_millis = millis();
  ntp_rx_fresh = true;
  xtal_trim_update(min_s);
}

// Seconds until the next scheduled sync. With the crystal trimmed it wakes every 12 hours (the ULP's
// 16-bit counters top out at ~18 h) and syncs every other time: once a day.
int sync_interval() {
  int level = _get(VAR_TUNE_LEVEL);
  bool last = level >= (int)(sizeof(TUNE_INTERVALS)/sizeof(int)) - 1;
  if (_get(VAR_XLOCK) && _get(VAR_XT_N) > 0 && last) return 12*60*60;
  return TUNE_INTERVALS[level];
}

void tune_ulp_timer() {
  int nethh = _get(VAR_NET_HH), netmm = _get(VAR_NET_MM), netss = _get(VAR_NET_SS), old_sleep_count = _get(VAR_SLEEP_COUNT);
  time_t t_before = time(NULL), set_before = net_set_at;   // system clock: off by well under 1% since the last sync
  if (!sync_time()) {
    debug("tune_ulp_timer() failed: ct=%02d:%02d:%02d, nt=%02d:%02d:%02d, tune_level=%d, ulp_sleep=%d, vlow=%d, vhigh=%d, vdd=%d", 
      _get(VAR_CLK_HH), _get(VAR_CLK_MM), _get(VAR_CLK_SS), _get(VAR_NET_HH), _get(VAR_NET_MM), _get(VAR_NET_SS), _get(VAR_TUNE_LEVEL), VAR_ULP_TIMER(), 
      adc_to_voltage(_get(VAR_ADC_VDDL))*2, adc_to_voltage(_get(VAR_ADC_VDDH))*2, adc_to_voltage(_get(VAR_ADC_VDD))*2);
    return;
  }
  int offset = _get(VAR_SLEEP_COUNT) - old_sleep_count;
  long diff = ((nethh * 3600L) + (netmm * 60L) + (netss + offset)) - ((_get(VAR_NET_HH) * 3600L) + (_get(VAR_NET_MM) * 60L) + _get(VAR_NET_SS));
  diff = ((diff % 43200) + 43200 + 21600) % 43200 - 21600;   // across 12:00
  long elapsed = set_before && t_before > set_before ? (long)(t_before - set_before) : 0;
  if (elapsed < 240 || elapsed > 4L * 86400) {
    debug("tune_ulp_timer(): %ld s off, no known stretch since the last sync (%ld s): not tuned", diff, elapsed);
    _set(VAR_SLEEP_INTERVAL, sync_interval());      // back from a failure's retry interval
    return;
  }
  if (abs(diff) > 60 && abs(diff) * 100 > elapsed * 3) {     // over 3%: not drift (DST change, hands set by hand)
    char prefix[512]; 
    sprintf(prefix, "tune_ulp_timer() aborted (mac=%s, old_nt=%02d:%02d:%02d, offset=%d, diff=%d)", 
      WiFi.macAddress().c_str(), nethh, netmm, netss, offset, diff);
    debug_vars(prefix);
    _set(VAR_SLEEP_INTERVAL, sync_interval());
    return;
  }
  if (_get(VAR_XLOCK)) {
    // Seconds come from the crystal: the ULP timer only paces the runs, nothing to tune. Log the drift.
    debug("tune_ulp_timer(): crystal lock, %d s off at this sync (trim %+.1f ppm)", (int)diff, xtal_trim_ppm_get());
    snprintf(xlock_drift, sizeof(xlock_drift), "%d s at the last sync", (int)diff);
    int level = _get(VAR_TUNE_LEVEL);
    if (level < (int)(sizeof(TUNE_INTERVALS)/sizeof(int)) - 1) _set(VAR_TUNE_LEVEL, ++level);
    _set(VAR_SLEEP_INTERVAL, sync_interval());
    return;
  }
  // The whole run period (the timer plus the ~60 ms the run itself takes) has to stretch by the error ratio,
  // not just the timer: scaling only the timer corrected about half the error per sync.
  float multipler = constrain((float)(elapsed + diff) / elapsed, 0.98f, 1.02f);
  int old_timer = VAR_ULP_TIMER();
  int new_timer = old_timer + (int)lroundf((multipler - 1) * (old_timer + MAX_PULSE_MS * 1000));
  {
    char prefix[512]; 
    sprintf(prefix, "tune_ulp_timer() update (old_nt=%02d:%02d:%02d, offset=%d, diff=%ld over %ld s, multiplier=%f, old_ulp_sleep=%d, new_ulp_sleep=%d)", 
      nethh, netmm, netss, offset, diff, elapsed, multipler, old_timer, new_timer);
    debug_vars(prefix);
  }
  // Longer intervals once it's close; back a step when it's well off (temperature change, bad tune)
  int tune_level = _get(VAR_TUNE_LEVEL);
  if (abs(diff) >= 3 && abs(diff) * 1000 > elapsed * 2 && tune_level > 0) tune_level--;   // over 0.2% (and over the 1 s reading)
  else if (tune_level < (int)(sizeof(TUNE_INTERVALS)/sizeof(int)) - 1) tune_level++;
  _set(VAR_TUNE_LEVEL, tune_level);
  _set(VAR_SLEEP_INTERVAL, TUNE_INTERVALS[tune_level]);
  if (abs(diff) <= 1 || abs(diff) * 10000 <= elapsed * 3) return;   // within 0.03% (2 s in 2 h): leave it
  _set(VAR_ULP_TIMERH, HI_WORD(new_timer));
  _set(VAR_ULP_TIMERL, LO_WORD(new_timer));
  if (old_timer != new_timer) { 
    ULP_SET_PERIODS(VAR_ULP_TIMER());
  }
}

static bool skip_startup_sweep = false;  // hands position unknown: don't move them

// SSID stored in NVS by a previous WiFi setup (empty if none)
String saved_wifi_ssid() {
  wifi_config_t conf;
  WiFi.mode(WIFI_STA);
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return String();
  return String((const char*)conf.sta.ssid);
}

void startup() {
  // Perform factory reset?
  int reset_pin = bd.resetbtn >= 0 ? bd.resetbtn : bd.cfgbtn;   // T-Beam: the middle button held at power-on
  input_pullup(reset_pin);
  bool reset_btn = !digitalRead(reset_pin);
  if (reset_btn && FILESYS.exists(CONFIG_FILE)) {
    delay(500);
    FILESYS.remove(CONFIG_FILE);
    clear_wifi_credentials();
    rtc_reset();
  }
  voice_poweron = true;

  // Init config and overwrite with config from flash if available
  init_vars();
  load_config();

  // Slow clock source (internal RC or 32 kHz crystal). ULP tuning made on the other source doesn't apply.
  if (slowclk_setup(saved_slowclk)) {
    debug("startup(): slow clock source changed, restarting ULP timer tuning");
    _set(VAR_TUNE_LEVEL, 0);
    _set(VAR_SLEEP_INTERVAL, TUNE_INTERVALS[0]);
    _set(VAR_ULP_TIMERH, HI_WORD(DEF_ULP_TIMER));
    _set(VAR_ULP_TIMERL, LO_WORD(DEF_ULP_TIMER));
    _set(VAR_XT_N, 0);                     // a crystal correction belongs to the crystal
  }
  if (_get(VAR_XT_N) && slowclk_is_xtal()) xtal_trim_apply();   // saved correction: trims from the first second

  // Initialize ADC and GPIO
  init_adc(); _set(VAR_ADC_VDD, _get(VAR_ADC_VDDH));
  if (bd.pmu) pmu_update_vdd();             // the real battery voltage (the ULP won't measure it)
  else if (!bd_divider) _set(VAR_ADC_VDD, 4095);   // no divider fitted: the supply counts as full (no boost, no parking)
  init_gpio();
  if (bd.pmu) tbeam_power_key_arm();       // power button: clear what's pending, watch the IRQ line if it's pulled up
  led_flash(2); // two flashes: starting in run mode

  // Skip if VDD is below minimum threshold
  if (_get(VAR_ADC_VDD) >= _get(VAR_ADC_VDDL)) {
    if (!FILESYS.exists(CONFIG_FILE) && saved_wifi_ssid().length()) {
      // Settings lost (e.g. flash layout changed) but WiFi is still configured: carry on with defaults,
      // paused so the hands don't move until their position is entered on the settings page.
      _set(VAR_PAUSE_CLOCK, 2);
      skip_startup_sweep = true;
      save_config();
      debug("startup(): no settings file, WiFi '%s' kept: paused, waiting for hand position", saved_wifi_ssid().c_str());
    } else if (FILESYS.exists(CONFIG_FILE) && !config_has_hands) {
      // Settings saved without the hand position (4.5.0 test builds overflowed the file): don't guess where the
      // hands are. Paused until their position is entered on the settings page.
      _set(VAR_PAUSE_CLOCK, 2);
      skip_startup_sweep = true;
      if (!config_bad) save_config();      // an unreadable file stays until the page saves (it may be read by a fix)
      debug("startup(): no hand position in the settings: paused, waiting for it");
    } else if (!FILESYS.exists(CONFIG_FILE)) {
      init_wifi();
      debug("startup(): factory reset");
      if (!WiFi.isConnected()) {
        // Nobody joined the setup hotspot (no WiFi here, or nobody with a phone): carry on without WiFi, hands
        // stopped until the time is set with the SET switch (or a phone on the clock's hotspot)
        cparams.wifi = false;
        _set(VAR_PAUSE_CLOCK, 2);
        skip_startup_sweep = true;
        save_config();
        debug("startup(): no WiFi set up: offline, waiting for the time");
      }
    } else if (!cparams.wifi) {
      // No WiFi here: after a power cut the time isn't known. The hands wait where they were saved until it's
      // set (or GPS gets it, where fitted).
      _set(VAR_PAUSE_CLOCK, 2);
      time_waiting = true;
      skip_startup_sweep = true;
      debug("startup(): offline, waiting for the time to be set");
    } else {
      debug("startup(): normal");
    }
    // Schedule net time update in 5s (offline: the power-on prompt only)
    _set(VAR_UPDATE_PENDING, 5);
  }
}

#include "chime.h"

// Stay-awake jumper (bd.awake_pin to GND): the pull-up is on only while reading, so it costs nothing in sleep
static bool awake_jumper() {
  if (bd.awake_pin < 0) return false;
  pinMode(bd.awake_pin, INPUT_PULLUP);
  delayMicroseconds(50);
  bool on = digitalRead(bd.awake_pin) == LOW;
  pinMode(bd.awake_pin, INPUT);
  return on;
}
static bool in_quiet_hours(int hour);
#include "voice.h"
#include "sun.h"
#include "voice_pack.h"

// Quarter-hour chime (woken by the ULP at net time mm:00 with mm = 0/15/30/45)
void handle_chime(bool force_quarter = false, int forced = 0);

void maybe_auto_update();

static bool open_settings_window = false;  // set when the user pauses the clock with the button
void retro_next_page();                     // retro.h: CONFIG pressed while at SET

void wakeup_ulp() {
  if (bd.pmu) {
    pmu_update_vdd();      // battery voltage from the power chip (the ULP's low-battery park uses it)
    if (_get(VAR_WAKE_REASON) == WAKE_PARK_CHECK) {
      // Parked: only the battery reading was wanted. The ULP starts the hands if it's back above the threshold.
      debug("wakeup_ulp(): parked, battery check: VDD adc %d (restart at %d)", _get(VAR_ADC_VDD), _get(VAR_ADC_VDDH));
      return;
    }
  } else {
    adc1_ulp_enable();     // This needs to be done ASAP, otherwise ULP will hang at I_ADC()
  }

  // If VDD is below minimum level, save config to flash and fall back to deep sleep
  load_config(SKIP_RTC_VARS);
  if (_get(VAR_ADC_VDD) < _get(VAR_ADC_VDDL)) {
    if (!config_bad) save_config();
    return;
  }

  // Low battery (park pending or parked): don't spend energy on WiFi syncs
  int reason = _get(VAR_WAKE_REASON);
  if (bd.pmu && reason == WAKE_POWER_KEY) {
    // Power button: a short press works like the config button (settings page; restarts paused hands), a long
    // press like holding it (hands stopped and saved) - before the AXP192 cuts the power at its shutdown time
    int k = pmu_power_key();
    debug("wakeup_ulp(): power button, %s", k == 2 ? "long press: saving the hands" : k == 1 ? "short press" : "nothing pending");
    reason = k == 2 ? WAKE_BATTERY_CHANGE : k == 1 ? WAKE_CONFIG_BUTTON : WAKE_NONE;
  }
  if (_get(VAR_PARK) != 0 && (reason == WAKE_UPDATE_NETTIME || reason == WAKE_TUNE_ULP_TIMER || reason == WAKE_CHIME)) {
    debug("wakeup_ulp(): low battery (park=%d), skipping sync", _get(VAR_PARK));
    save_config();
    return;
  }

  // Otherwise, handle ULP wakeup reason
  switch(reason) {
    case WAKE_CHIME: {
      handle_chime();
      break;
    }
    case WAKE_PARKED: {
      debug("wakeup_ulp(): hands parked at 12:00:00 on low battery");
      save_config();
      break;
    }
    case WAKE_UPDATE_NETTIME: {
      int oldhh = _get(VAR_NET_HH), oldmm = _get(VAR_NET_MM), oldss = _get(VAR_NET_SS);
      bool rc = !offline_no_source() && sync_time();
      if (rc && time_waiting) {                     // GPS found the time the clock was waiting for
        time_waiting = false;
        _set(VAR_PAUSE_CLOCK, 0);
      }
      if (!rc && !cparams.wifi) {
        debug("wakeup_ulp(): no WiFi here, no time to get");
        note_sync_result(true);                      // no failure count, LED code or :55 hold offline
        _set(VAR_SLEEP_INTERVAL, OFFLINE_WAKE_S);
        _set(VAR_SLEEP_COUNT, 0);
        if (voice_poweron && _get(VAR_PAUSE_CLOCK)) voice_say(VOICE_OFFLINE);
        voice_poweron = false;
        save_config();
        break;
      }
      {
        char prefix[64];
        sprintf(prefix, "Update nettime (rc=%d; old_nt=%02d:%02d:%02d)", rc, oldhh, oldmm, oldss);
        debug_vars(prefix);
      }
      note_sync_result(rc, WiFi.isConnected() ? SYNC_FAIL_TIME : SYNC_FAIL_WIFI);
      save_config();
      if (voice_poweron) {
        if (!rc) voice_say(WiFi.isConnected() ? VOICE_NOTIME : VOICE_NOWIFI);
        else {
          // Say where the hands really stand: on time, about to correct (fast-forward or wait), or stopped
          long d = (_get(VAR_NET_HH) * 3600L + _get(VAR_NET_MM) * 60L + _get(VAR_NET_SS))
                 - (_get(VAR_CLK_HH) * 3600L + _get(VAR_CLK_MM) * 60L + _get(VAR_CLK_SS));
          d = ((d % 43200) + 43200 + 21600) % 43200 - 21600;
          voice_say2(VOICE_CONNECTED, _get(VAR_PAUSE_CLOCK) ? VOICE_HANDS_STOPPED : labs(d) < cparams.tol ? VOICE_HANDS_OK : VOICE_HANDS_FIX);
        }
      }
      voice_poweron = false;
      if (rc) maybe_auto_update();
      break;
    }
    case WAKE_TUNE_ULP_TIMER: {
      if (_get(VAR_SYNC_SKIP) && !_get(VAR_SYNC_FAILS)) {
        _set(VAR_SYNC_SKIP, 0);            // crystal trimmed: every other 12-hour wake skips the sync
        _set(VAR_SLEEP_INTERVAL, sync_interval());
        debug("wakeup_ulp(): sync skipped (crystal trimmed, %+.1f ppm): next in %d s", xtal_trim_ppm_get(), sync_interval());
        break;
      }
      if (offline_no_source()) {                    // no WiFi here: only the date keeping (clock_reanchor before sleep)
        note_sync_result(true);
        _set(VAR_SLEEP_INTERVAL, OFFLINE_WAKE_S);
        _set(VAR_SLEEP_COUNT, 0);
        save_config();
        break;
      }
      last_sync_ok = false;
      tune_ulp_timer();
      if (last_sync_ok) {                  // from NTP, or from GPS without WiFi
        _set(VAR_SLEEP_INTERVAL, sync_interval());
        _set(VAR_SYNC_SKIP, sync_interval() >= 12*60*60 ? 1 : 0);
        note_sync_result(true);
        maybe_auto_update();
      } else if (!cparams.wifi) {                   // GPS failed indoors, no WiFi here: not a fault
        note_sync_result(true);
        _set(VAR_SLEEP_INTERVAL, OFFLINE_WAKE_S);
        _set(VAR_SLEEP_COUNT, 0);
      } else {
        note_sync_result(false, WiFi.isConnected() ? SYNC_FAIL_TIME : SYNC_FAIL_WIFI);
      }
      save_config();
      break;
    }
    case WAKE_CONFIG_BUTTON: {
      if (_get(VAR_RETRO_ACTIVE)) {                  // at SET: the button steps through the SET pages
        open_settings_window = true;
        retro_next_page();
        break;
      }
      debug("wakeup_ulp(): config button, opening the settings page");
      open_settings_window = true;   // clock keeps running
      if (_get(VAR_BATT_CHANGE)) {
        // Battery change called off (or done without removing power): start the hands again.
        // Network time didn't advance while paused, so sync first, then catch up.
        _set(VAR_BATT_CHANGE, 0);
        _set(VAR_UPDATE_PENDING, 2);
        _set(VAR_PAUSE_CLOCK, 0);
        save_config();
        debug("wakeup_ulp(): battery change cancelled, hands restarting");
        voice_say(VOICE_BATT_RESUME);
      } else if (_get(VAR_PARK) == 0) {  // not on a parked (flat) battery: the amp's current could brown it out
        voice_button = true;           // spoken once the page is up (or when WiFi fails)
      }
      break;
    }
    case WAKE_SET_SWITCH: {
      debug("wakeup_ulp(): SET switch moved");
      open_settings_window = true;   // retro_poll() in the awake loop does the rest
      break;
    }
    case WAKE_BATTERY_CHANGE: {
      // Config button held ~3 s: stop the hands, save where they are, and say it's safe to remove the battery.
      // With a new battery the clock starts from this saved position and catches up by itself.
      _set(VAR_JOG, 0);
      _set(VAR_PAUSE_CLOCK, 2);
      _set(VAR_BATT_CHANGE, 1);
      delay(200);                    // let a tick in progress finish so the saved position is exact
      save_config();
      debug("wakeup_ulp(): ready for battery change, hands saved at %02d:%02d:%02d",
        _get(VAR_CLK_HH), _get(VAR_CLK_MM), _get(VAR_CLK_SS));
      _set(VAR_LED_CPU, 1);          // three long flashes: safe to remove the battery
      for (int i = 0; i < 3; i++) { led_set(true); delay(700); led_set(false); delay(400); }
      _set(VAR_LED_CPU, led_cpu_mode ? 1 : 0);
      voice_say(VOICE_BATT_CHANGE);
      open_settings_window = false;
      break;
    }
    case WAKE_RESET_BUTTON: {
      save_config();
      if (_get(VAR_PAUSE_CLOCK) == 1) {
        // For the next second, check if reset button is held down. If so, perform reset.
        bool long_press = true;
        for (int i=0; i<1000/5; i++) {
          if (digitalRead(bd.resetbtn) == HIGH) {
            long_press = false;
            break;
          }
          delay(5);
        }
        if (long_press) {
          delay(500);
          rtc_reset();
        } else {
          led_attended = true;
          if (init_wifi()) {
            status("Clocked paused C[%02d:%02d:%02d], N[%02d:%02d:%02d]", 
             _get(VAR_CLK_HH), _get(VAR_CLK_MM), _get(VAR_CLK_SS), _get(VAR_NET_HH), _get(VAR_NET_MM), _get(VAR_NET_SS));
          }
          _set(VAR_PAUSE_CLOCK, 2);
          open_settings_window = true;
        }
      }
      break;
    }
  }
}

// Is the hour (0-23) inside the quiet period? quiet_from == quiet_to means never quiet.
// Chime wakes on, unless the next chime falls in quiet hours: then off, and sun_schedule() wakes the CPU
// when they end (EV_QUIET_END), which turns them back on. Saves the night's quarter wakes that play nothing.
// Offline, the system clock is set only by hand and drifts in deep sleep; sun_now_noon() puts up with under 6 h of
// it. Before each sleep (at least every 12 h), set it from the ULP's time: its date and half of the day, the ULP's
// hour, minute and second.
static void clock_reanchor() {
  if (cparams.wifi || time(NULL) < 1600000000L || _get(VAR_PAUSE_CLOCK) || _get(VAR_RETRO_ACTIVE)) return;
  int now_min;
  time_t noon = sun_now_noon(now_min);
  struct tm l;
  localtime_r(&noon, &l);
  l.tm_hour = now_min / 60; l.tm_min = now_min % 60; l.tm_sec = _get(VAR_NET_SS); l.tm_isdst = -1;
  struct timeval tv = { mktime(&l), 0 };
  settimeofday(&tv, NULL);
}

static void chime_arm() {
  if (!config_loaded) return;                        // a wake that didn't read the settings: leave it as it is
  int when = chime_when();
  if (when && time(NULL) >= 1600000000L) {
    int now_min;
    sun_now_noon(now_min);
    int step = when == CHIME_EVERY_HOUR ? 60 : when == CHIME_EVERY_HALF ? 30 : 15;
    int next = (now_min / step + 1) * step;          // the next chime's minute (net time)
    if (in_quiet_hours(next / 60 % 24)) {
      debug("chime_arm(): quiet hours from %02d:%02d: chime wakes off", next / 60 % 24, next % 60);
      when = 0;
    }
  }
  _set(VAR_CHIME_EN, when);
}

static bool in_quiet_hours(int hour) {
  int f = cparams.quiet_from, t = cparams.quiet_to;
  if (f == t || hour < 0) return false;
  return f < t ? (hour >= f && hour < t) : (hour >= f || hour < t);
}

bool retro_chimes_off();

// Chime wake (a quarter, or a sun-time announcement at EVT_HH:EVT_MM), or a test from the page
// (forced: 1..4 = a quarter, 10 + EV_* = an announcement)
void handle_chime(bool force_quarter, int forced) {
  if (cparams.chime_out == CHIME_OUT_OFF) return;
  if (!force_quarter && retro_chimes_off()) { debug("handle_chime(): switch at OFF"); sun_schedule(); return; }   // a test from the page always plays
  int quarter = 0, event = EV_NONE;
  time_t now = time(NULL);
  struct tm lt;
  localtime_r(&now, &lt);
  int hour24 = lt.tm_year >= 120 ? lt.tm_hour : -1;   // only trust the system clock once it has been synced
  int hh = _get(VAR_NET_HH);
  if (force_quarter) {
    if (forced >= 10) event = forced - 10; else quarter = forced;
  } else {
    int mm = _get(VAR_NET_MM);
    quarter = mm == 15 ? 1 : mm == 30 ? 2 : mm == 45 ? 3 : mm == 0 ? 4 : 0;
    if (cparams.chime_mode == CHIME_NEVER) quarter = 0;
    if (quarter != 4 && cparams.chime_mode == CHIME_EVERY_HOUR) quarter = 0;
    if ((quarter == 1 || quarter == 3) && cparams.chime_mode == CHIME_EVERY_HALF) quarter = 0;
    if (cparams.chime_style == CHIME_STYLE_SPOKEN && cparams.spoken_q == SPOKEN_Q_SILENT && quarter < 4) quarter = 0;
    event = sun_event_now();
    if (hour24 >= 0) hour24 = sun_net_hour24();      // net time decides the hour (the system clock drifts in sleep)
    if (in_quiet_hours(hour24)) {
      quarter = 0;
      bool amrit = cparams.lang == LANG_GU && cparams.amrit && event == EV_NIGHT1 + 3;
      if (!amrit) event = EV_NONE;                    // amrit vela is announced even in quiet hours
      debug("handle_chime(): quiet hours%s", amrit ? ", amrit vela" : "");
    }
    sun_schedule();
    if (!quarter && !event) return;
  }
  if (cparams.chime_vol == 0) return;               // sound off
  ChimeReq r;
  r.style = cparams.chime_style;
  r.tune = cparams.chime_tune;
  r.quarter = quarter;
  r.hour = hh % 12 == 0 ? 12 : hh % 12;
  r.hour24 = hour24;                                  // -1 before the first sync: said without the part of the day
  r.count = cparams.chime_strike;
  r.music = cparams.spoken_music;
  r.quarters = cparams.spoken_q;
  r.volume_pct = cparams.chime_vol;
  r.qmarks = cparams.qmarks;
  r.lang = cparams.lang;
  r.punjabi = cparams.lang != LANG_EN && vp_ready();
  r.event = event;
  r.event_voice = cparams.lang != LANG_EN && vp_ready();
  r.event_strokes = cparams.pehars && event >= EV_DAY1 && event < EV_SOHILA;
  if (cparams.lang == LANG_EN && event != EV_DAY1 && event != EV_NIGHT1) r.event = EV_NONE;
  if (cparams.lang != LANG_EN && !r.event_strokes && !r.event_voice) r.event = EV_NONE;   // nitnem with no pack: nothing to say
  chime_play(cparams.chime_out, r);
}

#include "ota.h"

// Once a day, after a successful sync: look for a newer GitHub release and install it.
// Release builds only (debug builds have no published asset).
void maybe_auto_update() {
  if (!cparams.auto_update || !valid_repo(param_repo)) return;
  if (strcmp(FIRMWARE_VARIANT, "std") != 0 && strcmp(FIRMWARE_VARIANT, "nodiv") != 0 && strcmp(FIRMWARE_VARIANT, "xtal") != 0 &&
      strcmp(FIRMWARE_VARIANT, "tbeam") != 0) return;
  if (_get(VAR_PARK) || !WiFi.isConnected()) return;
  time_t now = time(NULL);
  if (now < 1600000000L) return;                                  // clock not set yet
  if (upd_checked && now >= upd_checked && now - upd_checked < 24L * 3600) return;
  upd_checked = now;
  save_config();
  debug("maybe_auto_update(): checking %s", param_repo);
  if (ota_check(param_repo)) ota_install();                       // restarts on success
  debug("maybe_auto_update(): %s", ota_state);
}

#include "settings.h"
#include "retro.h"

#ifndef SETTINGS_WINDOW_MS
#define SETTINGS_WINDOW_MS (5*60*1000UL)   // settings page stays available this long after power-on / button pause
#endif

// No WiFi here: the clock's own hotspot (open, named like the setup one) with the settings page, so a phone can
// set the time and settings with no router or internet. Every address leads to the page (captive portal).
static DNSServer* hotspot_dns = nullptr;
static bool hotspot_on = false;
static void hotspot_start() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(getClockName());
  delay(100);
  if (!hotspot_dns) hotspot_dns = new DNSServer();
  hotspot_dns->start(53, "*", WiFi.softAPIP());
  hotspot_on = true;
  debug("hotspot_start(): '%s' on %s", getClockName(), WiFi.softAPIP().toString().c_str());
}
static void hotspot_stop() {
  if (!hotspot_on) return;
  hotspot_dns->stop();
  WiFi.softAPdisconnect(true);
  hotspot_on = false;
}

static bool ulp_wake_pending() { return READ_PERI_REG(RTC_CNTL_INT_RAW_REG) & RTC_CNTL_ULP_CP_INT_RAW; }

// Handle a ULP wake request raised while the main CPU is awake (instead of a deep-sleep wake)
static void service_ulp_wake() {
  WRITE_PERI_REG(RTC_CNTL_INT_CLR_REG, RTC_CNTL_SAR_INT_CLR);
  wake_cause = ESP_SLEEP_WAKEUP_ULP;
  debug("awake_window(): ULP wake request, wreason=%d", _get(VAR_WAKE_REASON));
  wakeup_ulp();
  debug_vars("awake_window(): after wakeup_ulp()");
}

// Stay awake with WiFi and the settings page for duration_ms (0 = forever), servicing ULP wake
// requests in place. Any change made on the page, or a button pause, restarts the window.
void awake_window(uint32_t duration_ms) {
  debug("awake_window(): staying awake %s", duration_ms ? "for the settings window" : "forever");
  WRITE_PERI_REG(RTC_CNTL_INT_CLR_REG, RTC_CNTL_SAR_INT_CLR);
  awake_until_ms = duration_ms ? millis() + duration_ms : 0;
  led_attended = true;
  bool settings_started = false, wifi_back_on = false;
  uint32_t window_start = millis(), last_report = millis(), last_wifi_try = 0;
  while (duration_ms == 0 || (int32_t)(awake_until_ms - millis()) > 0) {
    if (ulp_wake_pending()) {
      open_settings_window = false;
      service_ulp_wake();
      if (open_settings_window && duration_ms) awake_until_ms = millis() + duration_ms;
      settings_started = false; // WiFiManager may have reused the web server; re-register handlers
    }
    // In SET (switch or session) the buttons come first: a WiFi try blocks the loop for 10 s or more
    bool in_set = retro_set_switch() || _get(VAR_RETRO_ACTIVE);
    // No WiFi here: the clock's own hotspot instead, at power-on and when the config button is pressed
    if (!cparams.wifi && !in_set && !hotspot_on && (voice_button || wake_cause == ESP_SLEEP_WAKEUP_UNDEFINED)) {
      hotspot_start();
      settings_started = false;
      if (voice_button) { voice_button = false; voice_say(VOICE_SETUP); }
    }
    if (hotspot_on) hotspot_dns->processNextRequest();
    // WiFi switched back on from the hotspot page: close the hotspot and join the router now, not at the next
    // wake (offline that can be 12 hours away)
    if (hotspot_on && cparams.wifi) {
      debug("awake_window(): WiFi switched on, closing the hotspot to join the router");
      delay(1000);                                   // let the page's reply reach the phone first
      hotspot_stop();
      settings_started = false;
      wifi_back_on = true;
    }
    if (wifi_back_on && WiFi.isConnected()) {
      wifi_back_on = false;
      if (do_sync()) {
        note_sync_result(true);
        if (time_waiting) { time_waiting = false; _set(VAR_PAUSE_CLOCK, 0); }   // hands waiting for the time
        save_config();
      }
      _set(VAR_SLEEP_INTERVAL, TUNE_INTERVALS[_get(VAR_TUNE_LEVEL)]);          // back to the online schedule
      _set(VAR_SLEEP_COUNT, 0);
    }
    if (cparams.wifi && !in_set && !hotspot_on && !WiFi.isConnected() && FILESYS.exists(CONFIG_FILE) && (last_wifi_try == 0 || millis() - last_wifi_try > 60000)) {
      // After power-on the user is probably nearby: if the saved WiFi fails, keep the setup portal up for 3 minutes
      init_wifi(last_wifi_try == 0 && wake_cause == ESP_SLEEP_WAKEUP_UNDEFINED ? 180 : 10);
      last_wifi_try = millis() | 1;
      if (voice_button && !WiFi.isConnected()) { voice_button = false; voice_say(VOICE_NOWIFI_BTN); }
      settings_started = false;
    }
    // Settings page needs the network stack up, so start it once WiFi is connected
    if (!settings_started && (WiFi.isConnected() || hotspot_on)) {
      settings_begin();
      settings_started = true;
      if (voice_button) { voice_button = false; voice_say(VOICE_SETTINGS); }
    }
    bool activity = settings_poll();
    activity |= retro_poll();
    if (bd.gps && gps_test_pending) {                // /debug/gps (runs here: GPS power goes through the main task's I2C)
      int mode = gps_test_pending;
      gps_test_pending = 0;
      gps_get_time(mode == 1, gps_test_timeout);
    }
    if (activity && duration_ms) awake_until_ms = millis() + duration_ms;
    if (duration_ms && led_cpu_mode == 0) led_cpu(3);   // double blink: settings page open (WiFi code may have taken the LED)
    if (millis() - last_report >= 10000) {
      last_report = millis();
      if (bd.pmu) pmu_update_vdd();   // staying awake (settings window): keep the battery reading live
      power_sample();
      debug_vars("awake_window()");
    }
    delay(10);
  }
  // Don't lose a one-shot wake request raised just before going to sleep
  if (ulp_wake_pending()) service_ulp_wake();
  awake_until_ms = 0;
  // Awake, the ULP's internal-RC timing runs about 0.8 % slow (measured on a T-Beam): a 5-minute settings
  // window loses about 2 s, which the tuning (made over mostly-asleep hours) can't allow for. WiFi is still
  // up, so sync once more and the hands go back to sleep on time.
  if (millis() - window_start > 60000 && WiFi.isConnected() && !_get(VAR_XLOCK) && !_get(VAR_PAUSE_CLOCK) && !_get(VAR_JOG)) {
    bool ok = get_nettime();
    debug("awake_window(): sync before sleep %s", ok ? "done" : "failed");
  }
  if (led_cpu_mode == 3) led_cpu(0);
  server.end();
  hotspot_stop();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  debug("awake_window(): done, going to deep sleep");
}

void setup() {
  // Initialization
  setCpuFrequencyMhz(80); // Reduce CPU frequency to save power
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0); // Disable brownout for more stable battery operation
  init_debug();
  if (!FILESYS.begin(true)) fatal_error();

  // This function is called either due to initial powerup or ULP wakeup
  wake_cause = esp_sleep_get_wakeup_cause();
  WRITE_PERI_REG(RTC_CNTL_INT_CLR_REG, RTC_CNTL_SAR_INT_CLR);   // this wake's request: later ones are served before sleeping
  led_attended = wake_cause == ESP_SLEEP_WAKEUP_UNDEFINED;
  debug("setup(): reset_reason=%d, wake_cause=%d", esp_reset_reason(), wake_cause);
  board_detect();
#ifdef DEBUG
  if (wake_cause == ESP_SLEEP_WAKEUP_UNDEFINED) {   // ULP self-check: branches in range, program fits
    size_t size = bd.ulp_words;
    int rc = patched_ulp_process_macros_and_load(ULP_PROG_START, bd.ulp, &size);
    debug("setup(): ULP program check: %s (%u words at %d, %d free)", rc == 0 ? "ok" : "FAILED", (unsigned)size,
      ULP_PROG_START, 2048 - ULP_PROG_START - (int)size);
    if (rc) debug("setup(): ULP load error %d (0x%x)", rc, rc);
    // RTC_DATA_ATTR variables share RTC slow memory with the ULP: after its variables and stack, before its program
    extern int _rtc_data_start, _rtc_bss_end;
    int rtc_from = ((uintptr_t)&_rtc_data_start - (uintptr_t)RTC_SLOW_MEM) / 4, rtc_to = ((uintptr_t)&_rtc_bss_end - (uintptr_t)RTC_SLOW_MEM) / 4;
    debug("setup(): RTC data words %d-%d (ULP variables end at %d, program at %d): %s", rtc_from, rtc_to, VAR_STACK_REGION + 32, ULP_PROG_START,
      rtc_from >= VAR_STACK_REGION + 32 && rtc_to <= ULP_PROG_START ? "ok" : "OVERLAP");
  }
#endif
  if (bd.pmu) {
    // Power-on: radio supply on before anything drives its pins, then the radio to sleep and the GPS off.
    // Every other boot: the radio's control lines back to their idle levels.
    if (wake_cause == ESP_SLEEP_WAKEUP_UNDEFINED) tbeam_power_on(); else tbeam_boot();
  }
  power_wake = wake_cause == ESP_SLEEP_WAKEUP_UNDEFINED ? -1 : _get(VAR_WAKE_REASON);
  power_sample();                          // battery at rest, before WiFi
  #ifdef STRESS_TEST
    switch(wake_cause) {
      case ESP_SLEEP_WAKEUP_UNDEFINED: {
        init_vars(); 
        init_gpio();
        _set(VAR_CLK_SS, 4);
        _set(VAR_SLEEP_COUNT, 12*60*60);
        _set(VAR_TICK_ACTION, TICK_NORMAL);
        _set(VAR_TICK_DELAY, 5);
        while(digitalRead(bd.resetbtn) == HIGH);
        break;
      }
      case ESP_SLEEP_WAKEUP_ULP: {
        delay(5000);
        int randnum = random(1,6)*5;
        int count = _get(VAR_SLEEP_COUNT);
        while(count == 0) delay(60000);
        if (randnum >= count) randnum = count;
        _set(VAR_SLEEP_COUNT, count - randnum);
        _set(VAR_TICK_ACTION, TICK_REV);
        _set(VAR_TICK_DELAY, randnum); 
        _set(VAR_PAUSE_CLOCK, 0);
        break;
      }
      default:
        break;
    }
  #else // !STRESS_TEST
    switch(wake_cause) {
      case ESP_SLEEP_WAKEUP_UNDEFINED:
        startup();
        debug_vars("startup()");
        break;
      case ESP_SLEEP_WAKEUP_ULP:
        wakeup_ulp();
        break;
    }
  #endif // STRESS_TEST

  // RTC FAST MEM must stay powered during deep sleep: it holds the wake stub (esp_wake_deep_sleep)

  // Sleep now and let ULP take over
  if (wake_cause == ESP_SLEEP_WAKEUP_UNDEFINED) {
    load_and_run_ulp();
    if (cparams.sweep && !skip_startup_sweep) _set(VAR_JOG, 5);   // self-test: step the second hand 5 times (clock position follows)
  }
#ifdef ESPCLOCK_NO_SLEEP
  awake_window(0);                         // debug: stay awake forever
#else
  if (wake_cause == ESP_SLEEP_WAKEUP_UNDEFINED || open_settings_window) awake_window(SETTINGS_WINDOW_MS);
  while (awake_jumper()) awake_window(SETTINGS_WINDOW_MS);   // bench: jumper fitted, never sleep (pull it out to sleep again)
#endif
  for (int i = 0; i < 3 && ulp_wake_pending(); i++) {     // asked for while busy (a chime during a sync, a sync during a chime)
    service_ulp_wake();
    if (open_settings_window) awake_window(SETTINGS_WINDOW_MS);
  }
  chime_amp(false);                        // never sleep with the amp on (e.g. left in SET); held off
  clock_reanchor();                        // offline: the system clock follows the hands' time (date, half of the day)
  chime_arm();                             // quarter wakes off in quiet hours
  sun_schedule();                          // the next pehar or sunrise for the ULP (time and settings may have changed)
  if (!_get(VAR_LED_CPU)) { led_set(false); rtc_gpio_hold_en(bd.led); }   // the ULP re-latches it as it flashes
  power_log_write();
  if (bd.pmu) tbeam_sleep();
  esp_sleep_enable_ulp_wakeup();
  esp_deep_sleep_start();
}

void loop() {
  // Unused
}
