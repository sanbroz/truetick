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
 * While at SET, the CONFIG button steps through more pages, each announced, with the value read back
 * once the buttons have been still for a second:
 *   Time         as above
 *   Date         day and month as digits: H10 0-3, H1 0-9, M10 0-1, M1 0-9 (the year follows by itself)
 *   Volume       H10 or H1 softer, M10 or M1 louder: 0-10, 0 = sound off
 *   Quiet hours  H10 / H1: start hour down / up; M10 / M1: end hour down / up (equal = never quiet)
 *   Chimes       H10 / H1 or M10 / M1: previous / next of every quarter, half hour, hour, announcements only
 * Settings take effect at once and are saved; leaving SET without entering a time keeps the hands going.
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
enum { RP_TIME, RP_DATE, RP_VOL, RP_QUIET, RP_CHIME, RP_COUNT };   // SET pages (CONFIG steps through them)
RTC_DATA_ATTR static int8_t retro_page = RP_TIME;
RTC_DATA_ATTR static int8_t retro_day = 1, retro_mon = 1;   // date page (as entered)
RTC_DATA_ATTR static bool retro_date_keyed = false;   // the date page was changed
RTC_DATA_ATTR static bool retro_changed = false;      // volume, quiet hours or chimes changed
RTC_DATA_ATTR static bool retro_was_paused = false;   // hands were stopped before SET (e.g. waiting for the time)
static uint32_t retro_readback_at = 0;                // read the value back at this millis() (0 = nothing to say)
static int retro_dbg_set = -1;                // /debug/retro: -1 = real switch, 0/1 = simulated position
static volatile int retro_dbg_press = 0;      // /debug/retro: one simulated press (RB_* mask)
static volatile bool retro_dbg_page = false;  // /debug/retro: a simulated CONFIG press (next page)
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

// ---- Speaking values (built-in English clips) ----
static bool retro_say_stop() {                          // a press while speaking: stop, the press comes first
  return retro_buttons() || retro_dbg_pending() || (bd.cfgbtn >= 0 && digitalRead(bd.cfgbtn) == LOW);
}
static bool retro_say(int id) {
  if (retro_say_stop()) return false;
  voice_say(id);
  return true;
}
static bool retro_say_num(int n) {                      // 0-59
  if (n <= 0) return retro_say(VOICE_ZERO);
  if (n < 20) return retro_say(VOICE_NUM_1 + n - 1);
  if (!retro_say(VOICE_TENS_2 + n / 10 - 2)) return false;
  return n % 10 == 0 || retro_say(VOICE_NUM_1 + n % 10 - 1);
}
static void retro_say_hhmm(int h, int m) {              // "eighteen oh five", "seven hundred"
  if (!retro_say_num(h)) return;
  if (m == 0) { retro_say(VOICE_HUNDRED); return; }
  if (m < 10 && !retro_say(VOICE_OH)) return;
  retro_say_num(m);
}

