/*
 * sun.h
 *
 * Sunrise and sunset from the clock's location, and the times they set off:
 *   - 8 pehars: sunrise to sunset is four equal day pehars, sunset to the next sunrise four night pehars
 *   - English voice: "The sun has risen" / "The sun has set" (optional)
 *   - Punjabi and Gurmukhi voices: each pehar announced at its start; Gurmukhi also amrit vela (start of
 *     the 4th night pehar), So Dar Rehras (sunset) and Kirtan Sohila (a bedtime set on the page)
 *
 * The next one is handed to the ULP as a net time (VAR_EVT_HH:VAR_EVT_MM:00), which wakes the CPU like a
 * quarter chime. sun_schedule() runs after every chime wake, sync and settings change.
 *
 * Sun position: the NOAA solar calculator's equations (zenith 90.833 deg: upper limb at the horizon, with
 * refraction), checked against published times to about a minute.
 *
 * Included from espclock4.cpp after chime.h.
 */

#pragma once

// LANG_* and EV_* kinds: chime.h

static bool sun_location_set() { return cparams.lat != 0 || cparams.lon != 0; }
static bool vp_ready();                           // voice_pack.h

// Sunrise and sunset for a date, in minutes after local midnight (utc_off_min: local time - UTC).
// Returns false when the sun doesn't rise or set that day.
static void sun_eq_dec(double jd, double& eqtime, double& decl) {   // equation of time (min), declination (deg)
  double T = (jd - 2451545.0) / 36525;
  double L0 = fmod(280.46646 + T * (36000.76983 + 0.0003032 * T), 360.0);
  double M = 357.52911 + T * (35999.05029 - 0.0001537 * T);
  double e = 0.016708634 - T * (0.000042037 + 0.0000001267 * T);
  double Mr = M * DEG_TO_RAD;
  double C = sin(Mr) * (1.914602 - T * (0.004817 + 0.000014 * T)) + sin(2 * Mr) * (0.019993 - 0.000101 * T) + sin(3 * Mr) * 0.000289;
  double om = (125.04 - 1934.136 * T) * DEG_TO_RAD;
  double lam = (L0 + C - 0.00569 - 0.00478 * sin(om)) * DEG_TO_RAD;
  double eps = (23 + (26 + (21.448 - T * (46.815 + T * (0.00059 - T * 0.001813))) / 60) / 60 + 0.00256 * cos(om)) * DEG_TO_RAD;
  decl = asin(sin(eps) * sin(lam)) * RAD_TO_DEG;
  double y = tan(eps / 2) * tan(eps / 2), L = L0 * DEG_TO_RAD;
  eqtime = 4 * RAD_TO_DEG * (y * sin(2 * L) - 2 * e * sin(Mr) + 4 * e * y * sin(Mr) * cos(2 * L) - 0.5 * y * y * sin(4 * L) - 1.25 * e * e * sin(2 * Mr));
}

static bool sun_times(int y, int m, int d, int utc_off_min, float lat, float lon, int& rise, int& set) {
  int a = (14 - m) / 12, yy = y + 4800 - a, mm = m + 12 * a - 3;
  long jdn = d + (153 * mm + 2) / 5 + 365L * yy + yy / 4 - yy / 100 + yy / 400 - 32045;
  int out[2];
  for (int k = 0; k < 2; k++) {
    double sign = k == 0 ? 1 : -1, t = 720 - 4 * lon;              // minutes after UTC midnight; first guess: noon
    for (int it = 0; it < 2; it++) {                               // second pass at the event's own time
      double eq, dec;
      sun_eq_dec(jdn - 0.5 + t / 1440, eq, dec);
      double cw = cos(90.833 * DEG_TO_RAD) / (cos(lat * DEG_TO_RAD) * cos(dec * DEG_TO_RAD)) - tan(lat * DEG_TO_RAD) * tan(dec * DEG_TO_RAD);
      if (cw < -1 || cw > 1) return false;
      t = 720 - 4 * (lon + sign * acos(cw) * RAD_TO_DEG) - eq;
    }
    out[k] = (int)lround(t) + utc_off_min;
  }
  rise = out[0];
  set = out[1];
  return true;
}

