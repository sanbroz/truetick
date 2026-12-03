/*
 * board_tbeam.h
 *
 * LilyGO T-Beam T22 v1.1 support (used when board.h finds the AXP192; pins in ulppins.h and board.h).
 *
 * The board's own parts keep their pins, so the LoRa radio stays usable:
 *   - SX1276 LoRa: SCK 5, MISO 19, MOSI 27, CS 18, RST 23, DIO0 26, DIO1 33, DIO2 32. DIO1/DIO2 are wired to
 *     GPIO33/32 on the board (measured: 33 reads low with its pull-up on while the radio sleeps), so neither
 *     pin is free. The SET switch is on GPIO36 with a 100k pull-up to 3V3 (and 100 nF to GND: 36 and 39 dip
 *     for a moment whenever an ADC powers up); there's no stay-awake jumper on this board.
 *   - NEO-6M GPS: UART on GPIO34 (from GPS TX) and GPIO12 (to GPS RX)
 *   - AXP192 power chip: I2C on GPIO21/22, IRQ on GPIO35. DCDC3 powers the ESP32, LDO2 the LoRa radio,
 *     LDO3 the GPS. DCDC1 feeds the header's 3.3 V pin on some boards: it's kept on.
 *   - Board LED on GPIO4 (red, lit when low); the blue LED is the AXP192's charge LED; middle button on GPIO38
 *
 * At power-on TrueTick keeps the radio powered but puts it to sleep (about 1 uA) and switches the GPS off.
 * The radio's chip select is held high and its clock and data lines low on every boot and through deep
 * sleep, so nothing on those lines can wake it. Code that wants to use the radio calls lora_release()
 * first. Never switch LDO2 off while ESP32 pins drive the radio's inputs: an unpowered chip is fed backwards
 * through its pin protection diodes.
 *
 * The battery voltage comes from the AXP192 (read by the main CPU at each wake), not from an ADC divider:
 * the ULP can't reach the I2C bus, so the low-battery park works from the value read at the last wake.
 *
 * GPIO12 (to GPS RX) is isolated by init_gpio() like on every board; GPS code must rtc_gpio_hold_dis() and
 * rtc_gpio_deinit() it before starting the UART, and isolate it again before switching the GPS off.
 *
 * GPIO36 (SET) is input-only with no internal pull-up: fit a 100k pull-up to 3V3 (and 100 nF to GND: GPIO36
 * and 39 dip low for a moment whenever an ADC powers up) before running this build, or a floating pin reads
 * as SET and stops the hands. The resistor ladder on GPIO39 has its own pull-up.
 *
 * Included from espclock4.cpp.
 */

#pragma once

#include <Wire.h>
#include <SPI.h>
#include <driver/gpio.h>
#include "esp_private/esp_clk.h"

#ifndef BATT_CAPACITY_MAH
#define BATT_CAPACITY_MAH 2600      // for the battery-life estimate (a typical 18650)
#endif

#define AXP192_ADDR       0x34
#define AXP_REG_STATUS    0x01      // bit 5: battery connected
#define AXP_REG_IC_TYPE   0x03
#define AXP_REG_OUTPUTS   0x12      // bit 0 DCDC1, 1 DCDC3, 2 LDO2, 3 LDO3, 4 DCDC2, 6 EXTEN
#define AXP_REG_LDO23_V   0x28      // LDO2 voltage in the high nibble, LDO3 in the low: 1.8 V + 0.1 V per step
#define AXP_REG_BATT_V    0x78      // 12 bits over 0x78 (high 8) and 0x79 (low 4), 1.1 mV per step
#define AXP_REG_ADC_EN    0x82      // bit 7: battery voltage ADC
#define AXP_OUT_DCDC1     0x01
#define AXP_OUT_DCDC3     0x02
#define AXP_OUT_LDO2      0x04
#define AXP_OUT_LDO3      0x08

#define PMU_SDA           21
#define PMU_SCL           22
#define PEK_IRQ_GPIO      GPIO_NUM_35   // AXP192 IRQ (open drain, low while an enabled IRQ is pending)
#define LORA_SCK          5
#define LORA_MISO         19
#define LORA_MOSI         27
#define LORA_CS           18
#define LORA_RST          23
#define LORA_DIO0         26
#define LORA_DIO1         33
#define LORA_DIO2         32

