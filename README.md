# SI5351 Beacon - ESP32

Built by **Björn Pasteuning PA5DJ** - [www.ham4life.com](https://www.ham4life.com) - [www.pa5dj.nl](https://www.pa5dj.nl)

Up to **three beacons** on CLK0..CLK2 of a Si5351A, run by an **ESP32 DevKit** and set up from a **web page**
on your phone or PC. Each output runs a **sequence** of up to 16 steps: every step is **CW, WSPR, RTTY, FT8, FT4
or PI4** on its own frequency, and switches its own **filter output** (relay board on an I2C port expander). Time comes from GPS,
NTP and / or a DS3231 RTC; after power-up the beacon sends stand-alone.

![CLK0 with a five-step WSPR / CW sequence, WSPR on the air](docs/images/clk0-sequence.png)

This is the ESP32 version of [SI5351 Beacon](https://github.com/PA5DJ/SI5351-beacon) (Arduino Nano + Windows
program). The USB protocol is the same, so the Windows program works with the ESP32 too (CW, no sequences).

## Contents

- [Features](#features)
- [Hardware](#hardware)
- [Build and flash](#build-and-flash)
- [First start: WiFi](#first-start-wifi)
- [The web page](#the-web-page)
- [Sequences](#sequences)
- [Modes](#modes)
- [Filter outputs](#filter-outputs)
- [Examples](#examples)
- [USB serial protocol](#usb-serial-protocol)
- [Working on the page without hardware](#working-on-the-page-without-hardware)
- [Files](#files)
- [License](#license)

## Features

- 3 independent outputs, 8 kHz .. 200 MHz in 0.01 Hz steps (above 112.5 MHz on one output at a time).
- **CW**: FSK (F1A, mark / space) or on / off keying, 5..60 WPM, long carrier and pause per round, prosigns (`<AR>`).
- **WSPR** (call, 4 character locator, dBm), encoded in the ESP32, tones to 0.01 Hz, 1-in-N slots and random
  spread, locator from the GPS if you want.
- **RTTY** 45.45 baud, 170 Hz shift (ITA2), **FT8** and **FT4** (standard message or free text, encoded as WSJT-X does),
  **PI4** (the IARU R1 beacon mode: PI4, CW ID and carrier every minute).
- **Sequences**: per output up to 16 steps, all modes mixed, UTC aligned (same place after a restart,
  several beacons in step).
- **Filter outputs**: PCF8574 (8) or MCP23017 (16) port expander, active low / high, settle time, names, test buttons.
- **Live view**: active step, the character being sent, WSPR symbol and tone, countdown to the next step.
- **Time**: GPS (+ PPS), NTP, DS3231 RTC or the browser's clock.
- **WiFi**: joins your network (`http://si5351-beacon.local`) or opens its own access point; optional page password.
- **Firmware update over WiFi** from the page; settings stay.
- Keying runs in its own FreeRTOS task: WiFi, the page or the serial port do not disturb the timing.

## Hardware

![Wiring](docs/images/wiring.svg)

| ESP32 pin | To | Notes |
|---|---|---|
| GPIO21 / GPIO22 | SDA / SCL | Si5351 (0x60), DS3231 RTC (0x68) and the port expander (0x20..0x27) share the bus, 400 kHz |
| GPIO25 / 26 / 27 | KEY / PTT CLK0 / 1 / 2 | 3.3 V, high while the output sends (CW mark, RTTY, the WSPR / FT8 / FT4 / PI4 slot) |
| GPIO16 | GPS TX | NMEA, 9600 baud by default |
| GPIO17 | GPS RX | not needed |
| GPIO4 | GPS PPS | optional: time to well under 1 ms |
| GPIO2 | on-board LED | follows the first beacon on the air |
| 3V3 / GND | all modules | use a Si5351 module with 3.3 V logic |

Only the ESP32 and the Si5351 are needed; GPS, RTC, port expander and KEY outputs are optional.
The pins are in [`SI5351BeaconESP32/config.h`](SI5351BeaconESP32/config.h).

> The Si5351 gives a square wave of about +10 dBm, full of harmonics. Always use a **low-pass filter** for
> the band before an antenna or amplifier: that is what the filter outputs are for.

## Build and flash

Windows. The batch files fetch everything the first time (into `%LOCALAPPDATA%\SI5351Beacon\esp32`):
arduino-cli 1.6.0 and the ESP32 Arduino core 3.3.13. No Arduino IDE needed.

```
build_esp32.bat               build -> bin\SI5351BeaconESP32.ino.bin (and the merged image)
flash_esp32.bat COM7          flash over USB (builds first if there is no build yet)
flash_esp32.bat COM7 rebuild  build and flash
```

After the first flash over USB, updates go from the page: *System > Firmware*, choose
`bin\SI5351BeaconESP32.ino.bin`, *Update*. All settings stay.

## First start: WiFi

1. Power up. Without a network set, the beacon opens its own access point **SI5351-Beacon-xxxx**
   (password **beacon5351**). Connect your phone; the page usually opens by itself, otherwise go to
   **http://192.168.4.1**.
2. Tab *WiFi*: choose your network, enter the password, *Connect*. The beacon joins it and is then at
   **http://si5351-beacon.local** (or the IP address your router gives it, shown on the tab and on USB).
3. If the network cannot be reached (20 s at power-up, 60 s after losing it) the access point comes back by
   itself, so you can always get in. The beacon keeps sending whatever happens with WiFi.

![WiFi tab](docs/images/wifi.png)

An optional page password (user `admin`) is on the same tab.

**Page stops answering while one step sends?** That is RF getting into the ESP32's WiFi, not the firmware: the
beacon keeps keying (you hear it), the page comes back when the next step starts. Seen with an antenna on the
output at 2 m (144 MHz, also with a steady carrier and at 2 mA, not on 10 MHz and not on an output without antenna):
the Si5351's square wave has strong harmonics, 17 x 144.49 MHz = 2456 MHz is in the 2.4 GHz WiFi band. Use a
low-pass filter on the output (needed on the air anyway), put the antenna away from the ESP32 (coax), and if
that is not enough move the WiFi to a channel away from the harmonic.

## The web page

The bar at the top shows the Si5351, the UTC time and its source, GPS, the filter outputs and WiFi.
Changes on the page work immediately; **Store in beacon** keeps them for the next power-up (a `*` shows that
something is not stored yet).

| Tab | What |
|---|---|
| **CLK0 .. CLK2** | four frames: *Now on CLKn* (live view), *Output* (on / off, drive), *Sequence*, *CW settings* |
| **WSPR message** | call, locator, power; locator from the GPS |
| **Filters** | port expander, names and test of the filter outputs |
| **Reference / calibration** | crystal frequency, load capacitance, correction in ppb, calibration helper |
| **Time** | UTC, source, GPS, PPS, RTC; which time sources to use |
| **WiFi** | network, access point, host name, page password |
| **System** | store / back to stored / factory settings, profiles (export / import), firmware update, terminal |

### Output and CW settings

The frame **Output CLKn** switches the output on or off and sets its drive (2..8 mA); that holds for every step,
CW and WSPR. The frame **CW settings CLKn** is only for CW: the CW steps of the sequence use it (a step can have
its own text), and an output **without steps** is a plain CW beacon on *Frequency without sequence*, just like the
Nano version. Each frame has its own *Send* button and sends only its own settings.

![CLK1: plain CW beacon on 6 m](docs/images/clk1-cw.png)

- **CW keying**: *FSK (F1A)* keeps the carrier on and shifts between mark and space (shift e.g. -250 Hz);
  *on / off* switches the carrier.
- **Long carrier** after the text (for signal reports) and **pause** before the next round.
- The **Morse** line and the round time are worked out while you type; the live view highlights the character
  on the air. *Hold mark* / *Hold space* give a steady carrier for measuring; *Run* goes back to the beacon.

### WSPR message

![WSPR message](docs/images/wspr-message.png)

Call, 4 character locator and power in dBm (0, 3, 7, 10, 13 ... 60). With *Locator from the GPS* the beacon
sends the square it is in. WSPR only sends when the time is valid (tab *Time*).

### Reference / calibration

![Reference / calibration](docs/images/reference.png)

Crystal frequency, load capacitance and a correction in ppb. The calibration card works the correction out:
*Hold* an output, measure it, type the measured frequency, *Calculate*, *Send reference*.

### Time

![Time](docs/images/time.png)

Order of preference: **GPS** (with PPS if connected) > **NTP** (needs internet) > **DS3231** (set from GPS / NTP
every hour, keeps the time when they are gone) > the browser's clock (*Set from this device's clock*, valid 1 hour).
WSPR needs the time to within about a second; sequences use it to follow UTC.

The **GPS monitor** shows what comes in, also without a fix: the NMEA sentences live (green = checksum OK,
red = bad checksum; pause, filter e.g. `RMC`), the bytes and good / bad sentences received, and the **PPS** input
(a LED that blinks with every pulse, the number of pulses and the time between the last two). Bytes but no good
sentences usually means the wrong baud rate; no PPS pulse is normal until the GPS has a fix.

**Satellites** shows the constellation from the GSV / GSA sentences: a sky plot (centre = overhead, edge =
horizon, north up) with every satellite in view, coloured per system (GPS, GLONASS, Galileo, BeiDou, QZSS),
filled when it is used for the fix; a bar per satellite with its signal (C/N0, dB-Hz); and the fix (2D / 3D),
HDOP and the number used / in view per system.

![Satellites](docs/images/satellites.png)

### System

![System](docs/images/system.png)

**Profiles**: *Export to file* saves the outputs, sequences, WSPR message, filters and reference as a JSON file;
*Import from file* puts them back (also on another beacon). WiFi settings are not in a profile.
The **Terminal** speaks the [USB serial protocol](#usb-serial-protocol).

## Sequences

A sequence is a list of steps that an output runs in turn, as a **round**. Per step:

| Column | Meaning |
|---|---|
| **On** | a step that is off is skipped (the round gets shorter) |
| **Mode** | CW, WSPR, RTTY, FT8, FT4 or PI4 (see [Modes](#modes)) |
| **Band / frequency** | MHz. WSPR, FT8 and FT4 steps have a band choice: WSPR sets the WSPR frequency (dial + 1500 Hz, e.g. 20 m = 14.097100), FT8 / FT4 the dial frequency + 1500 Hz (20 m FT8 = 14.075500); a frequency can also be typed |
| **Filter** | filter output switched on during this step (- = none) |
| **Minutes** | length of the step. A WSPR step is always one 2 minute slot |
| **1 in N slots** | WSPR: send in 1 of N slots, at random (1 = every slot). FT8 / FT4 / PI4: send in the slots whose number is a multiple of N (2 = every other slot: FT8 at :00 and :30) |
| **Spread Hz** | WSPR: random offset of up to ± this many Hz per transmission (0 = exactly on the frequency) |
| **Own text / message** | CW / RTTY: text for this step (empty = the output's CW text). FT8 / FT4: the message (empty = `CQ call locator`). PI4: the message, up to 8 characters (empty = the call) |
| **Starts** | minute in the round at which the step starts |

- **Add step**, the arrows (move up / down), duplicate and remove change the list on the page;
  **Send sequence to beacon** puts it in the beacon (then *Store in beacon* keeps it).
- **No steps**: CW on the output's frequency, all the time. **One step**: that step all the time.
- With the time valid the steps **follow UTC**: the minutes since 1970 modulo the round length pick the step.
  After a restart the beacon is at the same place, and beacons with the same sequence run in step.
- **WSPR steps must start on an even minute.** The steps before a WSPR step must add up to an even number of
  minutes, and the whole round too. The page marks a step that does not with **odd** and a warning; such a step
  stays silent in the rounds where it would start on an odd minute. The **Fix** button next to the warning
  lengthens CW steps by the fewest minutes that make it right (e.g. a CW step of 1 -> 2 min), then send the sequence.
- Without valid time CW and RTTY steps run on the beacon's own timer; WSPR, FT8, FT4 and PI4 steps are silent.
- On every step change: output off, filter relays switched, **settle time**, new frequency, start.
- *Hold* (mark / space / a tone) keeps the output on the current step until *Run*.
- **Spot links**: every step, and the *Now on CLKn* line, has a link to the spots of your call (from *WSPR message*)
  on that band: **RBN** ([Reverse Beacon Network](https://www.reversebeacon.net), last 24 hours) for CW and RTTY,
  **WSPRnet** ([wsprnet.org](https://www.wsprnet.org) spot database) for WSPR, **PSK Reporter**
  ([pskreporter.info](https://pskreporter.info), map, last 24 hours) for FT8, FT4 and PI4.

## Modes

| Mode | On the air | Frequency of the step | Time |
|---|---|---|---|
| **CW** | FSK (mark / space) or on / off, the output's CW settings | mark | own timer without time |
| **RTTY** | 45.45 baud, 170 Hz shift (space below mark), ITA2 with 1.5 stop bits; a round is 1 s mark, CR LF, the text, CR LF, then the CW settings' pause with the output off | mark | own timer without time |
| **WSPR** | 4-FSK, 162 symbols of 0.683 s, from 1 s into the even minute | centre (tone 1.5) | 2 minute slots |
| **FT8** | 8-FSK, 6.25 Hz, 79 symbols of 0.16 s, from 0.5 s into the slot | tone 0 (dial + audio, the Tx frequency of WSJT-X) | 15 s slots |
| **FT4** | 4-FSK, 20.83 Hz, 105 symbols of 48 ms (with the ramp symbols), from 0.5 s into the slot | tone 0 | 7.5 s slots |
| **PI4** | 4-FSK, 234.375 Hz, 146 symbols of 0.1667 s from 0 s, CW identification (call + locator, 12 WPM, from 25 s), carrier until 59.5 s | nominal (carrier) frequency; tones -117.1875 .. +585.9375 Hz | every minute |

- **FT8 / FT4 messages**: a standard message - `CQ PA5DJ JO22`, `CQ DX PA5DJ JO22`, `CQ 123 PA5DJ JO22`, `PA5DJ K1ABC RR73`,
  calls with `/P` or `/R` - or free text of up to 13 characters (`0-9 A-Z + - . / ?` and space), e.g. `PA5DJ BEACON`.
  The encoding (77 bit message, CRC-14, LDPC (174,91), Costas sync; FT4 with its scrambling vector) gives the same
  tones as WSJT-X's `ft8code`, and audio made from them decodes in WSJT-X (`jt9`) as FT8 and FT4. Calls that do not
  fit a standard message (e.g. `PA5DJ/MM`) are not supported; the page says so when the step is sent (`ERR MSG`).
- The tones are plain FSK (no Gaussian shaping as in WSJT-X): decoders take it fine, the signal is a little wider.
- **PI4** follows [rudius.net/oz2m/ngnb/pi4.htm](https://www.rudius.net/oz2m/ngnb/pi4.htm) (checked against its OZ7IGY
  example). The CW part uses the output's CW keying: FSK with its shift (PI4 suggests -250 Hz below 1 GHz) or on / off.
  Give a PI4 step a whole number of minutes.
- The call and locator of *WSPR message* are the standard FT8 / FT4 message, the PI4 message and the PI4 CW
  identification (the locator as typed, 6 characters, or from the GPS).
- `SYM? FT8|FT4|PI4 message` shows the tones of a message (one digit per symbol).

## Filter outputs

![Filters tab](docs/images/filters.png)

1. Connect a **PCF8574 / PCF8574A** (8 outputs) or **MCP23017** (16 outputs: GPA0..7 = 1..8, GPB0..7 = 9..16)
   to the I2C bus, with a relay board on its outputs.
2. Tab *Filters*: choose the type, *Search* for the address, tick **Active low** for most relay boards
   (a relay is on when its input is low), set the **settle time** (relays: about 10..50 ms), *Apply*.
3. Give the outputs names ("LPF 20m") and try each with **Test**: the LED on the page and the relay go on.
4. In the sequence, choose the filter per step.

The outputs of the three clocks are combined: when CLK0 is on 20 m and CLK1 on 6 m, both filters are on.
If the expander is set but not found, the bar shows it in red and the beacon looks for it again every 2 s.

## Examples

All examples can be made on the page, or typed in the page's *Terminal* / over USB.
Frequencies in commands are in **0.01 Hz** (14.097100 MHz = `1409710000`).

### 1. WSPR band hopper with low-pass filters (the screenshot at the top)

One output, a relay board with LPFs for 40, 30, 20 and 10 m on a PCF8574, and a CW ID on 10 m every round.

| # | Mode | Frequency | Filter | Minutes | Starts |
|---|---|---|---|---|---|
| 1 | WSPR | 7.040100 | 1: LPF 40m | 2 | +0 |
| 2 | WSPR | 10.140200 | 2: LPF 30m | 2 | +2 |
| 3 | WSPR | 14.097100 | 3: LPF 20m | 2 | +4 |
| 4 | CW "VVV DE PA5DJ JO22LO 10M" | 28.205000 | 4: LPF 10m | 2 | +6 |
| 5 | WSPR | 28.126100 | 4: LPF 10m | 2 | +8 |

The round is 10 minutes and every WSPR step starts on an even minute. A round starts at every whole 10 minutes
UTC, so at 12:34 (minute 4 of the round) step 3 is on the air: 20 m WSPR with relay 3 on.

```
FILT 1 32 1 50
FNAME 1 LPF 40m
FNAME 2 LPF 30m
FNAME 3 LPF 20m
FNAME 4 LPF 10m
WMSG PA5DJ JO22 23 0
SEQ 0 CLEAR
SEQ 0 ADD 1 WSPR 704010000 1 2 1 0
SEQ 0 ADD 1 WSPR 1014020000 2 2 1 0
SEQ 0 ADD 1 WSPR 1409710000 3 2 1 0
SEQ 0 ADD 1 CW 2820500000 4 2 1 0 VVV DE PA5DJ JO22LO 10M
SEQ 0 ADD 1 WSPR 2812610000 4 2 1 0
SAVE
```

`FILT 1 32 1 50` = PCF8574 at 0x20, active low, 50 ms settle (`ERR NODEV` if nothing answers there; the
setting is kept and the beacon keeps looking). `WMSG call locator dBm gps(0/1)`.
A step is `on mode freq filter minutes every spread [text]`.

### 2. Plain CW beacon on 6 m

No sequence: CW all the time with FSK, a 5 s carrier and a 3 s pause (CLK1 in the screenshot above).

```
SEQ 1 CLEAR
BCN 1 1 0 5005300000 -25000 3 12 5 3
TEXT 1 VVV VVV DE PA5DJ JO22LO <AR>
SAVE
```

`BCN n on mode freq shift drive wpm carrierS pauseS`: mode 0 = FSK, shift -250 Hz (`-25000`), drive 3 = 8 mA, 12 WPM.

### 3. CW and WSPR on one band

Two minutes CW ID, then a WSPR slot, on 30 m (round 4 minutes, the WSPR step starts at +2):

```
SEQ 2 CLEAR
SEQ 2 ADD 1 CW 1013800000 0 2 1 0 VVV DE PA5DJ
SEQ 2 ADD 1 WSPR 1014010000 0 2 1 0
```

With **WSPR 1 in** = 5 (`... 0 2 5 0`) the WSPR step only sends in 1 of 5 rounds - kinder to the band when
several beacons share it - and with **Spread** = 50 (`... 0 2 5 50`) the tone lands somewhere in ±50 Hz each time.

### 4. A WSPR step that does not start on an even minute

```
SEQ 0 CLEAR
SEQ 0 ADD 1 CW 1409700000 0 3 1 0
SEQ 0 ADD 1 WSPR 1409710000 0 2 1 0
SEQ 0
```

The CW step is 3 minutes, so the WSPR step starts at +3 and the round is 5 minutes. `SEQ 0` answers
`SEQ 0 2 5 1`: step **1** is misaligned, and the page marks it *odd*. Make the CW step 2 or 4 minutes.

### 5. FT8, FT4, RTTY and PI4

CLK2 in the [mock server](#working-on-the-page-without-hardware): a 6 minute round on 20 m and a PI4 beacon on 2 m.

```
SEQ 2 CLEAR
SEQ 2 ADD 1 FT8 1407550000 3 2 2 0
SEQ 2 ADD 1 FT4 1408150000 3 1 1 0 PA5DJ BEACON
SEQ 2 ADD 1 RTTY 1408500000 3 1 1 0
SEQ 2 ADD 1 PI4 14447100000 0 2 1 0
```

- Step 1: FT8 `CQ PA5DJ JO22` (from *WSPR message*) on 14.074 MHz dial + 1500 Hz, every other 15 s slot, for 2 minutes.
- Step 2: FT4 free text `PA5DJ BEACON` in every 7.5 s slot for a minute.
- Step 3: RTTY with the output's CW text on 14.085 MHz (mark).
- Step 4: PI4 `PA5DJ` + CW `PA5DJ JO22LO` + carrier on 144.471 MHz, for 2 minutes.

![CLK2: FT8, FT4, RTTY and PI4](docs/images/clk2-digital.png)

### 6. Calibrate

1. Tab *Reference / calibration*, card *Calibration*: choose the output and *Hold*. It sends a steady carrier
   (CW: mark, WSPR: tone 0) and the sequence stays on this step.
2. Measure it with a counter or an SDR, e.g. 14 097 102.80 Hz.
3. Type it at *Measured frequency*, *Calculate*, *Send reference*, *Run*. Then *Store in beacon*.

## USB serial protocol

38400 baud, one command per line, answer lines and then `OK` or `ERR <reason>`. The same protocol as the Nano
firmware ([PROTOCOL.md](https://github.com/PA5DJ/SI5351-beacon/blob/main/firmware/PROTOCOL.md)); `HELP` lists
everything. The ID line ends in `ESP32`. Added for the ESP32:

| Command | Answer / effect |
|---|---|
| `SEQ n` | `SEQ n count roundMin misalignedStep(-1 = none)` and per step `STP n k on mode freq filter minutes every spread text` |
| `SEQ n ADD on mode freq filter minutes every spread [text]` | add a step: mode `CW` `WSPR` `RTTY` `FT8` `FT4` `PI4` (or 0..5), freq in 0.01 Hz, filter 0 = none, text = rest of the line (`ERR MSG`: a FT8 / FT4 / PI4 message that cannot be encoded) |
| `SEQ n SET k ...` / `DEL k` / `MOVE k j` / `CLEAR` | change, remove, move, remove all (k from 0) |
| `STEP?` | per output `ACT n step mode freq filter pending skip secondsLeft timed` (step -1 = no sequence, -2 = nothing; mode 0..5 as above) |
| `KEY n v` | CW / RTTY: 0 run, 1 hold mark, 2 hold space. WSPR / FT8 / FT4 / PI4: 0 run, 1..N hold tone 0..N-1, N+1 send in the next slot (N = 4, FT8 8) |
| `SYM? FT8\|FT4\|PI4 message` | `SYM` and the tones, one digit per symbol (`ERR MSG`: cannot be encoded) |
| `FILT type addr activeLow settleMs` | port expander: type 0 none, 1 PCF8574, 2 MCP23017; addr 32..39 (0x20..0x27) |
| `FILT?` | `FILT type addr activeLow settle found mask` |
| `FSCAN?` | addresses 32..39 that answer |
| `FNAME k name` / `FTEST mask` | name of output k (1..16) / switch outputs on by hand (bit mask, 0 = off) |
| `NMEA?` | `NMEA on bytes good bad ppsCount ppsAgeMs(-1 = none) ppsPeriodUs` and the last 10 lines: `NM OK\|BAD\|- sentence` |
| `TIME?` / `TIME hhmmss` | UTC, source, valid, seconds since sync, RTC / set UTC by hand |
| `NET?` | connected, SSID, IP, access point on, AP name, host name |
| `MEM?` | free / lowest free heap |

`MODE CW` removes all sequences; `MODE WSPR` and `WSPR n on freqHz every spread` make a one-step WSPR sequence
(compatible with the Nano firmware). `CFG?` gives `FILT`, `SEQ` and `STP` lines, `STATUS?` the `ACT` lines.

## Working on the page without hardware

```
python web\mock_server.py                     then open http://localhost:8351
python web\mock_server.py 8352 --at 12:34:40
```

The mock server serves `web\index.html` with a simulated beacon (example 1 above, filters, GPS) and the same
API; `--at` starts its UTC clock at a fixed time (the screenshots in this README were made that way).
`make_web.ps1` packs the page (gzip) into `SI5351BeaconESP32\web_ui.h` at every build.

## Files

| File | What |
|---|---|
| `SI5351BeaconESP32/SI5351BeaconESP32.ino` | setup / loop: serial, web, WiFi, time |
| `SI5351BeaconESP32/beacon.cpp` | Si5351 registers (AN619), keyer task (1 ms): sequences, CW, RTTY, the time slot modes, filter outputs; WSPR encoding |
| `SI5351BeaconESP32/digimodes.cpp` | FT8 / FT4 (77 bit message, CRC, LDPC), PI4 and RTTY (ITA2) encoders |
| `SI5351BeaconESP32/commands.cpp` | text protocol (USB and the page's terminal) |
| `SI5351BeaconESP32/web.cpp` | web server and JSON API |
| `SI5351BeaconESP32/net.cpp` | WiFi, access point fallback, captive DNS, mDNS |
| `SI5351BeaconESP32/timesrc.cpp` | GPS, PPS, NTP, DS3231 |
| `SI5351BeaconESP32/settings.cpp` | settings in flash (NVS) |
| `SI5351BeaconESP32/config.h` | pins, limits, defaults, firmware version |
| `web/index.html` | the web page (one file) |
| `web/mock_server.py` | simulated beacon for work on the page |
| `build_esp32.bat`, `flash_esp32.bat`, `ensure_esp32_toolchain.bat`, `make_web.ps1` | build and flash |

See [CHANGELOG.md](CHANGELOG.md) for the versions.

## License

GPL-3.0, see [LICENSE](LICENSE). Built on the ESP32 Arduino core (LGPL-2.1).

Björn Pasteuning - PA5DJ - [www.ham4life.com](https://www.ham4life.com) - [www.pa5dj.nl](https://www.pa5dj.nl)
