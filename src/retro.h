/*
 * retro.h
 *
 * Seiko-style controls (build flag RETRO_CONTROLS): a three-position OFF / ON / SET slide switch and
 * four digit buttons, H10 H1 M10 M1, for setting the clock without a phone. Pins are in ulpdefs.h.
 *
 *   SET     Flip to SET as the second hand reaches 12: the hands stop at once. Turn the knob to put the
 *           hour and minute hands anywhere, then enter the time they show as four digits, 24-hour,
 *           starting from 00:00: H10 steps the hours tens (0-2), H1 the hours units (0-9), M10 the
 *           minutes tens (0-5), M1 the minutes units (0-9). Every press beeps; a low beep when a digit
 *           wraps back to 0. Holding a button repeats. H10 and M10 together step the second hand one
 *           tick, in case it stopped just off 12.
 *   ON/OFF  Leaving SET records the hands at the entered HH:MM:00 and starts them. With WiFi the clock
 *           then catches up to the real time; without WiFi the entered time becomes the real time.
 *           OFF also silences the chimes.
 *
 * The ULP wakes the CPU when the switch moves (WAKE_SET_SWITCH); the state lives in RTC memory so it
 * survives deep sleep. Beeps use the chime output when one is configured, otherwise the LED blinks.
 *
 * Included from espclock4.cpp after settings.h.
 */

#pragma once

enum { RB_HP = 1, RB_HM = 2, RB_MP = 4, RB_MM = 8 };   // H10, H1, M10, M1

static bool retro_audio = false;              // beep session open
// retro_session (CPU-side SET handling running, re-armed after deep sleep) is defined in voice.h
static bool retro_bad = false;                // last entry wasn't a time: wait for SET again before retrying
RTC_DATA_ATTR static bool retro_keyed = false;  // a digit was pressed in this SET session (kept through deep sleep)
static int retro_dbg_set = -1;                // /debug/retro: -1 = real switch, 0/1 = simulated position
static volatile int retro_dbg_press = 0;      // /debug/retro: one simulated press (RB_* mask)
static bool retro_dbg_pending() { return retro_dbg_press != 0; }   // stops speech like a real press

// OFF and the four digit buttons on one ADC pin (T-Beam). 470k pull-up from 3V3 to the ADC pin, 10 nF from
// the ADC pin to GND, and each contact from the ADC pin to GND through:
//   OFF 0 (direct)   H1 47k   H10 220k   M10 680k   M1 1.5M
// giving about 0, 0.30, 1.05, 1.95 and 2.51 V; H10+M10 together 0.86 V. Other pairs read as one button.
// The OFF position draws 7 uA through the pull-up; nothing else draws current until pressed.
static bool retro_ladder_on = false;
static void retro_ladder_enable(bool on) {
  if (!on || retro_ladder_on) return;
  retro_ladder_on = true;
  adc1_config_width(ADC_WIDTH_BIT_12);
  adc1_config_channel_atten(bd.retro_ladder_ch, ADC_ATTEN_DB_11);
}
static int retro_ladder_mv() {
  int sum = 0;
  adc1_get_raw(bd.retro_ladder_ch);
  for (int i = 0; i < 8; i++) sum += adc1_get_raw(bd.retro_ladder_ch);
  return adc_to_voltage(sum / 8);
}
static int retro_ladder_decode(int mv) {
  if (mv > 2850) return 0;                              // nothing pressed
  if (mv > 2250) return RB_MM;
  if (mv > 1520) return RB_MP;
  if (mv > 965)  return RB_HP;
  if (mv > 590)  return RB_HP | RB_MP;
  if (mv > 150)  return RB_HM;
  return -1;                                            // OFF position
}

static void retro_init_pins() {
  if (bd.retro_ladder_gpio >= 0) { retro_ladder_enable(true); return; }
  for (int p : { bd.retro_off, bd.retro_hp, bd.retro_hm, bd.retro_mp, bd.retro_mm }) pinMode(p, INPUT_PULLUP);
}

