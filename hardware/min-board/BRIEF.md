# Minimum board PCB: brief for the KiCad session

Design the TrueTick minimum board PCB in KiCad 10 using the Konnect-EDA MCP server (`konnect`, registered
at user scope; KiCad's API server is enabled in kicad_common.json). Put the KiCad project in this folder
(`hardware/min-board/`). The result must be an ordinary KiCad project the user can open and edit.

Source of truth for the circuit: `docs/truetick-min-board.html` (schematic, parts list, pin map, layout notes)
and `docs/FACTS-4.3.md`. Firmware pin map: `src/board.h` (BOARD_XTAL) and `src/ulppins.h` (ULP_MAP 2).

## Circuit (crystal pin map)

**Through-hole rework (2026-12-03, user's specs):** every part is through-hole except the WROOM module itself (later exceptions: U2 HT7833 SOT-89 and the SOT-23 FETs Q1/Q3/Q4); the battery is off the board on a lead; all off-board wiring uses 2.5/2.54 mm connectors (JST XH for battery, coil and speaker; a plain 1x6 pin header for programming). The adapter-carrier version is kept in `route/adapter-final/`.

Required:
- U1 ESP32-WROOM-32E (4 MB, no PSRAM), soldered straight onto the board (no adapter or breakout). SMD parts on the final board: U1, U2, Q1, Q3, Q4. Original ESP32 only. Antenna end at the top board edge over a copper-free keep-out.
- J3 battery connector (JST XH 2-pin): one Li-ion/LiPo cell (3.0-4.2 V) on a lead, net VBAT. Pin 1 +, pin 2 -. No reverse-polarity FET: the keyed XH housing covers it, so check the lead's polarity once.
- U2 HT7833 LDO (3.3 V, 500 mA, about 4 uA quiescent per Holtek's HT78xx datasheet; SOT-89, assumed Holtek pinout 1 GND / 2 VIN / 3 VOUT, check the part bought) from VBAT to 3V3, C9 10 uF electrolytic at its input (was ceramic until the 2026-12-04 pre-order pass); C1/C2 on its output. Added 2026-12-03 at the user's request; the second SMD part (SOT-23 FETs Q1/Q3/Q4 are the others). Regulates down to roughly 3.5-3.7 V of cell voltage at full current (dropout); a LiFePO4 cell still works but sits below 3.3 V.
- C1 220 uF radial electrolytic bulk; C2 10 uF electrolytic + C3 100 nF ceramic disc on 3V3 (C3 at the WROOM 3V3 pin).
- R1 10k + C4 1 uF reset RC on EN (C4 electrolytic since 2026-12-04).
- Y1 32.768 kHz crystal, 2x6 mm cylinder (C26-LF size, CL 12.5 pF), lying flat at the IO32/IO33 pins; C5/C6 18 pF. GND pour under and around it, no other signals under it.
- R2/R3 1M/1M + C7 100 nF battery divider from VBAT (before the LDO) -> GPIO34. Firmware thresholds for this board (supply_vlow 2900 in src/board.h) were set for LiFePO4 on 3V3 and need Li-ion values.
- SW1 CONFIG tactile on GPIO0 to GND, R4 10k pull-up (strapping pin). Fitted: with no adapter it is the only way into the bootloader.
- D1 3 mm LED + R5 1k on GPIO2 (lit high).
- J1 coil connector (JST XH 2-pin) on GPIO25/GPIO27.
- J2 programming header (1x6 2.54 mm): 3V3, GND, TX0, RX0, EN, IO0. Not in a USB-serial adapter's own order: wire it with jumper leads (TX0 to the adapter's RX, RX0 to its TX), 3.3 V adapter only.

Optional (fit-or-not footprints on the same board):
- R6 coil series resistor (value from coil resistance) in series with J1 (fitted as 0R).
- D2-D5 BAT85 (DO-35) coil clamps, one to GND and one to 3V3 per coil line (replace the SMD BAT54S pair).
- SW7 pause button GPIO4 to GND (internal pull-up, no resistor).
- J4 stay-awake jumper GPIO13 to GND (2-pin header).
- SW2 3-position slide switch: SET -> GPIO14, OFF -> GPIO23, common GND; SW3-SW6 digit buttons H10/H1/M10/M1 -> GPIO18/19/21/22 to GND (internal pull-ups, no resistors).
- U4 socket (1x7 2.54 mm, fitted; now on the same face as every other part, see below) for the MAX98357A breakout (Adafruit 3006 layout, 17.8 x 19.05 mm), pins LRC BCLK DIN GAIN SD GND Vin: LRC GPIO5, BCLK GPIO26, DIN GPIO12, SD GPIO15, GAIN open (9 dB), GND, Vin 3V3; C8 10 uF near Vin. (Superseded 2026-12-04: Vin and SD now come from AMP_VIN through Q4, AMP_EN on IO15 is active low; C8 is an electrolytic on 3V3 next to U2.) Footprint `truetick:MAX98357A_Module_Socket` adds pads 8/9 under the module's 3.5 mm speaker-terminal holes (12.95 mm from the header row, from Adafruit's board file), routed to J5 SPEAKER (JST XH 2-pin, fitted). Fit long pins or wire links through the terminal holes instead of the screw terminal. Check a clone module's terminal position before ordering. Never add a pull-up on GPIO12 (flash-voltage strap).
- No GPS on this board. (Superseded: the GPS option J6/Q1 was added in the universal rework below.)
- No USB-serial chip, no power LED: each draws current all day. The one regulator is the low-quiescent HT7833.

## Defaults agreed so far (ask the user before changing)

- 2-layer, 1.6 mm FR4, JLCPCB design rules; ground pour both sides, stitched.
- Through-hole parts throughout (axial resistors and diodes, ceramic disc 100 nF / 18 pF and radial electrolytic capacitors, 3 mm LED, 6x6 mm THT tactile switches); SMD parts: the WROOM module, the HT7833 regulator and the AO3401A FETs (SOT-23).
- Board fits behind a standard quartz movement (64 x 56 mm); Li-ion battery off-board on the J3 lead, through the HT7833.
- WROOM antenna end overhanging or at a copper-free board edge (no copper, no pour under the antenna keep-out).
- Mounting: holes to suit the movement / clock case (ask the user for the movement's dimensions before fixing the outline).

## Steps

1. `get_installation_info`, then load the schematic toolset. Offer the user `konnect init` (installs Konnect's
   Claude skills, agents and hooks under ~/.claude) - it changes Claude's config, so only with their yes.
2. Schematic with every footprint assigned; optional parts marked DNP. ERC clean.
3. Board outline, placement (crystal next to GPIO32/33 pins, decoupling at the 3V3 pin, C1 near the cell),
   routing (Freerouting via Konnect; Java 17 is installed), pours, DRC clean.
4. Outputs: Gerbers, drill, BOM, pick-and-place, 3D render; check the render with the user.

## Universal board: options plan (PROPOSAL 2026-12-03, waiting for the user's OK before any layout)

Goal: one PCB, ordered once, that builds every variant by which parts are fitted, shallow enough for a wall clock.
"Core" = fitted on every build; everything else is DNP by default. Sleep cost = extra battery current in deep sleep.

### Pin check
GPS pins proposed by the firmware session are all free on the crystal map: U1 pin 4 IO36, pin 5 IO39, pin 27 IO16,
pin 28 IO17 are unconnected today. IO35 (pin 7) is also free and is offered below for charger status. After these,
every usable WROOM-32E GPIO is taken.

### Options

| # | Option | Parts (DNP unless core) | GPIO | Sleep cost | Firmware |
|---|--------|-------------------------|------|------------|----------|
| 1 | Core: WROOM, crystal, reset/boot, LED, coil, J2 prog | as now | as now | ESP32 deep sleep ~10 uA | none |
| 2a | Li-ion + LDO (default) | U2 HT7833 (SMD SOT-89), C9 | - | ~4 uA (HT7833 Iq) | supply_vlow 3300 (Li-ion) since 2026-12-04 |
| 2b | LiFePO4 direct | U2 not fitted, JP1 solder jumper VBAT->3V3 closed | - | 0 | existing 2900 mV thresholds fit |
| 2c | USB-C charging | footprint for a TP4056 USB-C module (2.54 pads, common in India), feeds VBAT | IO35 <- CHRG (opt., 100k pull-up) | a few uA drain into the module (to check on the module bought) | optional "charging" display |
| 2d | 2xAA + boost | NOT RECOMMENDED: needs an SMD boost IC with bypass mode, adds 1-5 uA and parts | - | 1-5 uA | AA thresholds |
| 3 | Reverse-polarity P-FET | Q2 DMG3415/AO3401 (SMD SOT-23) + JP2 bypass jumper (closed when Q2 not fitted) | - | 0 | none |
| 4 | Battery divider | R2/R3 1M/1M + C7 (core) | IO34 | ~2 uA at 4.2 V | none |
| 5 | Coil series R / clamps | R6 (0R default), D2-D5 BAT85 | IO25/27 | 0 | none |
| 6a | Chime: MAX98357A module (I2S) | U4 1x7 footprint + J5 SPEAKER, C8; Q4 P-FET switches its Vin and SD (2026-12-04) | IO5/26/12, enable IO15 (active low) | ~0 (Q4 off; to be measured) | exists |
| 6b | Chime: PAM8302 module (DAC) | footprint for PAM8302 module, IN+ from IO26 via RC, SD on IO15, shares J5 | IO26 (DAC), IO15 | 0 (SD low) | `dac` mode exists; amp choice setting to check |
| 7 | GPS | J6 1x6 2.54 header: VCC GND TX RX PPS VBCKP; Q1 DMG3415 high-side switch (SMD), gate IO16 + 100k pull-up to 3V3; R7 1k on IO17->GPS RX; JP3 + D6 BAT85 + R8 1k to VBCKP (open by default) | TX->IO36, RX<-IO17, PWR IO16, PPS->IO39 | 0 with GPS off (gate pulled high, no hold needed); 10-20 uA if JP3 closed for hot starts | new: firmware session implements (power at boot, listen for NMEA) |
| 8 | User controls | SW2 slide, SW3-SW6 digits, SW7 pause, J4 awake | as now | 0 (internal pull-ups, open switches) | exists |
| 9 | Test pads | TP for VBAT, 3V3, GND, COIL_A/B | - | 0 | none |

Rules kept: nothing that draws current all day without a jumper to cut it; no power LED; no USB-serial chip.

GPS notes:
- GPS modules have different pin orders (GY-GPS6MV2 NEO-6M is 4-pin VCC RX TX GND; NEO-M8N and ATGM336H boards vary).
  Proposal: mount the module OFF the board on a short lead (it needs sky view and must not sit behind the metal
  movement), J6 in a fixed order, the lead wired to the module's order. No swap jumpers needed. To decide: user.
- IO17 must not drive high while the GPS is off (it would back-power the module through RX): firmware keeps it
  input/low; R7 limits it anyway.
- Q1/Q3 are SMD: two more SMD exceptions (the user allowed one for the LDO). To confirm.

### Low depth (proposals, need the user's decisions)
- U1 stays the bare WROOM-32E soldered direct (lowest). The ESP-32S adapter-socket version stays in `route/adapter-final/` as an alternative board, not on this one (the sockets would add ~8.5 mm).
- One-sided build: all parts on the face away from the wall... CONFLICT with the current two-face layout (switches and amp outward). To choose.
- Tallest parts now: JST XH top-entry 9.8 mm; C1 220 uF radial 6.3x11 mm; amp module on a socket ~12 mm. Proposed:
  side-entry XH, C1 as 6.3x7 mm low-profile or laid flat, amp module soldered flat on short pins (~5 mm),
  low-profile 6x6 tactiles (4.3 mm), low slide switch. Target: max 8 mm above the board (9.6 mm with the PCB).
- Battery on board: CONFLICTS with the user's earlier spec "keep battery holder out of pcb". A flat 18650 holder is
  ~21 mm deep and a 14500 holder ~17 mm, so a cell on the board sets the depth. Proposal: keep the cell off board
  (beside the movement in the case). To confirm with the user.
- Outline: needs the movement's size (standard 56x56 mm?), shaft hole position/diameter, mounting holes, case depth,
  and whether the board sits behind the movement or beside it (both hole patterns can be on one board).

### User's decisions (2026-12-03)
- Battery: off board on the J3 XH lead (no holder on the PCB).
- All parts on one face; target max 8 mm part height.
- GPS: off board on a lead to a fixed 1x6 header J6 (VCC GND TX RX PPS VBCKP).
- SMD exceptions allowed: HT7833 LDO, GPS power P-FET, reverse-polarity P-FET (SOT-23).
- Still needed from the user: movement size, shaft hole, mounting holes, case depth, behind vs beside mounting; and
  which of options 2b/6b/9 to include (2d 2xAA proposed to drop).
- Dropped: 2c USB-C charging (user, 2026-12-03). IO35 stays free.
- 2026-12-03 decisions: keep 2b LiFePO4 direct (JP1); no PAM8302 (6b dropped); add test pads (9); board sits BESIDE
  the movement (no shaft hole, depth limit is the movement's own ~16 mm). 2xAA (2d) not built (no answer to the
  proposal to drop it; easy to revisit).

### Built so far (2026-12-03, universal rework)
- Schematic: added Q3 reverse-battery P-FET (J3 now on net BAT_IN, Q3 D->S to VBAT, gate GND) with JP2 bridged
  bypass; JP1 open jumper VBAT->3V3 for LiFePO4; GPS block J6 (JST XH 6-pin side-entry: VCC GND TX RX PPS VBCKP),
  Q1 high-side P-FET (S 3V3, D GPS_VCC, G GPS_PWR=IO16, R9 100k pull-up), R7 1k IO17->GPS_RX, GPS_TX->IO36,
  PPS->IO39, JP3 + D6 BAT85 + R8 1k for V_BCKP; TP1-TP5 (VBAT, 3V3, GND, COIL_A_OUT, COIL_B). ERC 0.
- DNP by default: C10, C11, D2-D6, J4, J6, J7, Q1, Q3, R7-R12, SW2-SW7. Jumpers and test pads are out of the BOM.
- Low height: J1/J3/J5 side-entry JST XH (S2B-XH-A), J2/J4 right-angle pin headers, C1 6.3x7 mm can.
- PCB: all parts on the front face, board 100 x 64 mm (beside the movement), 4 corner M3 holes.
  Previous two-face board kept in route/twoface-final.kicad_pcb/.kicad_sch.
- Routed with Freerouting 2.6.0 CLI (C:/Users/user/AppData/Local/freerouting-cli/freerouting-cli.exe,
  `-de x.dsn -do x.ses --router.autorouter.max_passes=300`; -mp/-mt are deprecated in 2.x). Crystal keep-out
  plus a small F.Cu strip under Y1 pin 2. DRC 0 / unconnected 0 / parity 0, ERC 0. Fab outputs and
  render/truetick-min-top.png regenerated; assembly PDF is fab/truetick-min-assembly-universal.pdf.
- Part numbers for JLCPCB (2026-12-03, hidden fields MPN / Manufacturer / LCSC, LCSC pages read the same day):
  U1 ESP32-WROOM-32E-N4, Espressif, LCSC C701341 (Extended); U2 HT7833, Holtek, LCSC C50936 (Extended; Holtek
  HT78xx datasheet Rev 1.50 confirms SOT-89 pin 1 GND, 2 VIN, 3 VOUT); U4 Adafruit 3006 breakout, not stocked
  by JLCPCB (plugged into its socket by hand). Avoid the HXY/UMW "HT7833" clones (450 mA, pinout unchecked).
  Synced to the board with Copperpour; Gerbers unchanged. BOMs regenerated with the new columns.
  Copperpour's live update left two DRC warnings (lib_footprint_mismatch on U1 and U2: a silk polygon lost its
  repeated closing point); KiCad's Update Footprint from Library on U1/U2 clears them. Backup: route/pre-mpn.*.
- Hall sensor input J7 (2026-12-03, all DNP by default): JST XH 3-pin side-entry (S3B-XH-A), pins 1 3V3, 2 GND,
  3 SIG. SIG -> R10 1k series -> HALL_IN = GPIO35 (pin 7, input only, no internal pulls); C10 100 nF to GND (RC
  filter) and R11 1M pull-down to GND are DNP options; no pull-up (use a push-pull sensor, or fit a pull-up on the
  sensor lead for open-drain). Current: the sensor's own ~1 uA (e.g. DRV5032) plus ~3.3 uA through R11 when fitted
  and the line is high. Placed at the board's left edge; only the new nets were routed (existing routing and GND
  stitching kept). IO35 is no longer free.
