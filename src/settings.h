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
 *   POST /chime/test    q = 1..4 (quarter; 4 = hour)
 *
 * HTTP handlers run in the async_tcp task, so they only queue work; settings_poll()
 * applies it from the main loop. Results are reported through status.json "msg".
 */

#pragma once

#include <ESPmDNS.h>
#include <MD5Builder.h>

static volatile bool pending_save = false, pending_sync = false, pending_params = false;
static volatile int pending_hand = 0, pending_chime_test = 0;
static volatile bool pending_fw_check = false, pending_fw_install = false, pending_restart = false;
static char pending_repo[sizeof(param_repo)];
static char upload_error[64] = "";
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

static const char* state_text() {
  if (_get(VAR_JOG) > 0) return "Moving second hand";
  if (_get(VAR_PARK) == 2) return "Parked at 12:00 (battery low)";
  if (_get(VAR_PAUSE_CLOCK) == 2) return "Paused";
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
  j += String("\"next_sync_s\":") + max(0, (int)_get(VAR_SLEEP_INTERVAL) - (int)_get(VAR_SLEEP_COUNT)) + ",";
#ifdef NO_VDD_CHECK
  j += "\"battery_mv\":null,";
#else
  j += String("\"battery_mv\":") + adc_to_voltage(_get(VAR_ADC_VDD)) * 2 + ",";
#endif
  j += String("\"boost\":") + ((_get(VAR_ADC_VDD) < _get(VAR_ADC_VBOOST)) ? "true" : "false") + ",";
  j += String("\"paused\":") + (_get(VAR_PAUSE_CLOCK) ? "true" : "false") + ",";
  j += String("\"jog\":") + (_get(VAR_JOG) > 0 ? "true" : "false") + ",";
  j += String("\"chime\":") + (cparams.chime_out ? "true" : "false") + ",";
  j += String("\"quiet_now\":") + (tvalid && in_quiet_hours(lt.tm_hour) ? "true" : "false") + ",";
  j += "\"ssid\":" + json_str(WiFi.SSID().c_str()) + ",\"ip\":\"" + WiFi.localIP().toString() + "\",";
  j += String("\"rssi\":") + WiFi.RSSI() + ",";
  j += String("\"window_s\":") + (awake_until_ms ? (long)(awake_until_ms - millis()) / 1000 : -1L) + ",";
  j += String("\"uptime_s\":") + (unsigned long)(millis() / 1000) + ",";
  j += "\"name\":" + json_str(getClockName()) + ",\"version\":\"" FIRMWARE_VERSION "\",\"variant\":\"" FIRMWARE_VARIANT "\",";
  j += "\"fw_latest\":" + json_str(ota_latest) + ",\"fw_state\":" + json_str(ota_state) + ",";
  j += String("\"fw_available\":") + (ota_asset_url[0] ? "true" : "false") + ",";
#ifdef CLOCK_25CM
  j += "\"profile\":\"25 cm movement\",";
#else
  j += "\"profile\":\"38 cm movement\",";
#endif
#ifdef ESPCLOCK_NO_SLEEP
  j += "\"build\":\"debug (always awake)\",";
#else
  j += "\"build\":\"battery (deep sleep)\",";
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
       ",\"chime_vol\":" + c.chime_vol + ",\"chime_quarters\":" + (c.chime_quarters ? 1 : 0) +
       ",\"chime_strike\":" + (c.chime_strike ? 1 : 0) + ",\"quiet_from\":" + c.quiet_from + ",\"quiet_to\":" + c.quiet_to +
       ",\"fault_hours\":" + c.fault_hours + ",\"sweep\":" + (c.sweep ? 1 : 0) + ",\"wiggle\":" + (c.wiggle ? 1 : 0) +
       ",\"auto_update\":" + (c.auto_update ? 1 : 0) + ",\"repo\":" + json_str(param_repo);
  return j + "}";
}

