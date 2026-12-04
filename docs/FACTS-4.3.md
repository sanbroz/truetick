# TrueTick 4.3 fact sheet (source of truth for the docs; checked against the code on 2026-12-03)

Delete this file once the docs are updated, or keep it as a changelog note. Where a doc disagrees with this
sheet, this sheet wins; where this sheet is silent, the code wins (src/board.h, src/ulppins.h, src/espclock4.cpp,
src/settings.h, src/voice.h, src/chime.h, src/board_tbeam.h, platformio.ini, flash.ps1, release.ps1).

## One firmware, three hardware types

The same `truetick-std.bin` runs on every board (release also publishes it as `truetick-nodiv.bin`,
`truetick-xtal.bin`, `truetick-tbeam.bin`: identical files, so clocks on older per-board firmware find an update).
At power-on (and after any restart, e.g. a firmware update) it detects the board before driving any pin:

1. AXP192 power chip answering on I2C SDA 21 / SCL 22 -> **LilyGO T-Beam T22 v1.1**
2. a 32.768 kHz crystal oscillating on GPIO32/33 -> **minimum board** (crystal map)
3. neither -> **ESP32 board** map (DevKitC V4, DOIT ESP32 DevKit V1, NodeMCU-32S, WeMos/LOLIN D1 Mini32, LOLIN32 Lite,
   bare ESP32-WROOM-32 / ESP-32S module on an adapter board)

A battery divider on GPIO33 (ESP32 map) is detected by charging the pin low with the internal pull-down for 200 us,
releasing it and reading the ADC 0.5 ms later: above 1000 counts = divider fitted (works up to a few megohms, with or without a capacitor).
The Board tile in Clock details shows the detected board name. GPIO34 (crystal map) has no internal pulls, so the divider there is assumed fitted.
The result is stored in RTC memory; deep-sleep wakes reuse it. The ULP program exists in three compiled copies
(one per pin map) and the right one is loaded.

Not supported: ESP32-C3, -S2, -S3, -C6, -H2 (no ULP-FSM co-processor; the hands are driven by the ULP in deep sleep).

## Pin maps (all inputs to GND use the chip's internal pull-up unless stated)

| Function | ESP32 map (DevKitC etc.) | Minimum board (crystal) | T-Beam T22 v1.1 |
|---|---|---|---|
| Clock coil (H-bridge via two pins, coil in series with R) | 25, 27 | 25, 27 | 25, 13 |
| Status LED | 2 (lit high) | 2 (lit high) | 4 (red, lit low; on board) |
| Config button (to GND) | 0 (BOOT) | 0 | 38 (middle button, on board, pulled up on board) |
| Pause / factory-reset button (to GND) | 4 | 4 | none (middle button held at power-on = factory reset) |
| Power button | - | - | PWR, via AXP192; IRQ on GPIO35 |
| Battery measurement | divider 1:2 on 33 (optional, auto-detected) | divider 1:2 on 34 | AXP192 over I2C (voltage, current, coulomb counter) |
| 32.768 kHz crystal | - | 32, 33 | - |
| SET switch (to GND) | 14 | 14 | 36 (input-only: external 100k pull-up R7 to 3V3 and 100 nF C9 to GND; same wiring as before 4.3) |
| OFF position + digit buttons H10 H1 M10 M1 | 23 + 18 19 21 22 (one pin each, to GND) | same | resistor ladder on 39 (ADC1 ch 3): 470k pull-up R8 to 3V3, 10 nF C10; OFF = ground; H10 220k, H1 47k, M10 680k, M1 1.5M to GND |
| MAX98357A I2S: BCLK / LRC / DIN | 26 / 5 / 12 | 26 / 5 / 12 | 14 / 0 / 2 |
| PAM8302 analog amp input (DAC), instead of MAX98357A | 26 (through 1 uF) | 26 | not available (26 is LoRa DIO0) |
| Amp enable (MAX98357A SD_MODE / PAM8302 SD; high = on, held low in sleep. Minimum board: Q4 P-FET switches the amp power, low = on, held high in sleep; without Q4 a setting makes it high = on) | 15 | 15 | 15 |
| GPS | - | optional J6 lead: power switch Q1 on 16 (low = on), module TX -> 36, 17 -> module RX through 1k, PPS -> 39 (board ready, firmware to come) | NEO-6M on board: RX 34, TX 12, power from AXP192 LDO3 |
| Hall sensor (hands at 12) | - | optional J7 lead: DRV5032 signal -> 35 through 1k (board ready, firmware to come) | - |
| Stay-awake jumper (to GND) | 13 | 13 | - (none: 33 carries LoRa DIO1) |
| Serial (flashing, debug log in test builds) | TX0 1 / RX0 3 | 1 / 3 (programming header) | 1 / 3 (USB CP2104) |