- Silkscreen pass (2026-12-03): the stale back-side labels are gone. Front labels: J2 3V3 GND TX0 RX0 EN IO0 in
  pin order (pin 1 = 3V3 at the top, vertical text), J3 "BAT" with + over pin 1 and - over pin 2, J1 COIL, J5 SPK,
  J6 VCC GND TX RX PPS BKP, J7 HALL 3V3 GND SIG. Board name "TrueTick min v1.0" and date 2026-12-03. All text is
  1.0 mm high, 0.15 mm stroke (JLCPCB minimum); crowded references moved clear of pads and other silk.
- Drill files now split per JLCPCB's KiCad guide: truetick-min-PTH.drl and -NPTH.drl (Excellon, mm, decimal,
  absolute origin, alternate oval mode) plus drill maps; stale drill files recycled and the Gerber zip rebuilt from
  clean. DRC: 0 errors, 0 unconnected, parity 0 (the two U1/U2 library warnings remain), ERC 0.
  Backup before this work: route/pre-hall.kicad_pcb / .kicad_sch.
- GPS power check (2026-12-03): modules peak 67 mA (u-blox) to 100 mA (ATGM336H); VCC ripple < 50 mVpp. Q1 is a
  hard switch: modules with ~0.1 uF on VCC (GY-NEO6MV2) are fine; 10-20 uF dips 3V3 by 0.13-0.25 V; 47 uF+ would
  want a soft-start (10k gate resistor + 100 nF gate-drain), not yet fitted. A bigger cap on GPS_VCC makes the dip
  worse; C1 220 uF on 3V3 is the reservoir. BN-880 needs 3.6 V min (not for this rail). Firmware: set IO17 input or
  low before switching the GPS off (back-power through its RX pin).