static bool retro_set_switch() {
  if (retro_dbg_set >= 0) return retro_dbg_set == 1;
  if (!cparams.retro) return false;                     // not fitted: the pin may float
  return rtc_gpio_get_level(bd.retro_set) == 0;
}

// OFF position of the slide switch: chimes silent
bool retro_chimes_off() {
  if (!cparams.retro) return false;
  if (bd.retro_ladder_gpio >= 0) {
    retro_ladder_enable(true);
    return retro_ladder_decode(retro_ladder_mv()) < 0;
  }
  pinMode(bd.retro_off, INPUT_PULLUP);
  delayMicroseconds(50);
  return digitalRead(bd.retro_off) == LOW;
}

static int retro_buttons() {
  if (!cparams.retro) return 0;
  if (bd.retro_ladder_gpio >= 0) {
    retro_ladder_enable(true);
    return max(0, retro_ladder_decode(retro_ladder_mv()));
  }
  int m = 0;
  if (digitalRead(bd.retro_hp) == LOW) m |= RB_HP;
  if (digitalRead(bd.retro_hm) == LOW) m |= RB_HM;
  if (digitalRead(bd.retro_mp) == LOW) m |= RB_MP;
  if (digitalRead(bd.retro_mm) == LOW) m |= RB_MM;
  return m;
}

// Beep, or blink the LED when there is no speaker
static void retro_beep(float freq, int ms) {
  if (retro_audio) chime_beep(freq, ms, max(cparams.chime_vol, 30) / 100.0f);
  else { led_set(false); delay(ms); led_set(true); }
}

static void retro_session_start() {
  retro_init_pins();
  led_cpu(2);                                           // LED steady while in SET
  retro_audio = chime_beep_begin(cparams.chime_out);
  retro_session = true;
}

static void retro_enter() {
  debug("retro: SET");
  _set(VAR_RETRO_ACTIVE, 1);
  _set(VAR_RETRO_H, 0);
  _set(VAR_RETRO_M, 0);
  retro_keyed = false;
  _set(VAR_JOG, 0);
  _set(VAR_PAUSE_CLOCK, 2);                             // stop where they are: the user flipped at :00
  retro_session_start();
  retro_beep(880, 350);
  voice_say(VOICE_SET);
  set_msg("SET: enter the time the hands show");
}

static void retro_exit() {
  debug("retro: leaving SET at %02d:%02d", _get(VAR_RETRO_H), _get(VAR_RETRO_M));
  if (!retro_session) retro_session_start();
  for (int i = 0; i < 200 && _get(VAR_JOG) > 0; i++) delay(100);   // second hand still running to 12
  int h = _get(VAR_RETRO_H), m = _get(VAR_RETRO_M);
  if (!retro_keyed) {
    // Flipped to SET and back without entering a time (by accident, or changed their mind). Taking that as
    // 00:00 would send the hands hours wrong: the clock still knows where they are, so just carry on.
    debug("retro: no time entered, cancelled");
    _set(VAR_RETRO_ACTIVE, 0);
    _set(VAR_PAUSE_CLOCK, 0);
    retro_beep(660, 80);
    voice_say(VOICE_SET_CANCEL);
    if (retro_audio) chime_beep_end();
    retro_audio = false;
    retro_session = false;
    led_cpu(0);
    set_msg("SET cancelled: no time entered, hands unchanged");
    return;
  }
  if (h > 23) {                                          // e.g. 27: not a time, stay in SET to correct it
    for (int i = 0; i < 3; i++) { retro_beep(330, 120); delay(100); }
    voice_say(VOICE_SET_BAD);
    char msg[48];
    snprintf(msg, sizeof(msg), "%02d:%02d is not a time: fix it, then flip again", h, m);
    set_msg(msg);
    retro_bad = true;                                    // hands stay stopped; flip to SET, fix, flip back
    return;
  }
  set_clock_face(h % 12, m, 0);
  if (!do_sync()) {
    // No time from the network: the entered time is the real time
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_year < 120) { t.tm_year = 126; t.tm_mon = 0; t.tm_mday = 1; }
    t.tm_hour = h; t.tm_min = m; t.tm_sec = 0; t.tm_isdst = -1;
    struct timeval tv = { mktime(&t), 0 };
    settimeofday(&tv, NULL);
    _set(VAR_NET_HH, h % 12); _set(VAR_NET_MM, m); _set(VAR_NET_SS, 0);
    note_time_source(TIME_SRC_HAND);
    debug("retro: no network time, using %02d:%02d", h, m);
  }
  _set(VAR_RETRO_ACTIVE, 0);
  _set(VAR_PAUSE_CLOCK, 0);
  save_config();
  retro_beep(1320, 80); delay(80); retro_beep(1320, 80);
  voice_say(VOICE_SET_DONE);
  if (retro_audio) chime_beep_end();
  retro_audio = false;
  retro_session = false;
  led_cpu(0);
  char msg[48];
  snprintf(msg, sizeof(msg), "Hands set to %02d:%02d", h, m);
  set_msg(msg);
}