Board notes:
- DevKitC V4 has no user LED: wire LED + 330 ohm from GPIO2 to GND. DOIT DevKit V1, NodeMCU-32S and D1 Mini32 have one on GPIO2.
- LOLIN32 Lite: its LED is on GPIO22 (shared with M1: the LED lights while M1 is pressed); GPIO21 is not broken out, so no M10 button.
- Strapping pins used: 0 (config, BOOT), 2 (LED), 5 (I2S LRC), 12 (I2S DIN; must be low at reset: the MAX98357A DIN input is high-impedance, fine), 15 (amp enable).
- Bare ESP-32S/WROOM adapter boards: use only the exposed GPIOs; SD0-SD3, CMD, CLK are the flash chip's and must stay unconnected.
- T-Beam T22 v1.1: the SX1276's DIO1 is wired to GPIO33 and DIO2 to GPIO32 on the board (measured: 33 reads low with its
  pull-up on and nothing connected), so leave 32 and 33 unconnected. Firmware 4.3 first put SET on 32 and a stay-awake
  jumper on 33 on the belief that DIO1/DIO2 only went to the LoRa_IO1/IO2 pads; that was wrong, and SET is back on 36
  (GPIO36 and 39 dip low for a moment whenever an ADC powers up, hence the 100 nF). The SX1276 is
  held in sleep by the firmware (CS 18 high, SCK 5 / MOSI 27 low, held through deep sleep). LoRa RST is 23, DIO0 26.