- GPS soft-start built (2026-12-04, user's yes): IO16 -> R12 10k -> GPS_GATE (Q1 gate, R9 100k pull-up to 3V3)
  and C11 100 nF gate to drain (GPS_VCC), the Miller method of onsemi AND9093. GPS_VCC ramps at ~2 V/ms (~1.6 ms),
  ~94 mA into 47 uF instead of amps; turn-off also slows to 1-2 ms. Final Vgs about -3.0 V (Rds(on) spec at -2.5 V).
  R12 vertical axial, C11 3 mm disc, beside Q1; both DNP, fitted with the GPS. Firmware unchanged (IO16 low = on).
- IR remote: dropped (user, 2026-12-04). No output GPIO is free for an IR LED, and an IR receiver on J7 would draw
  ~0.35 mA all the time (about 8 mAh a day). J7 stays a Hall sensor input.
- Logo (2026-12-04): hardware/min-board/logo/ (logo.py makes every file). A dial whose hands make a tick (hour hand
  10:30, minute hand ~1:05 breaking out through the rim); monoline wordmark, "True" light, "Tick" bold, the i's dot
  in the accent colour. Same strokes go to the silkscreen (group "TrueTick logo", 24 x 5 mm, bottom right, with
  "min board v1.0 2026-12-04"), the web page header (src/settings.h, mustard tick on the dark bar) and the favicon.
- Board after these changes: DRC 0 errors / 0 unconnected / parity 0 (the two U1/U2 library warnings remain),
  ERC 0, all silk text >= 1.0 mm. Fab outputs, BOMs, CPL, renders, schematic PDF regenerated.
  Backup before this work: route/pre-softstart.kicad_pcb / .kicad_sch.
- Parts policy (user, 2026-12-04): common, off-the-shelf, hand-solderable parts that are easy to buy in small
  quantities in India (robu.in, zbotic.in); through-hole where possible; standard aluminium electrolytics; no
  matching to JLCPCB/LCSC stock. Firmware may change to suit the hardware. A TI TPS22919 load switch and a 1210
  100 uF MLCC were tried that morning and withdrawn for this reason (kept only as route/tps22919-variant.*).
- Amp power switch (2026-12-04): Q4 AO3401A P-FET (SOT-23, the same part as Q1/Q3) between 3V3 and a new net
  AMP_VIN, which feeds U4 Vin (pin 7) and U4 SD (pin 5); SD is high whenever the amp is powered (left channel, as
  before). Gate network, all through-hole: R13 100k gate to 3V3 (off by default), R14 10k from AMP_EN (IO15) to
  the gate, C13 100 nF gate to drain. R14/C13 make the same Miller soft start as R12/C11 on Q1, so the module's
  input capacitor charges over ~1-2 ms instead of stepping 3V3 down. All fitted.
  FIRMWARE CHANGE NEEDED: AMP_EN is now active LOW (IO15 low = amp on, high or input = off). IO15's own boot
  pull-up and R13 keep the amp off through reset and deep sleep; firmware should leave IO15 high or as an input in
  deep sleep (no hold needed). Also: wait ~5 ms after switching the amp on before the first I2S audio, and keep
  the I2S pins (IO26/5/12) low or as inputs while it is off, in case the amp's inputs clamp to its Vin (not yet
  checked against the MAX98357A datasheet). Off, the amp and its 1M SD resistor are unpowered; the remaining drain
  is Q4's leakage (AO3401A data sheet: 1 uA max, typically far less), against ~3-4 uA before. To be measured.
