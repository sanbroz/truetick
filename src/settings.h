/*
 * settings.h
 *
 * Settings web app served on the clock's WiFi IP (port 80) while the main CPU is awake.
 * Included from espclock4.cpp after the config helpers it uses.
 *
 *   GET  /              single-page UI (static)
 *   GET  /status.json   live status
 *   GET  /config.json   current settings
 *   POST /time          tz, ntp, clock (clock-face time, optional)
 *   POST /sync          sync time now
 *   POST /config        any subset of the movement / chime / indicator settings
 *   POST /hands         a = pause | resume | jog | jogstop | plus | minus | zero
 *   POST /chime/test    q = 1..4 (quarter; 4 = hour), 20 = the next pehar or sun-time announcement
 *   POST /voice/get     download the voice pack for the chosen voice from the GitHub release
 *   POST /voice/upload  voice pack file (.pak) from the browser
 *
 * HTTP handlers run in the async_tcp task, so they only queue work; settings_poll()
 * applies it from the main loop. Results are reported through status.json "msg".
 */

#pragma once

#include <ESPmDNS.h>
#include <MD5Builder.h>

static volatile bool pending_save = false, pending_sync = false, pending_params = false;
static volatile bool pending_phone = false;           // /phonetime: the phone's clock as the real time
static int64_t phone_utc_ms = 0;
static uint32_t phone_at_ms = 0;
static char phone_tz[48] = "";
static volatile int pending_hand = 0, pending_chime_test = 0;
static volatile bool pending_fw_check = false, pending_fw_install = false, pending_restart = false;
static char pending_repo[sizeof(param_repo)];
static char pending_host[sizeof(param_host)];
static char upload_error[64] = "";
static volatile bool pending_vp_get = false, pending_vp_install = false, vp_busy = false;   // vp_busy: a download or upload is running
static char vp_state[64] = "";
static File vp_upload;
static volatile bool vp_upload_got = false;   // the upload's last chunk arrived
static size_t upload_bytes = 0;
static MD5Builder upload_md5;
static char pending_tz[sizeof(param_tz)], pending_ntp[sizeof(param_url)], pending_clock[16];
static ClockParams pending_cparams;
static char settings_msg[96] = "";
static uint32_t settings_msg_id = 0;  // bumps on every new message so the page can show it once
static uint32_t awake_until_ms = 0;   // end of the current awake window (0 = stay awake)

enum { HAND_NONE, HAND_ZERO, HAND_JOG, HAND_JOG_STOP, HAND_PLUS, HAND_MINUS, HAND_PAUSE, HAND_RESUME };

static void set_msg(const char* m) {
  strlcpy(settings_msg, m, sizeof(settings_msg));
  settings_msg_id++;
}

// Allow only characters that can appear in IANA names / POSIX TZ strings / hostnames
static bool valid_chars(const String& s, const char* allowed, size_t maxlen) {
  if (s.length() == 0 || s.length() >= maxlen) return false;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (!isalnum((unsigned char)c) && strchr(allowed, c) == NULL) return false;
  }
  return true;
}

// Parse "HHMMSS", "HHMM", "HH:MM:SS" or "HH:MM" (12-hr face). Returns false if malformed.
static bool parse_clock_face(const char* in, int& hh, int& mm, int& ss) {
  char digits[7] = {0}; int n = 0;
  for (const char* p = in; *p; p++) {
    if (isdigit((unsigned char)*p)) { if (n >= 6) return false; digits[n++] = *p; }
    else if (*p != ':' && *p != ' ') return false;
  }
  if (n != 4 && n != 6) return false;
  int v = atoi(digits); if (n == 4) v *= 100;
  hh = v / 10000; mm = (v / 100) % 100; ss = v % 100;
  if (hh > 23 || mm > 59 || ss > 59) return false;
  hh %= 12;
  return true;
}

// Minimal JSON string escaping for values we control (names, hosts, messages)
static String json_str(const char* s) {
  String o = "\"";
  if (s) for (; *s; s++) {
    if (*s == '"' || *s == '\\') { o += '\\'; o += *s; }
    else if ((unsigned char)*s >= 0x20) o += *s;
  }
  return o + "\"";
}

static void retro_debug(int set, const String& btn);

static const char* state_text() {
  if (_get(VAR_RETRO_ACTIVE)) {
    static char buf[40];
    snprintf(buf, sizeof(buf), "Setting: hands show %02d:%02d", _get(VAR_RETRO_H), _get(VAR_RETRO_M));
    return buf;
  }
  if (_get(VAR_JOG) > 0) return "Moving second hand";
  if (_get(VAR_PARK) == 2) return "Parked at 12:00 (battery low)";
  if (_get(VAR_PAUSE_CLOCK) == 2) return _get(VAR_BATT_CHANGE) ? "Ready for battery change" : "Paused";
  if (_get(VAR_PAUSE_CLOCK) == 1) return "Stopped (battery low)";
  if (_get(VAR_FAULT_HELD)) return _get(VAR_FAULT_MM) == 55 ? "Holding at :55 (no WiFi)" : "Holding at :50 (no time server)";
  if (_get(VAR_PARK) == 1) return "Battery low, will park at 12:00";
  switch (_get(VAR_TICK_ACTION)) {
    case TICK_FWD: return "Catching up (fast-forward)";
    case TICK_REV: return "Catching up (reverse)";
    case TICK_STOP: return "Waiting for the time to catch up";
    default: return "Running";
  }
}

// Good / warning / problem, for the status badge
static const char* state_level() {
  if (_get(VAR_PARK) || _get(VAR_PAUSE_CLOCK) == 1 || _get(VAR_FAULT_HELD)) return "bad";
  if (_get(VAR_PAUSE_CLOCK) || _get(VAR_JOG) || _get(VAR_SYNC_FAILS) || _get(VAR_TICK_ACTION) != TICK_NORMAL) return "warn";
  return "ok";
}

static String status_json() {
  char posix_tz[64], buf[160];
  lookup_posix_tz(param_tz, posix_tz, sizeof(posix_tz));
  time_t now = time(NULL);
  struct tm lt;
  localtime_r(&now, &lt);
  bool tvalid = lt.tm_year >= 120;
  String j = "{";
  snprintf(buf, sizeof(buf), "\"hands\":\"%02d:%02d:%02d\",\"net\":\"%02d:%02d:%02d\",",
    _get(VAR_CLK_HH) == 0 ? 12 : _get(VAR_CLK_HH), _get(VAR_CLK_MM), _get(VAR_CLK_SS),
    _get(VAR_NET_HH) == 0 ? 12 : _get(VAR_NET_HH), _get(VAR_NET_MM), _get(VAR_NET_SS));
  j += buf;
  if (tvalid) {
    strftime(buf, sizeof(buf), "\"local\":\"%H:%M:%S\",\"date\":\"%a %d %b %Y\",\"zone\":\"%Z\",", &lt);
    j += buf;
    j += String("\"dst\":") + (lt.tm_isdst > 0 ? "true" : "false") + ",";
  } else {
    j += "\"local\":null,\"date\":null,\"zone\":null,\"dst\":false,";
  }
  j += "\"state\":" + json_str(state_text()) + ",\"level\":\"" + state_level() + "\",";
  j += "\"tz\":" + json_str(param_tz) + ",\"posix\":" + json_str(posix_tz) + ",\"ntp\":" + json_str(param_url) + ",";
  j += String("\"last_sync_s\":") + (last_sync_ms ? (long)((millis() - last_sync_ms) / 1000) : -1L) + ",";
  j += String("\"last_sync_ok\":") + (last_sync_ok ? "true" : "false") + ",";
  j += String("\"sync_fails\":") + _get(VAR_SYNC_FAILS) + ",";
  j += String("\"offline\":") + (cparams.wifi ? "false" : "true") + ",";
  j += String("\"next_sync_s\":") + max(0, (int)_get(VAR_SLEEP_INTERVAL) - (int)_get(VAR_SLEEP_COUNT)) + ",";
  if (!bd.pmu && !bd_divider) j += "\"battery_mv\":null,";
  else j += String("\"battery_mv\":") + adc_to_voltage(_get(VAR_ADC_VDD)) * 2 + ",";
  j += String("\"boost\":") + ((_get(VAR_ADC_VDD) < _get(VAR_ADC_VBOOST)) ? "true" : "false") + ",";
  j += String("\"paused\":") + (_get(VAR_PAUSE_CLOCK) ? "true" : "false") + ",";
  j += String("\"jog\":") + (_get(VAR_JOG) > 0 ? "true" : "false") + ",";
  j += String("\"chime\":") + (cparams.chime_out ? "true" : "false") + ",\"chime_mode\":" + cparams.chime_mode + ",";
  j += String("\"quiet_now\":") + (tvalid && in_quiet_hours(lt.tm_hour) ? "true" : "false") + ",";
  {
    int rise, set;
    char b[96] = "null";
    if (sun_today(rise, set)) snprintf(b, sizeof(b), "{\"rise\":\"%02d:%02d\",\"set\":\"%02d:%02d\"}", rise / 60, rise % 60, set / 60, set % 60);
    j += String("\"sun\":") + b + ",";
    if (sun_next_min >= 0) snprintf(b, sizeof(b), "\"%02d:%02d\"", sun_next_min / 60, sun_next_min % 60); else strcpy(b, "null");
    j += String("\"sun_next\":") + b + ",\"sun_next_kind\":" + sun_next_kind + ",";
    j += String("\"ulp_chime\":") + _get(VAR_CHIME_EN) + ",\"ulp_evt\":" + (_get(VAR_EVT_HH) == EVT_NONE ? -1 : _get(VAR_EVT_HH) * 60 + _get(VAR_EVT_MM)) + ",";   // what the ULP wakes for
  }
  if (vp_lang == -2) vp_check();
  j += String("\"vpack\":") + vp_lang + ",\"vpack_kb\":" + (int)(vp_size / 1024) + ",\"vp_state\":" + json_str(vp_state) + ",";
  j += "\"ssid\":" + json_str(WiFi.SSID().c_str()) + ",\"ip\":\"" + WiFi.localIP().toString() + "\",";
  j += String("\"rssi\":") + WiFi.RSSI() + ",";
  j += String("\"window_s\":") + (awake_until_ms ? (long)(awake_until_ms - millis()) / 1000 : -1L) + ",";
  j += String("\"uptime_s\":") + (unsigned long)(millis() / 1000) + ",";
  j += "\"host\":" + json_str(clock_host()) + ",";
  j += "\"name\":" + json_str(getClockName()) + ",\"version\":\"" FIRMWARE_VERSION "\",\"variant\":\"" FIRMWARE_VARIANT "\",";
  j += "\"fw_latest\":" + json_str(ota_latest) + ",\"fw_state\":" + json_str(ota_state) + ",";
  j += String("\"fw_available\":") + (ota_asset_url[0] ? "true" : "false") + ",";
  j += "\"timebase\":" + json_str(slowclk_describe().c_str()) + ",";
  if (!bd.dac) j += "\"dac\":false,";
  j += String("\"retro\":") + (cparams.retro ? "true" : "false") + ",";
  j += String("\"board\":\"") + bd.id + "\",\"board_name\":" + json_str(bd.pmu ? tbeam_describe().c_str() : bd.name) + ",";
  if (bd.pmu) {
    j += tbeam_power_json();
    j += tbeam_run_json(cparams.batt_mah);
    j += "\"gps\":" + json_str(gps_status) + ",";
  } else {
    j += "\"power\":null,\"charging\":false,\"battery_ma\":null,\"gps\":\"none fitted\",";
  }
  {
    // Where the time last came from, and how long ago (the system clock runs on through deep sleep)
    int src = _get(VAR_TIME_SRC);
    time_t at = ((uint32_t)_get(VAR_TIME_AT_H) << 16) | _get(VAR_TIME_AT_L), now = time(NULL);
    String s = src == TIME_SRC_NTP ? String("NTP (") + ntp_server_label(_get(VAR_TIME_SRV)) + ")" :
               src == TIME_SRC_HAND ? String("set by hand (SET switch)") : src == TIME_SRC_GPS ? String("GPS") :
               src == TIME_SRC_PHONE ? String("a phone") : String("none yet");
    j += "\"time_source\":" + json_str(s.c_str()) + ",\"time_source_age_s\":" + (src && now >= at ? (long)(now - at) : -1L) + ",";
  }
  if (_get(VAR_XLOCK) == 2) {
    // Lock check: RTC counter seconds minus seconds the ULP counted. Constant while no second is lost.
    j += String("\"xlock_off\":") + (int)(uint16_t)((rtc_time_get() >> XLOCK_BIT) - _get(VAR_XLOCK_SECS)) + ",";
    j += "\"drift\":" + json_str(xlock_drift) + ",";
    char trim[80];
    if (_get(VAR_XT_N)) snprintf(trim, sizeof(trim), "%+.1f ppm (%d measurements, %u seconds corrected)", xtal_trim_ppm_get(), _get(VAR_XT_N), W16(VAR_TRIM_DONE));
    else strlcpy(trim, "measuring (needs two syncs an hour apart)", sizeof(trim));
    j += "\"xtal_trim\":" + json_str(trim) + ",";
  }
#ifdef CLOCK_25CM
  j += "\"profile\":\"25 cm movement\",";
#else
  j += "\"profile\":\"38 cm movement\",";
#endif
#ifdef ESPCLOCK_NO_SLEEP
  j += "\"build\":\"debug (always awake)\",";
#else
  j += awake_jumper() ? "\"build\":\"battery, stay-awake jumper fitted\"," : "\"build\":\"battery (deep sleep)\",";
  j += String("\"jumper\":") + (awake_jumper() ? "true" : "false") + ",";
#endif
  j += String("\"msg_id\":") + settings_msg_id + ",\"msg\":" + json_str(settings_msg) + "}";
  return j;
}