- T-Beam header (from LilyGO's pinout): left VP36, VN39, RST, 15, 35, 32, 33, 25, 14, 13, 2, GND, 5V;
  right TX1, RX3, 23, 4, 0, GND, DCDC1, GND, 21, 22, 3V3, LoRa_IO1, LoRa_IO2. Buttons: PWR (AXP192), GPIO38 (middle), RST.
- Minimum board PCB v1.0 (hardware/min-board, KiCad 10; ready to order 2026-12-04, not yet built): 100.1 x 64.1 mm, 2 layers,
  1.6 mm, all parts on one face, mounted beside the movement (tallest parts 11-12 mm, inside the movement's ~16 mm).
  ESP32-WROOM-32E soldered on; HT7833 LDO (SOT-89, ~4 uA) from a Li-ion cell on JST XH J3 (JP1 + no U2 = LiFePO4 direct);
  MAX98357A module on a socket, its power switched by AO3401A Q4 (IO15 low = on); JST XH side-entry for battery, coil,
  speaker, GPS (J6) and Hall (J7); 1x6 programming header J2 (3V3 GND TX0 RX0 EN IO0). Through-hole parts except U1, U2
  and the SOT-23 FETs; all from Indian shops. Options by fitted parts: GPS, Hall, slide switch + digit buttons, pause,
  stay-awake jumper, coil clamps, reverse-battery FET Q3 (cut JP2), amp without Q4 (JP4/JP5 + amp_hi setting).
  ERC 0, DRC 0. ORDER.md lists the fab settings, parts and shops, assembly order and pre-order checks.
- Amplifier and coil can share 3V3; the MAX98357A runs from 3V3 (or 5V for more volume when on USB-powered builds).

## Flashing

- `.\flash.ps1` finds the board's USB-serial chip by VID/PID (CP210x 10C4:EA60/EA70, CH340 1A86:7523/7522, CH9102 1A86:55D4,
  FTDI 0403:6001/6010), builds the release env and flashes. `-List` shows ports, `-Port COMx` picks one, `-Env espclock4-test` another build.
  A port with VID 303A (ESP32 native USB) is the C3/S2/S3 family and is refused.
- Bare module / minimum board: USB-serial adaptor on the programming header (3V3, GND, TX->RX0, RX->TX0, EN, IO0);
  hold CONFIG (IO0) while pulsing EN to enter the bootloader.
- Before flashing a running clock, press Save on its page or the config button: the USB flash resets the chip, and the clock
  records where the hands are on those events.
- After the first flash: updates over WiFi from GitHub releases (daily if "Update automatically") or a .bin upload on the page
  (Firmware card, or `curl -F "fw=@firmware.bin" http://<clock>.local/update`).
- Release: `.\release.ps1 4.3.0` builds once, saves the four names in `release\`; create the GitHub release by hand and attach all four.

## PlatformIO envs

`espclock4` (release, every board), `espclock4-test` (deep-sleeps, serial debug, 60 s settings window),
`espclock4-debug` (always awake, /debug endpoints), `espclock4-xlocktest` (crystal-lock code on a board without a crystal; bench only).

## Default thresholds per board (settings, changeable)

boost = supply_vlow + 200 mV, park = supply_vlow + 150 mV:
- ESP32 board: supply_vlow 3100 -> boost below 3.30 V, park below 3.25 V (only with a divider fitted; without one, the supply counts as full)
- Minimum board (Li-ion through the HT7833): 3300 -> boost below 3.50 V, park below 3.45 V. LiFePO4 straight on 3V3 (JP1 closed): set boost 3100 and park 3050 on the settings page
- T-Beam (18650 via AXP192): 3300 -> boost below 3.50 V, park below 3.45 V
- SET switch and digit buttons: on by default except T-Beam (enable under For the installer once wired; floating ladder reads OFF).

## Timekeeping

- ULP co-processor drives the coil and counts seconds while the main CPU deep-sleeps.
- Without a crystal: internal RC tuned against NTP; checks every 5 min, 15 min, 30 min, 1 h, then every 2 h.
- With the crystal (minimum board): ULP counts crystal seconds; the firmware measures and trims the crystal (~1 ppm), then checks once a day.
- T-Beam: GPS fallback when WiFi or NTP fails (or GPS only), GPS powered only while used.
- Hands ahead: stop and wait (or run backwards if Allow reverse). Behind: fast-forward 2/4/8 ticks per second, unless waiting is quicker.
- Status shown with the hands: :55 = no WiFi for fault_hours (default 24 h); :50 = WiFi but no time server; 12:00:00 = flat battery (parked).
- Five-tick self-test at power-on; two quick ticks after a manual sync.

## Chimes and spoken help

- Westminster or Whittington; **every quarter, every half hour, or on the hour** (setting "Chime"); hour strikes on/off; volume; quiet hours (default 22 to 7).
- The ULP wakes the CPU only for the chimes chosen (half-hour mode: wakes at :00 and :30 only; verified on hardware).
- Synthesis at 22050 Hz; ~33% CPU load at 80 MHz with WiFi off. A chime wake lasts ~9 s (quarter) to ~32 s (hour with 9 strikes).
- Outputs: MAX98357A (I2S) on every board; PAM8302 on the DAC (GPIO26) on ESP32 and minimum boards only.
- **Spoken help** (setting, default on; needs a chime output; silent in quiet hours; never on background wakes):
  12 English clips (Windows "Zira" voice, 11025 Hz 4-bit IMA ADPCM, ~368 KB, 68 s total), played through the chime speaker:
  first setup (T-Beam only, before the setup hotspot appears, even before a speaker is chosen),
  settings page open after a button press, WiFi failed after a button press, power-on sync result (synced / no WiFi / no time server),
  battery change saved, battery change cancelled, SET mode entered / done / invalid time / cancelled (nothing keyed).
  Speech stops as soon as a button is pressed or the SET switch moves. Not spoken on a parked (flat) battery.
  Clips are rebuilt from tools/voice/lines.txt with tools/voice/make_voice.ps1.

## Buttons and lights (release build)

- Settings page open for 5 minutes after power-on, after a config-button press, and extended while in use. Page: http://truetick-xxxx.local/ (rename it, e.g. kitchen.local).
- Config button short press: page opens, clock keeps running; if stopped for a battery change, restarts the hands.
- Config button held 3 s (LED blinks fast), release: hands stop, position saved, three long flashes = safe to remove the battery.
- Pause button (ESP32/minimum board, GPIO4): short press pauses + page; hold ~10 s = factory reset.
- T-Beam: middle button = config button; PWR short = config press; PWR held 2 s = save hands; 6 s = AXP192 power-off. Middle button held at power-on = factory reset. RST restarts without saving the hands: avoid.
- SET switch (when fitted): flip to SET as the second hand reaches 12, set hour/minute with the knob, key the time shown with H10 H1 M10 M1 (24 h, beep per press), flip back. Flipping back with nothing keyed cancels: hands unchanged (tested on the T-Beam).
- LED: off = fine; double blink = page open; fast blink = connecting / button held 3 s; steady = setup portal; short blink every 4 s = time checks failing; short blink every 2 s = hands ahead, waiting; three long flashes = safe to remove battery. T-Beam blue LED = charging (AXP192).
- Stay-awake jumper (13; none on the T-Beam) to GND: never sleeps, page always on, works in the release build; the page says it's fitted. Pull it to sleep again.

## Settings page

Home card: clock face drawing with the hands' position, state, local time and date, and three tiles: Battery (% and days on T-Beam, voltage with a divider, "USB"/"Charging"), Last sync, Chimes (Quarters / Half hours / Hours / Quiet now / Off). Buttons Set the hands, Get the time.
Cards: Chimes (speaker, tune, Chime: every quarter / every half hour / on the hour, volume, count the hours, Spoken help, quiet hours);
Time zone; Clock details (status tiles, name, power log link); For the installer: Time server, Movement, Battery & warning hands, Power & GPS (T-Beam), Firmware.

## Power and battery

- T-Beam: AXP192 reports battery voltage, charge/discharge current and a coulomb counter; page shows % (resting voltage), mA, measured mAh and days left after 6 h on battery. Battery capacity setting default 2600 mAh (the bench T-Beam's cell is ~2900 mAh).
- Power log: /power.csv, one line per wake (time, wake reason, awake ms, USB, battery mV, average mA, net mAh), rolls to /power-old.csv past 48 KB.
- WiFi modem sleep is turned off while the settings page is open (it caused ~80% packet loss); background syncs are unaffected.
- T-Beam battery benchmark (firmware 4.3.0, 2900 mAh 18650, read from the AXP192 coulomb counter over whole stretches with no
  settings-page sessions): asleep with the hands ticking, chimes silent (quiet hours, 8.75 h) 1.83 mA; with quarter chimes and
  the hour strike (about 4 h over two stretches) 2.5 mA. A day with chimes 07:00-22:00 averages about 2.3 mA: about 7.5 weeks on
  2900 mAh, about 9 weeks with chimes off. Firmware 4.2.1 measured the same way over 7.2 h of chimes: 2.6 mA (no change).
  An earlier figure of 1.5 mA asleep was wrong: it subtracted a settings session the counter hadn't yet recorded.
  The T-Beam's own parts (AXP192, sleeping radio, GPS backup) set most of the sleep floor. Minimum-board figures are estimates.

## Tested on hardware (2026-12-03)

DevKitC (ESP32 map): board detection (no divider), half-hour chime wakes (:00 and :30, none at :15), status tiles, chime-mode and Spoken help settings round-trip, voice trigger points (synced, settings, battery change, cancel) via serial log; no speaker on the DevKitC, so clips not heard yet.
T-Beam: everything up to 4.2.1 (LED, WiFi fix, chimes, setup wizard, sync fallback, GitHub update, uploads, PWR short/long, battery-change cancel, power log, battery benchmark), SET on GPIO36 with 100k + 100 nF in 4.2.x; universal 4.3 detection and the WiFi update from 4.2.1 to the universal binary. Not yet tested on the T-Beam: SET in firmware 4.3 (same wiring as 4.2.x) and spoken clips. Minimum board (crystal): built-in detection not yet tested on hardware.