- C1 stays the fitted 3V3 bulk: 220 uF standard aluminium electrolytic, 6.3 mm can (10 V or 16 V rating is fine).
  Leakage of a general-purpose can is specified as 0.01 CV or 3 uA, whichever is larger, after a few minutes of
  charge; real parts at 3.3 V usually sit well below that. A "low leakage" series is an option if one turns up.
- SW2 footprint changed to the Indian-stock 1P3T slide switch: Shou Han SS-13D07VG4 (robu.in, Rs 3.31, in stock
  2026-12-04) or SS-13D01 1P3T (robu.in Rs 2.76, zbotic.in Rs 12.98, in stock). Project footprint
  truetick:SW_Slide_SP3T_SS-13D07_Straight from the Shou Han drawing: 4 pins 0.8 mm at 4 / 2 / 2 mm spacing,
  2 slotted lugs (1.5 x 0.7) 12.4 mm apart, body 12.8 x 4.4 mm, 4.7 mm tall plus 4 mm knob. Pads are numbered for
  KiCad's SW_SP3T symbol: the 2nd pin (common) is pad 3 = GND, the 3rd pin (middle position) is pad 2 = open (ON),
  the 1st and 4th pins are OFF (IO23) and SET (IO14). Check with a meter which end position is which before
  soldering; firmware can NOT swap OFF/SET (see the 2026-12-04 firmware note below). Still DNP by default. The SS-13D01's drawing was not found, so
  confirm its pins match before using it in place of the SS-13D07.