static String config_json() {
  const ClockParams& c = cparams;
  String j = "{";
  j += "\"tz\":" + json_str(param_tz) + ",\"ntp\":" + json_str(param_url) + ",";
  j += String("\"norm_ms\":") + c.norm_ms + ",\"norm_duty\":" + c.norm_duty + ",\"fwd_ms\":" + c.fwd_ms +
       ",\"fwd_duty\":" + c.fwd_duty + ",\"fwd_rate\":" + c.fwd_rate + ",\"tol\":" + c.tol +
       ",\"allow_rev\":" + (c.allow_rev ? 1 : 0) + ",\"boost_pct\":" + c.boost_pct + ",\"boost_mv\":" + c.boost_mv +
       ",\"park_mv\":" + c.park_mv + ",\"chime_out\":" + c.chime_out + ",\"chime_tune\":" + c.chime_tune +
       ",\"chime_vol\":" + c.chime_vol + ",\"chime_mode\":" + c.chime_mode +
       ",\"chime_strike\":" + (c.chime_strike ? 1 : 0) + ",\"chime_style\":" + c.chime_style +
       ",\"spoken_music\":" + c.spoken_music + ",\"spoken_q\":" + c.spoken_q + ",\"voice\":" + (c.voice ? 1 : 0) + ",\"quiet_from\":" + c.quiet_from + ",\"quiet_to\":" + c.quiet_to +
       ",\"fault_hours\":" + c.fault_hours + ",\"sweep\":" + (c.sweep ? 1 : 0) + ",\"wiggle\":" + (c.wiggle ? 1 : 0) +
       ",\"gps_mode\":" + c.gps_mode + ",\"batt_mah\":" + c.batt_mah + ",\"retro\":" + (c.retro ? 1 : 0) + ",\"amp_hi\":" + (c.amp_hi ? 1 : 0) +
       ",\"qmarks\":" + (c.qmarks ? 1 : 0) + ",\"lang\":" + c.lang + ",\"sun_en\":" + (c.sun_en ? 1 : 0) + ",\"pehars\":" + (c.pehars ? 1 : 0) +
       ",\"amrit\":" + (c.amrit ? 1 : 0) + ",\"rehras\":" + (c.rehras ? 1 : 0) + ",\"sohila\":" + (c.sohila ? 1 : 0) +
       ",\"sohila_t\":\"" + (c.sohila_min / 600) + (c.sohila_min / 60 % 10) + ":" + (c.sohila_min % 60 / 10) + (c.sohila_min % 10) + "\"" +
       ",\"loc\":\"" + (sun_location_set() ? String(c.lat, 4) + ", " + String(c.lon, 4) : String("")) + "\"" +
       ",\"auto_update\":" + (c.auto_update ? 1 : 0) + ",\"repo\":" + json_str(param_repo) + ",\"host\":" + json_str(param_host) + ",\"wifi\":" + (c.wifi ? 1 : 0);
  return j + "}";
}