static void retro_press(int mask) {
  if ((mask & (RB_HP | RB_MP)) == (RB_HP | RB_MP)) {    // H10 and M10 together: step the second hand
    if (_get(VAR_JOG) == 0) _set(VAR_JOG, 1);
    retro_beep(660, 30);
    return;
  }
  int h = _get(VAR_RETRO_H), m = _get(VAR_RETRO_M);
  int ht = h / 10, hu = h % 10, mt = m / 10, mu = m % 10, digit;
  if (mask & RB_HP)      { ht = (ht + 1) % 3;  digit = ht; }   // H10: 0-2
  else if (mask & RB_HM) { hu = (hu + 1) % 10; digit = hu; }   // H1:  0-9
  else if (mask & RB_MP) { mt = (mt + 1) % 6;  digit = mt; }   // M10: 0-5
  else if (mask & RB_MM) { mu = (mu + 1) % 10; digit = mu; }   // M1:  0-9
  else return;
  retro_keyed = true;
  _set(VAR_RETRO_H, ht * 10 + hu); _set(VAR_RETRO_M, mt * 10 + mu);
  if (digit == 0) retro_beep(440, 150);
  else retro_beep((mask & (RB_HP | RB_HM)) ? 1320 : 1050, 35);
}

// Called from the awake loop. Returns true on user activity (keeps the clock awake).
bool retro_poll() {
  static int last = 0, stable = 0;
  static uint32_t t_change = 0, t_repeat = 0;
  bool on = retro_set_switch();
  bool active = _get(VAR_RETRO_ACTIVE);
  if (on && !active) { retro_enter(); return true; }
  if (!on && active) { if (!retro_bad) { retro_exit(); return true; } return false; }
  if (!active) return false;
  retro_bad = false;                                     // back in SET: entry can be fixed
  if (!retro_session) retro_session_start();            // woke from deep sleep while in SET
  bool activity = false;
  if (retro_dbg_press) { int p = retro_dbg_press; retro_dbg_press = 0; retro_press(p); activity = true; }
  int m = retro_buttons();
  uint32_t now = millis();
  if (m != last) { last = m; t_change = now; }
  if (now - t_change >= 30 && stable != m) {             // debounced change
    stable = m;
    if (stable) { retro_press(stable); t_repeat = now + 600; activity = true; }
  } else if (stable && (int32_t)(now - t_repeat) >= 0) {   // held: repeat
    retro_press(stable);
    t_repeat = now + 300;
    activity = true;
  }
  return activity;
}

// /debug/retro (bench testing without the switch and buttons)
static void retro_debug(int set, const String& btn) {
  if (set != -2) retro_dbg_set = set;
  int p = btn == "h10" ? RB_HP : btn == "h1" ? RB_HM : btn == "m10" ? RB_MP : btn == "m1" ? RB_MM : btn == "ss" ? (RB_HP | RB_MP) : 0;
  if (p) retro_dbg_press = p;
}