- Board after these changes: DRC 0 errors / 0 unconnected / parity 0 (U1/U2 library warnings remain), ERC 0.
  Q4/R13/R14/C13 sit above U4; SW_OFF, SW_SET and HALL_IN were rerouted for the new SW2 pins, and the AMP nets
  routed new (AMP_VIN and the Q4 3V3 feed widened to 0.4 mm where clearance allows). Fab outputs, BOMs (LCSC column
  dropped), CPL, renders, schematic PDF regenerated. Backup of the state before: route/pre-ampsw.kicad_pcb / .kicad_sch.

## Pre-order pass (2026-12-04)

Board ready to order. See `ORDER.md` for the fab settings, the parts list with Indian sources and the checks to
make before ordering.

- **Capacitors to electrolytic (sourcing rule).** C2, C8 and C9 (10 uF) and C4 (1 uF) were unpolarised ceramic
  discs, which broke the user's rule. They are now `Device:C_Polarized` with `CP_Radial_D5.0mm_P2.00mm` footprints
  (5 mm can, a 4 mm can fits too; 16 V or more). Pin 1 (+) goes to +3V3, +3V3, VBAT and EN respectively.
  New places: C2 (119.0, 107.5) beside R1, C4 (113.25, 103.75) at the top-left corner, C8 (167.5, 126.45) under
  U2, C9 (167.35, 116.6) above U2. C2 now sits about 15 mm of track from the WROOM 3V3 pin; C3 100 nF stays at the
  pin, and C1 220 uF is the bulk. The nets around them (CONFIG, GPS_PWR, EN, RXD0, TXD0, SW_OFF, plus short
  +3V3/VBAT links) were rerouted with Freerouting; SW_OFF was routed again with a temporary B.Cu keep-out to
  clear the J7 pin-2 ground thermal. The 100 nF and 18 pF parts stay ceramic discs (there is no electrolytic
  at those values; "104" and "180" discs are stocked everywhere).
  Backup of the state before: route/pre-elec.kicad_pcb / .kicad_sch.