// ------------------------------------------------------------------------------------------
static const char SETTINGS_PAGE[] = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#2b2118">
<title>TrueTick</title>
<link rel="icon" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0.00 1.00 24.00 23.99' role='img' aria-label='TrueTick'%3E%3Cg fill='none' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='M15.42,3.07 L14.61,2.83 L13.79,2.65 L12.96,2.54 L12.13,2.50 L11.29,2.52 L10.46,2.61 L9.63,2.77 L8.82,2.99 L8.03,3.28 L7.27,3.62 L6.54,4.03 L5.84,4.50 L5.18,5.01 L4.57,5.58 L4.00,6.20 L3.48,6.86 L3.02,7.56 L2.61,8.29 L2.27,9.06 L1.98,9.85 L1.77,10.65 L1.61,11.48 L1.52,12.31 L1.50,13.15 L1.55,13.99 L1.66,14.82 L1.84,15.64 L2.08,16.44 L2.39,17.22 L2.75,17.97 L3.18,18.70 L3.66,19.38 L4.20,20.03 L4.78,20.63 L5.41,21.18 L6.09,21.68 L6.80,22.12 L7.54,22.51 L8.31,22.83 L9.11,23.09 L9.93,23.29 L10.75,23.43 L11.59,23.49 L12.43,23.49 L13.26,23.42 L14.09,23.29 L14.90,23.09 L15.70,22.83 L16.47,22.50 L17.22,22.11 L17.93,21.67 L18.60,21.17 L19.23,20.61 L19.81,20.01 L20.35,19.37 L20.83,18.68 L21.25,17.96 L21.62,17.21 L21.93,16.42 L22.17,15.62 L22.34,14.80 L22.45,13.97 L22.50,13.13 L22.48,12.30 L22.39,11.46 L22.23,10.64 L22.01,9.83 L21.73,9.04 L21.38,8.28 L20.97,7.55 L20.51,6.85 L19.99,6.19' stroke='%23f1e7cf' stroke-width='1.8'/%3E%3Cpath d='M6.52,12.52 L10.20,16.20' stroke='%23c4512f' stroke-width='2.6'/%3E%3Cpath d='M10.20,16.20 L18.91,2.78' stroke='%23c4512f' stroke-width='2.0'/%3E%3C/g%3E%3Ccircle cx='12.00' cy='5.00' r='0.65' fill='%23f1e7cf'/%3E%3Ccircle cx='20.00' cy='13.00' r='0.65' fill='%23f1e7cf'/%3E%3Ccircle cx='12.00' cy='21.00' r='0.65' fill='%23f1e7cf'/%3E%3Ccircle cx='4.00' cy='13.00' r='0.65' fill='%23f1e7cf'/%3E%3Ccircle cx='10.20' cy='16.20' r='1.75' fill='%23c4512f'/%3E%3C/svg%3E">
<style>
:root{--paper:#f1e7cf;--card:#fbf5e6;--ink:#2b2118;--mute:#6f5f4b;--rust:#c4512f;--mustard:#e3a92b;--teal:#2f7d72;
--ok:#2f7d72;--warn:#c98216;--bad:#b83a2a;--field:#fffaf0;--serif:Georgia,"Times New Roman",serif;--mono:"Courier New",Courier,monospace}
*{box-sizing:border-box}[hidden]{display:none!important}html{-webkit-text-size-adjust:100%}
body{margin:0;background:var(--paper);color:var(--ink);font:17px/1.5 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
.stripes{height:14px;background:linear-gradient(var(--rust) 0 33%,var(--mustard) 33% 66%,var(--teal) 66%)}
header{background:var(--ink);color:var(--paper);padding:calc(12px + env(safe-area-inset-top)) 0 12px}
.wrap{max-width:560px;margin:0 auto;padding:0 14px}
header .wrap{display:flex;flex-direction:column;gap:4px}
.logo{display:flex;align-items:center;color:var(--paper);--tt-accent:var(--mustard)}.logo .mk{height:30px;width:auto;display:block}.logo small{font:600 11px/1 system-ui,sans-serif;letter-spacing:.18em;text-transform:uppercase;color:var(--mustard);margin-left:8px;font-style:normal}
#name{font-size:11px;color:#bfae92;letter-spacing:.05em}
main{padding:8px 0 30px}
.card{background:var(--card);border:2px solid var(--ink);border-radius:16px;box-shadow:4px 4px 0 var(--ink);margin:18px 0;padding:16px}
h2{font:700 21px/1.2 var(--serif);margin:0 0 10px}
p{margin:6px 0}.mute{color:var(--mute)}.small{font-size:14px}
.face{display:block;width:min(260px,72vw);height:auto;margin:4px auto 6px}
.now{text-align:center}
.status{display:inline-flex;align-items:center;gap:9px;font-weight:700;font-size:18px;margin-top:6px}
.lamp{width:14px;height:14px;border-radius:50%;border:2px solid var(--ink);background:var(--ok);flex:none}
.lamp.warn{background:var(--mustard)}.lamp.bad{background:var(--bad)}
.digital{font:700 20px/1.3 var(--mono);margin-top:4px}
.mini{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:8px;margin-top:12px}
.mini div{border:2px solid var(--ink);border-radius:10px;padding:6px 4px;background:var(--field);min-width:0}
.mini span{display:block;font-size:13px;color:var(--mute)}.mini b{display:block;font-size:15px;overflow-wrap:anywhere}
button{font:inherit;font-weight:700;font-size:17px;color:var(--ink);background:var(--field);border:2px solid var(--ink);border-radius:12px;
box-shadow:3px 3px 0 var(--ink);padding:12px 16px;min-height:54px;cursor:pointer;width:100%;transition:transform .06s,box-shadow .06s}
button:active{transform:translate(3px,3px);box-shadow:0 0 0 var(--ink)}
button.pri{background:var(--rust);color:#fff8ea}button.go{background:var(--teal);color:#fff8ea}button.sun{background:var(--mustard)}
button:disabled{opacity:.45;cursor:default}
.two{display:grid;grid-template-columns:1fr 1fr;gap:12px}.btns{display:grid;gap:12px;margin-top:14px}
label{display:block;font-weight:700;margin:14px 0 6px}
input,select{width:100%;font:inherit;color:var(--ink);background:var(--field);border:2px solid var(--ink);border-radius:10px;padding:10px 12px;min-height:52px}
input:focus,select:focus,button:focus-visible,summary:focus-visible{outline:3px solid var(--mustard);outline-offset:2px}
input[type=range]{border:0;background:none;padding:0;min-height:36px;accent-color:var(--rust)}
input[type=file]{font-size:15px}
.hint{color:var(--mute);font-size:14px;margin-top:6px}
.big-select{display:grid;grid-template-columns:1fr auto 1fr auto 1fr;gap:6px;align-items:center}
.big-select select{font:700 26px/1 var(--mono);text-align:center;text-align-last:center;min-height:68px;padding:8px 2px}
.big-select b{font:700 26px var(--mono)}
details.card{padding:0}
details>summary{list-style:none;cursor:pointer;padding:16px;font:700 19px/1.2 var(--serif);display:flex;justify-content:space-between;align-items:center;gap:10px}
details>summary::-webkit-details-marker{display:none}
details>summary:after{content:"+";font:700 26px/1 var(--mono);color:var(--rust)}details[open]>summary:after{content:"\2212"}
details>.in{padding:0 16px 16px}
details details.card{box-shadow:none;margin:12px 0}
.seg{display:grid;grid-auto-flow:column;grid-auto-columns:1fr;border:2px solid var(--ink);border-radius:12px;overflow:hidden;background:var(--field)}
.seg label{margin:0;text-align:center;padding:10px 4px;cursor:pointer;font-size:15px;line-height:1.2;border-left:2px solid var(--ink);display:flex;align-items:center;justify-content:center;min-height:48px;min-width:0;overflow-wrap:anywhere}
.seg label:first-child{border-left:0}.seg input{position:absolute;opacity:0;pointer-events:none}.seg label.on{background:var(--ink);color:var(--paper)}
.sw{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:12px 0;border-top:2px dashed #cbb994;margin-top:10px}
label.sw{font-weight:400;margin:10px 0 0;cursor:pointer;min-height:56px}.sw b{display:block}.sw div span{color:var(--mute);font-size:14px}
.tog{display:block;position:relative;flex:none;width:58px;height:32px;margin:0}.tog input{opacity:0;width:0;height:0;position:absolute}
.tog i{position:absolute;inset:0;background:#d9caa8;border:2px solid var(--ink);border-radius:999px;transition:.15s}
.tog i:before{content:"";position:absolute;width:22px;height:22px;left:3px;top:3px;background:var(--field);border:2px solid var(--ink);border-radius:50%;transition:.15s;box-sizing:border-box}
.tog input:focus-visible+i{outline:3px solid var(--mustard);outline-offset:2px}.vp{border:2px dashed #cbb994;border-radius:12px;padding:10px 12px;margin-top:12px}.vp button{margin-top:10px}button.dirty{outline:3px solid var(--mustard);outline-offset:2px}.tog input:checked+i{background:var(--teal)}.tog input:checked+i:before{transform:translateX(26px)}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:10px}
.stat{border:2px solid var(--ink);border-radius:10px;padding:8px 10px;background:var(--field);min-width:0}
.stat span{display:block;color:var(--mute);font-size:13px}.stat b{display:block;font-size:16px;overflow-wrap:anywhere}.stat b.sm{font-size:13px;line-height:1.3;font-weight:600}
.step{display:none}.step.on{display:block}
.stepno{font:700 13px/1 system-ui,sans-serif;letter-spacing:.16em;text-transform:uppercase;color:var(--rust);margin-bottom:6px}
.dots{display:flex;gap:8px;justify-content:center;margin:14px 0 2px}.dots i{width:12px;height:12px;border-radius:50%;border:2px solid var(--ink)}.dots i.on{background:var(--ink)}
.pic{font-size:46px;text-align:center;line-height:1;margin:6px 0 10px}
.legend{display:grid;gap:10px;font-size:15px}.legend div{display:flex;gap:10px;align-items:center}
.led{width:16px;height:16px;border-radius:50%;border:2px solid var(--ink);background:#d9caa8;position:relative;flex:none;overflow:hidden}
.led:after{content:"";position:absolute;inset:0;background:var(--mustard);opacity:0}
.led.s:after{animation:ls 4s infinite}.led.l:after{animation:ll 1s infinite}.led.f:after{animation:ll .25s infinite}.led.on:after{opacity:1}.led.d:after{animation:ld 1s infinite}.led.w:after{animation:ls 2s infinite}
@keyframes ls{0%,3%{opacity:1}4%,100%{opacity:0}}@keyframes ld{0%,12%{opacity:1}13%,24%{opacity:0}25%,37%{opacity:1}38%,100%{opacity:0}}@keyframes ll{0%,49%{opacity:1}50%,100%{opacity:0}}
.note{border:2px dashed var(--ink);border-radius:12px;padding:10px 12px;font-size:15px;background:#f7edd2;margin-top:14px}
#toast{position:fixed;left:50%;bottom:calc(18px + env(safe-area-inset-bottom));transform:translate(-50%,160px);background:var(--ink);color:var(--paper);
padding:14px 18px;border-radius:12px;border:2px solid var(--paper);font-weight:700;transition:transform .25s;max-width:calc(100% - 24px);z-index:9;text-align:center}
#toast.show{transform:translate(-50%,0)}#toast.err{background:var(--bad)}
footer{color:var(--mute);font-size:12px;text-align:center;padding:4px 0 24px}
@media (prefers-reduced-motion:reduce){*{transition:none!important;animation:none!important}}
</style></head><body>
<div class="stripes"></div>
<header><div class="wrap"><div class="logo"><svg xmlns="http://www.w3.org/2000/svg" viewBox="0.00 1.00 115.00 23.99" class="mk" role="img" aria-label="TrueTick"><g fill="none" stroke-linecap="round" stroke-linejoin="round"><path d="M15.42,3.07 L14.61,2.83 L13.79,2.65 L12.96,2.54 L12.13,2.50 L11.29,2.52 L10.46,2.61 L9.63,2.77 L8.82,2.99 L8.03,3.28 L7.27,3.62 L6.54,4.03 L5.84,4.50 L5.18,5.01 L4.57,5.58 L4.00,6.20 L3.48,6.86 L3.02,7.56 L2.61,8.29 L2.27,9.06 L1.98,9.85 L1.77,10.65 L1.61,11.48 L1.52,12.31 L1.50,13.15 L1.55,13.99 L1.66,14.82 L1.84,15.64 L2.08,16.44 L2.39,17.22 L2.75,17.97 L3.18,18.70 L3.66,19.38 L4.20,20.03 L4.78,20.63 L5.41,21.18 L6.09,21.68 L6.80,22.12 L7.54,22.51 L8.31,22.83 L9.11,23.09 L9.93,23.29 L10.75,23.43 L11.59,23.49 L12.43,23.49 L13.26,23.42 L14.09,23.29 L14.90,23.09 L15.70,22.83 L16.47,22.50 L17.22,22.11 L17.93,21.67 L18.60,21.17 L19.23,20.61 L19.81,20.01 L20.35,19.37 L20.83,18.68 L21.25,17.96 L21.62,17.21 L21.93,16.42 L22.17,15.62 L22.34,14.80 L22.45,13.97 L22.50,13.13 L22.48,12.30 L22.39,11.46 L22.23,10.64 L22.01,9.83 L21.73,9.04 L21.38,8.28 L20.97,7.55 L20.51,6.85 L19.99,6.19" stroke="currentColor" stroke-width="1.8"/><path d="M6.52,12.52 L10.20,16.20" style="stroke:var(--tt-accent,#c4512f)" stroke-width="2.6"/><path d="M10.20,16.20 L18.91,2.78" style="stroke:var(--tt-accent,#c4512f)" stroke-width="2.0"/><path d="M28.00,6.00 L37.00,6.00" stroke="currentColor" stroke-width="1.5"/><path d="M32.50,6.00 L32.50,20.00" stroke="currentColor" stroke-width="1.5"/><path d="M41.10,10.00 L41.10,20.00" stroke="currentColor" stroke-width="1.5"/><path d="M41.10,15.20 L41.13,14.37 L41.23,13.61 L41.40,12.92 L41.63,12.31 L41.93,11.77 L42.30,11.30 L42.73,10.90 L43.23,10.58 L43.80,10.32 L44.43,10.14 L45.13,10.04 L45.90,10.00" stroke="currentColor" stroke-width="1.5"/><path d="M50.00,10.00 L50.00,16.40 L50.07,17.10 L50.27,17.78 L50.61,18.40 L51.05,18.95 L51.60,19.39 L52.22,19.73 L52.90,19.93 L53.60,20.00 L54.30,19.93 L54.98,19.73 L55.60,19.39 L56.15,18.95 L56.59,18.40 L56.93,17.78 L57.13,17.10 L57.20,16.40 L57.20,10.00" stroke="currentColor" stroke-width="1.5"/><path d="M57.20,10.00 L57.20,20.00" stroke="currentColor" stroke-width="1.5"/><path d="M61.30,15.00 L69.30,15.00 L69.26,14.31 L69.15,13.63 L68.96,12.98 L68.70,12.37 L68.38,11.80 L67.99,11.30 L67.56,10.87 L67.08,10.52 L66.57,10.26 L66.03,10.08 L65.48,10.00 L64.92,10.02 L64.38,10.14 L63.85,10.34 L63.35,10.64 L62.88,11.02 L62.46,11.47 L62.10,12.00 L61.80,12.58 L61.57,13.21 L61.40,13.87 L61.32,14.56 L61.30,15.25 L61.37,15.94 L61.51,16.61 L61.73,17.25 L62.01,17.84 L62.36,18.38 L62.76,18.86 L63.21,19.26 L63.70,19.58 L64.22,19.82 L64.77,19.96 L65.32,20.00 L65.87,19.95 L66.42,19.80 L66.94,19.56 L67.43,19.24 L67.87,18.83 L68.27,18.35" stroke="currentColor" stroke-width="1.5"/><path d="M74.20,6.00 L83.20,6.00" stroke="currentColor" stroke-width="2.4"/><path d="M78.70,6.00 L78.70,20.00" stroke="currentColor" stroke-width="2.4"/><path d="M88.60,10.00 L88.60,20.00" stroke="currentColor" stroke-width="2.4"/><path d="M100.97,11.65 L100.59,11.19 L100.16,10.79 L99.69,10.47 L99.19,10.23 L98.67,10.07 L98.14,10.00 L97.61,10.02 L97.08,10.13 L96.57,10.33 L96.08,10.61 L95.63,10.97 L95.22,11.40 L94.86,11.90 L94.56,12.45 L94.32,13.05 L94.14,13.68 L94.04,14.33 L94.00,15.00 L94.04,15.67 L94.14,16.32 L94.32,16.95 L94.56,17.55 L94.86,18.10 L95.22,18.60 L95.63,19.03 L96.08,19.39 L96.57,19.67 L97.08,19.87 L97.61,19.98 L98.14,20.00 L98.67,19.93 L99.19,19.77 L99.69,19.53 L100.16,19.21 L100.59,18.81 L100.97,18.35" stroke="currentColor" stroke-width="2.4"/><path d="M106.80,6.00 L106.80,20.00" stroke="currentColor" stroke-width="2.4"/><path d="M106.80,16.20 L112.80,10.00" stroke="currentColor" stroke-width="2.4"/><path d="M109.10,13.90 L113.20,20.00" stroke="currentColor" stroke-width="2.4"/></g><circle cx="12.00" cy="5.00" r="0.65" fill="currentColor"/><circle cx="20.00" cy="13.00" r="0.65" fill="currentColor"/><circle cx="12.00" cy="21.00" r="0.65" fill="currentColor"/><circle cx="4.00" cy="13.00" r="0.65" fill="currentColor"/><circle cx="10.20" cy="16.20" r="1.75" style="fill:var(--tt-accent,#c4512f)"/><circle cx="88.60" cy="6.90" r="1.87" style="fill:var(--tt-accent,#c4512f)"/></svg><small>WiFi clock</small></div><div id="name"></div></div></header>
<div class="wrap"><main>

<div id="home">
<section class="card now">
 <svg class="face" viewBox="0 0 200 200" aria-hidden="true">
  <circle cx="100" cy="100" r="95" fill="#fffaf0" stroke="#2b2118" stroke-width="5"/>
  <circle cx="100" cy="100" r="86" fill="none" stroke="#e3a92b" stroke-width="2"/>
  <g id="ticks"></g>
  <g font-family="Georgia,serif" font-size="20" font-weight="700" fill="#2b2118" text-anchor="middle">
   <text x="100" y="40">12</text><text x="166" y="107">3</text><text x="100" y="174">6</text><text x="34" y="107">9</text></g>
  <line id="hh" x1="100" y1="112" x2="100" y2="58" stroke="#2b2118" stroke-width="8" stroke-linecap="round"/>
  <line id="mh" x1="100" y1="114" x2="100" y2="30" stroke="#2b2118" stroke-width="5" stroke-linecap="round"/>
  <line id="sh" x1="100" y1="120" x2="100" y2="24" stroke="#c4512f" stroke-width="2.5" stroke-linecap="round"/>
  <circle cx="100" cy="100" r="6" fill="#c4512f" stroke="#2b2118" stroke-width="2"/>
 </svg>
 <div class="mute small">Your clock's hands should look like this</div>
 <div class="status"><i class="lamp" id="lamp"></i><span id="state">Connecting&hellip;</span></div>
 <div class="digital" id="local">--:--:--</div>
 <div class="mute small" id="date">&nbsp;</div>
 <div class="mini"><div><span>Battery</span><b id="mbat">-</b></div><div><span>Time checked</span><b id="msync">-</b></div><div><span>Chimes</span><b id="mchime">-</b></div></div>
 <div class="btns" id="phw" hidden><button class="go" id="bphone">Set to this phone&rsquo;s time</button></div>
 <div class="btns two"><button class="pri" id="bwiz">Set the hands</button><button class="go" id="bsync">Get the time</button></div>
 <div class="note small" id="win">&nbsp;</div>
</section>

<details class="card" id="cchime"><summary>Chimes</summary><div class="in"><form id="fchime" data-cfg>
 <p class="hint" id="nospk" hidden>No speaker chosen yet: <b>For the installer &rsaquo; Speaker</b>.</p>
 <label>Chime</label><div class="seg" role="radiogroup" aria-label="Chime">
  <label><input type="radio" name="chime_mode" value="0">Off</label>
  <label><input type="radio" name="chime_mode" value="1">Quarters</label>
  <label><input type="radio" name="chime_mode" value="2">Half hours</label>
  <label><input type="radio" name="chime_mode" value="3">Hours</label></div>
 <div data-on><label>Style</label><div class="seg" role="radiogroup" aria-label="Style">
  <label><input type="radio" name="chime_style" value="0">Melody</label>
  <label><input type="radio" name="chime_style" value="1">Strike</label>
  <label><input type="radio" name="chime_style" value="2">Spoken</label></div>
 <div class="hint" id="hstyle"></div>
 <div data-style="0"><label>Tune</label><div class="seg" role="radiogroup" aria-label="Tune">
  <label><input type="radio" name="chime_tune" value="0">Westminster</label>
  <label><input type="radio" name="chime_tune" value="1">Whittington</label></div></div>
 <div data-style="2"><label>Before the hour</label><div class="seg" role="radiogroup" aria-label="Before the hour">
  <label><input type="radio" name="spoken_music" value="0">Westminster</label>
  <label><input type="radio" name="spoken_music" value="1">Bells</label></div>
 <label>At the quarters</label><div class="seg" role="radiogroup" aria-label="At the quarters">
  <label><input type="radio" name="spoken_q" value="0">Speak</label>
  <label><input type="radio" name="spoken_q" value="1">Strike</label>
  <label><input type="radio" name="spoken_q" value="2">Silent</label></div></div>
 <label class="sw" data-style="0"><div><b>Count the hours</b><span>Ring the hour bell after the tune</span></div><span class="tog"><input type="checkbox" name="chime_strike"><i></i></span></label>
 <label class="sw" data-style="0"><div><b>Quarters you can tell apart</b><span>Longer pauses in the tune, then 1, 2 or 3 strokes</span></div><span class="tog"><input type="checkbox" name="qmarks"><i></i></span></label>
 </div>
 <label for="chime_vol">Volume <span id="volv" class="mute"></span></label><input type="range" id="chime_vol" name="chime_vol" min="0" max="100" step="5">
 <div class="two"><div><label for="quiet_from">Quiet from</label><select id="quiet_from" name="quiet_from"></select></div>
 <div><label for="quiet_to">Until</label><select id="quiet_to" name="quiet_to"></select></div></div>
 <div class="hint">No chimes or announcements at night (amrit vela still plays). The same hour twice: never quiet.</div>
 <div class="btns"><button class="pri" type="submit">Save</button><div class="two" data-on><button type="button" data-test="1">Hear a quarter</button><button type="button" data-test="4">Hear the hour</button></div></div>
</form></div></details>

<details class="card" id="cann"><summary>Announcements</summary><div class="in"><form id="fann" data-cfg>
 <label>Language</label><div class="seg" role="radiogroup" aria-label="Language">
  <label><input type="radio" name="lang" value="0">English</label>
  <label><input type="radio" name="lang" value="1">&#2602;&#2672;&#2588;&#2622;&#2604;&#2624;</label>
  <label><input type="radio" name="lang" value="2">&#2583;&#2625;&#2608;&#2606;&#2625;&#2582;&#2624;</label></div>
 <div class="hint" id="hlang"></div>
 <div data-lang="12" class="vp"><div id="vpst"></div><button type="button" id="bvpg">Get the voice</button></div>
 <label for="city">Your location <span class="mute">(for sunrise and sunset)</span></label>
 <select id="city"><option value="">Not set</option><option value="31.6340, 74.8723">Amritsar</option><option value="30.9010, 75.8573">Ludhiana</option>
 <option value="31.3260, 75.5762">Jalandhar</option><option value="30.3398, 76.3869">Patiala</option><option value="30.7333, 76.7794">Chandigarh</option>
 <option value="30.2110, 74.9455">Bathinda</option><option value="31.5143, 75.9115">Hoshiarpur</option><option value="28.6139, 77.2090">Delhi</option><option value="other">Other place&hellip;</option></select>
 <div id="locw" hidden><input id="loc" name="loc" placeholder="31.6340, 74.8723" inputmode="decimal" style="margin-top:8px" aria-label="Latitude, longitude">
 <div class="hint">In Google Maps, press and hold the spot, then copy the two numbers here.</div></div>
 <div class="hint" id="hsun"></div>
 <label class="sw" data-lang="0"><div><b>Sunrise and sunset</b><span>&ldquo;The sun has risen&rdquo;, &ldquo;The sun has set&rdquo;</span></div><span class="tog"><input type="checkbox" name="sun_en"><i></i></span></label>
 <label class="sw" data-lang="12"><div><b>Pehars</b><span>As each pehar begins: its number on the bell, then the voice</span></div><span class="tog"><input type="checkbox" name="pehars"><i></i></span></label>
 <label class="sw" data-lang="2"><div><b>Amrit vela</b><span>As the last pehar of the night begins, even in quiet hours</span></div><span class="tog"><input type="checkbox" name="amrit"><i></i></span></label>
 <label class="sw" data-lang="2"><div><b>So Dar Rehras</b><span>At sunset</span></div><span class="tog"><input type="checkbox" name="rehras"><i></i></span></label>
 <label class="sw" data-lang="2"><div><b>Kirtan Sohila</b><span>At bedtime</span></div><span class="tog"><input type="checkbox" name="sohila" id="sohila"><i></i></span></label>
 <div data-lang="2" id="sohw"><label for="sohila_t">Bedtime</label><input type="time" id="sohila_t" name="sohila_t"></div>
 <div class="hint" id="hann"></div>
 <div class="btns"><button class="pri" type="submit">Save</button><button type="button" data-test="20">Hear the next announcement</button></div>
 <details><summary class="mute small">Install a voice file from this phone</summary><input type="file" id="vpfile" accept=".pak"><div class="btns"><button type="button" id="bvpu">Upload</button></div></details>
</form></div></details>

<details class="card"><summary>WiFi</summary><div class="in"><form id="fwifi" data-cfg>
 <label class="sw"><div><b>Get the time over WiFi</b><span>Off where there is no WiFi: the clock keeps time by itself. Set it here with &ldquo;Set to this phone&rsquo;s time&rdquo; (join the clock&rsquo;s own WiFi: press the config button), or with the SET switch. Switched on from the clock&rsquo;s own WiFi, it closes that and joins yours.</span></div><span class="tog"><input type="checkbox" name="wifi"><i></i></span></label>
 <div class="btns"><button class="pri" type="submit">Save</button></div>
</form></div></details>

<details class="card"><summary>Time zone</summary><div class="in"><form id="ftime">
 <p class="mute small">The clock sets itself from the internet. It only needs to know where you are. Summer time changes by itself.</p>
 <label for="tz">Time zone</label><input id="tz" name="tz" autocomplete="off" autocapitalize="off" spellcheck="false">
 <div class="btns"><button type="button" class="sun" id="btzb">Use this phone&rsquo;s time zone</button><button class="pri" type="submit">Save</button></div>
</form></div></details>

<details class="card"><summary>Clock details</summary><div class="in"><div class="grid">
 <div class="stat"><span>Hands show</span><b id="hands">-</b></div>
 <div class="stat"><span>Correct time</span><b id="net">-</b></div>
 <div class="stat"><span>Time checked</span><b id="sync">-</b></div>
 <div class="stat"><span>Next check</span><b id="nsync">-</b></div>
 <div class="stat"><span>Battery</span><b id="batt">-</b></div>
 <div class="stat"><span>WiFi</span><b id="wifi">-</b></div>
 <div class="stat"><span>Board</span><b id="board">-</b></div>
 <div class="stat"><span>Time from</span><b id="tsrc">-</b></div>
 <div class="stat"><span>GPS</span><b id="gps">-</b></div>
 <div class="stat" id="pwrst"><span>Power</span><b id="pwr">-</b></div>
 <div class="stat" id="brunst" hidden><span>On battery</span><b id="brun">-</b></div>
 <div class="stat" id="xtst" hidden><span>Crystal</span><b id="xt">-</b></div>
</div>
 <form id="fname" data-cfg><label for="host">This clock&rsquo;s name</label>
 <input id="host" name="host" maxlength="31" autocomplete="off" autocapitalize="off" spellcheck="false">
 <div class="hint">Give each clock in the house its own name, like <b>kitchen</b>. Open this one at <b id="hosturl">-</b></div>
 <div class="btns"><button class="pri" type="submit">Save</button></div></form>
 <details class="card"><summary>Help: battery and the light</summary><div class="in">
 <h2 style="font-size:18px">Changing the battery</h2>
 <p class="small">Hold the button on the clock for 3 seconds until the light blinks fast, then let go. After three long flashes the hands stop where they are and it&rsquo;s safe to take the battery out. With the new battery in, the clock carries on from there and catches up by itself. Changed your mind? Press the button once to start the hands again.</p>
 <h2 style="margin-top:18px;font-size:18px">What the light on the board means</h2><div class="legend">
 <div><span class="led"></span>Off: all fine</div>
 <div><span class="led d"></span>Two blinks a second: this page is open</div>
 <div><span class="led s"></span>Short blink every 4 seconds: can&rsquo;t get the time, trying again</div>
 <div><span class="led w"></span>Short blink every 2 seconds: the hands are ahead, waiting for the time</div>
 <div><span class="led f"></span>Fast blinking: connecting to WiFi after you pressed the button, or button held 3 s (let go to prepare for a battery change)</div>
 <div><span class="led l"></span>Three long flashes after letting go: safe to change the battery</div>
 <div><span class="led on"></span>Steady: WiFi setup &ndash; join the TrueTick network</div>
 </div></div></details>
 <p class="small mute">Power log, one line per wake: <a href="/power.csv">power.csv</a> &middot; <a href="/power-old.csv">older</a></p>
</div></details>

<details class="card"><summary>For the installer</summary><div class="in">
 <p class="mute small">Settings for whoever built the clock. You won&rsquo;t normally need these.</p>

 <details class="card"><summary>Speaker</summary><div class="in"><form id="fspk" data-cfg>
  <label>Amplifier</label><div class="seg" role="radiogroup" aria-label="Amplifier">
   <label><input type="radio" name="chime_out" value="0">None</label>
   <label><input type="radio" name="chime_out" value="1">I2S amp</label>
   <label id="sdac"><input type="radio" name="chime_out" value="2">DAC amp</label></div>
  <div class="hint">The amplifier fitted inside the clock: MAX98357A is I2S, PAM8302 is DAC. None turns all sound off.</div>
  <label class="sw"><div><b>Spoken help</b><span>Short spoken tips when you press the buttons</span></div><span class="tog"><input type="checkbox" name="voice"><i></i></span></label>
  <label class="sw" id="ramp" hidden><div><b>Amp switched by its SD pin</b><span>Only for a minimum board built without Q4 (JP4 and JP5 set the other way). Leave off for the standard build</span></div><span class="tog"><input type="checkbox" name="amp_hi"><i></i></span></label>
  <div class="btns"><button class="pri" type="submit">Save</button></div></form></div></details>

 <details class="card"><summary>Time server</summary><div class="in"><form id="fntp">
  <label for="ntp">NTP server</label><input id="ntp" name="ntp" autocomplete="off" autocapitalize="off" spellcheck="false">
  <div class="hint">time.google.com, time.cloudflare.com and pool.ntp.org are tried if this one doesn&rsquo;t answer.</div>
  <div class="btns"><button class="pri" type="submit">Save</button></div></form></div></details>

 <details class="card"><summary>Movement</summary><div class="in"><form id="fmove" data-cfg>
  <div class="two"><div><label for="norm_ms">Tick pulse (ms)</label><input type="number" id="norm_ms" name="norm_ms" min="1" max="59" inputmode="numeric"></div>
  <div><label for="norm_duty">Tick strength (%)</label><input type="number" id="norm_duty" name="norm_duty" min="10" max="95" inputmode="numeric"></div></div>
  <div class="two"><div><label for="fwd_ms">Fast pulse (ms)</label><input type="number" id="fwd_ms" name="fwd_ms" min="1" max="59" inputmode="numeric"></div>
  <div><label for="fwd_duty">Fast strength (%)</label><input type="number" id="fwd_duty" name="fwd_duty" min="10" max="95" inputmode="numeric"></div></div>
  <label>Fast-forward speed</label><div class="seg">
   <label><input type="radio" name="fwd_rate" value="2">2/s</label><label><input type="radio" name="fwd_rate" value="4">4/s</label><label><input type="radio" name="fwd_rate" value="8">8/s</label></div>
  <div class="hint">Slower if fast-forward skips or stutters.</div>
  <label for="tol">Correct the hands when off by (s)</label><input type="number" id="tol" name="tol" min="1" max="59" inputmode="numeric">
  <label class="sw"><div><b>Run backwards when ahead</b><span>Off: stop and wait (recommended)</span></div><span class="tog"><input type="checkbox" name="allow_rev"><i></i></span></label>
  <div class="btns"><button class="pri" type="submit">Save</button></div></form></div></details>

 <details class="card"><summary>Battery &amp; warning hands</summary><div class="in"><form id="fstat" data-cfg>
  <div class="two"><div><label for="boost_mv">Boost below (mV)</label><input type="number" id="boost_mv" name="boost_mv" min="0" max="6000" inputmode="numeric"></div>
  <div><label for="boost_pct">Boost by (%)</label><input type="number" id="boost_pct" name="boost_pct" min="0" max="50" inputmode="numeric"></div></div>
  <label for="park_mv">Park at 12:00 below (mV)</label><input type="number" id="park_mv" name="park_mv" min="0" max="6000" inputmode="numeric">
  <div class="hint">On a weak battery the pulses get longer; weaker still, the clock stops at 12:00:00 so it restarts from a known place. 0 turns it off.</div>
  <label for="fault_hours">Show lost time signal with the hands after</label>
  <select id="fault_hours" name="fault_hours"><option value="0">Never</option><option value="12">12 hours</option><option value="24">24 hours</option><option value="48">48 hours</option></select>
  <div class="hint">Hands stop at <b>:55</b> with no WiFi, or <b>:50</b> with no time server, and catch up when it&rsquo;s back.</div>
  <label class="sw" id="rretro" hidden><div><b>Hand-set controls fitted</b><span>SET switch and digit buttons. Leave off if they aren&rsquo;t wired: loose pins read as SET or OFF</span></div><span class="tog"><input type="checkbox" name="retro"><i></i></span></label>
  <div class="btns"><button class="pri" type="submit">Save</button></div></form></div></details>

 <details class="card" id="cpwr" hidden><summary>Power &amp; GPS</summary><div class="in"><form id="fpwr" data-cfg>
  <label for="gps_mode">Time from GPS</label>
  <select id="gps_mode" name="gps_mode"><option value="1">When WiFi or the time server fails</option><option value="2">Always (no WiFi needed)</option><option value="0">Never (GPS off)</option></select>
  <div class="hint">GPS needs a view of the sky: up to 3 minutes for a first fix, seconds after that. With <b>Always</b> the clock never joins WiFi on its own, so it can&rsquo;t update its firmware; this page still uses WiFi.</div>
  <label for="batt_mah">Battery capacity (mAh)</label><input type="number" id="batt_mah" name="batt_mah" min="100" max="20000" inputmode="numeric">
  <div class="hint">For the days-left estimate. An 18650 cell holds about 2500&ndash;3500 mAh; the figure is printed on it.</div>
  <div class="hint"><b>PWR button</b>: a short press opens this page. Hold it 2 seconds and the hands stop and their place is saved; keep holding to 6 seconds and the board switches off. Press it again to switch on: the hands carry on from where they stopped.</div>
  <div class="btns"><button class="pri" type="submit">Save</button></div></form></div></details>

 <details class="card"><summary>Firmware</summary><div class="in">
  <div class="grid"><div class="stat"><span>Installed</span><b id="fwv">-</b></div><div class="stat"><span>Latest release</span><b id="fwl">-</b></div></div>
  <div class="hint" id="fws"></div>
  <div class="btns two"><button type="button" id="bfwc">Check for updates</button><button type="button" class="pri" id="bfwi" disabled>Install</button></div>
  <form id="fupd" data-cfg>
  <label for="repo">GitHub repository</label><input id="repo" name="repo" placeholder="owner/truetick" autocomplete="off" autocapitalize="off" spellcheck="false">
  <div class="hint">Also where the Punjabi and Gurmukhi voices are downloaded from.</div>
  <label class="sw"><div><b>Update automatically</b><span>Once a day, after a time check</span></div><span class="tog"><input type="checkbox" name="auto_update"><i></i></span></label>
  <div class="btns"><button class="pri" type="submit">Save</button></div></form>
  <label for="fwfile">Install from a file</label><input type="file" id="fwfile" accept=".bin">
  <div class="btns"><button type="button" id="bupl">Upload</button></div>
  <div class="hint" id="uplp">The clock remembers the hand position and restarts into the new firmware.</div>
 </div></details>
</div></details>

</div>

<section class="card" id="wiz" hidden>
 <div class="dots" id="dots"><i></i><i></i></div>
 <div class="step"><div class="stepno">Step 1 of 2</div><h2>Stop the clock</h2><div class="pic">&#9208;</div>
  <p>The hands stop so you can read them exactly.</p>
  <div class="btns"><button class="pri" data-go="pause">Stop the clock</button></div></div>
 <div class="step"><div class="stepno">Step 2 of 2</div><h2>What do the hands show?</h2>
  <div class="big-select"><select id="wh" aria-label="Hour"></select><b>:</b><select id="wm" aria-label="Minute"></select><b>:</b><select id="ws" aria-label="Second"></select></div>
  <p class="mute small">This is where the clock thinks the hands are. If the dial shows something else, change it to match, then start.</p>
  <div class="btns"><button class="go" data-go="start">Start the clock</button></div></div>
 <div class="step"><h2>All done!</h2><div class="pic">&#10004;</div>
  <p>The clock now hurries or waits until it shows the right time, then keeps it by itself.</p>
  <p class="mute small">Second hand a little early or late afterwards? Nudge it:</p>
  <div class="btns two"><button data-hand="minus">1 second fast</button><button data-hand="plus">1 second slow</button></div>
  <div class="btns"><button class="pri" data-close>Back</button></div></div>
 <div class="btns" id="wcancel"><button data-cancel>Cancel</button></div>
</section>

<footer id="foot">&nbsp;</footer>
</main></div>
<div id="toast" role="status" aria-live="polite"></div>
<script>
const $=id=>document.getElementById(id),Q=(s,r=document)=>r.querySelectorAll(s);
let lastMsg=0,cfg={},st={},step=0,wizPaused=false;
function toast(t,err){const e=$('toast');e.textContent=t;e.className='show'+(err?' err':'');clearTimeout(e._t);e._t=setTimeout(()=>e.className='',3800)}
function ago(s){if(s<0)return'not yet';if(s<90)return s+' s ago';if(s<5400)return Math.round(s/60)+' min ago';return Math.round(s/3600)+' h ago'}
function dur(s){if(s<90)return s+' s';if(s<5400)return Math.round(s/60)+' min';return (s/3600).toFixed(1)+' h'}
function segs(){for(const l of Q('.seg label'))l.classList.toggle('on',l.querySelector('input').checked);
 const v=n=>(Q('[name='+n+']:checked')[0]||{}).value||'0';
 const sty=v('chime_style'),lg=v('lang'),on=v('chime_mode')!='0';
 for(const d of Q('[data-style]'))d.hidden=!on||d.dataset.style!=sty;
 for(const d of Q('[data-on]'))d.hidden=!on;
 for(const d of Q('[data-lang]'))d.hidden=!d.dataset.lang.includes(lg);
 if(lg=='2'&&!$('sohila').checked)$('sohw').hidden=true;
 $('locw').hidden=$('city').value!='other';
 $('nospk').hidden=cfg.chime_out!==0;
 $('hlang').textContent=['Spoken time in English.','Punjabi time, as people say it: “ਦੁਪਹਿਰ ਦੇ ਸਵਾ ਦੋ ਵੱਜੇ ਨੇ”, and the eight pehars from sunrise and sunset.','Time in Gurmukhi with Gurbani words, the eight pehars, and reminders for amrit vela, Rehras and Sohila.'][lg];
 $('hstyle').textContent=['The tune at the quarters, then the hours on the hour bell.','1, 2 or 3 light strokes at the quarters, the hours on the hour bell.','Music, then the time spoken: “It’s five o’clock”. At the quarters a soft bell and “It’s quarter past five”, the quarter strokes, or nothing.'][sty]}
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
async function post(url,data,quiet,btn){
 if(btn){if(btn.disabled)return false;btn.disabled=true}
 try{const r=await fetch(url,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(data)});
  const j=await r.json().catch(()=>({ok:r.ok}));if(!r.ok||!j.ok){toast(j.error||'That didn\'t work, please try again',1);return false}
  if(j.msg&&!quiet)toast(j.msg);setTimeout(refresh,600);return true}
 catch(e){toast('Can\'t reach the clock',1);return false}
 finally{if(btn)btn.disabled=false}}
function defined(o){for(const k in o)if(o[k]===undefined)delete o[k];return o}
function dirty(f,on){const b=f.querySelector('[type=submit]');if(b){b.classList.toggle('dirty',on);b.textContent=on?'Save changes':'Save'}f._dirty=on}
(function(){let t='';for(let i=0;i<60;i++){const a=i*6*Math.PI/180,r1=i%5?82:76,w=i%5?1.5:3.5;
 t+=`<line x1="${100+r1*Math.sin(a)}" y1="${100-r1*Math.cos(a)}" x2="${100+86*Math.sin(a)}" y2="${100-86*Math.cos(a)}" stroke="#2b2118" stroke-width="${w}"/>`}$('ticks').innerHTML=t})();
function setHands(s){const p=(s||'').split(':').map(Number);if(p.length<3||p.some(isNaN))return;
 const [h,m,x]=p;$('hh').setAttribute('transform',`rotate(${(h%12)*30+m/2} 100 100)`);
 $('mh').setAttribute('transform',`rotate(${m*6+x/10} 100 100)`);$('sh').setAttribute('transform',`rotate(${x*6} 100 100)`)}
function friendly(j){const s=j.state||'';
 if(s=='Running')return['Your clock is on time','ok'];
 if(/^Catching up/.test(s))return['Catching up to the right time','warn'];
 if(/^Waiting/.test(s))return['Clock is ahead – waiting for the right time','warn'];
 if(s=='Paused')return[j.offline?'Waiting for the time – press “Set to this phone’s time”':'Clock is stopped','warn'];
 if(/^Setting/.test(s))return[s,'warn'];
 if(/battery change/.test(s))return['Ready – you can change the battery now','warn'];
 if(/^Moving/.test(s))return['Moving the second hand','warn'];
 if(/no WiFi/.test(s))return['Can\'t reach WiFi – hands parked at :55','bad'];
 if(/no time server/.test(s))return['Can\'t get the time – hands parked at :50','bad'];
 return[s,j.level=='ok'?'ok':j.level]}
async function refresh(){
 try{const j=await(await fetch('/status.json',{cache:'no-store'})).json();st=j;
  const [txt,lv]=friendly(j);$('state').textContent=txt;$('lamp').className='lamp '+(lv=='ok'?'':lv);
  $('name').textContent=j.name;setHands(j.hands);
  $('local').textContent=j.local||'--:--:--';$('date').textContent=j.local?(j.date+' · '+j.zone):'Getting the time…';
  $('hands').textContent=j.hands;$('net').textContent=j.net;
  $('sync').textContent=ago(j.last_sync_s>=0?j.last_sync_s:j.time_source_age_s)+(j.last_sync_s>=0&&!j.last_sync_ok?' (failed)':'');
  $('nsync').textContent=(j.sync_fails?'retry in ':'in ')+dur(j.next_sync_s);
  $('batt').textContent=(j.battery_mv==null?'not measured':(j.battery_mv/1000).toFixed(2)+' V')+(j.battery_pct>=0?', about '+j.battery_pct+'%':'')+
   (j.battery_days>0?', '+j.battery_days+' days left':'')+(j.boost?', boosted':'');
  $('mbat').textContent=j.power=='usb'?(j.charging?'Charging':'USB'):j.battery_pct>=0?j.battery_pct+'%'+(j.battery_days>0?' · '+j.battery_days+' d':''):
   j.battery_mv!=null?(j.battery_mv/1000).toFixed(2)+' V':'-';
  const sy=j.last_sync_s>=0?j.last_sync_s:j.time_source_age_s;   // last_sync_s restarts with each wake; the time source's age doesn't
  $('msync').textContent=sy<0?'not yet':(j.last_sync_s>=0&&!j.last_sync_ok?'failed, ':'')+ago(sy);
  $('mchime').textContent=!j.chime||!j.chime_mode?'Off':j.quiet_now?'Quiet now':['','Quarters','Half hours','Hours'][j.chime_mode]||'On';
  const vl=+((Q('[name=lang]:checked')[0]||{}).value||0);
  const have=j.vpack==vl;
  $('vpst').textContent=j.vp_state||(have?'Voice installed ('+j.vpack_kb+' KB).':j.vpack>0?'The other Punjabi voice is installed. Get this one to replace it.':'This voice needs a download of about 100 KB.');
  $('bvpg').textContent=have?'Download it again':'Get the voice';$('bvpg').classList.toggle('pri',!have);
  $('hsun').textContent=j.sun?'Today: sunrise '+j.sun.rise+', sunset '+j.sun.set+'.':'';
  $('hann').textContent=j.sun_next?'Next announcement at '+j.sun_next+'.':vl>0||cfg.sun_en?(j.sun?'':'Choose your location to hear these.'):'';
  $('tsrc').textContent=j.time_source+(j.time_source_age_s>=0?', '+ago(j.time_source_age_s):'');
  $('gps').textContent=j.gps||'-';
  $('board').textContent=j.board_name||j.board||'-';
  $('phw').hidden=!j.offline;$('bsync').hidden=!!j.offline;
  $('pwrst').hidden=j.power==null;$('rretro').hidden=j.board=='tbeam';$('ramp').hidden=j.board!=='xtal';$('sdac').hidden=j.dac===false;$('cpwr').hidden=j.power==null;
  if(j.power!=null)$('pwr').textContent=(j.power=='usb'?'USB':'Battery')+(j.charging?', charging '+Math.abs(j.battery_ma)+' mA':
   j.battery_ma==null?', no battery':j.battery_ma<0?', using '+(-j.battery_ma)+' mA from the battery':j.power=='usb'?', battery full':', '+j.battery_ma+' mA');
  $('xtst').hidden=!j.xtal_trim;if(j.xtal_trim)$('xt').textContent=j.xtal_trim;
  $('brunst').hidden=!j.battery_run;
  if(j.battery_run){const r=j.battery_run;$('brun').textContent=r.hours==null?'measuring since the last wake':(r.running?'':'last run: ')+r.hours.toFixed(1)+' h, '+r.mah.toFixed(1)+' mAh, average '+r.avg_ma.toFixed(2)+' mA'+(r.est_days>0?' → about '+r.est_days+' days on '+r.capacity_mah+' mAh':'')}
  $('hosturl').textContent='http://'+j.host+'.local';if(!cfg.host)$('host').placeholder=j.host;
  $('wifi').textContent=j.ssid?(j.ssid+(j.rssi>-67?' (good)':j.rssi>-80?' (fair)':' (weak)')):'-';
  $('win').innerHTML=j.window_s<0?'This page is always on (test build).':j.jumper?'Stay-awake jumper fitted: the clock doesn\'t sleep and this page stays on. Remove it to save the battery.':
   'This page closes in <b>'+dur(Math.max(0,j.window_s))+'</b> to save the battery. To open it again, press the '+(j.board=='tbeam'?'<b>middle button</b> on the board.':'<b>config button</b> on the clock (BOOT on the board).');
  $('fwv').textContent=j.version+' ('+j.variant+')';$('fwl').textContent=j.fw_latest||'-';$('fws').textContent=j.fw_state;$('bfwi').disabled=!j.fw_available;
  $('foot').textContent='TrueTick v'+j.version+' · '+j.profile+' · '+(j.timebase||'')+' · '+j.ip;
  document.querySelectorAll('.stat b').forEach(b=>b.classList.toggle('sm',b.textContent.length>18));  // long values: smaller, wrapped
  if(lastMsg&&j.msg_id!=lastMsg&&j.msg&&$('wiz').hidden)toast(j.msg,/fail/i.test(j.msg));lastMsg=j.msg_id;
 }catch(e){$('state').textContent='Can\'t reach the clock';$('lamp').className='lamp bad'}}
function fill(){
 for(const f of Q('form[data-cfg]')){if(f._dirty)continue;for(const el of f.elements){if(!el.name||!(el.name in cfg))continue;
  if(el.type=='checkbox')el.checked=!!cfg[el.name];else if(el.type=='radio')el.checked=String(cfg[el.name])==el.value;else el.value=cfg[el.name]}
  if(f.id=='fann'){const c=$('city');c.value=[...c.options].some(o=>o.value==cfg.loc)?cfg.loc:cfg.loc?'other':''}}
 if(!$('ftime')._dirty&&cfg.tz!=null)$('tz').value=cfg.tz;if(!$('fntp')._dirty&&cfg.ntp!=null)$('ntp').value=cfg.ntp;
 $('volv').textContent=$('chime_vol').value+'%';segs()}
async function loadCfg(n=0){try{const r=await fetch('/config.json',{cache:'no-store'});if(!r.ok)throw 0;cfg=await r.json();fill()}catch(e){if(n<5)setTimeout(()=>loadCfg(n+1),2000)}}
for(const s of ['quiet_from','quiet_to']){const e=$(s);for(let h=0;h<24;h++)e.add(new Option((h%12||12)+(h<12?' am':' pm'),h))}
for(let h=1;h<=12;h++)$('wh').add(new Option(h,h));for(let m=0;m<60;m++){$('wm').add(new Option(String(m).padStart(2,'0'),m));$('ws').add(new Option(String(m).padStart(2,'0'),m))}
$('chime_vol').oninput=e=>$('volv').textContent=e.target.value+'%';
document.addEventListener('change',e=>{if(e.target.type=='radio'||e.target.type=='checkbox')segs()});
for(const f of Q('form'))f.addEventListener('input',e=>{if(e.target.type!='file')dirty(f,true)});
$('btzb').onclick=()=>{try{const z=Intl.DateTimeFormat().resolvedOptions().timeZone;$('tz').value=z;dirty($('ftime'),true);toast(z+' – now press Save')}catch(e){toast('Not available on this phone',1)}};
async function saveForm(f,quiet){const d={};
 for(const el of f.elements){if(!el.name||el.type=='file')continue;if(el.type=='checkbox')d[el.name]=el.checked?1:0;else if(el.type=='radio'){if(el.checked)d[el.name]=el.value}else d[el.name]=el.value}
 if(!await post('/config',d,quiet,f.querySelector('[type=submit]')))return false;dirty(f,false);setTimeout(loadCfg,900);return true}
for(const f of Q('form[data-cfg]'))f.onsubmit=e=>{e.preventDefault();saveForm(f)};
async function saveTime(f,d){if(await post('/time',defined(d),0,f.querySelector('[type=submit]'))){dirty(f,false);setTimeout(loadCfg,900)}}
$('ftime').onsubmit=e=>{e.preventDefault();saveTime($('ftime'),{tz:$('tz').value.trim()})};
$('fntp').onsubmit=e=>{e.preventDefault();saveTime($('fntp'),{ntp:$('ntp').value.trim()})};
$('bsync').onclick=e=>post('/sync',{},0,e.currentTarget);
$('bphone').onclick=e=>{let z='';try{z=Intl.DateTimeFormat().resolvedOptions().timeZone||''}catch(x){}post('/phonetime',{ms:Date.now(),tz:z},0,e.currentTarget)};
$('bfwc').onclick=e=>post('/fw/check',{},0,e.currentTarget);
$('bfwi').onclick=e=>{if(confirm('Install the update now? The clock restarts and then catches up.'))post('/fw/install',{},0,e.currentTarget)};
$('bupl').onclick=e=>{const f=$('fwfile').files[0],b=e.currentTarget;if(!f){toast('Choose a .bin file first',1);return}if(b.disabled)return;b.disabled=true;
 const x=new XMLHttpRequest(),fd=new FormData();fd.append('firmware',f,f.name);x.onloadend=()=>b.disabled=false;
 x.upload.onprogress=e=>{if(e.lengthComputable)$('uplp').textContent='Uploading '+Math.round(100*e.loaded/e.total)+'%'};
 x.onload=()=>{let j={};try{j=JSON.parse(x.responseText)}catch(e){}if(x.status==200&&j.ok){$('uplp').textContent='Installed. Restarting – reload in 20 s';toast('Firmware installed, restarting')}else{$('uplp').textContent='Upload failed';toast(j.error||'Upload failed',1)}};
 x.onerror=()=>toast('Upload failed',1);x.open('POST','/update');x.send(fd)};
for(const b of Q('[data-hand]'))b.onclick=()=>post('/hands',{a:b.dataset.hand},!$('wiz').hidden,b);
// Hear: unsaved changes in the card are saved first, so what plays is what's on the screen
for(const b of Q('[data-test]'))b.onclick=async()=>{const f=b.form;if(b.disabled)return;
 if(f&&f._dirty){b.disabled=true;const ok=await saveForm(f,1);if(ok)await sleep(1500);b.disabled=false;if(!ok)return}
 post('/chime/test',{q:b.dataset.test},0,b)};
$('city').onchange=e=>{const v=e.target.value;if(v=='other'){$('locw').hidden=false;$('loc').focus()}else $('loc').value=v;segs()};
$('bvpu').onclick=e=>{const f=$('vpfile').files[0],b=e.currentTarget;if(!f){toast('Choose a .pak file first',1);return}if(b.disabled)return;b.disabled=true;
 const x=new XMLHttpRequest(),fd=new FormData();fd.append('voice',f,f.name);
 x.upload.onprogress=e=>{if(e.lengthComputable)b.textContent='Uploading '+Math.round(100*e.loaded/e.total)+'%'};
 x.onloadend=()=>{b.disabled=false;b.textContent='Upload'};
 x.onload=()=>{let j={};try{j=JSON.parse(x.responseText)}catch(e){}toast(x.status==200&&j.ok?(j.msg||'Installing the voice...'):(j.error||'Upload failed'),!(x.status==200&&j.ok));refresh()};
 x.onerror=()=>toast('Upload failed',1);x.open('POST','/voice/upload');x.send(fd)};
$('bvpg').onclick=e=>post('/voice/get',{lang:(Q('[name=lang]:checked')[0]||{}).value||0},0,e.currentTarget);
// Set-the-hands wizard
function show(n){step=n;Q('#wiz .step').forEach((s,i)=>s.classList.toggle('on',i==n));Q('#dots i').forEach((d,i)=>d.classList.toggle('on',i<=n));
 $('wcancel').hidden=n>=2;$('dots').hidden=n>=2;scrollTo(0,0)}
function openWiz(on){$('home').hidden=on;$('wiz').hidden=!on;if(on){wizPaused=false;show(0)}else scrollTo(0,0)}
$('bwiz').onclick=()=>openWiz(true);
for(const b of Q('[data-close]'))b.onclick=()=>openWiz(false);
for(const b of Q('[data-cancel]'))b.onclick=async()=>{if(wizPaused)await post('/hands',{a:'resume'},1);openWiz(false)};
Q('[data-go=pause]')[0].onclick=async()=>{if(await post('/hands',{a:'pause'},1)){wizPaused=true;show(1)}};
Q('[data-go=start]')[0].onclick=async()=>{
 const p2=v=>String(v).padStart(2,'0'),c=p2(+$('wh').value%12)+p2($('wm').value)+p2($('ws').value);
 if(!await post('/time',{clock:c},1))return;
 await sleep(1200);
 if(!await post('/hands',{a:'resume'},1))return;
 wizPaused=false;show(2)};
// Pre-select the hour/minute the clock thinks the hands show
const _show=show;show=n=>{if(n==1&&st.hands){const p=st.hands.split(':').map(Number);$('wh').value=(p[0]%12)||12;$('wm').value=p[1];$('ws').value=p[2]}_show(n)};
loadCfg();refresh();setInterval(refresh,2000);
</script></body></html>
)HTML";

// ------------------------------------------------------------------------------------------
static void send_ok(AsyncWebServerRequest* req, const char* msg) {
  req->send(200, "application/json", String("{\"ok\":true,\"msg\":") + (msg ? json_str(msg) : String("null")) + "}");
}
static void send_err(AsyncWebServerRequest* req, int code, const char* err) {
  req->send(code, "application/json", String("{\"ok\":false,\"error\":") + json_str(err) + "}");
}

static int int_param(AsyncWebServerRequest* req, const char* name, int def) {
  return req->hasParam(name, true) ? req->getParam(name, true)->value().toInt() : def;
}

static void handle_time(AsyncWebServerRequest* req) {
  String tz = req->hasParam("tz", true) ? req->getParam("tz", true)->value() : String(param_tz);
  String ntp = req->hasParam("ntp", true) ? req->getParam("ntp", true)->value() : String(param_url);
  String clk = req->hasParam("clock", true) ? req->getParam("clock", true)->value() : String("");
  tz.trim(); ntp.trim(); clk.trim();
  int hh, mm, ss;
  if (!valid_chars(tz, "_+-/:<>,.", sizeof(pending_tz))) { send_err(req, 400, "That timezone isn't valid"); return; }
  if (!valid_chars(ntp, ".-", sizeof(pending_ntp))) { send_err(req, 400, "That NTP server name isn't valid"); return; }
  if (clk.length() && !parse_clock_face(clk.c_str(), hh, mm, ss)) { send_err(req, 400, "Enter the hands' time as HHMMSS"); return; }
  if (pending_save) { send_err(req, 503, "Busy, try again"); return; }
  strlcpy(pending_tz, tz.c_str(), sizeof(pending_tz));
  strlcpy(pending_ntp, ntp.c_str(), sizeof(pending_ntp));
  strlcpy(pending_clock, clk.c_str(), sizeof(pending_clock));
  pending_save = true;
  send_ok(req, clk.length() ? "Setting the hands..." : "Saving...");
}

// ---- Voice pack: download from the GitHub release, or upload --------------------------------
#define VOICE_PACK_TMP "/voice.tmp"
static volatile int vp_want = LANG_PA;

// Room for a new pack of `len` bytes (0 = unknown), once its header has been checked: the old pack's space
// counts as free (it is replaced), then the power log goes as needed (the file system is 192 KB). Nothing is
// deleted unless the new one then fits with POWER_LOG_RESERVE left over.
static bool vp_make_room(size_t len) {
  FILESYS.remove(VOICE_PACK_TMP);
  auto size_of = [](const char* p) { File f = FILESYS.open(p, "r"); size_t n = f ? f.size() : 0; if (f) f.close(); return n; };
  size_t pack = size_of(VOICE_PACK), olog = size_of(POWER_LOG_OLD), log = size_of(POWER_LOG);
  size_t used = FILESYS.usedBytes(), total = FILESYS.totalBytes(), need = len + 8192 + POWER_LOG_RESERVE;
  debug("vp_make_room(): %u bytes wanted, %u of %u used (pack %u, logs %u + %u)", (unsigned)len, (unsigned)used, (unsigned)total,
        (unsigned)pack, (unsigned)log, (unsigned)olog);
  if (len && used - pack - olog - log + need > total) return false;     // won't fit even with the logs gone
  vp_lang = -1; vp_rate = 0; vp_size = 0;
  FILESYS.remove(VOICE_PACK);
  if (len && used - pack + need > total) FILESYS.remove(POWER_LOG_OLD);
  if (len && used - pack - olog + need > total) FILESYS.remove(POWER_LOG);
  return true;
}

// Check the uploaded or downloaded file and put it in place (main loop only)
static bool vp_install_tmp() {
  File f = FILESYS.open(VOICE_PACK_TMP, "r");
  VpHeader h;
  bool ok = f && f.read((uint8_t*)&h, sizeof(h)) == sizeof(h) && vp_header_ok(h) && f.size() >= sizeof(h) + h.count * 8UL;
  if (f) f.close();
  if (!ok) { FILESYS.remove(VOICE_PACK_TMP); vp_check(); return false; }
  FILESYS.remove(VOICE_PACK);
  FILESYS.rename(VOICE_PACK_TMP, VOICE_PACK);
  vp_check();
  debug("voice pack: language %d, %u bytes, %d Hz", vp_lang, (unsigned)vp_size, vp_rate);
  if (vp_lang < 0) FILESYS.remove(VOICE_PACK);
  return vp_lang >= 0;
}

static void vp_download(int lang) {
  vp_state[0] = 0;
  vp_busy = true;
  struct Done { ~Done() { vp_busy = false; } } done;
  if (!valid_repo(param_repo)) { strlcpy(vp_state, "Set the GitHub repository first (Firmware)", sizeof(vp_state)); set_msg(vp_state); return; }
  if (!WiFi.isConnected()) { strlcpy(vp_state, "No WiFi", sizeof(vp_state)); set_msg(vp_state); return; }
  String url = String("https://github.com/") + param_repo + "/releases/latest/download/voice-" + (lang == LANG_GU ? "gu" : "pa") + ".pak";
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  if (!http.begin(client, url)) { strlcpy(vp_state, "Can't reach GitHub", sizeof(vp_state)); set_msg(vp_state); return; }
  http.setUserAgent("TrueTick-clock");
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(15000);
  int rc = http.GET();
  int len = http.getSize();
  debug("vp_download(): %s -> %d, %d bytes", url.c_str(), rc, len);
  if (rc != 200 || len <= 0) {
    snprintf(vp_state, sizeof(vp_state), rc == 404 ? "This voice isn't in the latest release yet" : "Download failed (HTTP %d)", rc);
    http.end(); set_msg(vp_state); return;
  }
  WiFiClient* stream = http.getStreamPtr();
  static uint8_t buf[1024];
  // The header first: nothing on the clock is touched for a reply that isn't a voice pack
  VpHeader h;
  uint32_t last = millis();
  int hn = 0;
  while (hn < (int)sizeof(h) && millis() - last < 15000) {
    if (stream->available()) hn += stream->readBytes((uint8_t*)&h + hn, sizeof(h) - hn);
    else if (!stream->connected()) break;
    else delay(5);
  }
  if (hn != (int)sizeof(h) || !vp_header_ok(h)) { strlcpy(vp_state, "The downloaded file isn't a voice", sizeof(vp_state)); http.end(); set_msg(vp_state); return; }
  if (!vp_make_room(len)) { strlcpy(vp_state, "Not enough space for the voice", sizeof(vp_state)); http.end(); set_msg(vp_state); return; }
  File f = FILESYS.open(VOICE_PACK_TMP, "w");
  if (!f || f.write((uint8_t*)&h, sizeof(h)) != sizeof(h)) { if (f) f.close(); strlcpy(vp_state, "Can't write the file", sizeof(vp_state)); http.end(); set_msg(vp_state); return; }
  int got = sizeof(h);
  last = millis();
  const char* fail = nullptr;
  while (got < len) {
    size_t avail = stream->available();
    if (avail) {
      size_t n = stream->readBytes(buf, min(avail, sizeof(buf)));
      if (f.write(buf, n) != n) { fail = "not enough space"; break; }
      got += n;
      last = millis();
      snprintf(vp_state, sizeof(vp_state), "Getting the voice: %d%%", got * 100 / len);
    } else if (!stream->connected()) { fail = "connection closed"; break; }
    else if (millis() - last > 20000) { fail = "download stalled"; break; }
    else delay(2);
  }
  f.close();
  http.end();
  if (fail) { FILESYS.remove(VOICE_PACK_TMP); snprintf(vp_state, sizeof(vp_state), "Download failed: %s", fail); }
  else if (!vp_install_tmp()) strlcpy(vp_state, "The downloaded file isn't a voice", sizeof(vp_state));
  else strlcpy(vp_state, vp_lang == cparams.lang ? "Voice installed" : "Voice installed. Choose it and press Save", sizeof(vp_state));
  set_msg(vp_state);
}

static void handle_config(AsyncWebServerRequest* req) {
  if (pending_params) { send_err(req, 503, "Busy, try again"); return; }
  ClockParams c = cparams;
  c.norm_ms = int_param(req, "norm_ms", c.norm_ms);
  c.norm_duty = int_param(req, "norm_duty", c.norm_duty);
  c.fwd_ms = int_param(req, "fwd_ms", c.fwd_ms);
  c.fwd_duty = int_param(req, "fwd_duty", c.fwd_duty);
  c.fwd_rate = int_param(req, "fwd_rate", c.fwd_rate);
  c.tol = int_param(req, "tol", c.tol);
  c.allow_rev = int_param(req, "allow_rev", c.allow_rev);
  c.boost_pct = int_param(req, "boost_pct", c.boost_pct);
  c.boost_mv = int_param(req, "boost_mv", c.boost_mv);
  c.park_mv = int_param(req, "park_mv", c.park_mv);
  c.chime_out = int_param(req, "chime_out", c.chime_out);
  c.chime_tune = int_param(req, "chime_tune", c.chime_tune);
  c.chime_vol = int_param(req, "chime_vol", c.chime_vol);
  c.chime_mode = int_param(req, "chime_mode", c.chime_mode);
  c.chime_strike = int_param(req, "chime_strike", c.chime_strike);
  c.chime_style = int_param(req, "chime_style", c.chime_style);
  c.spoken_music = int_param(req, "spoken_music", c.spoken_music);
  c.spoken_q = int_param(req, "spoken_q", c.spoken_q);
  c.voice = int_param(req, "voice", c.voice);
  c.quiet_from = int_param(req, "quiet_from", c.quiet_from);
  c.quiet_to = int_param(req, "quiet_to", c.quiet_to);
  c.fault_hours = int_param(req, "fault_hours", c.fault_hours);
  c.gps_mode = int_param(req, "gps_mode", c.gps_mode);
  c.batt_mah = int_param(req, "batt_mah", c.batt_mah);
  c.retro = int_param(req, "retro", c.retro);
  c.amp_hi = int_param(req, "amp_hi", c.amp_hi);
  c.sweep = int_param(req, "sweep", c.sweep);
  c.wiggle = int_param(req, "wiggle", c.wiggle);
  c.auto_update = int_param(req, "auto_update", c.auto_update);
  c.wifi = int_param(req, "wifi", c.wifi);
  c.qmarks = int_param(req, "qmarks", c.qmarks);
  c.lang = int_param(req, "lang", c.lang);
  c.sun_en = int_param(req, "sun_en", c.sun_en);
  c.pehars = int_param(req, "pehars", c.pehars);
  c.amrit = int_param(req, "amrit", c.amrit);
  c.rehras = int_param(req, "rehras", c.rehras);
  c.sohila = int_param(req, "sohila", c.sohila);
  if (req->hasParam("sohila_t", true)) {
    int h, m;
    if (sscanf(req->getParam("sohila_t", true)->value().c_str(), "%d:%d", &h, &m) == 2 && h >= 0 && h < 24 && m >= 0 && m < 60) c.sohila_min = h * 60 + m;
  }
  if (req->hasParam("loc", true)) {
    String v = req->getParam("loc", true)->value();
    v.trim();
    float la, lo;
    if (v.length() == 0) c.lat = c.lon = 0;
    else if (sscanf(v.c_str(), "%f , %f", &la, &lo) == 2 && la >= -66 && la <= 66 && lo >= -180 && lo <= 180 && (la != 0 || lo != 0)) { c.lat = la; c.lon = lo; }
    else { send_err(req, 400, "Location: two numbers, like 31.634, 74.872"); return; }
  }
  String repo = req->hasParam("repo", true) ? req->getParam("repo", true)->value() : String(param_repo);
  repo.trim();
  if (repo.length() && (!valid_chars(repo, "-_./", sizeof(pending_repo)) || repo.indexOf('/') < 1)) { send_err(req, 400, "Repository must look like owner/name"); return; }
  strlcpy(pending_repo, repo.c_str(), sizeof(pending_repo));
  String host = req->hasParam("host", true) ? req->getParam("host", true)->value() : String(param_host);
  host.trim(); host.toLowerCase();
  if (host.length() && (!valid_chars(host, "-", sizeof(pending_host)) || host[0] == '-' || host[host.length() - 1] == '-')) {
    send_err(req, 400, "Name: letters, digits and hyphens only, up to 31"); return;
  }
  strlcpy(pending_host, host.c_str(), sizeof(pending_host));
  clamp_params(c);
  pending_cparams = c;
  pending_params = true;
  send_ok(req, "Applying...");
}

static void handle_hands(AsyncWebServerRequest* req) {
  String a = req->hasParam("a", true) ? req->getParam("a", true)->value() : String("");
  int h = a == "zero" ? HAND_ZERO : a == "jog" ? HAND_JOG : a == "jogstop" ? HAND_JOG_STOP : a == "plus" ? HAND_PLUS :
          a == "minus" ? HAND_MINUS : a == "pause" ? HAND_PAUSE : a == "resume" ? HAND_RESUME : HAND_NONE;
  if (h == HAND_NONE) { send_err(req, 400, "Unknown action"); return; }
  if (pending_hand) { send_err(req, 503, "Busy, try again"); return; }
  pending_hand = h;
  send_ok(req, NULL);
}

// Advertise http://<clock_host()>.local/ (restarted when the name changes)
static void mdns_start() {
  MDNS.end();
  if (MDNS.begin(clock_host())) {
    MDNS.setInstanceName(String("TrueTick ") + clock_host());
    MDNS.addService("http", "tcp", 80);
  }
}

void settings_begin() {
  // Someone is using the page: with WiFi modem sleep on, many routers lose most packets to the clock (pings
  // drop 80%, page requests time out, uploads stall). The window is short and attended, so keep the radio awake.
  // Background time checks never open the page and keep modem sleep.
  WiFi.setSleep(false);
  server.reset();  // drop any handlers WiFiManager left behind
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
    AsyncWebServerResponse* res = req->beginResponse_P(200, "text/html", (const uint8_t*)SETTINGS_PAGE, strlen(SETTINGS_PAGE));
    res->addHeader("Cache-Control", "no-cache");
    req->send(res);
  });
  server.on("/status.json", HTTP_GET, [](AsyncWebServerRequest* req) { req->send(200, "application/json", status_json()); });
  server.on("/config.json", HTTP_GET, [](AsyncWebServerRequest* req) { req->send(200, "application/json", config_json()); });
  server.on("/power.csv", HTTP_GET, [](AsyncWebServerRequest* req) {
    if (!FILESYS.exists(POWER_LOG)) { send_err(req, 404, "No power log yet"); return; }
    req->send(FILESYS, POWER_LOG, "text/csv");
  });
  server.on("/power-old.csv", HTTP_GET, [](AsyncWebServerRequest* req) {
    if (!FILESYS.exists(POWER_LOG_OLD)) { send_err(req, 404, "No older power log"); return; }
    req->send(FILESYS, POWER_LOG_OLD, "text/csv");
  });
  server.on("/time", HTTP_POST, handle_time);
  server.on("/save", HTTP_POST, handle_time);   // older name
  server.on("/phonetime", HTTP_POST, [](AsyncWebServerRequest* req) {
    // The phone's own clock (Date.now()) and time zone: for clocks with no internet time
    String ms = req->hasParam("ms", true) ? req->getParam("ms", true)->value() : String("");
    String tz = req->hasParam("tz", true) ? req->getParam("tz", true)->value() : String("");
    int64_t v = atoll(ms.c_str());
    if (v < 1600000000000LL || v > 4000000000000LL) { send_err(req, 400, "That time isn't valid"); return; }
    tz.trim();
    if (tz.length() && !valid_chars(tz, "_+-/:<>,.", sizeof(phone_tz))) tz = "";
    if (pending_phone) { send_err(req, 503, "Busy, try again"); return; }
    phone_at_ms = millis();
    phone_utc_ms = v;
    strlcpy(phone_tz, tz.c_str(), sizeof(phone_tz));
    pending_phone = true;
    send_ok(req, "Setting the time...");
  });
  server.on("/sync", HTTP_POST, [](AsyncWebServerRequest* req) { pending_sync = true; send_ok(req, "Syncing..."); });
  server.on("/config", HTTP_POST, handle_config);
  server.on("/hands", HTTP_POST, handle_hands);
  server.on("/fw/check", HTTP_POST, [](AsyncWebServerRequest* req) { pending_fw_check = true; send_ok(req, "Checking GitHub..."); });
  server.on("/fw/install", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (!ota_asset_url[0]) { send_err(req, 400, "Check for updates first"); return; }
    pending_fw_install = true; send_ok(req, "Downloading update...");
  });
  // Firmware upload from the browser. The clock restarts into the new firmware afterwards.
  server.on("/update", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (upload_error[0]) { send_err(req, 400, upload_error); return; }
    if (Update.hasError() || !Update.isFinished()) { send_err(req, 400, Update.hasError() ? Update.errorString() : "Upload incomplete"); return; }
    send_ok(req, "Firmware installed, restarting");
    pending_restart = true;
  }, [](AsyncWebServerRequest* req, String filename, size_t index, uint8_t* data, size_t len, bool final) {
    if (index == 0) {
      upload_error[0] = 0;
      upload_bytes = 0;
      upload_md5.begin();
      if (Update.isRunning()) Update.abort();
      debug("upload: %s", filename.c_str());
      if (!filename.endsWith(".bin")) { strlcpy(upload_error, "Choose a .bin firmware file", sizeof(upload_error)); return; }
      if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) { strlcpy(upload_error, Update.errorString(), sizeof(upload_error)); return; }
    } else if (index != upload_bytes) {
      if (!upload_error[0]) snprintf(upload_error, sizeof(upload_error), "Upload data lost at %u of %u bytes", (unsigned)upload_bytes, (unsigned)index);
    }
    if (upload_error[0] || !Update.isRunning()) return;
    upload_md5.add(data, len);
    size_t w = Update.write(data, len);
    upload_bytes += w;
    if (w != len) { snprintf(upload_error, sizeof(upload_error), "Flash write failed: %s", Update.errorString()); Update.abort(); return; }
    if (final) {
      upload_md5.calculate();
      debug("upload: %u bytes received, md5 %s", (unsigned)upload_bytes, upload_md5.toString().c_str());
      if (!Update.end(true)) strlcpy(upload_error, Update.errorString(), sizeof(upload_error));
    }
  });
  server.on("/voice/get", HTTP_POST, [](AsyncWebServerRequest* req) {
    int l = int_param(req, "lang", cparams.lang);
    if (l != LANG_PA && l != LANG_GU) { send_err(req, 400, "English is built in"); return; }
    if (vp_busy || pending_vp_get || pending_vp_install) { send_err(req, 503, "Already getting the voice"); return; }
    vp_want = l;
    pending_vp_get = true;
    send_ok(req, "Getting the voice...");
  });
  // Upload: the file is streamed to /voice.tmp here; checking and installing it is left to the main loop
  // (settings_poll), which also plays the chimes that read the pack
  server.on("/voice/upload", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (upload_error[0]) { send_err(req, 400, upload_error); return; }
    if (!vp_upload_got) { send_err(req, 400, "No voice file received"); return; }
    send_ok(req, "Installing the voice...");
  }, [](AsyncWebServerRequest* req, String filename, size_t index, uint8_t* data, size_t len, bool final) {
    if (index == 0) {
      upload_error[0] = 0;
      vp_upload_got = false;
      if (vp_upload) vp_upload.close();
      if (vp_busy || pending_vp_get || pending_vp_install) { strlcpy(upload_error, "Busy getting the voice, try again", sizeof(upload_error)); return; }
      if (len < sizeof(VpHeader) || !vp_header_ok(*(const VpHeader*)data)) { strlcpy(upload_error, "That isn't a TrueTick voice file", sizeof(upload_error)); return; }
      size_t total = req->contentLength();
      vp_busy = true;
      bool room = vp_make_room(total > 1024 ? total - 1024 : 0);
      if (room) vp_upload = FILESYS.open(VOICE_PACK_TMP, "w");
      if (!room || !vp_upload) { vp_busy = false; strlcpy(upload_error, room ? "Can't write the file" : "Not enough space for the voice", sizeof(upload_error)); return; }
    }
    if (upload_error[0] || !vp_upload) return;
    if (vp_upload.write(data, len) != len) {
      strlcpy(upload_error, "Not enough space for the voice", sizeof(upload_error));
      vp_upload.close(); FILESYS.remove(VOICE_PACK_TMP); vp_busy = false; return;
    }
    if (final) {
      vp_upload.close();
      vp_busy = false;
      vp_upload_got = true;
      pending_vp_install = true;
    }
  });
  server.on("/chime/test", HTTP_POST, [](AsyncWebServerRequest* req) {
    int q = int_param(req, "q", 0);
    if ((q < 1 || q > 4) && q != 20) { send_err(req, 400, "q=1..4 or 20"); return; }
    if (q == 20) q = 10 + (sun_next_kind ? sun_next_kind : EV_DAY1);
    if (q == 10 + EV_DAY1 && cparams.lang == LANG_EN && !sun_location_set()) { send_err(req, 400, "Choose your location and press Save first"); return; }
    if (cparams.chime_out == CHIME_OUT_OFF) { send_err(req, 400, "No speaker set: For the installer, Speaker"); return; }
    pending_chime_test = q;
    send_ok(req, "Chiming...");
  });
