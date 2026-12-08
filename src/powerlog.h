/*
 * powerlog.h
 *
 * Power log for battery-life benchmarks: one CSV line per wake of the main CPU, written just before it
 * goes back to deep sleep. Read it at http://<clock>/power.csv (the previous file at /power-old.csv).
 *
 *   time       local time of the wake (blank until the clock has the time)
 *   wake       what woke the CPU: power-on, sync, chime, button, ... (see power_wake_name())
 *   awake_ms   how long the CPU stayed awake
 *   usb        1 = on USB power
 *   batt_mv    battery voltage at the start of the wake (before WiFi loads the cell)
 *   batt_ma    battery current averaged over the wake (- = from the battery, + = charging)
 *   net_mah    the AXP192 charge counter: mAh taken from the battery since power-on (resolution 0.36 mAh)
 *
 * On boards without the AXP192 only time, wake and awake_ms are filled in. The file is kept below
 * POWER_LOG_MAX bytes: when it grows past that it becomes /power-old.csv and a new one starts.
 * Each line costs one small flash write per wake.
 *
 * Included from espclock4.cpp after the board files.
 */

#pragma once

#define POWER_LOG       "/power.csv"
#define POWER_LOG_OLD   "/power-old.csv"
#define POWER_LOG_MAX   49152
#define POWER_LOG_RESERVE 16384          // file system space always left free (settings, saved hands)

// Size at which the log starts a new file: POWER_LOG_MAX, or less when a voice pack (voice_pack.h) leaves
// too little room for two files of that size
static size_t power_log_limit() {
  size_t logs = 0;
  for (const char* n : { POWER_LOG, POWER_LOG_OLD }) {
    File f = FILESYS.open(n, FILE_READ);
    if (f) { logs += f.size(); f.close(); }
  }
  long room = (long)FILESYS.totalBytes() - (long)(FILESYS.usedBytes() - logs) - POWER_LOG_RESERVE;
  return constrain(room / 2, 4096L, (long)POWER_LOG_MAX);
}
#define POWER_LOG_HEAD  "time,wake,awake_ms,usb,batt_mv,batt_ma,net_mah\n"

static int power_wake = -2;              // -1 = power-on, else VAR_WAKE_REASON at the wake (-2 = not set)
static int32_t power_ma_sum = 0;
static int power_samples = 0;
static int power_first_mv = -1;

static const char* power_wake_name(int w) {
  switch (w) {
    case -1: return "power-on";
    case WAKE_TUNE_ULP_TIMER: return "sync";
    case WAKE_CHIME: return "chime";
    case WAKE_CONFIG_BUTTON: return "button";
    case WAKE_POWER_KEY: return "pwr-button";
    case WAKE_SET_SWITCH: return "set-switch";
    case WAKE_BATTERY_CHANGE: return "battery-change";
    case WAKE_PARKED: return "parked";
    case WAKE_PARK_CHECK: return "park-check";
    case WAKE_RESET_BUTTON: return "pause-button";
    default: break;
  }
  static char buf[8];
  snprintf(buf, sizeof(buf), "w%d", w);
  return buf;
}


// One sample of the currents: at the start of a wake, every 10 s while awake, and just before sleep
void power_sample() {
  if (!bd.pmu || !tbeam_pmu_found) return;
  int mv = pmu_batt_mv();
  if (power_first_mv < 0 && mv > 0) power_first_mv = mv;
  power_ma_sum += pmu_batt_ma();
  power_samples++;
}

void power_log_write() {
  power_sample();
  char line[112];
  char when[24] = "";
  time_t now = time(NULL);
  if (now > 1600000000L) {
    struct tm lt;
    localtime_r(&now, &lt);
    strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &lt);
  }
  int n = snprintf(line, sizeof(line), "%s,%s,%lu", when, power_wake_name(power_wake), (unsigned long)millis());
  int32_t net = 0;
  if (bd.pmu && tbeam_pmu_found && power_samples && pmu_coulomb(net)) {
    bool usb = pmu_read(0x00) & 0x20;
    n += snprintf(line + n, sizeof(line) - n, ",%d,%d,%d,%.2f", usb ? 1 : 0, power_first_mv,
                  (int)(power_ma_sum / power_samples), coulomb_mah(net));
  } else {
    n += snprintf(line + n, sizeof(line) - n, ",,,,");
  }
  snprintf(line + n, sizeof(line) - n, "\n");
  if (FILESYS.exists(POWER_LOG)) {
    File f = FILESYS.open(POWER_LOG, FILE_READ);
    size_t size = f ? f.size() : 0;
    String head = f ? f.readStringUntil('\n') + "\n" : String(POWER_LOG_HEAD);
    if (f) f.close();
    if ((size > 4096 && size > power_log_limit()) || head != POWER_LOG_HEAD) {    // full (the limit is never below 4 KB), or other columns
      FILESYS.remove(POWER_LOG_OLD);
      FILESYS.rename(POWER_LOG, POWER_LOG_OLD);
    }
  }
  bool fresh = !FILESYS.exists(POWER_LOG);
  File f = FILESYS.open(POWER_LOG, FILE_APPEND);
  if (!f) { debug("power_log_write(): can't open %s", POWER_LOG); return; }
  if (fresh) f.print(POWER_LOG_HEAD);
  f.print(line);
  f.close();
  debug("power log: %s", line);
}
