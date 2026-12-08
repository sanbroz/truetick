/*
 * gps.h
 *
 * GPS time (build flag HAS_GPS; the T-Beam's NEO-6M). Used when WiFi or NTP fails.
 *
 * The module is powered only while a fix is wanted (AXP192 LDO3) and talks NMEA at 9600 baud: GPS TX into
 * bd.gps_rx, GPS RX from bd.gps_tx. The time is taken from an RMC sentence with status A (a real fix).
 * The sentences of each second come as one burst starting shortly after that second begins, so the time
 * is stamped at the start of its burst (good to about 0.2 s; the UART delivers bytes in chunks).
 *
 * Leap seconds: until a receiver has downloaded the UTC parameters (broadcast every 12.5 minutes) it
 * converts GPS time to UTC with a leap-second count built into its firmware, which can be 2-3 s out of
 * date. A u-blox reports the count it's using and whether it is confirmed (UBX NAV-TIMEGPS), so the time
 * is corrected to the last confirmed count, or to GPS_LEAP_SECONDS if none has been seen yet. A receiver
 * that doesn't answer UBX polls is trusted as it is.
 *
 * Included from espclock4.cpp after the NTP code (uses apply_utc() and note_time_source()).
 */

#pragma once


#include <HardwareSerial.h>

#ifndef GPS_TIMEOUT_S
#define GPS_TIMEOUT_S     180       // give up after this long without a usable fix
#endif
#define GPS_LEAP_SECONDS  18        // GPS - UTC since 2017; no further leap second has been announced

static HardwareSerial gps_uart(1);
static char gps_status[112] = "fitted, off (used when WiFi fails)";
static volatile int gps_test_pending = 0;   // /debug/gps: 1 = sync from GPS now, 2 = compare with the system clock
static volatile int gps_test_timeout = GPS_TIMEOUT_S;

// Parser state
static char gps_line[96];
static int gps_len = 0;
static uint32_t gps_last_byte_ms = 0, gps_burst_ms = 0;
static int gps_sats_used = 0, gps_sats_seen = 0;
static uint8_t gps_ubx[32];
static int gps_ubx_pos = -1;       // -1 = not in a UBX frame
static int gps_ubx_len = 0;
static int gps_leap_now = -100;    // leap seconds the receiver is using (-100 = unknown)
static bool gps_leap_valid = false;
static int gps_leap_confirmed = -100;   // last confirmed count since power-on

static void gps_set_status(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(gps_status, sizeof(gps_status), fmt, ap);
  va_end(ap);
}

static void gps_power(bool on) {
  if (on) {
    pmu_gps(true);
    rtc_gpio_hold_dis((gpio_num_t)bd.gps_tx);       // init_gpio() isolates GPIO12
    rtc_gpio_deinit((gpio_num_t)bd.gps_tx);
    gps_uart.begin(9600, SERIAL_8N1, bd.gps_rx, bd.gps_tx);
  } else {
    gps_uart.end();
    pinMode(bd.gps_tx, INPUT);                       // stop driving the module's RX before its power goes
    rtc_gpio_isolate((gpio_num_t)bd.gps_tx);
    pmu_gps(false);
  }
}

static void gps_ubx_poll(uint8_t cls, uint8_t id) {
  uint8_t m[8] = { 0xb5, 0x62, cls, id, 0, 0, 0, 0 };
  uint8_t a = 0, b = 0;
  for (int i = 2; i < 6; i++) { a += m[i]; b += a; }
  m[6] = a; m[7] = b;
  gps_uart.write(m, sizeof(m));
}

static int gps_hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

// Field n (0 = sentence name) of an NMEA line, copied into out
static bool gps_field(const char* line, int n, char* out, int size) {
  const char* p = line;
  for (int i = 0; i < n; i++) { p = strchr(p, ','); if (!p) return false; p++; }
  int k = 0;
  while (*p && *p != ',' && *p != '*' && k < size - 1) out[k++] = *p++;
  out[k] = 0;
  return true;
}

struct GpsFix { bool valid; time_t utc; uint32_t burst_ms; };
#define GPS_BURST_MS 50     // NMEA burst start after the top of the second it reports (u-blox at 9600 baud: tens of ms)