#ifdef DEBUG_ENDPOINTS
  // Bench testing without the voltage divider: pretend the supply reads this ADC value
  server.on("/debug/vdd", HTTP_POST, [](AsyncWebServerRequest* req) {
    int adc = int_param(req, "adc", -1);
    if (adc < 0 || adc > 4095) { send_err(req, 400, "adc=0..4095"); return; }
    _set(VAR_ADC_VDD, adc);
    send_ok(req, "ok");
  });
  // Bench testing: set clock-face time and pause state directly (no sync)
  server.on("/debug/set", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (req->hasParam("hh", true)) _set(VAR_CLK_HH, int_param(req, "hh", 0) % 12);
    if (req->hasParam("mm", true)) _set(VAR_CLK_MM, int_param(req, "mm", 0) % 60);
    if (req->hasParam("ss", true)) _set(VAR_CLK_SS, int_param(req, "ss", 0) % 60);
    if (req->hasParam("pause", true)) _set(VAR_PAUSE_CLOCK, int_param(req, "pause", 0));
    // Simulate the config button being released after this many held ULP runs (21+ = battery change)
    if (req->hasParam("cfg_held", true)) _set(VAR_CFG_ARMED, int_param(req, "cfg_held", 0));
    send_ok(req, "ok");
  });
  // Bench testing of the retro controls: set=1/0 simulates the SET switch (-1 = real switch), btn=h10|h1|m10|m1|ss presses
  server.on("/debug/retro", HTTP_POST, [](AsyncWebServerRequest* req) {
    retro_debug(req->hasParam("set", true) ? int_param(req, "set", -1) : -2, req->hasParam("btn", true) ? req->getParam("btn", true)->value() : String());
    send_ok(req, "ok");
  });
  // GPS test: mode=sync sets the clock from GPS; mode=compare only measures GPS against the clock; t=seconds
  server.on("/debug/gps", HTTP_POST, [](AsyncWebServerRequest* req) {
    String m = req->hasParam("mode", true) ? req->getParam("mode", true)->value() : String("compare");
    gps_test_timeout = constrain(int_param(req, "t", GPS_TIMEOUT_S), 10, 1800);   // seconds to wait for a fix
    gps_test_pending = m == "sync" ? 1 : 2;
    send_ok(req, "GPS on: watch the GPS line on the status page");
  });
  // Bench testing: record one failed sync (backoff, LED code, fault hands) without taking the network down
  server.on("/debug/syncfail", HTTP_POST, [](AsyncWebServerRequest* req) {
    note_sync_result(false, int_param(req, "kind", SYNC_FAIL_TIME));
    send_ok(req, "ok");
  });
