# Changelog - SI5351 Beacon ESP32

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