- **Checks after the change.** ERC 0 (all severities). DRC run in place: 0 errors, 0 unconnected, parity 0,
  2 warnings (U1/U2 lib_footprint_mismatch, cosmetic). The "truetick library not enabled" warnings only appear in
  the scratch copy.
- **Net-by-net review.** U1 pin map agrees with BOARD_XTAL in src/board.h (coil 25/27, LED 2, CONFIG 0, PAUSE 4,
  VBAT_SENSE 34, SET 14, OFF 23, digits 18/19/21/22, I2S 26/5/12, AMP_EN 15, AWAKE 13). GPS (J6: VCC GND TX RX
  PPS VBCKP; TX->IO36, IO17->R7->RX, PPS->IO39, IO16->R12->Q1 gate), Hall (J7 3V3 GND SIG -> R10 -> IO35), the
  AO3401A pin maps (1 G, 2 S, 3 D: Q1 S=3V3 D=GPS_VCC, Q3 D=BAT_IN S=VBAT G=GND, Q4 S=3V3 D=AMP_VIN), U2
  (1 GND, 2 VIN + tab, 3 VOUT), U4 (LRC BCLK DIN GAIN SD GND Vin), LED (pad 1 = K to GND), BAT85 cathodes, J3
  (pin 1 +), SW2 (pad 3 common = GND, pad 2 middle open) and the 6x6 tactiles (pads 6.5 mm apart joined) all check.
  Firmware not yet matching the board: AMP_EN active low (Q4), Li-ion supply_vlow, GPS and Hall support.
