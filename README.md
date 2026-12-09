# TrueTick

WiFi-synchronised analog wall clock driver for the ESP32: a battery-powered clock with no buttons to set, and a settings page on your phone.

TrueTick is based on [ESPCLOCK4](https://github.com/victor-chew/espclock4) by Victor Chew (Apache 2.0). It adds features in the style of Geoff Graham's Silicon Chip GPS clocks. The original ESPCLOCK4 documentation is kept further down.

## Features

- **Accurate time:** NTP with automatic fallback servers (time.google.com, time.cloudflare.com, pool.ntp.org). Timezone and daylight saving are set from the IANA name, e.g. `Asia/Kolkata`.
- **Never runs backwards:** when the hands are ahead the clock stops and waits. When they're behind it fast-forwards, unless waiting is quicker. Every second of error is corrected.
- **Settings page** at `http://truetick-xxxx.local/` (the last 4 characters of the chip ID; rename each clock on the page, e.g. `http://kitchen.local/`):
  - set the hands (pause, move the second hand, ±1 s, enter the time they show)
  - timezone and NTP server
  - movement pulse tuning
  - chimes, battery options, firmware updates
- **Chimes:** Westminster or Whittington, every quarter, every half hour or on the hour, with hour strikes. Plays through a MAX98357A I2S amp or a PAM8302 on the DAC, with quiet hours.
- **Works without WiFi:** for places with no WiFi and no GPS signal, switch "Get the time over WiFi" off. Set the time from a phone joined to the clock's own hotspot ("Set to this phone's time", no internet needed), or with the SET switch and buttons. While at SET, the config button steps through spoken pages: time, date, volume, quiet hours and chimes. The clock keeps the date, AM/PM and the crystal correction through battery changes, and learns the crystal's error from each setting.
- **Spoken help:** short English tips through the chime speaker when you're at the clock: first setup, the config button, battery change, SET mode, a failed first sync. Never on background wakes, never in quiet hours.
- **One firmware for every board:** it finds the board at power-on (T-Beam power chip, 32 kHz crystal, battery divider) and uses that board's pins.
- **Status shown with the hands:**
  - hands stop at **:55** after a long WiFi outage
  - hands stop at **:50** when WiFi works but no time server answers
  - hands park at **12:00:00** on a flat battery
  - five-tick self-test at power-on
  - two quick ticks to confirm a manual sync
- **LED codes:** short flash every 4 s = time checks failing; long flash = waiting for the time to catch up; fast blink = connecting; steady = setup portal; double flash = settings page open.
- **Low-battery pulse boost:** longer pulses when the supply drops.
- **Firmware updates:** upload a `.bin` on the settings page, or install the latest GitHub release. Optionally the clock checks once a day by itself.
- **Battery friendly:** the ULP co-processor drives the hands while the main CPU sleeps.
- **Crystal lock (minimum board):** with a 32.768 kHz crystal the ULP counts crystal seconds, the firmware measures and trims the crystal's drift, and the clock then checks the time once a day.
- **Minimum board PCB:** one 100 × 64 mm two-layer board, ordered once, for every build: a bare ESP32-WROOM-32E, the 32.768 kHz crystal, a Li-ion cell through a 4 µA regulator, the I2S amp with its power switched off between chimes, and footprints for the slide switch, digit buttons, GPS and a Hall sensor. Hand-solderable parts from Indian shops; it sits beside the movement. KiCad project and files for ordering in `hardware/min-board`.
- **LilyGO T-Beam:** rechargeable 18650 with charge %, measured current and days left (about 7 to 9 weeks on a 2900 mAh cell, measured); GPS time when WiFi or NTP fails (or GPS only); the PWR button saves the hands. The red LED gives the status codes, the blue LED shows charging.

## Documentation

- [User guide](docs/truetick-user-guide.html): setup, lights, buttons, the settings page, batteries and troubleshooting.
- [Builder's reference](docs/truetick-builder-reference.html): schematics for the minimum board and the T-Beam, pin maps, builds, every setting, timekeeping internals and test status.
- [Minimum board](docs/truetick-min-board.html): the universal PCB: schematic, parts list, ordering, assembly, options and battery budget. The KiCad project and the files for ordering are in [hardware/min-board](hardware/min-board) ([ORDER.md](hardware/min-board/ORDER.md) has the checklist).

## Boards

One firmware runs on all of them. At power-on it looks for the T-Beam's AXP192 power chip (I2C on 21/22), then for a 32.768 kHz crystal (minimum board), and otherwise uses the ESP32 pin map below. A battery divider on GPIO33 is found by reading the pin with its internal pull-down on.

| Board | Pin map | Notes |
|---|---|---|
| ESP32-DevKitC V4, DOIT ESP32 DevKit V1, NodeMCU-32S | ESP32 | DevKit V1 and NodeMCU-32S have an LED on GPIO2. The DevKitC has none: wire LED + 330 ohm from GPIO2 to GND |
| WeMos/LOLIN D1 Mini32 (ESP32 "D1 mini") | ESP32 | All pins used here are on its headers; LED on GPIO2 |
| LOLIN32 Lite | ESP32 | Its LED is on GPIO22 (not 2), shared with the M1 button (the LED lights while M1 is pressed), and GPIO21 isn't broken out: no M10 button. Wire an LED to GPIO2 if you want the status codes |
| TrueTick minimum board PCB, or a bare ESP32-WROOM / ESP-32S on an adapter board | ESP32, or crystal map | With a 32.768 kHz crystal on 32/33 the battery divider moves to GPIO34 |
| LilyGO T-Beam T22 v1.1 | T-Beam | See the builder's reference |
| ESP32-C3, -S2, -S3 boards | not supported | They have no ULP-FSM co-processor, which drives the hands |

### ESP32 pin map

Every input uses the chip's internal pull-up or pull-down, so buttons need no resistors: wire them from the pin to GND.

| Function | GPIO |
|---|---|
| Clock coil | 25 and 27 |
| Pause / reset button (to GND) | 4 |
| Config button (to GND) | 0 (the board's BOOT button) |
| Battery voltage divider (1:2), optional | 33 (34 on the crystal board) |
| Status LED | 2 |
| MAX98357A I2S amp: BCLK / LRC / DIN | 26 / 5 / 12 |
| PAM8302 amp input (DAC), instead of the MAX98357A | 26 |
| Amp enable: MAX98357A SD_MODE or PAM8302 SD (high = on, low between chimes) | 15 |
| SET switch, OFF position, H10 H1 M10 M1 buttons (to GND) | 14, 23, 18 19 21 22 |
| Stay-awake jumper (to GND): never sleeps, settings page always on, for bench work | 13 (none on the T-Beam) |

## Flashing

```powershell
.\flash.ps1
```

`flash.ps1` finds the board by its USB-serial chip (CP210x, CH340, CH9102 or FTDI), builds and flashes. `-List` only shows the ports found; `-Port COM7` picks one when several boards are plugged in. Boards with the ESP32's own USB (VID 303A) are the C3/S2/S3 family and can't run this firmware.

Before flashing a running clock, press **Save** on its settings page (or the config button) so it records where the hands are: the USB flash resets the chip.

## Getting to the settings page

The clock sleeps most of the time with WiFi off. The settings page at `http://truetick-xxxx.local/`, or whatever name you gave the clock (or the clock's IP), is available:

- **for 5 minutes after power-on.** If the saved WiFi can't be reached, the **TrueTick-xxxx** setup hotspot opens for 3 minutes instead.
- **after a press of the config button (BOOT, GPIO0).** The clock keeps running; the LED double-flashes while the page is up (5 minutes, longer while you use it). The LED lights while the button is held; the clock wakes when you let go.
- **after a short press of the pause button.** The clock pauses and the page stays up for 5 minutes, longer while you use it. Press again, or use Resume on the page, to restart. It then catches up by itself.
- **without a phone** (boards with the Seiko-style controls): flip the switch to SET as the second hand reaches 12, set the hour and minute hands with the knob, enter the time they show with the four digit buttons (H10 H1 M10 M1, 24-hour, one beep per press) and flip back to ON. Set them ahead and the clock waits for the time to catch up. Flip to SET and back without pressing a digit and nothing changes: the hands carry on from where they were.
- **to change the battery:** hold the config button for 3 seconds until the LED blinks fast, then let go. Three long flashes: the hands are stopped and their position saved, so the battery can come out. With a new battery the clock carries on from there and catches up. A short press instead starts the hands again.
- **to start from scratch:** hold the pause button for about 10 seconds for a factory reset. This opens the setup hotspot until WiFi is configured.

## Builds

| PlatformIO env | Use | Release asset |
|---|---|---|
| `espclock4` | Every board | `truetick-std.bin`, also published as `truetick-nodiv.bin`, `-xtal.bin` and `-tbeam.bin` |
| `espclock4-test` | Sleeps like a release build, with serial debug output and a 60 s settings window | none |
| `espclock4-debug` | Always awake, serial debug, `/debug` endpoints | none |
| `espclock4-xlocktest` | Crystal-lock code on a board without a crystal (bench only) | none |

The spoken help clips are in `src/voice_clips.h`, built from `tools/voice/lines.txt` with a Windows speech voice: edit the lines, then run `.\tools\voice\make_voice.ps1`.

Set your repository in `platformio.ini` (`GITHUB_REPO`) or on the settings page under **Firmware**.

## Releasing firmware

```powershell
.\release.ps1 4.2.0
```

This builds the firmware once and saves it in `release\` as `truetick-std.bin`, `truetick-nodiv.bin`, `truetick-xtal.bin` and `truetick-tbeam.bin`, stamped with version 4.2.0. They are the same file: clocks still on older per-board firmware look for their own name.

1. Create a GitHub release tagged `v4.2.0`.
2. Attach all four files.

Clocks with **Update automatically** on install it within a day, after their next successful sync. Others can use **Firmware → Check for updates**. Before restarting into new firmware, the clock records the hand position.

The update download uses HTTPS, but the server certificate is not verified (this framework build has no CA bundle), so updates trust your network.

---

# Original ESPCLOCK4 documentation

Internet-enabled Analog Clock using ESP32.

### Description
This is version 4 of the ESPCLOCK project.

The clock gets accurate time information from the Internet and makes sure the physical clock time is up-to-date. It also automatically detects your current timezone via browser geolocation and deals with daylight saving adjustments with no user intervention.

V4 uses a [ESP32 D1 Mini dev board](https://www.aliexpress.com/item/32816073234.html) with the power LED and UART module removed to save power. The low power ULP coprocessor is used to drive the clock and monitor the voltage for low power, while the more power hungry ESP32 is only woken up every 2 hours to get the current time from the Internet.

The ULP timer (RTC_SLOW_CLK) is used to keep time. Since this clock is not very accurate (5% drift), the number of cycles between ticks is dynamically tuned using the actual time retrieved from the Internet. It is found that with this method, the actual drift every 2 hours can be contained to within 30 seconds.

The advantages of this approach are as follows:

- Very easy to implement, simple enough for a prototype board. You only need the following components:
  - 1 x ESP32 D1 Mini dev board
  - 1 x 0.47F supercap
  - 1 x pushbutton
  - 2 x resistors to form a divider to measure the input voltage

- Similar or better power efficiency compared to V3. A set of 4 x 1.2V AA NiMH rechargables will drive the clock for at least 4 months.

- More stable than V2/V3, where the ESP8266 and ATtiny85 do not share a common ground. This leads to ESP8266 sometimes not restarting cleanly when power is removed/reconnected.

- Adds driving the second hand in reverse (anti-clockwise) so that synchronization with network time can be achieved more quickly.

### Circuit Diagram
![ESPClock4 circuit diagram](https://github.com/victor-chew/espclock4/raw/main/images/circuit.png)

### Makes
Two clocks have been made so far.

- **25cm clock ($2)**:

![25cm clock front](https://github.com/victor-chew/espclock4/raw/main/images/clock-25cm-front.jpg)
![25cm clock back](https://github.com/victor-chew/espclock4/raw/main/images/clock-25cm-back.jpg)

- **38cm clock ($10)**:

![38cm clock front](https://github.com/victor-chew/espclock4/raw/main/images/clock-38cm-front.jpg)
![38cm clock back](https://github.com/victor-chew/espclock4/raw/main/images/clock-38cm-back.jpg)

### Usage
The user interface has not changed much from previous versions. 

When the clock is first started, the built-in LED turns on to indicate that it is ready to be configured. Configuration is done via a captive WiFi portal spun up by the ESP32. Connecting to the captive portal brings up the web browser with the following configuration page:

![ESPClock4 configuration page](https://github.com/victor-chew/espclock4/raw/main/images/configuration.png)

Select your WiFi router and enter the router password. 

The time on the clock face should be entered in `HHMMSS` format eg. `120000`. If SS is not entered, 00 is assumed eg. `1200`.

The timezone is prefilled with information obtained from your web browser. However if the prefill is wrong, you can always enter the correct value by consulting [this list](https://en.wikipedia.org/wiki/List_of_tz_database_time_zones).

The last field lets you enter the URL from which network time is obtained. By default, it is [http://espclock.randseq.org/now.php](http://espclock.randseq.org/now.php), though you can change that to point to another URL hosted by your own server.

Once configuration is done, the clock will start ticking. If necessary, it will also start fast ticking clockwise or anticlockwise to catch up with the network time. After that, it simply behaves like a normal clock but will adjust to daylight saving automatically.

### Connecting to WiFi hotspot with Android 11+
One annoying thing about Android 11 and above is that if you try to connect to a hotspot that has no Internet connectivity, it will automatically switch you over to another hotspot with connectivity very quickly. There is insufficient time to perform the configuration.

A workaround is to switch the phone to airplane mode, then manually enable WiFi and connect to the hotspot. The automatic switching of hotspot will be disabled under this scenario.

### ULP Timer Calibration
As mentioned previously, the ULP timer is not very accurate and has a 5% drift. Hence the clock calibrates the timer every 2 hours based on the difference between current clock and network time.

However, when it first starts running, it will perform this calibration after 5, 15, 30 and 60 minutes. This is to quickly arrive at a suitable value for the timer instead of waiting for the full 2 hours.

### Factory Reset
A click of the pushbutton will pause the clock, and another click will restart it. Pausing the clock will also save the current clock time to flash storage.

A long press of the pushbutton after about 10 seconds will factory reset the clock and bring up the captive portal again for configuration.

*Note: That is a minor deviation from previous versions where a click of the pushbutton will reboot the MCU, and a long press will perform a factory reset.*

### Battery change
When the battery runs low, or it is removed altogether, the clock will pause (but not save the current clock time to flash storage, because there might not be enough power to do so). The ULP code is still running, but it is not doing much else other than waiting for the supply voltage to be restored to working level.

If the battery is simply low (4.2V for 4xAA battery, 3.1V for 18650 battery), it will have ample reserve to keep the ULP running for many days, so clock time will not be lost.

When the battery is removed to change to a fresh set, the supercapacitor will have enough juice to power the ULP for about 5 to 6 minutes before clock time is lost. So any change of batteries have to be performed within that time interval.

### Router Offline
If the router is down, or the ESP32 is unable to connect to the router for whatever reason, it will wait for the next opportunity to do so i.e. wait for another 2 hours.

Note that if the ESP32 is unable to connect to the Internet for an extended period of time, the clock will drift noticeably due to the 5% RTC clock error. However, this will be fixed automatically once the ESP32 is able to get online again.

### Calibration
To drive the clock clockwise and anti-clockwise, the following pulse patterns are used:

![ESPClock4 clock pulse patterns](https://github.com/victor-chew/espclock4/raw/main/images/forward-and-reverse-pulses.png)

Because the clock is designed to work with ~1.5V, and ESP32 outputs 3.3V, we use pulse width modulation (PWN) to reduce the effective voltage applied to the clock's Lavet motor pins. 

In `ulpdefs.h`, a file `clockXXX.h` is included eg. `clock20cm.h`. This file contains all the operational parameters specific to the clock.

	#define SUPPLY_VLOW             3100    // 4xAA = 4200; 18650 = 3100
	#define NORM_TICK_MS            31      // Length of forward tick pulse in msecs
	#define NORM_TICK_ON_US         60      // Duty cycle of forward tick pulse (out of 100us)
	#define NORM_COUNT_MASK         7       // 0 = 8 ticks/sec, 1 = 4 ticks/sec, 3 = 2 ticks/sec, 7 = 1 tick /sec
	#define FWD_TICK_MS             32      // Length of forward tick pulse in msecs
	#define FWD_TICK_ON_US          60      // Duty cycle of forward tick pulse (out of 100us)
	#define FWD_COUNT_MASK          1       // 0 = 8 ticks/sec, 1 = 4 ticks/sec, 3 = 2 ticks/sec, 7 = 1 tick /sec
	#define REV_TICKA_LO            35      // REV_TICKA_LO <= second hand < REV_TICKA_HI will use REV_TICKA_* parameters
	#define REV_TICKA_HI            55      //   Otherwise, REV_TICKA_* parameters will be used
	#define REV_TICKA_T1_MS         10      // Length of reverse tick short pulse in msecs
	#define REV_TICKA_T2_MS         7       // Length of delay before reverse tick long pulse in msecs
	#define REV_TICKA_T3_MS         28      // Length of reverse tick long pulse in msecs
	#define REV_TICKA_ON_US         90      // Duty cycle of reverse tick pulse in usec (out of 100usec)
	#define REV_TICKB_T1_MS         10      // Length of reverse tick short pulse in msecs
	#define REV_TICKB_T2_MS         7       // Length of delay before reverse tick long pulse in msecs
	#define REV_TICKB_T3_MS         28      // Length of reverse tick long pulse in msecs
	#define REV_TICKB_ON_US         82      // Duty cycle of reverse tick pulse in usec (out of 100usec)
	#define REV_COUNT_MASK          3       // 0 = 8 ticks/sec, 1 = 4 ticks/sec, 3 = 2 ticks/sec, 7 = 1 tick /sec
	#define DIFF_THRESHOLD_HH       6       // If diff(clock time, network time) < threshold, fastforward; else reverse
	#define DIFF_THRESHOLD_MM       0
	#define DIFF_THRESHOLD_SS       2

In theory, this is how things work. The ULP is called every 125ms, 8x per sec. But the ULP timer does not work like a timer interrupt with hard deadlines. Instead, a timer value is set via `ulp_set_wakeup_period()`. When the timer counts down to 0, ULP code is executed. When ULP code finishes execution via `I_HAIT()`, the timer value counts down again from the original set value. Hence the timer does not include the ULP execution time. If the timer value is 125ms, and ULP code takes 10ms to execution, the ULP code will actually execute at 135ms interval.

So what I did was to allocate 60ms for the ULP code (`MAX_PULSE_MS`), leaving 65ms for the ULP timer (`DEF_ULP_TIMER`). If the ULP code takes less than 60ms to execute, it will call the `X_DELAY_MS()` macro to wait out the remaining time before calling `I_HAIT()`. So for example, if the forward tick cycle takes 32ms to execute, then it will wait out 60ms - 32ms = 28ms before calling `I_HALT()`. This value is precalculated in `FWD_TICK_FILLER_MS` for the forward tick example.

Note that this is still an approximation of the amount of time taken by the code, because I am not doing cycle counting for the code path. During each call of the ULP code, besides certain mandatory tasks (eg. check supply voltage, check reset button etc.), it decides on 1 of 3 clock actions to take: normal tick (1 tick per sec), fast-forward (up to 8 ticks per sec, decided by `FWD_COUNT_MASK`), fast-reverse (up to 4 ticks per sec, decided by `REV_COUNT_MASK`). Based on the action performed, the corresponding padding time will be used for the wait-out (`NORM_TICK_FILLER_MS`, `FWD_TICK_FILLER_MS`, `REV_TICKA_FILLER_MS`, `REV_TICKB_FILLER_MS`).

The 65ms ULP timer will be calibrated every 2 hours based on the difference between the clock and network time. This makes the 5% timer drift more bearable, and also help to account for the average additional time taken by the code paths.

The reason why there are 2 fast-reverse filler types is because on my 20cm clock, I found that between the 7 to 11 region, a little more power (90% duty cycle versus 82% duty cycle) is required to get the second hand to reverse reliably. However, the same 90% duty cycle applied to the region between 1 and 4 will cause some skipping). Hence, I split the fast-reverse cycle into 2 regions. If the second hand is between `REV_TICKA_LO (35)` and `REV_TICKA_HI (55)`, `REV_TICKA` values will be used. Otherwise `REV_TICKB` values will be used.

Note that on my 30cm clock, this issue is not present. Hence, `REV_TICKA` and `REV_TICKB` values are the same.

To ensure the set values works reliably for the clock, a stress test must be performed. This is done by uncommenting `STRESS_TEST` in `espclock4.h`.

The stress test basically performs a 12-hour tick test of the second hand in a particular direction. 

First, if you are performing a fast-reverse test, the second hand position must be set in the code:

	case ESP_SLEEP_WAKEUP_UNDEFINED:
		init_vars(); 
		init_gpio();
		_set(VAR_CLK_SS, 4); // Set second hand position here (0-59)
		_set(VAR_SLEEP_COUNT, 12*60*60);
		_set(VAR_TICK_ACTION, TICK_NORMAL);
		_set(VAR_TICK_DELAY, 5);
		while(digitalRead(RESETBTN_PIN_GPIO) == HIGH);
		break;

Then, specifying the direction of test (`TICK_NORMAL`, `TICK_FWD`, `TICK_REV`):

	case ESP_SLEEP_WAKEUP_ULP:
		delay(5000);
		int randnum = random(1,6)*5;
		int count = _get(VAR_SLEEP_COUNT);
		while(count == 0) delay(60000);
		if (randnum >= count) randnum = count;
		_set(VAR_SLEEP_COUNT, count - randnum);
		_set(VAR_TICK_ACTION, TICK_REV); // Set direction here (TICK_NORMAL, TICK_FWD, TICK_REV)
		_set(VAR_TICK_DELAY, randnum); 
		_set(VAR_PAUSE_CLOCK, 0);
		break;

Finally, compile and run. The clock will wait for you to press the reset button, then it will tick normally 5 times. This is to make sure the pin polarity are sorted out before the test is started (i.e. because we always start with pulsing pin 1, there is a likelihood we will miss the first tick if pin 2 is supposed to be pulsed first. However, this will possibly lead to a major slippage if we start fast-reverse on the wrong pin). Then the clock will pause for 5s (note the second hand position now) and start the 12-hour test. It will tick in the chosen direction for random number of ticks (between 5s to 25s) each time, pause for 5s and continue until exactly 12*60*60 ticks are made. The random number of ticks each time will test reliability issues when the second hand starts from different positions, which it is extremely sensitive for fast-reverse. If all goes well, the second hand should return to the original position.

Normal ticking should be easy to tune, since the default value 31ms should be standard for all analog clocks, and the only thing that you might like to tune is the duty cycle `NORM_TICK_ON_US`. The lower the value, the less power will be used for normal ticking (which is what the clock will be doing most of the time). 

	#define NORM_TICK_MS            31      // Length of forward tick pulse in msecs
	#define NORM_TICK_ON_US         60      // Duty cycle of forward tick pulse (out of 100us)

Fast-forward ticking should also be quite easy to tune. Typically, a little more power is required (either by increasing the pulse width `FWD_TICK_MS`, or by increasing the PWM duty cycle `FWD_TICK_ON_US`. In the case of my 20cm clock, I find that I am unable to get reliable fast-forward operation at 8 ticks/sec, so I have to lower it to 4 ticks/sec. This did not happen for my 30cm clock). 

	#define FWD_TICK_MS             32      // Length of forward tick pulse in msecs
	#define FWD_TICK_ON_US          60      // Duty cycle of forward tick pulse (out of 100us)
	#define FWD_COUNT_MASK          1       // 0 = 8 ticks/sec, 1 = 4 ticks/sec, 3 = 2 ticks/sec, 7 = 1 tick /sec

Fast-reverse is the most finicky to tune. Not only are there more parameters, different clock regions (typically at the 3 and 9 regions) may require different treatment, so it is not for the impatient!

	#define REV_TICKA_LO            35      // REV_TICKA_LO <= second hand < REV_TICKA_HI will use REV_TICKA_* parameters
	#define REV_TICKA_HI            55      //   Otherwise, REV_TICKA_* parameters will be used
	#define REV_TICKA_T1_MS         10      // Length of reverse tick short pulse in msecs
	#define REV_TICKA_T2_MS         7       // Length of delay before reverse tick long pulse in msecs
	#define REV_TICKA_T3_MS         28      // Length of reverse tick long pulse in msecs
	#define REV_TICKA_ON_US         90      // Duty cycle of reverse tick pulse in usec (out of 100usec)
	#define REV_TICKB_T1_MS         10      // Length of reverse tick short pulse in msecs
	#define REV_TICKB_T2_MS         7       // Length of delay before reverse tick long pulse in msecs
	#define REV_TICKB_T3_MS         28      // Length of reverse tick long pulse in msecs
	#define REV_TICKB_ON_US         82      // Duty cycle of reverse tick pulse in usec (out of 100usec)
	#define REV_COUNT_MASK          3       // 0 = 8 ticks/sec, 1 = 4 ticks/sec, 3 = 2 ticks/sec, 7 = 1 tick /sec

You may wish to disable reverse ticking altogether by changing the following definitions in `ulpdefs.h`:

	#define DIFF_THRESHOLD_HH       6
	#define DIFF_THRESHOLD_MM       0
	#define DIFF_THRESHOLD_SS       2

to

	#define DIFF_THRESHOLD_HH       12
	#define DIFF_THRESHOLD_MM       0
	#define DIFF_THRESHOLD_SS       0

Then the clock will only use fast-forwarding for synchronization.

The `DIFF_THRESHOLD` parameters can be determined by running the `threshold.py` Python code. The following values need to be set:

	fwd_speedup = 4
	rev_speedup = 2

The program will then generate a threshold value that will help the ULP to decide whether to use fast-forward or fast-reverse for clock sync for any particular clock-network-time-pair.

### Calibrating I_DELAY timing
The `I_DELAY()` macro is used in ULP code to perform various delay operations eg. when generating PWM. Since the ULP uses the onboard 8MHz clock, each cycle is 1/8,000,0000 = 0.125us. So `I_DELAY(8000)` gives a 1ms delay.

However, the 8MHz clock is not exactly that, so we need to find out exactly what frequency it is running at. Once we have that, we can calculate the exact cycle time and adjust all the I_DELAY parameters to match the desired time. For example, `I_DELAY(8000)` may be adjust to `I_DELAY(8100)` so that it will delay for closer to the desired 1ms interval.

To do that, the following code is used in `espclock4.cpp`:

	// Calibrate 8M/256 clock against XTAL and patch up I_DELAY() instructions with recalibrated values
	uint32_t rtc_8md256_period;
	while(true) {
		rtc_8md256_period = rtc_clk_cal(RTC_CAL_8MD256, 100);
		if (rtc_8md256_period > 0) break;
		debug("load_and_run_ulp: rtc_clk_cal() timed out");
		delay(500);
	}
	uint32_t rtc_fast_freq_hz = 1000000ULL * (1 << RTC_CLK_CAL_FRACT) * 256 / rtc_8md256_period;
	uint32_t ulp_cycles_1ms = round((1.0/1000)/(1.0/rtc_fast_freq_hz));
	for (int i=0; i<size; i++) {
		int old_inst = RTC_SLOW_MEM[ULP_PROG_START+i];
		if ((old_inst & 0xffff0000) == 0x40000000) {
			int interval = old_inst & 0x0000ffff;
			interval *= ulp_cycles_1ms / 8000.0;
			RTC_SLOW_MEM[ULP_PROG_START+i] = 0x40000000 | interval; 
		}
	}

This takes advantage of the fact that `I_DELAY()` translates into the `WAIT` instruction, which takes the form:

	4000 xxxx

where `xxxx` is the 16-bit value for the number of cycles to wait.

### Clock Synchronization
In ESPCLOCK4, during the clock synchronization operation every 2 hours, an error margin of up to 30s is permitted unlike previous versions. This reduces the need to fast-forward or fast-reverse to sync up the clock drastically. The ULP timer value will still be adjusted, and since the timer drift is somewhat random, it is likely during the next synchronization interval, the error margin would be reduced. 

In summary, the clock may be up to 30s ahead or behind, and the ULP code will not take any action to effect an exact match.

### Future Work
The RTC_SLOW_CLK drift can be dramatically improved by [connecting an external 32K crystal](https://www.esp32.com/viewtopic.php?t=1175&start=10) to the 32K_XP and 32K_XN pins of the ESP32. However, the [ESP32 Arduino Core](https://github.com/espressif/arduino-esp32) will need to be recompiled in order to use the external crystal, as there is currently no way to achieve this programmtically.

Programming the ULP coprocessor using assembly is tedious and error-prone. In the future, I might like to try using the ULP-RISC-V coprocessor on the ESP32-S2, which can be programmed with C. However, I would have to wait for support to become available in the Arduino framework before I can proceed.

### References
- [Project diary](https://www.randseq.org/search/label/espclock4)