static bool retro_date_ok(int d, int mo) {
  static const int8_t DAYS[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  return mo >= 1 && mo <= 12 && d >= 1 && d <= DAYS[mo - 1];
}

// Put the entered day and month into t. The year: the one nearest to t's own date (so 31 Dec entered on 1 Jan
// goes back a year), never before the firmware was built.
static void retro_fill_date(struct tm& t) {
  time_t b = build_epoch() - 86400;
  struct tm bt;
  localtime_r(&b, &bt);
  if (t.tm_year < bt.tm_year) t = bt;                   // year unknown
  time_t ref = mktime(&t);
  t.tm_mday = retro_day; t.tm_mon = retro_mon - 1; t.tm_isdst = -1;
  time_t c = mktime(&t);
  if (c - ref > 183L * 86400) { t.tm_year--; t.tm_mday = retro_day; t.tm_mon = retro_mon - 1; t.tm_isdst = -1; c = mktime(&t); }
  else if (ref - c > 183L * 86400) { t.tm_year++; t.tm_mday = retro_day; t.tm_mon = retro_mon - 1; t.tm_isdst = -1; c = mktime(&t); }
  if (c < b) { t.tm_year++; t.tm_mday = retro_day; t.tm_mon = retro_mon - 1; t.tm_isdst = -1; mktime(&t); }
}

static const int RETRO_CHIMES[4] = { CHIME_EVERY_QUARTER, CHIME_EVERY_HALF, CHIME_EVERY_HOUR, CHIME_NEVER };

// Say the current page's value
static void retro_readback() {
  switch (retro_page) {
    case RP_TIME:
      if (retro_keyed) retro_say_hhmm(_get(VAR_RETRO_H), _get(VAR_RETRO_M));
      break;
    case RP_DATE:
      if (!retro_say_num(retro_day)) break;
      if (retro_mon >= 1 && retro_mon <= 12) retro_say(VOICE_MON_1 + retro_mon - 1);
      else retro_say_num(retro_mon);
      break;
    case RP_VOL: {
      int v = (cparams.chime_vol + 5) / 10;
      if (v == 0) retro_say(VOICE_SOUND_OFF);
      else if (retro_say(VOICE_PAGE_VOL)) retro_say_num(v);
      break;
    }
    case RP_QUIET:
      if (cparams.quiet_from == cparams.quiet_to) { retro_say(VOICE_NEVER_QUIET); break; }
      if (retro_say(VOICE_QUIET_FROM) && retro_say_num(cparams.quiet_from) && retro_say(VOICE_TO)) retro_say_num(cparams.quiet_to);
      break;
    case RP_CHIME: {
      static const int CL[4] = { VOICE_CH_QUARTER, VOICE_CH_HALF, VOICE_CH_HOUR, VOICE_CH_NONE };
      for (int i = 0; i < 4; i++) if (RETRO_CHIMES[i] == cparams.chime_mode) retro_say(CL[i]);
      break;
    }
  }
}

// CONFIG pressed while at SET: next page, announced with its value
void retro_next_page() {
  if (!retro_session) retro_session_start();
  retro_page = (retro_page + 1) % RP_COUNT;
  debug("retro: page %d", retro_page);
  retro_beep(990, 60);
  if (retro_say(VOICE_PAGE_TIME + retro_page)) retro_readback();
  retro_readback_at = 0;
}

static void retro_enter() {
  debug("retro: SET");
  _set(VAR_RETRO_ACTIVE, 1);
  _set(VAR_RETRO_H, 0);
  _set(VAR_RETRO_M, 0);
  retro_keyed = false;
  retro_page = RP_TIME;
  retro_date_keyed = retro_changed = false;
  retro_readback_at = 0;
  {
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    retro_day = now >= 1600000000L ? t.tm_mday : 1;
    retro_mon = now >= 1600000000L ? t.tm_mon + 1 : 1;
  }
  retro_was_paused = _get(VAR_PAUSE_CLOCK) != 0;
  _set(VAR_JOG, 0);
  _set(VAR_PAUSE_CLOCK, 2);                             // stop where they are: the user flipped at :00
  retro_session_start();
  retro_beep(880, 350);
  voice_say(VOICE_SET);
  set_msg("SET: enter the time the hands show");
}

static void retro_exit() {
  debug("retro: leaving SET at %02d:%02d", _get(VAR_RETRO_H), _get(VAR_RETRO_M));
  uint32_t t_flip = millis();                           // the entered time is the real time at this moment (HH:MM:00)
  if (!retro_session) retro_session_start();
  for (int i = 0; i < 200 && _get(VAR_JOG) > 0; i++) delay(100);   // second hand still running to 12
  int h = _get(VAR_RETRO_H), m = _get(VAR_RETRO_M);
  if (retro_date_keyed && !retro_date_ok(retro_day, retro_mon)) {   // e.g. 31/02: stay in SET to correct it
    for (int i = 0; i < 3; i++) { retro_beep(330, 120); delay(100); }
    voice_say(VOICE_DATE_BAD);
    char msg[48];
    snprintf(msg, sizeof(msg), "%02d/%02d is not a date: fix it, then flip again", retro_day, retro_mon);
    set_msg(msg);
    retro_page = RP_DATE;
    retro_bad = true;
    return;
  }
  if (!retro_keyed) {
    // Flipped to SET and back without entering a time (by accident, changed their mind, or only settings
    // changed). Taking that as 00:00 would send the hands hours wrong: the clock still knows where they are,
    // so just carry on (or stay stopped, if they were waiting for the time).
    bool changed = retro_changed || retro_date_keyed;
    debug("retro: no time entered, %s", changed ? "settings saved" : "cancelled");
    if (retro_date_keyed && cparams.wifi) retro_date_keyed = false;    // with WiFi the date comes from the internet
    if (retro_date_keyed) {                              // the new date, the same time of day
      time_t now = time(NULL);
      struct tm t;
      localtime_r(&now, &t);
      retro_fill_date(t);
      struct timeval tv = { mktime(&t), 0 };
      settimeofday(&tv, NULL);
    }
    if (!retro_was_paused && time(NULL) >= 1600000000L) {
      // The ULP doesn't count the time while the hands are stopped: take it back from the system clock
      time_t now = time(NULL);
      struct tm t;
      localtime_r(&now, &t);
      _set(VAR_NET_HH, t.tm_hour % 12); _set(VAR_NET_MM, t.tm_min); _set(VAR_NET_SS, t.tm_sec);
    }
    _set(VAR_RETRO_ACTIVE, 0);
    _set(VAR_PAUSE_CLOCK, retro_was_paused ? 2 : 0);
    if (changed) save_config();
    retro_beep(660, 80);
    voice_say(changed ? VOICE_SET_SAVED : VOICE_SET_CANCEL);
    if (retro_audio) chime_beep_end();
    retro_audio = false;
    retro_session = false;
    led_cpu(0);
    set_msg(changed ? "Settings saved, hands unchanged" : "SET cancelled: no time entered, hands unchanged");
    return;
  }
  if (h > 23) {                                          // e.g. 27: not a time, stay in SET to correct it
    retro_page = RP_TIME;
    for (int i = 0; i < 3; i++) { retro_beep(330, 120); delay(100); }
    voice_say(VOICE_SET_BAD);
    char msg[48];
    snprintf(msg, sizeof(msg), "%02d:%02d is not a time: fix it, then flip again", h, m);
    set_msg(msg);
    retro_bad = true;                                    // hands stay stopped; flip to SET, fix, flip back
    return;
  }
  set_clock_face(h % 12, m, 0);
  if (cparams.wifi && !WiFi.isConnected()) init_wifi();  // WiFi waited while in SET: the real time comes from it
  if (!do_sync()) {
    // No time from the network: the entered time is the real time
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_year < 120) { time_t b = build_epoch(); localtime_r(&b, &t); }   // date unknown: the firmware's
    if (retro_date_keyed) retro_fill_date(t);
    t.tm_hour = h; t.tm_min = m; t.tm_sec = 0; t.tm_isdst = -1;
    time_t set_t = mktime(&t);
    xtal_learn_manual((int64_t)set_t * 1000 + (int32_t)(millis() - t_flip), 14L * 86400);   // to the second at best
    struct timeval tv = { set_t + (time_t)((millis() - t_flip) / 1000), 0 };
    settimeofday(&tv, NULL);
    _set(VAR_NET_HH, h % 12); _set(VAR_NET_MM, m); _set(VAR_NET_SS, 0);
    note_time_source(TIME_SRC_HAND);
    note_sync_result(true);                              // the time is right again: release a :55 hold, LED code
    if (!cparams.wifi) { _set(VAR_SLEEP_INTERVAL, OFFLINE_WAKE_S); _set(VAR_SLEEP_COUNT, 0); }
    debug("retro: no network time, using %02d:%02d", h, m);
  }
  time_waiting = false;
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

// A press on the volume, quiet-hours or chimes page
static void retro_press_setting(int mask) {
  bool down = mask & (RB_HP | RB_MP), left = mask & (RB_HP | RB_HM);
  if (retro_page == RP_VOL) {
    int v = constrain((cparams.chime_vol + 5) / 10 + (left ? -1 : 1), 0, 10);
    cparams.chime_vol = v * 10;
    if (v && retro_audio) chime_beep(1050, 120, v / 10.0f);   // a sample at the new level
    else retro_beep(v ? 1050 : 440, 60);
  } else if (retro_page == RP_QUIET) {
    int& hr = left ? cparams.quiet_from : cparams.quiet_to;
    hr = (hr + (down ? 23 : 1)) % 24;
    retro_beep(left ? 1320 : 1050, 35);
  } else {
    int i = 0;
    while (i < 3 && RETRO_CHIMES[i] != cparams.chime_mode) i++;
    cparams.chime_mode = RETRO_CHIMES[(i + (down ? 3 : 1)) % 4];
    retro_beep(1050, 35);
  }
  retro_changed = true;
  save_config();                                         // now: any wake reloads the settings from the file
}

static void retro_press(int mask) {
  retro_readback_at = millis() + 1000;                   // say the value once the buttons are still
  if (retro_page == RP_VOL || retro_page == RP_QUIET || retro_page == RP_CHIME) {
    // one button at a time on these pages (the first in H10 H1 M10 M1 order)
    retro_press_setting(mask & RB_HP ? RB_HP : mask & RB_HM ? RB_HM : mask & RB_MP ? RB_MP : RB_MM);
    return;
  }
  if (retro_page == RP_DATE) {
    int dt = retro_day / 10, du = retro_day % 10, mt = retro_mon / 10, mu = retro_mon % 10, digit;
    if (mask & RB_HP)      { dt = (dt + 1) % 4;  digit = dt; }   // day tens:   0-3
    else if (mask & RB_HM) { du = (du + 1) % 10; digit = du; }   // day units:  0-9
    else if (mask & RB_MP) { mt = (mt + 1) % 2;  digit = mt; }   // month tens: 0-1
    else if (mask & RB_MM) { mu = (mu + 1) % 10; digit = mu; }   // month units: 0-9
    else return;
    retro_day = dt * 10 + du; retro_mon = mt * 10 + mu;
    retro_date_keyed = true;
    if (digit == 0) retro_beep(440, 150);
    else retro_beep((mask & (RB_HP | RB_HM)) ? 1320 : 1050, 35);
    return;
  }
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
  if (retro_dbg_page) { retro_dbg_page = false; retro_next_page(); activity = true; }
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
  if (retro_readback_at && !stable && (int32_t)(now - retro_readback_at) >= 0) {
    retro_readback_at = 0;
    retro_readback();
  }
  return activity;
}

// /debug/retro (bench testing without the switch and buttons)
static void retro_debug(int set, const String& btn) {
  if (set != -2) retro_dbg_set = set;
  int p = btn == "h10" ? RB_HP : btn == "h1" ? RB_HM : btn == "m10" ? RB_MP : btn == "m1" ? RB_MM : btn == "ss" ? (RB_HP | RB_MP) : 0;
  if (p) retro_dbg_press = p;
  if (btn == "page") retro_dbg_page = true;            // done in retro_poll() (speech blocks: not in the web task)
}