- **Height (datasheet and shop sizes, not the 3D models).** Tallest fitted parts: the electrolytics (a standard
  220 uF 6.3 x 11 mm, 10 uF 5 x 11 mm, about 11-12 mm on their leads), the MAX98357A module on a female header
  (about 11-12 mm; about 5-6 mm if soldered on its male header pins), R13/R14 standing (about 9 mm), SW2 with its
  knob (8.7 mm), the 3 mm LED (about 6-8 mm), XH side-entry (about 6 mm), tactiles (4.3-5 mm). That is over the
  8 mm target but inside the ~16 mm the movement allows, because the board sits beside the movement: nothing stands
  behind it. Lower options if wanted: 4 x 7 / 5 x 7 mm caps, the amp soldered direct, 1/8 W resistors.
- **Sourcing found online (2026-12-04, not ordered).** At robu.in or zbotic.in: ESP32-WROOM-32E-N4 (robu,
  about Rs 276), SS-13D07VG4 / SS-13D01 (robu, zbotic), Adafruit MAX98357A (zbotic, about Rs 766), 32.768 kHz
  2 x 6 mm crystal (robu LFXTAL002997, stock varies). Also at robu.in: HT7833 Holtek SOT-89-3 (about Rs 46; also
  sharvielectronics.com about Rs 25) and AO3401A by UMW (also quartzcomponents.com and sharvielectronics.com). An
  SOT-23-5 "HT7833" (Quartz Components) does NOT fit the SOT-89 footprint; "AO3401-ED" is a different 20 V part. JST XH right angle at probots.co.in and dnatechindia
  (generic 2.54 mm pitch, fits the 2.5 mm footprint). BAT85 (optional) at element14 India / Tanotis.
- **Renders regenerated** (render/): top, bottom, outward (angled view of the parts face), inward (angled view of
  the plain back), place-top. The old inward/outward images came from the two-face board.
- **Open risks to measure (not blocking the order).** (1) The new electrolytics sit on always-powered nets
  (C9 on VBAT, C2/C8 on 3V3, C4 on EN through R1). By the general-purpose spec (0.01 CV or 3 uA, whichever is
  larger) each could leak up to 3 uA, several uA in total against a ~10 uA sleep budget; real parts at 3.3-4.2 V
  are usually far lower. Measure the sleep current; a "low leakage" series or fewer cans (C2 could be left off,
  C1 is the bulk) are the fixes. (2) U2's output now has only electrolytics plus 100 nF ceramic. The HT7833
  stability section was not read; Holtek's related HT75 datasheet asks for at least 2.2 uF electrolytic, which
  C1 220 uF and C8 10 uF meet. Check the 3V3 rail for ripple at first power-up.