#define SX127X_REG_OPMODE  0x01
#define SX127X_REG_VERSION 0x42

uint16_t supply_mv_to_adc(int mv);

static bool pmu_started = false;
static int tbeam_lora_ver = -1;         // SX127x version register read at power-on (0x12 = SX1276/77/78/79)
static bool tbeam_pmu_found = false;

static void pmu_begin() {
  if (pmu_started) return;
  Wire.begin(PMU_SDA, PMU_SCL, 400000);
  pmu_started = true;
}

// Board detection: does an AXP192 answer on the T-Beam's I2C pins? On other boards those pins are the digit
// buttons (pulled up, switched to GND), which an I2C probe doesn't disturb; they're released afterwards.
static bool tbeam_probe() {
  Wire.begin(PMU_SDA, PMU_SCL, 100000);
  Wire.beginTransmission((uint8_t)AXP192_ADDR);
  bool found = Wire.endTransmission() == 0;
  if (found) { pmu_started = true; return true; }
  pinMode(PMU_SDA, INPUT);                          // back to plain inputs (this core's Wire has no end())
  pinMode(PMU_SCL, INPUT);
  return false;
}

static int pmu_read(uint8_t reg) {
  pmu_begin();
  Wire.beginTransmission((uint8_t)AXP192_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom((uint8_t)AXP192_ADDR, (uint8_t)1) != 1) return -1;
  return Wire.read();
}