#endif
  server.onNotFound([](AsyncWebServerRequest* req) {
    if (WiFi.getMode() & WIFI_AP) req->redirect("http://" + WiFi.softAPIP().toString() + "/");   // own hotspot: phones' captive checks open the page
    else req->send(404, "text/plain", "Not found");
  });
  server.begin();
  mdns_start();
  debug("settings_begin(): settings page on http://%s/ and http://%s.local/",
    (WiFi.getMode() & WIFI_AP ? WiFi.softAPIP() : WiFi.localIP()).toString().c_str(), clock_host());
}

// Sync now. A good sync after failures clears the warning and restores the normal schedule.
static bool do_sync() {
  bool ok = WiFi.isConnected() && get_nettime();
  if (!ok) { set_msg("Time sync failed"); return false; }
  if (_get(VAR_SYNC_FAILS) || _get(VAR_FAULT_MM)) {
    note_sync_result(true);
    _set(VAR_SLEEP_INTERVAL, TUNE_INTERVALS[_get(VAR_TUNE_LEVEL)]);
    _set(VAR_SLEEP_COUNT, 0);
  }
  return true;
}

// Set clock-face time, pausing the ULP so it doesn't tick while the variables change
static void set_clock_face(int hh, int mm, int ss) {
  int was_paused = _get(VAR_PAUSE_CLOCK);
  _set(VAR_PAUSE_CLOCK, 1);
  delay(300);
  _set(VAR_CLK_HH, hh); _set(VAR_CLK_MM, mm); _set(VAR_CLK_SS, ss);
  _set(VAR_PAUSE_CLOCK, was_paused);
  debug("settings: clock face set to %02d:%02d:%02d", hh, mm, ss);
}