## Amp bypass jumpers, via change, clock fit and Zbotic check (2026-12-04)

- **JP4 AMP_BYPASS** (SolderJumper 2-pad, open): +3V3 to AMP_VIN. Close it only when Q4 is not fitted.
  **JP5 AMP_SD_SEL** (SolderJumper 3-pad, 1-2 bridged by copper): pin 1 AMP_VIN, pin 2 the amp's SD pin (net
  AMP_SD, was tied to AMP_VIN), pin 3 AMP_EN. Default 1-2: SD follows the switched supply, IO15 active low through
  Q4. Without the switch: leave Q4, R13, R14, C13 off, close JP4, cut 1-2 and bridge 2-3, and IO15 drives SD
  directly (active high), like the earlier boards. Placed below U4 at (190.0, 154.5) and (194.5, 154.5); the
  AMP_VIN/+3V3 links were routed and widened to 0.4 mm. ERC 0, DRC in place 0 errors / 0 unconnected / parity 0
  (2 cosmetic lib warnings). Backup of the state before: route/pre-ampjp.kicad_pcb / .kicad_sch.
- **Thermal vias in U1 pad 39** went from 0.2 to 0.3 mm drill (0.6 mm pad), so the whole board now drills 0.3 mm
  or more: every cheap fab takes it.
- **Gerber package** now RS-274X (`--no-x2 --no-netlist`) with only the 7 layers and 2 drill files in the zip,
  following Zbotic's file guide; paste layers dropped (hand build); drill maps are PDFs outside the zip.
  Checked against Zbotic's 1-2 layer minimums (see ORDER.md section 6): all met; the one mask web below 0.2 mm is
  inside JP5 and harmless.
- **Clock fit.** A 25 cm clock back: flat about 188 mm across, rim depth 21 mm or more, movement 56 x 56 x 16 mm.
  The biggest board beside the movement there is about 120 x 42 or 100 x 48 mm; 100 x 64 is tight in that size,
  fits 30 cm and up. The user kept 100 x 64 mm.
- **Firmware asked for** (parent session): AMP_EN polarity setting, about 5 ms after enable before audio, I2S pins
  low while off, Li-ion thresholds, GPS/Hall support, SW2 swap option.
- **Further savings not applied (suggestions):** R2/R3 1M to 2.2M saves about 1 uA (more ADC error); C2 can be left
  off if electrolytic leakage shows up on the meter; the biggest gain is firmware tick-pulse calibration.

### Firmware status (from the firmware session, 2026-12-04, not committed yet)
- `amp_low` in board.h, true for BOARD_XTAL: IO15 low = amp on, held high while off and in deep sleep. Setting
  `amp_hi` ("Amp switched by its SD pin", xtal board only) gives active high for the build without Q4.
- Audio waits 20 ms after amp enable; I2S pins are released (IO26/IO5 inputs, IO12 isolated) after each sound.
- BOARD_XTAL `supply_vlow` is now 3300 (Li-ion via HT7833: boost < 3.50 V, park < 3.45 V). LiFePO4-direct:
  Boost 3100 / Park 3050 on the page.
- **SW2 OFF/SET cannot be swapped in firmware:** the ULP reads SET on IO14 (RTC pin) in deep sleep; IO23 is not
  an RTC pin. The footprint is asymmetric (pads 1/3/2/4 at -4/0/+2/+4 mm), so the switch can't be rotated. If the
  bought switch reads the other way, label the case accordingly, or swap the SW_OFF/SW_SET tracks before ordering.
- Still to do in firmware: GPS on J6 and the Hall sensor.
- **SW2 footprint confirmed** against the SS-13D07VG4 drawing (LCSC C2681578, Shou Han, 2016): pin and lug positions, hole sizes and the common on the second pin all match. Test print added: fab/truetick-min-print-1to1.pdf (F.Mask + F.SilkS + Edge.Cuts, black and white, actual drill shapes, scale 1, A4).