// ------------------------------------------------------------------------------------------
static const char SETTINGS_PAGE[] = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#0f172a">
<title>TrueTick</title>
<style>
:root{--bg:#f3f4f6;--card:#fff;--ink:#0f172a;--mute:#64748b;--line:#e2e8f0;--acc:#2563eb;--acc2:#1d4ed8;
--ok:#16a34a;--warn:#d97706;--bad:#dc2626;--field:#f8fafc;--shadow:0 1px 2px rgba(15,23,42,.06),0 4px 16px rgba(15,23,42,.06)}
@media (prefers-color-scheme:dark){:root{--bg:#0b1120;--card:#111827;--ink:#e5e7eb;--mute:#94a3b8;--line:#1f2937;
--acc:#3b82f6;--acc2:#60a5fa;--field:#0f172a;--shadow:none}}
*{box-sizing:border-box}html{-webkit-text-size-adjust:100%}
body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.45 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
header{background:#0f172a;color:#f8fafc;padding:calc(14px + env(safe-area-inset-top)) 0 18px}
.wrap{max-width:720px;margin:0 auto;padding:0 14px}
.brand{display:flex;align-items:center;justify-content:space-between;gap:8px}
.brand b{font-size:16px;letter-spacing:.04em}.brand small{color:#94a3b8;font-size:12px}
.time{display:flex;align-items:flex-end;justify-content:space-between;margin-top:14px;gap:12px;flex-wrap:wrap}
.big{font:600 44px/1 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;letter-spacing:.02em}
.sub{color:#cbd5e1;font-size:13px;margin-top:6px}
.badge{display:inline-flex;align-items:center;gap:6px;padding:5px 10px;border-radius:999px;font-size:13px;font-weight:600;background:#1e293b;max-width:60%}
.badge span{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.dot{flex:none;width:8px;height:8px;border-radius:50%;background:var(--ok)}.badge.warn .dot{background:var(--warn)}.badge.bad .dot{background:var(--bad)}
main{padding:6px 0 40px}
.card{background:var(--card);border-radius:14px;box-shadow:var(--shadow);margin:12px 0;border:1px solid var(--line)}
.card>h2,.card>summary{margin:0;padding:15px 16px;font-size:15px;font-weight:650;display:flex;justify-content:space-between;align-items:center;cursor:pointer;list-style:none}
.card>summary::-webkit-details-marker{display:none}
.card>summary:after{content:"";width:8px;height:8px;border-right:2px solid var(--mute);border-bottom:2px solid var(--mute);transform:rotate(45deg);transition:.2s;margin-right:4px}
details[open]>summary:after{transform:rotate(-135deg)}
.body{padding:0 16px 16px}
.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:10px}
.stat{background:var(--field);border:1px solid var(--line);border-radius:10px;padding:10px 12px;min-width:0}
.stat span{display:block;color:var(--mute);font-size:12px}.stat b{display:block;font-size:15px;font-weight:600;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.mono{font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace}
label{display:block;font-weight:600;font-size:13px;margin:12px 0 5px}
.hint{color:var(--mute);font-size:12px;margin-top:5px}
input,select{width:100%;font:inherit;color:var(--ink);background:var(--field);border:1px solid var(--line);border-radius:10px;padding:10px 12px;min-height:44px}
input:focus,select:focus{outline:2px solid var(--acc);outline-offset:1px}
input[type=range]{padding:0;min-height:32px;accent-color:var(--acc);border:0;background:none}
.row{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:10px}
.inl{display:grid;grid-template-columns:1fr auto;gap:8px}
.btns{display:flex;flex-wrap:wrap;gap:8px;margin-top:14px}
button{font:inherit;font-weight:600;border-radius:10px;padding:10px 16px;min-height:44px;cursor:pointer;background:var(--field);color:var(--ink);border:1px solid var(--line)}
button.pri{background:var(--acc);color:#fff;border-color:var(--acc)}button.pri:active{background:var(--acc2)}
button:active{transform:translateY(1px)}
.seg{display:grid;grid-auto-flow:column;grid-auto-columns:1fr;background:var(--field);border:1px solid var(--line);border-radius:10px;padding:3px;gap:3px}
.seg label{margin:0;text-align:center;padding:9px 4px;border-radius:8px;font-weight:600;cursor:pointer;font-size:13px}
.seg input{position:absolute;opacity:0;pointer-events:none}.seg label.on{background:var(--acc);color:#fff}
.sw{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:12px 0;border-top:1px solid var(--line);margin-top:8px}
.sw b{display:block;font-size:14px}.sw span{color:var(--mute);font-size:12px}
.tog{position:relative;flex:none;width:48px;height:28px;margin:0}.tog input{opacity:0;width:0;height:0;position:absolute}
.tog i{position:absolute;inset:0;background:#cbd5e1;border-radius:999px;transition:.2s}
.tog i:before{content:"";position:absolute;width:22px;height:22px;left:3px;top:3px;background:#fff;border-radius:50%;transition:.2s;box-shadow:0 1px 3px rgba(0,0,0,.3)}
.tog input:checked+i{background:var(--acc)}.tog input:checked+i:before{transform:translateX(20px)}
.steps{margin:0;padding-left:20px;color:var(--mute);font-size:13px}.steps li{margin:3px 0}
.legend{display:grid;gap:10px;font-size:13px}.legend div{display:flex;gap:10px;align-items:center}
.led{width:26px;height:10px;border-radius:3px;background:var(--line);position:relative;flex:none;overflow:hidden}
.led:after{content:"";position:absolute;inset:0;background:#f59e0b;opacity:0}
.led.s:after{animation:ls 1s infinite}.led.l:after{animation:ll 1s infinite}.led.f:after{animation:ll .25s infinite}.led.on:after{opacity:1}
@keyframes ls{0%,12%{opacity:1}13%,100%{opacity:0}}@keyframes ll{0%,49%{opacity:1}50%,100%{opacity:0}}
#toast{position:fixed;left:50%;bottom:calc(18px + env(safe-area-inset-bottom));transform:translate(-50%,140px);background:#0f172a;color:#fff;
padding:12px 18px;border-radius:12px;font-weight:600;box-shadow:0 8px 24px rgba(0,0,0,.25);transition:transform .3s;max-width:calc(100% - 24px);z-index:9}
#toast.show{transform:translate(-50%,0)}#toast.err{background:var(--bad)}
footer{color:var(--mute);font-size:12px;text-align:center;padding:8px 0 24px}
@media (max-width:420px){.big{font-size:38px}}
@media (prefers-reduced-motion:reduce){*{transition:none!important;animation:none!important}}
</style></head><body>
<header><div class="wrap">
 <div class="brand"><div><b>TrueTick</b><br><small id="name">&nbsp;</small></div><span class="badge" id="badge"><i class="dot"></i><span id="state">Connecting...</span></span></div>
 <div class="time"><div><div class="big" id="local">--:--:--</div><div class="sub" id="date">Waiting for time</div></div>
 <div style="text-align:right"><div class="sub">Hands show</div><div class="mono" style="font-size:22px;font-weight:600" id="hands">--:--:--</div></div></div>
</div></header>
<div class="wrap"><main>

<section class="card"><h2>Status</h2><div class="body"><div class="grid">
 <div class="stat"><span>Should show</span><b class="mono" id="net">-</b></div>
 <div class="stat"><span>Last time sync</span><b id="sync">-</b></div>
 <div class="stat"><span>Timezone</span><b id="tzs">-</b></div>
 <div class="stat"><span>Next sync</span><b id="nsync">-</b></div>
 <div class="stat"><span>Battery</span><b id="batt">-</b></div>
 <div class="stat"><span>Chimes</span><b id="chs">-</b></div>
 <div class="stat"><span>WiFi</span><b id="wifi">-</b></div>
 <div class="stat"><span>This page</span><b id="win">-</b></div>
</div></div></section>

<details class="card" open><summary>Set the hands</summary><div class="body">
 <ol class="steps"><li><b>Pause</b>, then <b>Move second hand</b> and <b>Stop</b> it exactly on 12.</li>
 <li>Set the hour and minute hands with the crown.</li><li>Enter the time the hands show and press <b>Set</b>.</li><li><b>Resume</b>: the clock catches up by itself.</li></ol>
 <div class="btns"><button data-hand="pause">Pause</button><button data-hand="resume" class="pri">Resume</button>
 <button data-hand="jog">Move second hand</button><button data-hand="jogstop">Stop</button></div>
 <form id="fface"><label for="clock">Time shown by the hands</label>
 <div class="inl"><input id="clock" name="clock" inputmode="numeric" placeholder="HHMMSS, e.g. 101500" autocomplete="off"><button class="pri" type="submit">Set</button></div>
 <div class="hint">12-hour clock face. Seconds are optional (1015 means 10:15:00).</div></form>
 <label>Fine trim</label><div class="btns" style="margin-top:0"><button data-hand="minus">&minus;1 s (hands ahead)</button><button data-hand="plus">+1 s (hands behind)</button>
 <button data-hand="zero">Hands at 12:00:00</button></div>
</div></details>

<details class="card"><summary>Time &amp; sync</summary><div class="body"><form id="ftime">
 <label for="tz">Timezone</label><input id="tz" name="tz" autocomplete="off" autocapitalize="off" spellcheck="false">
 <div class="hint">IANA name such as Asia/Kolkata or Europe/London, or a POSIX rule. Daylight saving changes automatically.</div>
 <label for="ntp">NTP server</label><input id="ntp" name="ntp" autocomplete="off" autocapitalize="off" spellcheck="false">
 <div class="hint">time.google.com, time.cloudflare.com and pool.ntp.org are tried if this one doesn't answer.</div>
 <div class="btns"><button class="pri" type="submit">Save</button><button type="button" id="bsync">Sync now</button>
 <button type="button" id="btzb">Use this phone's timezone</button></div></form></div></details>

<details class="card"><summary>Chimes</summary><div class="body"><form id="fchime" data-cfg>
 <label>Speaker</label><div class="seg">
  <label><input type="radio" name="chime_out" value="0">Off</label>
  <label><input type="radio" name="chime_out" value="1">I2S amp</label>
  <label><input type="radio" name="chime_out" value="2">DAC</label></div>
 <div class="hint">I2S: MAX98357A on GPIO18 (BCLK), 19 (LRC), 21 (DIN). DAC: PAM8302 input on GPIO26.</div>
 <label>Tune</label><div class="seg">
  <label><input type="radio" name="chime_tune" value="0">Westminster</label>
  <label><input type="radio" name="chime_tune" value="1">Whittington</label></div>
 <label for="chime_vol">Volume <span id="volv" style="color:var(--mute)"></span></label><input type="range" id="chime_vol" name="chime_vol" min="0" max="100" step="5">
 <div class="sw"><div><b>Quarter chimes</b><span>At :15, :30 and :45 as well as the hour</span></div><label class="tog"><input type="checkbox" name="chime_quarters"><i></i></label></div>
 <div class="sw" style="margin-top:0"><div><b>Strike the hours</b><span>Hour bell after the hour chime</span></div><label class="tog"><input type="checkbox" name="chime_strike"><i></i></label></div>
 <div class="row"><div><label for="quiet_from">Quiet from</label><select id="quiet_from" name="quiet_from"></select></div>
 <div><label for="quiet_to">Until</label><select id="quiet_to" name="quiet_to"></select></div></div>
 <div class="hint">Set both to the same hour to chime all night. Each chime wakes the clock, which shortens battery life.</div>
 <div class="btns"><button class="pri" type="submit">Save</button><button type="button" data-test="1">Test quarter</button><button type="button" data-test="4">Test hour</button></div>
</form></div></details>

<details class="card"><summary>Movement</summary><div class="body"><form id="fmove" data-cfg>
 <div class="row"><div><label for="norm_ms">Tick pulse (ms)</label><input type="number" id="norm_ms" name="norm_ms" min="1" max="59" inputmode="numeric"></div>
 <div><label for="norm_duty">Tick strength (%)</label><input type="number" id="norm_duty" name="norm_duty" min="10" max="95" inputmode="numeric"></div></div>
 <div class="row"><div><label for="fwd_ms">Fast pulse (ms)</label><input type="number" id="fwd_ms" name="fwd_ms" min="1" max="59" inputmode="numeric"></div>
 <div><label for="fwd_duty">Fast strength (%)</label><input type="number" id="fwd_duty" name="fwd_duty" min="10" max="95" inputmode="numeric"></div></div>
 <label>Fast-forward speed</label><div class="seg">
  <label><input type="radio" name="fwd_rate" value="2">2 / s</label>
  <label><input type="radio" name="fwd_rate" value="4">4 / s</label>
  <label><input type="radio" name="fwd_rate" value="8">8 / s</label></div>
 <div class="hint">Use a slower speed if fast-forward skips or stutters.</div>
 <label for="tol">Correct the hands when off by (s)</label><input type="number" id="tol" name="tol" min="1" max="59" inputmode="numeric">
 <div class="sw"><div><b>Run backwards when ahead</b><span>Off: stop and wait instead (recommended)</span></div><label class="tog"><input type="checkbox" name="allow_rev"><i></i></label></div>
 <div class="btns"><button class="pri" type="submit">Apply</button></div>
</form></div></details>

<details class="card"><summary>Battery &amp; status hands</summary><div class="body"><form id="fstat" data-cfg>
 <div class="row"><div><label for="boost_mv">Boost below (mV)</label><input type="number" id="boost_mv" name="boost_mv" min="0" max="6000" inputmode="numeric"></div>
 <div><label for="boost_pct">Boost pulses by (%)</label><input type="number" id="boost_pct" name="boost_pct" min="0" max="50" inputmode="numeric"></div></div>
 <label for="park_mv">Park at 12:00 below (mV)</label><input type="number" id="park_mv" name="park_mv" min="0" max="6000" inputmode="numeric">
 <div class="hint">Below "Boost below", pulses get longer so a weak battery still moves the hands. On a weaker battery still, the clock runs on to 12:00:00 and stops there, so it restarts from a known position. 0 turns this off.</div>
 <label for="fault_hours">Show a lost time signal with the hands after</label>
 <select id="fault_hours" name="fault_hours"><option value="0">Never</option><option value="12">12 hours</option><option value="24">24 hours</option><option value="48">48 hours</option></select>
 <div class="hint">The hands stop at <b>:55</b> if WiFi can't be reached, or at <b>:50</b> if WiFi works but no time server answers. They catch up as soon as the time is back.</div>
 <div class="sw"><div><b>Start-up self-test</b><span>Step the second hand 5 times at power-on</span></div><label class="tog"><input type="checkbox" name="sweep"><i></i></label></div>
 <div class="sw" style="margin-top:0"><div><b>Confirm manual sync</b><span>Two quick ticks and a short pause after Sync now</span></div><label class="tog"><input type="checkbox" name="wiggle"><i></i></label></div>
 <div class="btns"><button class="pri" type="submit">Save</button></div>
</form></div></details>

<details class="card"><summary>Firmware</summary><div class="body">
 <div class="grid"><div class="stat"><span>Installed</span><b id="fwv">-</b></div><div class="stat"><span>Latest release</span><b id="fwl">-</b></div></div>
 <div class="hint" id="fws"></div>
 <div class="btns"><button type="button" id="bfwc">Check for updates</button><button type="button" class="pri" id="bfwi" disabled>Install update</button></div>
 <form id="fupd" data-cfg>
 <label for="repo">GitHub repository</label><input id="repo" name="repo" placeholder="owner/truetick" autocomplete="off" autocapitalize="off" spellcheck="false">
 <div class="hint">Releases must include truetick-std.bin (with battery divider) or truetick-nodiv.bin.</div>
 <div class="sw"><div><b>Update automatically</b><span>Once a day, after a successful time sync</span></div><label class="tog"><input type="checkbox" name="auto_update"><i></i></label></div>
 <div class="btns"><button class="pri" type="submit">Save</button></div></form>
 <label for="fwfile">Install from a file</label>
 <div class="inl"><input type="file" id="fwfile" accept=".bin"><button type="button" id="bupl">Upload</button></div>
 <div class="hint" id="uplp">The clock records the hand position and restarts into the new firmware.</div>
</div></details>

<details class="card"><summary>What the LED means</summary><div class="body"><div class="legend">
 <div><span class="led"></span>Off: running normally</div>
 <div><span class="led s"></span>Short flash each second: time sync failing, retrying</div>
 <div><span class="led l"></span>Long flash each second: hands waiting for the time to catch up</div>
 <div><span class="led f"></span>Fast blinking: connecting to WiFi</div>
 <div><span class="led on"></span>Steady: WiFi setup portal (join the TrueTick hotspot)</div>
 <div><span class="led"></span>Two flashes at power-on: starting up</div>
</div></div></details>

<footer id="foot">&nbsp;</footer>
</main></div>
<div id="toast" role="status" aria-live="polite"></div>
<script>
const $=id=>document.getElementById(id),Q=(s,r=document)=>r.querySelectorAll(s);
let lastMsg=0,cfg={};
function toast(t,err){const e=$('toast');e.textContent=t;e.className='show'+(err?' err':'');clearTimeout(e._t);e._t=setTimeout(()=>e.className='',3500)}
function ago(s){if(s<0)return'never';if(s<90)return s+' s ago';if(s<5400)return Math.round(s/60)+' min ago';return Math.round(s/3600)+' h ago'}
function dur(s){if(s<90)return s+' s';if(s<5400)return Math.round(s/60)+' min';return (s/3600).toFixed(1)+' h'}
function segs(){for(const l of Q('.seg label'))l.classList.toggle('on',l.querySelector('input').checked)}
async function post(url,data){
 try{const r=await fetch(url,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(data)});
  const j=await r.json().catch(()=>({ok:r.ok}));if(!r.ok||!j.ok){toast(j.error||'Request failed',1);return false}if(j.msg)toast(j.msg);setTimeout(refresh,600);return true}
 catch(e){toast('Clock not reachable',1);return false}}
async function refresh(){
 try{const j=await(await fetch('/status.json',{cache:'no-store'})).json();
  $('name').textContent=j.name;$('state').textContent=j.state;$('badge').className='badge '+(j.level=='ok'?'':j.level);
  $('local').textContent=j.local||'--:--:--';$('date').textContent=j.local?(j.date+' · '+j.zone+(j.dst?' (daylight saving)':'')):'Waiting for time';
  $('hands').textContent=j.hands;$('net').textContent=j.net;
  $('sync').textContent=j.last_sync_s<0?'not yet':ago(j.last_sync_s)+(j.last_sync_ok?'':' (failed)');
  $('nsync').textContent=j.sync_fails?('retry in '+dur(j.next_sync_s)):('in '+dur(j.next_sync_s));
  $('tzs').textContent=j.tz;
  $('batt').textContent=(j.battery_mv==null?'not measured':(j.battery_mv/1000).toFixed(2)+' V')+(j.boost?', boosted':'');
  $('chs').textContent=j.chime?(j.quiet_now?'quiet hours':'on'):'off';
  $('wifi').textContent=j.ssid?(j.ssid+' · '+j.rssi+' dBm'):'-';
  $('win').textContent=j.window_s<0?'always on':'open '+dur(Math.max(0,j.window_s))+' more';
  $('fwv').textContent=j.version+' ('+j.variant+')';$('fwl').textContent=j.fw_latest||'-';$('fws').textContent=j.fw_state;$('bfwi').disabled=!j.fw_available;
  $('foot').textContent='v'+j.version+' · '+j.profile+' · '+j.build+' · '+j.ip+' · up '+dur(j.uptime_s);
  if(lastMsg&&j.msg_id!=lastMsg&&j.msg)toast(j.msg,/fail/i.test(j.msg));lastMsg=j.msg_id;
 }catch(e){$('state').textContent='Offline';$('badge').className='badge bad'}}
function fill(){
 for(const f of Q('form[data-cfg]'))for(const el of f.elements){if(!el.name||!(el.name in cfg))continue;
  if(el.type=='checkbox')el.checked=!!cfg[el.name];else if(el.type=='radio')el.checked=String(cfg[el.name])==el.value;else el.value=cfg[el.name]}
 if(document.activeElement!=$('tz'))$('tz').value=cfg.tz;if(document.activeElement!=$('ntp'))$('ntp').value=cfg.ntp;
 $('volv').textContent=cfg.chime_vol+'%';segs()}
async function loadCfg(){try{cfg=await(await fetch('/config.json',{cache:'no-store'})).json();fill()}catch(e){}}
for(const s of ['quiet_from','quiet_to']){const e=$(s);for(let h=0;h<24;h++)e.add(new Option(String(h).padStart(2,'0')+':00',h))}
$('chime_vol').oninput=e=>$('volv').textContent=e.target.value+'%';
document.addEventListener('change',e=>{if(e.target.type=='radio')segs()});
$('btzb').onclick=()=>{try{const z=Intl.DateTimeFormat().resolvedOptions().timeZone;$('tz').value=z;toast(z+': press Save')}catch(e){toast('Not available',1)}};
for(const f of Q('form[data-cfg]'))f.onsubmit=async e=>{e.preventDefault();const d={};
 for(const el of f.elements){if(!el.name)continue;if(el.type=='checkbox')d[el.name]=el.checked?1:0;else if(el.type=='radio'){if(el.checked)d[el.name]=el.value}else d[el.name]=el.value}
 if(await post('/config',d))setTimeout(loadCfg,900)};
$('ftime').onsubmit=async e=>{e.preventDefault();if(await post('/time',{tz:$('tz').value.trim(),ntp:$('ntp').value.trim()}))setTimeout(loadCfg,900)};
$('fface').onsubmit=async e=>{e.preventDefault();if(await post('/time',{tz:cfg.tz,ntp:cfg.ntp,clock:$('clock').value}))$('clock').value=''};
$('bsync').onclick=()=>post('/sync',{});
$('bfwc').onclick=()=>post('/fw/check',{});
$('bfwi').onclick=()=>{if(confirm('Install the update now? The clock restarts and catches up.'))post('/fw/install',{})};
$('bupl').onclick=()=>{const f=$('fwfile').files[0];if(!f){toast('Choose a .bin file first',1);return}
 const x=new XMLHttpRequest(),fd=new FormData();fd.append('firmware',f,f.name);
 x.upload.onprogress=e=>{if(e.lengthComputable)$('uplp').textContent='Uploading '+Math.round(100*e.loaded/e.total)+'%'};
 x.onload=()=>{let j={};try{j=JSON.parse(x.responseText)}catch(e){}if(x.status==200&&j.ok){$('uplp').textContent='Installed. Restarting, reload in 20 s';toast('Firmware installed, restarting')}else{$('uplp').textContent='Upload failed';toast(j.error||'Upload failed',1)}};
 x.onerror=()=>toast('Upload failed',1);x.open('POST','/update');x.send(fd)};
for(const b of Q('[data-hand]'))b.onclick=()=>post('/hands',{a:b.dataset.hand});
for(const b of Q('[data-test]'))b.onclick=()=>post('/chime/test',{q:b.dataset.test});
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
  c.chime_quarters = int_param(req, "chime_quarters", c.chime_quarters);
  c.chime_strike = int_param(req, "chime_strike", c.chime_strike);
  c.quiet_from = int_param(req, "quiet_from", c.quiet_from);
  c.quiet_to = int_param(req, "quiet_to", c.quiet_to);
  c.fault_hours = int_param(req, "fault_hours", c.fault_hours);
  c.sweep = int_param(req, "sweep", c.sweep);
  c.wiggle = int_param(req, "wiggle", c.wiggle);
  c.auto_update = int_param(req, "auto_update", c.auto_update);
  String repo = req->hasParam("repo", true) ? req->getParam("repo", true)->value() : String(param_repo);
  repo.trim();
  if (repo.length() && (!valid_chars(repo, "-_./", sizeof(pending_repo)) || repo.indexOf('/') < 1)) { send_err(req, 400, "Repository must look like owner/name"); return; }
  strlcpy(pending_repo, repo.c_str(), sizeof(pending_repo));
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

void settings_begin() {
  server.reset();  // drop any handlers WiFiManager left behind
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
    AsyncWebServerResponse* res = req->beginResponse_P(200, "text/html", (const uint8_t*)SETTINGS_PAGE, strlen(SETTINGS_PAGE));
    res->addHeader("Cache-Control", "no-cache");
    req->send(res);
  });
  server.on("/status.json", HTTP_GET, [](AsyncWebServerRequest* req) { req->send(200, "application/json", status_json()); });
  server.on("/config.json", HTTP_GET, [](AsyncWebServerRequest* req) { req->send(200, "application/json", config_json()); });
  server.on("/time", HTTP_POST, handle_time);
  server.on("/save", HTTP_POST, handle_time);   // older name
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
  server.on("/chime/test", HTTP_POST, [](AsyncWebServerRequest* req) {
    int q = int_param(req, "q", 0);
    if (q < 1 || q > 4) { send_err(req, 400, "q=1..4"); return; }
    if (cparams.chime_out == CHIME_OUT_OFF) { send_err(req, 400, "Choose a speaker and press Save first"); return; }
    pending_chime_test = q;
    send_ok(req, "Chiming...");
  });
#ifdef NO_VDD_CHECK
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
    send_ok(req, "ok");
  });
  // Bench testing: record one failed sync (backoff, LED code, fault hands) without taking the network down
  server.on("/debug/syncfail", HTTP_POST, [](AsyncWebServerRequest* req) {
    note_sync_result(false, int_param(req, "kind", SYNC_FAIL_TIME));
    send_ok(req, "ok");
  });
#endif
  server.onNotFound([](AsyncWebServerRequest* req) { req->send(404, "text/plain", "Not found"); });
  server.begin();
  MDNS.end();
  if (MDNS.begin("truetick")) MDNS.addService("http", "tcp", 80);   // http://truetick.local/
  debug("settings_begin(): settings page on http://%s/ and http://truetick.local/", WiFi.localIP().toString().c_str());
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
  bool active = pending_save || pending_sync || pending_params || pending_hand || pending_chime_test || pending_fw_check || pending_fw_install;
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
  if (pending_sync) {
    pending_sync = false;
    if (do_sync()) { set_msg("Time synced"); sync_wiggle(); }
  }
  if (pending_params) {
    bool chime_changed = pending_cparams.chime_out != cparams.chime_out;
    cparams = pending_cparams;
    strlcpy(param_repo, pending_repo, sizeof(param_repo));
    pending_params = false;
    save_config();
    reload_ulp();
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
    set_msg("Chime finished");
  }
  return active;
}