static bool pmu_write(uint8_t reg, uint8_t val) {
  pmu_begin();
  Wire.beginTransmission((uint8_t)AXP192_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

// Battery voltage in mV; 0 if there's no battery or the AXP192 doesn't answer
int pmu_batt_mv() {
  int st = pmu_read(AXP_REG_STATUS);
  if (st < 0 || !(st & 0x20)) return 0;
  int h = pmu_read(AXP_REG_BATT_V), l = pmu_read(AXP_REG_BATT_V + 1);
  if (h < 0 || l < 0) return 0;
  return ((h << 4) | (l & 0x0f)) * 11 / 10;
}

// GPS power (AXP192 LDO3). Off unless something needs a fix.
void pmu_gps(bool on) {
  int out = pmu_read(AXP_REG_OUTPUTS);
  if (out < 0) return;
  pmu_write(AXP_REG_OUTPUTS, on ? (out | AXP_OUT_LDO3) : (out & ~AXP_OUT_LDO3));
}

// Battery voltage into the ULP's supply variable, as if read through the 1:2 divider. With no battery
// (USB power only) the supply counts as full, so the clock never parks.
// I2C is used from the main task only; the settings page (web server task) shows these cached values.
static int pmu_last_mv = -1;            // last battery reading (0 = no battery), -1 = not read yet
static bool pmu_last_ok = false;        // AXP192 answered at the last reading
static int pmu_last_ma = 0;             // battery current, mA: + charging, - discharging (0.5 mA steps)
static int pmu_last_st = -1;            // status register 0x01: bit 6 charging, bit 5 battery, bit 7 over-temperature
static int pmu_last_in = -1;            // input status register 0x00: bit 5 USB (VBUS) present

// Battery current in mA (+ charging, - discharging); the AXP192 measures in 0.5 mA steps
static int pmu_batt_ma() {
  int ch = pmu_read(0x7a), cl = pmu_read(0x7b), dh = pmu_read(0x7c), dl = pmu_read(0x7d);
  if (ch < 0 || cl < 0 || dh < 0 || dl < 0) return 0;
  int chg = (ch << 5) | (cl & 0x1f), dis = (dh << 5) | (dl & 0x1f);   // 13 bits each
  return (chg - dis) / 2;
}

// Battery run: from the first wake from deep sleep with USB unplugged, the AXP192's charge counter measures what the
// clock takes from the cell. Read at the start of each wake, before WiFi, so reading the result on the
// status page doesn't count the page's own awake time until the next wake.
// The result is kept in RTC memory (VAR_BRUN_MIN, VAR_BRUN_UAH_*): it survives deep sleep and stays on the
// status page after USB is plugged back in, until the next run starts.

static uint32_t rtc_secs() { return (uint32_t)(esp_clk_rtc_time() / 1000000ULL); }

// The AXP192's charge counter (coulomb counter) runs from power-on and is never cleared: a battery run keeps
// its own starting value. Net count = discharged - charged; mAh = count x 65536 x 0.5 mA / 3600 / 25 Hz.
static bool pmu_read32(uint8_t reg, uint32_t& v) {
  v = 0;
  for (int i = 0; i < 4; i++) { int b = pmu_read(reg + i); if (b < 0) return false; v = (v << 8) | b; }
  return true;
}
static bool pmu_coulomb(int32_t& net) {
  uint32_t dis, chg;
  if (!pmu_read32(0xb4, dis) || !pmu_read32(0xb0, chg)) return false;
  net = (int32_t)(dis - chg);
  return true;
}
static float coulomb_mah(int32_t count) { return count * 65536.0f * 0.5f / 3600.0f / 25.0f; }

static uint32_t brun_minutes() { return ((uint32_t)(_get(VAR_BRUN_MINH) & 0xffff) << 16) | (_get(VAR_BRUN_MIN) & 0xffff); }

static void pmu_battery_run(bool usb) {
  uint32_t now = rtc_secs();
  int32_t net;
  if (!pmu_coulomb(net)) return;                 // I2C error: leave the run as it is
  // Start only on a wake from deep sleep: the power-on settings window and first sync aren't typical
  if (!usb && !_get(VAR_BRUN) && esp_reset_reason() == ESP_RST_DEEPSLEEP) {
    _set(VAR_BRUN, 1);
    _set(VAR_BRUN_MIN, 0); _set(VAR_BRUN_MINH, 0); _set(VAR_BRUN_UAH_H, 0); _set(VAR_BRUN_UAH_L, 0);
    _set(VAR_BRUN_C0H, ((uint32_t)net >> 16) & 0xffff);
    _set(VAR_BRUN_C0L, (uint32_t)net & 0xffff);
    _set(VAR_BRUN_T0H, now >> 16);
    _set(VAR_BRUN_T0L, now & 0xffff);
    debug("pmu: on battery, measuring consumption from now");
    return;
  } else if (usb && _get(VAR_BRUN)) {
    _set(VAR_BRUN, 0);                           // USB back: the last result stays on the page until the next run
    debug("pmu: USB connected, battery run ended after %u min", brun_minutes());
    return;
  }
  if (!_get(VAR_BRUN)) return;
  uint32_t t0 = ((uint32_t)(_get(VAR_BRUN_T0H) & 0xffff) << 16) | (_get(VAR_BRUN_T0L) & 0xffff);
  int32_t c0 = (int32_t)(((uint32_t)(_get(VAR_BRUN_C0H) & 0xffff) << 16) | (_get(VAR_BRUN_C0L) & 0xffff));
  float mah = coulomb_mah(net - c0);
  if (mah < 0) mah = 0;
  uint32_t mah100 = (uint32_t)(mah * 100.0f);    // units of 10 uAh
  uint32_t mins = now > t0 ? (now - t0) / 60 : 0;
  _set(VAR_BRUN_MIN, mins & 0xffff); _set(VAR_BRUN_MINH, mins >> 16);
  _set(VAR_BRUN_UAH_H, mah100 >> 16);
  _set(VAR_BRUN_UAH_L, mah100 & 0xffff);
  debug("pmu: battery run %u min, %.2f mAh", mins, mah);
}

// State of charge from the resting voltage of a Li-ion 18650 (read at the start of a wake, before WiFi
// loads the cell). Rough: about +/-10 %. The clock parks below park_mv (3.45 V, about 5 %).
static int liion_pct(int mv) {
  static const int16_t t[][2] = { {3300, 0}, {3450, 5}, {3600, 15}, {3700, 35}, {3750, 50}, {3800, 60},
                                  {3900, 75}, {4000, 85}, {4100, 94}, {4180, 100} };
  const int n = sizeof(t) / sizeof(t[0]);
  if (mv <= t[0][0]) return 0;
  for (int i = 1; i < n; i++)
    if (mv < t[i][0]) return t[i-1][1] + (mv - t[i-1][0]) * (t[i][1] - t[i-1][1]) / (t[i][0] - t[i-1][0]);
  return 100;
}
static int pmu_rest_mv = -1;              // first battery reading of this wake on battery power (-1 = none)

void pmu_update_vdd() {
  pmu_last_ok = pmu_read(AXP_REG_IC_TYPE) >= 0;
  int mv = pmu_batt_mv();
  pmu_last_mv = mv;
  pmu_last_st = pmu_read(AXP_REG_STATUS);
  pmu_last_in = pmu_read(0x00);
  if (pmu_last_in >= 0 && mv > 0) {
    bool usb = pmu_last_in & 0x20;
    if (!usb && pmu_rest_mv < 0) pmu_rest_mv = mv;
    pmu_battery_run(usb);
  }
  pmu_last_ma = pmu_batt_ma();
  _set(VAR_ADC_VDD, mv > 0 ? supply_mv_to_adc(mv) : 4095);
}

// LoRa control lines to their idle levels (every boot): chip select high, clock and data low, all held
// so they keep these levels through deep sleep
static void tbeam_lora_pins() {
  const gpio_num_t pins[] = { (gpio_num_t)LORA_CS, (gpio_num_t)LORA_SCK, (gpio_num_t)LORA_MOSI };
  pinMode(LORA_CS, OUTPUT);   digitalWrite(LORA_CS, HIGH);    // set before the hold is released: CS never floats
  pinMode(LORA_SCK, OUTPUT);  digitalWrite(LORA_SCK, LOW);
  pinMode(LORA_MOSI, OUTPUT); digitalWrite(LORA_MOSI, LOW);
  for (gpio_num_t p : pins) gpio_hold_dis(p);
  pinMode(LORA_CS, OUTPUT);   digitalWrite(LORA_CS, HIGH);
  pinMode(LORA_SCK, OUTPUT);  digitalWrite(LORA_SCK, LOW);
  pinMode(LORA_MOSI, OUTPUT); digitalWrite(LORA_MOSI, LOW);
  for (gpio_num_t p : pins) gpio_hold_en(p);
}

// Let other code drive the LoRa radio (e.g. a LoRa library). Call tbeam_lora_pins() when done with it.
void lora_release() {
  gpio_hold_dis((gpio_num_t)LORA_CS);
  gpio_hold_dis((gpio_num_t)LORA_SCK);
  gpio_hold_dis((gpio_num_t)LORA_MOSI);
}

static uint8_t sx127x_rw(uint8_t addr, uint8_t val) {
  SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(LORA_CS, LOW);
  SPI.transfer(addr);
  uint8_t r = SPI.transfer(val);
  digitalWrite(LORA_CS, HIGH);
  SPI.endTransaction();
  return r;
}

// Reset the radio and put it to sleep. Returns its version register (0x12 for an SX1276).
static int lora_sleep() {
  lora_release();
  pinMode(LORA_CS, OUTPUT);
  digitalWrite(LORA_CS, HIGH);
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_CS);
  pinMode(LORA_RST, OUTPUT);
  digitalWrite(LORA_RST, LOW);
  delay(1);
  pinMode(LORA_RST, INPUT);                       // released: the radio's own pull-up takes it high
  delay(10);
  int ver = sx127x_rw(SX127X_REG_VERSION & 0x7f, 0);
  if (ver == 0x12) {
    sx127x_rw(SX127X_REG_OPMODE | 0x80, 0x00);    // FSK sleep (LoRa mode can only be chosen while asleep)
    sx127x_rw(SX127X_REG_OPMODE | 0x80, 0x80);    // LoRa sleep
  }
  SPI.end();
  pinMode(LORA_MISO, INPUT);
  tbeam_lora_pins();
  return ver;
}

// Power-on setup, first thing in setup(): radio supply on (before anything drives its pins), radio asleep,
// GPS off. Writes no RTC memory (startup() clears it afterwards).
void tbeam_power_on() {
  int type = pmu_read(AXP_REG_IC_TYPE);
  tbeam_pmu_found = type >= 0;
  if (tbeam_pmu_found) {
    pmu_write(AXP_REG_LDO23_V, 0xff);                          // LDO2 and LDO3 at 3.3 V
    int out = pmu_read(AXP_REG_OUTPUTS);
    if (out >= 0) pmu_write(AXP_REG_OUTPUTS, (out | AXP_OUT_DCDC1 | AXP_OUT_DCDC3 | AXP_OUT_LDO2) & ~AXP_OUT_LDO3);
    int adc = pmu_read(AXP_REG_ADC_EN);
    if (adc >= 0) pmu_write(AXP_REG_ADC_EN, (adc & 0x03) | 0xc0);  // battery voltage and current ADCs only (USB ones read 0 on the T-Beam)
    pmu_write(0xb8, 0x80);                                     // charge counter on (never cleared: see pmu_coulomb())
    // IRQ line (GPIO35) for the power button only: short press (0x42 bit 1) and long press (bit 0)
    pmu_write(0x40, 0); pmu_write(0x41, 0); pmu_write(0x42, 0x03); pmu_write(0x43, 0); pmu_write(0x4a, 0);
    for (uint8_t r = 0x44; r <= 0x47; r++) pmu_write(r, 0xff);   // clear everything pending
    pmu_write(0x4d, 0xff);
    // Power button timing (0x36): on after 512 ms, long press at 2 s, power off when held 6 s
    int pek = pmu_read(0x36);
    if (pek >= 0) pmu_write(0x36, (1 << 6) | (2 << 4) | 0x08 | (pek & 0x04) | 1);
    // Charge LED (CHGLED) back to the charger. Firmware such as SoftRF
    // takes it over (register control, bit 3) and the AXP192 keeps that setting while a cell is fitted.
    int led = pmu_read(0x32);
    if (led >= 0) pmu_write(0x32, led & ~0x08);
    debug("tbeam_power_on(): AXP192 IRQ status 44=%02x 45=%02x 46=%02x 47=%02x",
      pmu_read(0x44) & 0xff, pmu_read(0x45) & 0xff, pmu_read(0x46) & 0xff, pmu_read(0x47) & 0xff);
    debug("tbeam_power_on(): AXP192 regs 00=%02x 01=%02x 12=%02x 30=%02x 32=%02x 33=%02x 82=%02x 84=%02x",
      pmu_read(0x00) & 0xff, pmu_read(0x01) & 0xff, pmu_read(0x12) & 0xff, pmu_read(0x30) & 0xff, pmu_read(0x32) & 0xff,
      pmu_read(0x33) & 0xff, pmu_read(0x82) & 0xff, pmu_read(0x84) & 0xff);
    delay(20);                                                 // radio supply settles; first battery sample
  }
  tbeam_lora_ver = lora_sleep();
  debug("tbeam_power_on(): AXP192 %s (type 0x%02x), LoRa version 0x%02x%s, battery %d mV",
    tbeam_pmu_found ? "found" : "NOT FOUND", type & 0xff, tbeam_lora_ver & 0xff,
    tbeam_lora_ver == 0x12 ? " (SX127x, asleep)" : " (not an SX127x: left as it is)", pmu_batt_mv());
}

// Every boot, before anything else: keep the radio's lines at their idle levels
void tbeam_boot() {
  tbeam_lora_pins();
  tbeam_pmu_found = pmu_read(AXP_REG_IC_TYPE) >= 0;          // the power log reads the AXP192 on every wake
}

// Power button (PWR, the AXP192's PEK). Returns 1 = short press, 2 = long press (the AXP192 cuts the power if
// it's held on to its shutdown time, 6 s by default), 0 = none. Clears the AXP192's status and re-arms the
// ULP. If the IRQ line is still low afterwards, it isn't pulled up on this board: the ULP stops watching it.
int pmu_power_key() {
  int st = pmu_read(0x46);
  if (st < 0) return 0;
  int press = (st & 0x01) ? 2 : (st & 0x02) ? 1 : 0;
  pmu_write(0x46, 0x03);
  delayMicroseconds(200);
  bool high = rtc_gpio_get_level(PEK_IRQ_GPIO);
  if (!high) {
    for (uint8_t r = 0x44; r <= 0x47; r++) pmu_write(r, 0xff);
    pmu_write(0x4d, 0xff);
    delayMicroseconds(200);
    high = rtc_gpio_get_level(PEK_IRQ_GPIO);
  }
  _set(VAR_PEK_EN, high ? 1 : 0);
  _set(VAR_PEK_LATCH, 0);
  if (!high) debug("pmu_power_key(): IRQ line (GPIO35) stays low: power button not watched");
  return press;
}

// Every boot: watch the power button if the IRQ line reads high (released) with nothing pending
void tbeam_power_key_arm() {   // after init_gpio() (GPIO35 an RTC input)
  if (_get(VAR_WAKE_REASON) != WAKE_POWER_KEY) pmu_power_key();
}

// Just before deep sleep: digital pads keep their held levels through sleep only with this set
void tbeam_sleep() { gpio_deep_sleep_hold_en(); }

// Power state for status.json (cached values): "power":"usb|battery", "charging", "battery_ma"
// Battery-run result for status.json: "battery_run":{hours, mah, avg_ma, est_days, running} or null.
// Battery gauge: "battery_pct" (resting voltage, on battery only) and "battery_days" (from the run's average).
String tbeam_run_json(int capacity_mah) {
  bool running = _get(VAR_BRUN);
  uint32_t mins = brun_minutes();
  String j;
  float avg = -1;
  if (mins < 1) j = running ? "\"battery_run\":{\"running\":true}," : "\"battery_run\":null,";
  else {
    float hours = mins / 60.0f;
    float mah = ((((uint32_t)_get(VAR_BRUN_UAH_H) & 0xffff) << 16) | (_get(VAR_BRUN_UAH_L) & 0xffff)) / 100.0f;
    avg = mah / hours;
    char buf[200];
    snprintf(buf, sizeof(buf), "\"battery_run\":{\"hours\":%.2f,\"mah\":%.2f,\"avg_ma\":%.3f,\"est_days\":%.0f,\"capacity_mah\":%d,\"running\":%s},",
      hours, mah, avg, avg > 0.001f ? capacity_mah / avg / 24.0f : -1.0f, capacity_mah, running ? "true" : "false");
    j = buf;
  }
  bool usb = pmu_last_in >= 0 && (pmu_last_in & 0x20);
  int pct = (!usb && pmu_rest_mv > 0) ? liion_pct(pmu_rest_mv) : -1;
  j += "\"battery_pct\":" + String(pct) + ",";
  // Days left: usable charge above the park voltage (~5 %) at the measured average current (needs a run of 6 h+)
  float days = (pct > 5 && avg > 0.001f && mins >= 360) ? capacity_mah * (pct - 5) / 100.0f / avg / 24.0f : -1;
  j += "\"battery_days\":" + String(days, 0) + ",";
  return j;
}

String tbeam_power_json() {
  if (pmu_last_mv < 0 || pmu_last_st < 0 || pmu_last_in < 0) return "\"power\":null,\"charging\":false,\"battery_ma\":null,";
  bool usb = pmu_last_in & 0x20;
  bool chg = pmu_last_st & 0x40;
  return String("\"power\":\"") + (usb ? "usb" : "battery") + "\",\"charging\":" + (chg ? "true" : "false") +
    ",\"battery_ma\":" + (pmu_last_mv > 0 ? String(pmu_last_ma) : String("null")) + ",";
}

// Uses only cached values: safe to call from the web server task
String tbeam_describe() {
  char buf[160];
  int mv = pmu_last_mv;
  char cur[48] = "";
  if (mv > 0 && pmu_last_st >= 0)
    snprintf(cur, sizeof(cur), ", %s %d mA%s", pmu_last_ma > 0 ? "charging" : "drawing", abs(pmu_last_ma),
      (pmu_last_st & 0x80) ? ", CHIP HOT" : "");
  snprintf(buf, sizeof(buf), "T-Beam: AXP192 %s, LoRa %s, GPS off, battery %s%s",
    pmu_last_mv < 0 ? "not read yet" : pmu_last_ok ? "ok" : "missing",
    tbeam_lora_ver == 0x12 ? "SX127x asleep" : tbeam_lora_ver < 0 ? "not checked since wake" : "not found",
    mv > 0 ? (String(mv) + " mV").c_str() : mv == 0 ? "none (USB)" : "?", cur);
  return String(buf);
}
