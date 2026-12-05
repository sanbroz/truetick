# Ordering the TrueTick minimum board

> **Status: v1.0 ordered (by 2026-12-05).** The v1.0 layout and fab files are frozen. Fixes found while assembling
> and testing go to the next revision, which carries its revision on the silkscreen from the title block.

Board v1.0 (silkscreen date 2026-12-04). KiCad project: `truetick-min.kicad_pro`. Checked 2026-12-04:
ERC 0, DRC 0 errors / 0 unconnected / schematic parity 0. Two cosmetic warnings remain (U1/U2 footprint differs
from the library copy).

## 1. Before you order: checks only you can make

1. **Print the board at 1:1 on paper.** Use `fab/truetick-min-print-1to1.pdf` (A4 landscape: pads with their real drill holes, silkscreen and outline) at 100 % scale ("actual
   size", not "fit to page"). Check the print with a ruler: the board is 100.1 x 64.1 mm. Push the real parts'
   legs through the paper. Check these parts in particular:
   - the SS-13D07 slide switch;
   - the JST XH connectors;
   - the 5 mm and 6.3 mm electrolytics (2.0 / 2.5 mm lead pitch);
   - the 32.768 kHz crystal;
   - the MAX98357A module on its 7-pin header. On a clone, also check where its speaker-terminal holes sit: the
     footprint has pads 8/9 for them, 12.95 mm from the header row (Adafruit 3006 layout).

   Also hold the print against the clock case and the movement. The board goes beside the movement, with M3 holes
   in the four corners.
2. **USB-serial adapter pin map, with a meter.** J2 PROG is not in any adapter's own order. Its order is, from
   pin 1 (marked 3V3 on the silkscreen): **3V3, GND, TX0, RX0, EN, IO0**.
   - Wire it with jumper leads: J2 TX0 to the adapter's RX, J2 RX0 to the adapter's TX, and GND to GND.
   - Use a **3.3 V** adapter only. With a meter, check that its "VCC" pin is 3.3 V and not 5 V before you
     connect J2 pin 1.
   - Without an auto-reset adapter, hold SW1 CONFIG (IO0) while you power up or pull EN low.
3. **Slide-switch pinout, with a meter.** Buy the switch first.
   - Footprint: 4 pins at 4 / 2 / 2 mm spacing, plus 2 lugs. In board order from the left: pad 1 OFF (IO23),
     pad 3 common (GND), pad 2 middle position (open), pad 4 SET (IO14).
   - With the switch at each end, check which outer pin connects to pin 2. If OFF and SET come out swapped,
     the firmware can NOT swap them: the ULP reads SET on IO14 in deep sleep and IO23 is not an RTC pin. The
     footprint is not symmetric, so the switch can't be turned round either. Either mark the case so the knob
     end that reads OFF is labelled OFF (no board change), or swap the SW_OFF and SW_SET tracks at pads 1 and 4
     in the layout before ordering.
   - The footprint matches the Shou Han SS-13D07VG4 drawing (LCSC C2681578): pins 2.2 / 6.2 / 8.2 / 10.2 mm from
     the left lug, lugs at 0 and 12.4 mm, pins 0.8 mm (holes 0.9 mm), lugs 1.5 x 0.7 mm (slots 1.7 x 0.8 mm),
     knob 4 mm above a 4.7 mm body. The second pin (6.2 mm) is the common. The Zbotic SS-13D01 is a generic part with no
     drawing; its photo shows the same 4 + 2 layout, so check it on the 1:1 print.
4. **Battery lead polarity.** J3 pin 1 is + (the silkscreen marks + and -). Generic JST leads come wired either
   way, so check yours with a meter before plugging in. Reverse protection Q3 is not fitted by default.
5. **HT7833 package.** The footprint is SOT-89 with pin 1 GND, pin 2 VIN (and the tab), pin 3 VOUT (Holtek
   datasheet).
   - An "HT7833" sold in SOT-23-5 will not fit.
   - Some clone parts (HXY/UMW "HT7833", 450 mA) have unchecked pinouts.

## 2. Fab settings

| Setting | Value |
|---|---|
| Files | `fab/truetick-min-gerbers.zip`: Gerber RS-274X (X2 attributes only as comments) + Excellon. The zip holds only the 7 layers and the 2 drill files; the job file and drill-map PDFs stay in `fab/gerbers/`. No paste layers (hand-built, no stencil). |
| Layers | 2 |
| Size | 100.1 x 64.1 mm |
| Thickness | 1.6 mm FR-4 |
| Copper | 1 oz (35 um) |
| Finish | HASL (lead-free if offered), easiest for hand soldering. ENIG is fine too. |
| Solder mask / silkscreen | Green / white. Any colour works; green is usually cheapest and fastest. |
| Smallest track / gap | 0.2 mm track; 0.15 mm minimum clearance rule (0.2 mm in the net classes) |
| Smallest drill | 0.3 mm (vias 0.3 / 0.6 mm, and the 12 thermal vias in the WROOM ground pad U1 pad 39). Smallest annular ring 0.15 mm. Mounting holes 3.2 mm non-plated. |
| Drill files | Plated and non-plated holes in separate files (`-PTH.drl`, `-NPTH.drl`) |
| Assembly | None (hand-built). The BOM and CPL files are in `fab/` if you ever want assembly. |

The antenna end of the WROOM sits at the top edge over a copper-free area. Don't let the fab add copper there.

## 3. Parts list (fitted by default)

Prices and stock were seen online on 2026-12-04. Nothing was ordered.

| Ref | Part | Where in India |
|---|---|---|
| U1 | ESP32-WROOM-32E-N4 module (4 MB, no PSRAM) | robu.in (about Rs 276); zbotic.in has N8/N16, which also work |
| U2 | HT7833 LDO, **SOT-89**, Holtek | robu.in (Holtek HT7833 SOT-89-3, about Rs 46), sharvielectronics.com (SOT-89, about Rs 25). Check the package: Quartz Components also sells an SOT-23-5 version that does not fit. |
| Q4 | AO3401A P-MOSFET, SOT-23 | robu.in (AO3401A by UMW), quartzcomponents.com, sharvielectronics.com (AO3401). Skip "AO3401-ED" (a different 20 V part). Buy spares for Q1/Q3. |
| U4 | MAX98357A I2S amp module, Adafruit 3006 layout, plus a 1x7 female header | zbotic.in (Adafruit, about Rs 766). Clones are cheaper; check the pin order (LRC BCLK DIN GAIN SD GND Vin). |
| SW2 | SS-13D07VG4 (Shou Han) or SS-13D01 1P3T slide switch | robu.in (Rs 3.31 / Rs 2.76), zbotic.in (SS-13D01, about Rs 13). Optional, but buy it now for the pinout check. |
| Y1 | 32.768 kHz crystal, 2 x 6 mm cylinder, CL 12.5 pF | robu.in (LFXTAL002997, pack of 2; stock varies) |
| C1 | 220 uF electrolytic, 10 V or more, 6.3 mm can, 2.5 mm pitch | any shop |
| C2, C8, C9 | 10 uF electrolytic, 16 V or more, 5 mm can (4 mm fits), 2.0 mm pitch | any shop |
| C4 | 1 uF electrolytic, 16 V or more, 5 mm can (4 mm fits), 2.0 mm pitch | any shop |
| C3, C7, C13 | 100 nF ceramic disc "104", 2.5 mm pitch | any shop |
| C5, C6 | 18 pF ceramic disc "180", 2.5 mm pitch | any shop |
| R1, R4, R14 | 10k, 1/4 W | any shop |
| R2, R3 | 1M, 1/4 W | any shop |
| R5 | 1k, 1/4 W | any shop |
| R6 | 0 ohm (or a wire link) | any shop |
| R13 | 100k, 1/4 W | any shop |
| D1 | 3 mm LED | any shop |
| SW1 | 6 x 6 mm tactile switch (4.3-5 mm tall) | any shop |
| J1, J3, J5 | JST XH 2-pin, right-angle (side entry) | probots.co.in, dnatechindia.com. Generic "XH" is 2.54 mm pitch and fits. |
| J2 | 1x6 right-angle pin header, 2.54 mm | any shop |
| JP2 | solder jumper, bridged on the board | (none) |
| JP4, JP5 | amp-supply solder jumpers: JP4 open, JP5 bridged 1-2 on the board | (none) |

Optional parts (DNP), to buy with the option:
- **GPS:** J6 XH 6-pin, Q1 AO3401A, R7/R8 1k, R9 100k, R12 10k, C11 100 nF. For the backup supply also D6 BAT85
  and JP3.
- **Hall sensor:** J7 XH 3-pin, R10 1k, R11 1M, C10 100 nF.
- **Coil clamps:** D2-D5 BAT85. element14 India or Tanotis; 1N5819 is easier to find but leaks more.
- **Buttons and jumpers:** SW3-SW7 tactiles, J4 2-pin header.
- **Reverse protection:** Q3 AO3401A. **Cut JP2 when you fit Q3.**
- **LiFePO4 without a regulator:** leave U2 off and close JP1.
- **Amp without its power switch:** leave Q4, R13, R14 and C13 off, close JP4 (3V3 straight to the amp's Vin), cut the 1-2 link on JP5 and bridge 2-3 (SD then comes from AMP_EN, so IO15 is active high). The amp then draws its shutdown current (about 3-4 uA) all the time.

## 4. Assembly order

1. **SMD first.** Q4 (and Q1/Q3 if wanted): SOT-23, pin 1 is the gate, the single pin is the drain. Then U2
   (SOT-89; solder the tab). Then U1 WROOM: tack two corner pads, check alignment, solder the edge pads. The
   ground pad underneath is optional for hand building; pins 1, 15 and 38 are GND.
2. **Low parts:** horizontal resistors, the R6 link, the crystal Y1 lying flat, ceramic discs C3/C5/C6/C7/C13.
3. **Standing parts:** R13 and R14 (stand them up), the LED D1 (flat side = cathode = square pad 1), SW1.
4. **Electrolytics:** C1, C2, C4, C8, C9. **Long lead = + = the pad marked +.** Every + goes to 3V3, VBAT or EN,
   never to GND.
5. **Connectors:** J1, J3, J5 (XH side entry, opening toward the board edge), J2 right-angle header, then the
   U4 female header.
6. **First power-up, before plugging in the amp module:**
   - Connect the cell through J3 and measure TP1 VBAT and TP2 3V3 (3.3 V) against TP3 GND.
   - Then flash the firmware through J2 and plug in U4.
7. **Firmware for this board:**
   - AMP_EN (IO15) is **active low** with Q4 fitted (the default; firmware `amp_low` for this board). Without Q4
     (JP4 closed, JP5 2-3) tick "Amp switched by its SD pin" (`amp_hi`) on the settings page.
   - Battery thresholds default to Li-ion through the HT7833 (`supply_vlow` 3300: boost below 3.50 V, park below
     3.45 V). For the LiFePO4-direct build (U2 off, JP1 closed) set Boost 3100 and Park 3050 on the page.
   - GPS and Hall support are still to come.

## 5. Heights (parts face)

The board sits beside the movement, not behind it. So the limit is the movement's depth (about 16 mm), not the
8 mm target.

| Part | Height |
|---|---|
| Electrolytics, standard 5 x 11 / 6.3 x 11 mm, standing | about 11-12 mm |
| MAX98357A module in a female header | about 11-12 mm |
| R13, R14 standing | about 9 mm |
| SW2 with its knob | 8.7 mm |
| Everything else | 6 mm or less |

To bring the board down to about 8 mm:
- use 4 x 7 / 5 x 7 mm low-profile caps;
- solder the amp module straight onto its male pins (about 5-6 mm);
- use 1/8 W resistors for R13/R14.

## 6. Zbotic check (zbotic.in PCB pages, read 2026-12-04)

Zbotic's published minimums for 1-2 layer boards, against this board:

| Rule | Zbotic minimum | This board |
|---|---|---|
| Track width | 0.127 mm | 0.2 mm |
| Spacing | 0.127 mm | 0.15 mm rule (0.2 mm in the net classes) |
| Via diameter | 0.3 mm | 0.6 mm |
| Via drill | 0.15 mm | 0.3 mm |
| Annular ring | 0.13 mm | 0.15 mm |
| Solder mask bridge | 0.2 mm | 0.2 mm or more between pads, except inside solder jumper JP5 (0.15 mm). Losing that web is harmless: JP5 is meant to be soldered. |
| Board size | 5 x 5 to 500 x 1100 mm, +-0.2 mm | 100.1 x 64.1 mm |

- Files: Gerber RS-274X + Excellon in a ZIP, board outline included, no extra files in the zip. The zip follows that.
  Layer extensions match their table (.GTL .GBL .GTS .GBS .GTO .GBO .GM1, .DRL).
- Order options to pick: FR-4, 1.6 mm, 1 oz, HASL or lead-free HASL, vias tented (their default), no
  order-number marking or "specified location" if offered (the back is plain copper and has room).
- Their pages state no silkscreen, hole-to-edge or copper-to-edge limits. This board keeps copper 0.5 mm from the
  edge; the smallest silkscreen text is 1 mm high with 0.15 mm strokes, and the thinnest silkscreen line is 0.1 mm (inside some library footprints). Check with them if they reject it.
- Use their online Gerber viewer on the zip before paying.

## 7. Will it fit the clock?

From a 25 cm clock photographed from the back: flat back about 188 mm across, rim depth 21 mm or more, movement
56 x 56 x 16 mm in the middle. Beside that movement, the biggest flat board that fits is about 120 x 42 mm or
100 x 48 mm, so this 100 x 64 mm board is tight in a 25 cm clock with a shallow, open back. It fits 30 cm and
larger clocks. The user chose to keep 100 x 64 mm (2026-12-04). Check with the 1:1 print in step 1.