// One complete NMEA line: checks the checksum, updates the satellite counts, fills fix from RMC
static void gps_nmea(const char* line, GpsFix& fix) {
  const char* star = strrchr(line, '*');
  if (line[0] != '$' || !star || gps_hex(star[1]) < 0 || gps_hex(star[2]) < 0) return;
  uint8_t sum = 0;
  for (const char* p = line + 1; p < star; p++) sum ^= *p;
  if (sum != gps_hex(star[1]) * 16 + gps_hex(star[2])) return;
  char f[16];
  const char* t = line + 3;                         // skip "$GP" / "$GN"
#ifdef DEBUG
  {
    // Raw sentences for diagnosis: each type at most every 10 s
    static char seen[8][4];
    static uint32_t at[8];
    int k = 0;
    while (k < 8 && seen[k][0] && strncmp(seen[k], t, 3)) k++;
    if (k < 8) {
      if (!seen[k][0]) strncpy(seen[k], t, 3);
      if (!at[k] || millis() - at[k] >= 10000) { at[k] = millis() | 1; debug("gps: %s", line); }
    }
  }
#endif
  if (!strncmp(t, "GGA", 3)) {
    if (gps_field(line, 7, f, sizeof(f))) gps_sats_used = atoi(f);
  } else if (!strncmp(t, "GSV", 3)) {
    if (gps_field(line, 3, f, sizeof(f)) && f[0]) gps_sats_seen = atoi(f);
  } else if (!strncmp(t, "RMC", 3)) {
    char tm[16], st[4], dt[12];
    if (!gps_field(line, 1, tm, sizeof(tm)) || !gps_field(line, 2, st, sizeof(st)) || !gps_field(line, 9, dt, sizeof(dt))) return;
    if (st[0] != 'A' || strlen(tm) < 6 || strlen(dt) != 6) return;
    struct tm u = {};
    u.tm_hour = (tm[0] - '0') * 10 + tm[1] - '0';
    u.tm_min  = (tm[2] - '0') * 10 + tm[3] - '0';
    u.tm_sec  = (tm[4] - '0') * 10 + tm[5] - '0';
    u.tm_mday = (dt[0] - '0') * 10 + dt[1] - '0';
    u.tm_mon  = (dt[2] - '0') * 10 + dt[3] - '0' - 1;
    u.tm_year = (dt[4] - '0') * 10 + dt[5] - '0' + 100;
    // Days since 1970 for a UTC date (no timegm() here, and mktime() would apply the local zone)
    int y = u.tm_year + 1900, m = u.tm_mon + 1;
    if (m <= 2) { y--; m += 12; }
    long days = 365L * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + u.tm_mday - 719469L;
    fix.utc = days * 86400L + u.tm_hour * 3600L + u.tm_min * 60L + u.tm_sec;
    fix.burst_ms = gps_burst_ms;
    fix.valid = fix.utc > 1700000000L;
  }
}

// UBX frame bytes (B5 62 class id len_lo len_hi payload ck_a ck_b): NAV-TIMEGPS gives the leap-second count
static void gps_ubx_byte(uint8_t c) {
  if (gps_ubx_pos < (int)sizeof(gps_ubx)) gps_ubx[gps_ubx_pos] = c;
  gps_ubx_pos++;
  if (gps_ubx_pos == 2 && gps_ubx[1] != 0x62) { gps_ubx_pos = -1; return; }
  if (gps_ubx_pos == 6) {
    gps_ubx_len = gps_ubx[4] | (gps_ubx[5] << 8);
    if (gps_ubx_len > (int)sizeof(gps_ubx) - 8) { gps_ubx_pos = -1; return; }
  }
  if (gps_ubx_pos >= 6 && gps_ubx_pos == 8 + gps_ubx_len) {
    uint8_t a = 0, b = 0;
    for (int i = 2; i < 6 + gps_ubx_len; i++) { a += gps_ubx[i]; b += a; }
    if (a == gps_ubx[6 + gps_ubx_len] && b == gps_ubx[7 + gps_ubx_len] &&
        gps_ubx[2] == 0x01 && gps_ubx[3] == 0x20 && gps_ubx_len == 16) {
      const uint8_t* p = gps_ubx + 6;
      gps_leap_now = (int8_t)p[10];
      gps_leap_valid = p[11] & 0x04;
      if (gps_leap_valid) gps_leap_confirmed = gps_leap_now;
    }
    gps_ubx_pos = -1;
  }
}