static void apply_hand_action(int h) {
  switch (h) {
    case HAND_ZERO:
      set_clock_face(0, 0, 0);
      if (_get(VAR_PAUSE_CLOCK) == 0) do_sync();
      save_config();
      set_msg("Hands recorded at 12:00:00");
      break;
    case HAND_PAUSE:
      _set(VAR_JOG, 0);
      _set(VAR_PAUSE_CLOCK, 2);
      save_config();
      set_msg("Paused");
      break;
    case HAND_RESUME:
      _set(VAR_JOG, 0);
      if (_get(VAR_PAUSE_CLOCK) == 0) { set_msg("Already running"); break; }
      do_sync();
      _set(VAR_PAUSE_CLOCK, 0);
      _set(VAR_BATT_CHANGE, 0);
      save_config();
      if (last_sync_ok) set_msg("Resumed");
      break;
    case HAND_JOG:
      if (_get(VAR_PAUSE_CLOCK) == 0) { _set(VAR_PAUSE_CLOCK, 2); save_config(); }
      _set(VAR_JOG, 8 * 60);  // up to 60s of hand movement at 8 ticks/s (2 minutes at 4/s)
      set_msg("Moving: press Stop when the second hand reaches 12");
      break;
    case HAND_JOG_STOP:
      _set(VAR_JOG, 0);
      set_msg("Stopped. Enter the time the hands show and press Set");
      break;
    case HAND_PLUS:
    case HAND_MINUS:
      for (int i = 0; i < 50 && _get(VAR_CLK_ADJ) != 0; i++) delay(20);
      // Hands behind: firmware believes 1s less, so the clock ticks once more to catch up (and vice versa)
      _set(VAR_CLK_ADJ, h == HAND_PLUS ? 2 : 1);
      set_msg(h == HAND_PLUS ? "Hands will advance 1 s" : "Hands will hold back 1 s");
      break;
  }
}

