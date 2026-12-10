# Changelog - SI5351 Beacon ESP32

## 1.3.1
- Page: fields that belong together in a frame with a title inside the card, the frames side by side: Time sources
  (GPS / NTP / RTC), WiFi settings (network / own access point / name and page), filter outputs (port expander /
  switching), reference (crystal / correction), WSPR message (station / locator), CW settings (frequency and
  keying / timing / text).

## 1.3.0
- Page layout: every form in one raster (label above the field, hint below it, three fields per row, two in half
  width cards), check boxes as a box the size of a field, cards that belong together side by side with the same
  height, status values (time, GPS, WiFi, firmware) as tiles, buttons in a footer of each card, long explanations
  of the sequence and the CW settings folded away. Band and frequency of a sequence step on one line.

## 1.2.2
- RBN spot links also select the mode (CW or RTTY).

## 1.2.1
- Page: under *Now on CLKn* a bar that runs down with the time left in the current sequence step.

## 1.2.0
- New step modes: **RTTY** (45.45 baud, 170 Hz shift, ITA2, 1.5 stop bits), **FT8** and **FT4** (standard message
  or free text, empty = `CQ call locator`; same tones as WSJT-X, decoded by WSJT-X from audio of them) and **PI4**
  (PI4 + CW identification + carrier every minute, as rudius.net/oz2m/ngnb/pi4.htm).
- WSPR, FT8, FT4 and PI4 share one time slot engine: the symbol follows from the UTC time in the slot.
  "1 in N slots" works for FT8 / FT4 / PI4 too (slot number modulo N, 2 = every other slot).
- Page: mode choice per step, band choice with the FT8 / FT4 dial frequencies, hold buttons per tone, live view of
  the symbol / message / RTTY character, spot links to PSK Reporter for FT8 / FT4 / PI4 and RBN for RTTY.
- Protocol: `SEQ` modes `RTTY FT8 FT4 PI4`, `ACT` gives the mode number, `KEY` holds up to 8 tones, `SYM?` shows
  the tones of a message, `ERR MSG` for a message that cannot be encoded.

## 1.1.5
- Spot links: per sequence step and in the *Now on CLKn* line, a link to the Reverse Beacon Network (CW) or
  WSPRnet (WSPR) with the call of the WSPR message and the band of the step filled in.

## 1.1.4
- Sequence: a **Fix** button next to the warning when WSPR steps do not start on an even minute. It lengthens CW
  steps by the fewest minutes that make every WSPR step start on an even minute and shows what it changes.
  The warning now says whether the round is odd (silent in every other round) and marks every affected step.

## 1.1.3
- GPS monitor on the Time tab: the NMEA sentences as they come in (checksum OK / bad, pause, filter), bytes and
  good / bad sentences, and the PPS input (blinking LED, pulse count, time between pulses), also without a fix.
  `/api/gps?since=n` and the command `NMEA?` give the same over the API and USB.
- Satellites on the Time tab: sky plot (elevation / azimuth) and signal bars per satellite from GSV / GSA,
  per system (GPS, GLONASS, Galileo, BeiDou, QZSS), used / in view, fix type and HDOP.

## 1.1.2
- Web page: the output tabs have a separate *Output* frame (on / off, drive: for every step) and a *CW settings*
  frame (only for CW steps and for CW without sequence). Each frame sends only its own settings. The frequency
  without sequence says when it is not used because the sequence has steps.

## 1.1.1
- Web page: a WSPR step has a **band** choice (2200 m .. 2 m) next to the frequency; typing a frequency selects
  the matching band. Switching a step to WSPR moves it to the nearest WSPR frequency (within 5 %).

## 1.1.0
- Sequences: per output up to 16 steps, each CW or WSPR on its own frequency, own filter output, own length
  (CW, minutes) and optional own CW text. Steps follow UTC (minutes since 1970 modulo the round); WSPR steps are
  one 2 minute slot on an even minute; without time CW steps run on a timer. CW and WSPR now per output and per
  step: the global CW / WSPR mode is gone (`MODE` / `WSPR` still work and make sequences).
- Filter outputs: PCF8574 (8) or MCP23017 (16) port expander on the I2C bus, active high or low, settle time,
  names and a test per output (tab *Filters*).
- New commands `SEQ`, `STEP?`, `FILT`, `FILT?`, `FSCAN?`, `FNAME`, `FTEST`; `CFG?` gives `FILT`, `SEQ` and `STP` lines.
- Fix: *Apply* on the Time tab always switched the DS3231 off (two elements with the same id).
- The access point name comes from the factory MAC (was SI5351-Beacon-0000 on the air).
- Mock server: `--at HH:MM:SS` for a fixed simulated UTC time.
- Documentation with screenshots, wiring diagram and examples.
- Credits: built by Björn Pasteuning PA5DJ - www.ham4life.com - www.pa5dj.nl (page, README, serial banner).

## 1.0.0
- First ESP32 version (ESP32 DevKit / WROOM-32): the beacon core of the Nano (CW + WSPR) in a 1 ms keyer task,
  set up from a web page with live view (keying, text position, WSPR symbol and tone, time, GPS, WiFi),
  calibration, profiles, terminal and firmware update over WiFi. WiFi with access point fallback (captive
  portal) and mDNS; time from GPS (+ PPS), NTP and / or a DS3231 RTC. Same USB protocol as the Nano (38400),
  plus `TIME?` and `NET?`. Built with arduino-cli by `build_esp32.bat`.