// Local time minus UTC, in minutes, at `t`
static int sun_utc_offset(time_t t) {
  struct tm g, l;
  gmtime_r(&t, &g);
  localtime_r(&t, &l);
  int off = (l.tm_hour - g.tm_hour) * 60 + (l.tm_min - g.tm_min);
  int dd = l.tm_yday - g.tm_yday;
  if (dd > 1) dd = -1; else if (dd < -1) dd = 1;   // across a year end
  return off + dd * 1440;
}

struct SunEvent { int at; int kind; };            // at: minutes after local midnight of the reference day (may be <0 or >=1440)

// Is this kind announced with the current settings? (Only what would actually make a sound: the nitnem
// reminders are voice only, so they need the voice pack; pehars ring their number on the bell without it.)
static bool sun_event_on(int kind) {
  if (cparams.chime_out == CHIME_OUT_OFF) return false;
  if (kind == EV_SOHILA) return cparams.lang == LANG_GU && cparams.sohila && vp_ready();
  if (!sun_location_set()) return false;
  if (cparams.lang == LANG_EN) return cparams.sun_en && (kind == EV_DAY1 || kind == EV_NIGHT1);
  if (cparams.pehars) return true;
  if (cparams.lang == LANG_GU && vp_ready()) return (kind == EV_NIGHT1 + 3 && cparams.amrit) || (kind == EV_NIGHT1 && cparams.rehras);
  return false;
}

static bool in_quiet_hours(int hour);
static int chime_when();
// Played at that minute of the day? Quiet hours silence everything but amrit vela (handle_chime)
static bool sun_event_heard(int at, int kind) {
  int h = ((at % 1440) + 1440) % 1440 / 60;
  return !in_quiet_hours(h) || (kind == EV_NIGHT1 + 3 && cparams.lang == LANG_GU && cparams.amrit);
}

// Events of the local day `day0` (time_t at its noon), as minutes after that day's midnight. Night pehars
// run on past midnight into the next morning. Returns the number written (up to 9).
static int sun_day_events(time_t noon, SunEvent* ev) {
  struct tm l;
  localtime_r(&noon, &l);
  int off = sun_utc_offset(noon);
  int n = 0;
  int rise, set, rise2, set2;
  if (sun_location_set() && sun_times(l.tm_year + 1900, l.tm_mon + 1, l.tm_mday, off, cparams.lat, cparams.lon, rise, set)) {
    time_t next = noon + 86400;
    struct tm l2;
    localtime_r(&next, &l2);
    if (sun_times(l2.tm_year + 1900, l2.tm_mon + 1, l2.tm_mday, sun_utc_offset(next), cparams.lat, cparams.lon, rise2, set2)) {
      for (int k = 0; k < 4; k++) ev[n++] = { rise + (set - rise) * k / 4, EV_DAY1 + k };
      int night = rise2 + 1440 - set;
      for (int k = 0; k < 4; k++) ev[n++] = { set + night * k / 4, EV_NIGHT1 + k };
    }
  }
  ev[n++] = { cparams.sohila_min, EV_SOHILA };
  return n;
}

// The local day and minute that the ULP's net time is in now. Net time is a 12-hour clock and the system
// clock drifts in deep sleep (resynced every sync): net time decides the minute, the system clock the
// half of the day and the date.
static time_t sun_now_noon(int& now_min) {
  time_t now = time(NULL);
  struct tm l;
  localtime_r(&now, &l);
  int sys_min = l.tm_hour * 60 + l.tm_min;
  int d = ((_get(VAR_NET_HH) % 12) * 60 + _get(VAR_NET_MM) - sys_min) % 720;   // net - system, -719..719
  if (d >= 360) d -= 720; else if (d < -360) d += 720;
  now_min = sys_min + d;
  long day_shift = 0;
  if (now_min < 0) { now_min += 1440; day_shift = -1; }
  else if (now_min >= 1440) { now_min -= 1440; day_shift = 1; }
  l.tm_hour = 12; l.tm_min = l.tm_sec = 0;
  l.tm_isdst = -1;                                  // noon's own DST state (the day may change it)
  return mktime(&l) + day_shift * 86400;
}

