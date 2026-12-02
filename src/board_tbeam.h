/*
 * board_tbeam.h
 *
 * LilyGO T-Beam T22 v1.1 support (build flag BOARD_TBEAM; pin map in ulpdefs.h).
 *
 * The board's own parts keep their pins, so the LoRa radio stays usable:
 *   - SX1276 LoRa: SCK 5, MISO 19, MOSI 27, CS 18, RST 23, DIO0 26, DIO1 33, DIO2 32
 *   - NEO-6M GPS: UART on GPIO34 (from GPS TX) and GPIO12 (to GPS RX)
 *   - AXP192 power chip: I2C on GPIO21/22, IRQ on GPIO35. DCDC3 powers the ESP32, LDO2 the LoRa radio,
 *     LDO3 the GPS. DCDC1 feeds the header's 3.3 V pin on some boards: it's kept on.
 *   - Board LED on GPIO4 (lit when low), middle button on GPIO38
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

#ifdef BOARD_TBEAM

#include <Wire.h>
#include <SPI.h>
#include <driver/gpio.h>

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

void pmu_update_vdd() {
  pmu_last_ok = pmu_read(AXP_REG_IC_TYPE) >= 0;
  int mv = pmu_batt_mv();
  pmu_last_mv = mv;
  pmu_last_st = pmu_read(AXP_REG_STATUS);
  pmu_last_in = pmu_read(0x00);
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
    if (adc >= 0) pmu_write(AXP_REG_ADC_EN, adc | 0xc0);         // battery voltage and current ADCs
    // Red LED (CHGLED) back to the charger: lit while charging, off when full. Firmware such as SoftRF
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
void tbeam_boot() { tbeam_lora_pins(); }

// Just before deep sleep: digital pads keep their held levels through sleep only with this set
void tbeam_sleep() { gpio_deep_sleep_hold_en(); }

// Power state for status.json (cached values): "power":"usb|battery", "charging", "battery_ma"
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

#endif // BOARD_TBEAM