// Two quick ticks then a short pause: visible confirmation that a manual sync worked
static void sync_wiggle() {
  if (!cparams.wiggle || _get(VAR_PAUSE_CLOCK) || _get(VAR_JOG)) return;
  _set(VAR_JOG, 2);
  for (int i = 0; i < 100 && _get(VAR_JOG); i++) delay(20);
  delay(300);
  get_nettime();  // re-sync quietly: the jog skipped a few ULP time steps
}

// Call regularly from the main loop. Returns true if a change from the page was applied.
bool settings_poll() {
  bool active = pending_phone || pending_save || pending_sync || pending_params || pending_hand || pending_chime_test || pending_fw_check || pending_fw_install || pending_vp_get || pending_vp_install;
  if (pending_vp_get) { vp_busy = true; pending_vp_get = false; vp_download(vp_want); }
  if (pending_vp_install) {
    bool ok = vp_install_tmp();
    pending_vp_install = false;
    strlcpy(vp_state, !ok ? "That isn't a TrueTick voice file" : vp_lang == cparams.lang ? "Voice installed" : "Voice installed. Choose it and press Save", sizeof(vp_state));
    set_msg(vp_state);
  }
  if (Update.isRunning() || vp_busy) active = true;   // a firmware upload is coming in: don't let the window close under it
  if (pending_restart) { delay(800); restart_keeping_hands(); }
  if (pending_fw_check) { pending_fw_check = false; ota_check(param_repo); set_msg(ota_state); }
  if (pending_fw_install) { pending_fw_install = false; set_msg("Installing update, the clock will restart"); ota_install(); set_msg(ota_state); }
  if (pending_save) {
    strlcpy(param_tz, pending_tz, sizeof(param_tz));
    strlcpy(param_url, pending_ntp, sizeof(param_url));
    apply_timezone();
    int hh, mm, ss;
    bool set_hands = pending_clock[0] && parse_clock_face(pending_clock, hh, mm, ss);
    if (set_hands) set_clock_face(hh, mm, ss);
    pending_save = false;
    debug("settings: tz=%s, ntp=%s", param_tz, param_url);
    if (do_sync()) set_msg(set_hands ? "Hands set, catching up" : "Saved and synced");
    save_config();
  }
  if (pending_phone) {
    if (phone_tz[0] && strcmp(phone_tz, param_tz) != 0) { strlcpy(param_tz, phone_tz, sizeof(param_tz)); apply_timezone(); }
    xtal_learn_manual(phone_utc_ms + (int32_t)(millis() - phone_at_ms), 7L * 86400);   // drift since the last setting
    apply_utc((time_t)(phone_utc_ms / 1000), phone_utc_ms, phone_at_ms);
    pending_phone = false;
    note_time_source(TIME_SRC_PHONE);
    note_sync_result(true);                          // the time is right again: release a :55 hold, LED code
    if (offline_no_source()) { _set(VAR_SLEEP_INTERVAL, OFFLINE_WAKE_S); _set(VAR_SLEEP_COUNT, 0); }
    if (time_waiting && !_get(VAR_RETRO_ACTIVE)) {   // stopped only for want of the time: start them
      time_waiting = false;
      _set(VAR_PAUSE_CLOCK, 0);
    }
    save_config();
    debug("settings: time from the phone, tz=%s", param_tz);
    set_msg("Time set from this phone, the hands are catching up");
  }
  if (pending_sync) {
    pending_sync = false;
    if (do_sync()) { set_msg("Time synced"); sync_wiggle(); }
  }
  if (pending_params) {
    bool chime_changed = pending_cparams.chime_out != cparams.chime_out;
    if (pending_cparams.lang != cparams.lang) vp_state[0] = 0;   // a message about the other voice
    cparams = pending_cparams;
    strlcpy(param_repo, pending_repo, sizeof(param_repo));
    bool host_changed = strcmp(param_host, pending_host) != 0;
    strlcpy(param_host, pending_host, sizeof(param_host));
    if (host_changed) { WiFi.setHostname(clock_host()); mdns_start(); }
    pending_params = false;
    save_config();
    reload_ulp();
    sun_schedule();
    set_msg(chime_changed && cparams.chime_out ? "Saved. Chimes on" : "Saved");
  }
  if (pending_hand) {
    int h = pending_hand;
    pending_hand = HAND_NONE;
    apply_hand_action(h);
  }
  if (pending_chime_test) {
    int q = pending_chime_test;
    pending_chime_test = 0;
    handle_chime(true, q);
    set_msg(q >= 10 && cparams.lang != LANG_EN && !vp_ready() ? "Bells only: get the voice to hear it spoken" : "Chime finished");
  }
  return active;
}