// Local hour (0-23) of the net time
static int sun_net_hour24() {
  int m;
  sun_now_noon(m);
  return m / 60;
}

// The announcement due at the net time's current minute (EV_NONE if none)
static int sun_event_now() {
  if (time(NULL) < 1600000000L) return EV_NONE;
  int now_min;
  time_t noon = sun_now_noon(now_min);
  for (int dd = -1; dd <= 0; dd++) {
    SunEvent ev[9];
    int n = sun_day_events(noon + dd * 86400L, ev);
    for (int i = 0; i < n; i++)
      if (ev[i].at + dd * 1440 == now_min && sun_event_on(ev[i].kind)) return ev[i].kind;
  }
  return EV_NONE;
}

static int sun_next_min = -1, sun_next_kind = EV_NONE;   // for the status page

// Hand the next announcement to the ULP. Only times that will make a sound wake the CPU.
static void sun_schedule() {
  if (!config_loaded) return;                         // a wake that didn't read the settings (parked battery check)
  int best = INT_MAX, kind = EV_NONE;
  int now_min = 0;
  if (time(NULL) >= 1600000000L && !_get(VAR_PARK)) {
    time_t noon = sun_now_noon(now_min);
    for (int dd = -1; dd <= 1; dd++) {
      SunEvent ev[9];
      int n = sun_day_events(noon + dd * 86400L, ev);
      for (int i = 0; i < n; i++) {
        int at = ev[i].at + dd * 1440;
        if (at > now_min && at < best && sun_event_on(ev[i].kind) && sun_event_heard(at, ev[i].kind)) { best = at; kind = ev[i].kind; }
      }
    }
  }
  sun_next_min = kind == EV_NONE ? -1 : ((best % 1440) + 1440) % 1440;   // the page shows announcements only
  sun_next_kind = kind;
  // While chime wakes are off for quiet hours (chime_arm), wake when they end to turn them back on
  if (time(NULL) >= 1600000000L && !_get(VAR_PARK) && _get(VAR_CHIME_EN) == 0 && chime_when() && cparams.quiet_from != cparams.quiet_to) {
    int end = cparams.quiet_to * 60;
    if (end <= now_min) end += 1440;
    if (end < best) { best = end; kind = EV_QUIET_END; }
  }
  if (kind == EV_NONE) {
    _set(VAR_EVT_HH, EVT_NONE);
  } else {
    int m = ((best % 1440) + 1440) % 1440;
    _set(VAR_EVT_MM, m % 60);
    _set(VAR_EVT_HH, m / 60 % 12);                     // net time is 12-hour: a wake 12 h early finds nothing and reschedules
  }
  debug("sun_schedule(): next %d at %02d:%02d", kind, best / 60 % 24, best % 60);
}

// Today's sunrise and sunset (minutes after midnight) for the page; false when not known
static bool sun_today(int& rise, int& set) {
  if (!sun_location_set() || time(NULL) < 1600000000L) return false;
  time_t now = time(NULL);
  struct tm l;
  localtime_r(&now, &l);
  return sun_times(l.tm_year + 1900, l.tm_mon + 1, l.tm_mday, sun_utc_offset(now), cparams.lat, cparams.lon, rise, set);
}

// Is the net time now in the last night pehar (amrit vela)? -1 when the location isn't set.
static int sun_in_amrit_vela() {
  if (!sun_location_set() || time(NULL) < 1600000000L) return -1;
  int now_min;
  time_t noon = sun_now_noon(now_min);
  SunEvent ev[9];
  int n = sun_day_events(noon - 86400L, ev);         // yesterday's night pehars run into this morning
  for (int i = 0; i < n; i++) {
    if (ev[i].kind != EV_NIGHT1 + 3) continue;
    int start = ev[i].at - 1440;
    int sunrise_today = ev[i].at - 1440 + (ev[i].at - ev[i - 3].at) / 3;   // the 4th night pehar ends at sunrise
    return now_min >= start && now_min < sunrise_today ? 1 : 0;
  }
  return -1;
}