static void gps_read(GpsFix& fix) {
  while (gps_uart.available()) {
    int c = gps_uart.read();
    uint32_t now = millis();
    if (now - gps_last_byte_ms > 300) gps_burst_ms = now;   // first byte after a pause: a new second's burst
    gps_last_byte_ms = now;
    if (gps_ubx_pos >= 0) { gps_ubx_byte(c); continue; }
    if (c == 0xb5 && gps_len == 0) { gps_ubx_pos = 0; gps_ubx_byte(c); continue; }
    if (c == '$') gps_len = 0;
    if (c == '\r' || c == '\n') {
      if (gps_len > 0) { gps_line[gps_len] = 0; gps_nmea(gps_line, fix); }
      gps_len = 0;
    } else if (gps_len < (int)sizeof(gps_line) - 1) {
      gps_line[gps_len++] = c;
    }
  }
}

// Get the time from GPS. apply: set the clock (true) or only compare it with the system clock (false).
// Returns true once a usable fix arrived within timeout_s.
bool gps_get_time(bool apply = true, int timeout_s = GPS_TIMEOUT_S) {
  uint32_t t0 = millis();
  gps_sats_used = gps_sats_seen = 0;
  gps_leap_now = -100; gps_leap_valid = false;
  gps_len = 0; gps_ubx_pos = -1;
  gps_power(true);
  gps_set_status("searching");
  debug("gps_get_time(): GPS on, waiting up to %d s for a fix", timeout_s);
  GpsFix fix = {};
  int polls = 0;
  uint32_t last_poll = 0, last_log = t0;
  bool ok = false;
  while (millis() - t0 < (uint32_t)timeout_s * 1000) {
    gps_read(fix);
    uint32_t now = millis();
    if (now - last_log >= 1000) {
      last_log = now;
      gps_set_status("searching, %d s, %d satellites in view, %d used", (int)((now - t0) / 1000), gps_sats_seen, gps_sats_used);
    }
    if (fix.valid) {
      // A fix. Ask a u-blox for its leap-second count (a few polls: clones don't answer)
      if (gps_leap_now == -100 && polls < 4) {
        if (now - last_poll >= 1000) { gps_ubx_poll(0x01, 0x20); last_poll = now; polls++; }
        fix.valid = false;                            // wait for the next second's RMC
        continue;
      }
      int leap_fix = 0;
      const char* leap_note = "no UBX reply, time as sent";
      if (gps_leap_now != -100) {
        int want = gps_leap_confirmed != -100 ? gps_leap_confirmed : GPS_LEAP_SECONDS;
        leap_fix = gps_leap_valid ? 0 : gps_leap_now - want;    // receiver UTC = GPS - leap_now
        leap_note = gps_leap_valid ? "leap seconds confirmed" : "leap seconds corrected";
      }
      // Time now = fix time + time since its burst began, rounded to the nearest second
      uint32_t age = millis() - fix.burst_ms;
      time_t utc = fix.utc + leap_fix + (age + 500) / 1000;
      int ttff = (int)((millis() - t0) / 1000);
      if (apply) {
        // The burst starts a little after the second it reports (GPS_BURST_MS): enough to line the ULP's second up
        apply_utc(utc, (int64_t)(fix.utc + leap_fix) * 1000 + GPS_BURST_MS, fix.burst_ms);
        note_time_source(TIME_SRC_GPS);
        gps_set_status("time from GPS after %d s, %d satellites, %s", ttff, gps_sats_used, leap_note);
      } else {
        struct timeval tv;
        gettimeofday(&tv, NULL);
        double diff = (double)(fix.utc + leap_fix) + age / 1000.0 - (tv.tv_sec + tv.tv_usec / 1e6);
        gps_set_status("GPS minus clock %+.2f s (fix after %d s, %d satellites, %s)", diff, ttff, gps_sats_used, leap_note);
      }
      debug("gps_get_time(): %s (leap now %d%s, fix %d)", gps_status, gps_leap_now, gps_leap_valid ? " confirmed" : "", leap_fix);
      ok = true;
      break;
    }
    delay(5);
  }
  if (!ok) {
    gps_set_status("no fix after %d s (%d satellites in view): last try failed", timeout_s, gps_sats_seen);
    debug("gps_get_time(): %s", gps_status);
  }
  gps_power(false);
  return ok;
}

