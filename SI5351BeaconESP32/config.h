// ============================================================================
//  SI5351 Beacon - ESP32 version: constants and pins (ESP32 DevKit / WROOM-32)
// ============================================================================
#pragma once
#include <Arduino.h>

#define FW_NAME     "SI5351-BEACON"     // same name as the Nano firmware: the Windows program works too
#define FW_VERSION  "1.3.1"
#define FW_AUTHOR   "Bjorn Pasteuning PA5DJ - www.ham4life.com - www.pa5dj.nl"
#define FW_VARIANT  "ESP32"

// ---- pins -------------------------------------------------------------------
#define PIN_SDA       21    // Si5351 and DS3231 (I2C)
#define PIN_SCL       22
#define PIN_LED       2     // on-board LED: follows the first beacon on the air
#define PIN_KEY0      25    // key / PTT outputs: high during mark (CW) / while sending (WSPR)
#define PIN_KEY1      26
#define PIN_KEY2      27
#define PIN_GPS_RX    16    // UART2 RX <- GPS TX (NMEA)
#define PIN_GPS_TX    17    // UART2 TX -> GPS RX (not needed)
#define PIN_PPS       4     // GPS PPS (optional)

// ---- beacon -----------------------------------------------------------------
#define NB          3       // outputs CLK0..CLK2
#define TEXT_MAX    200
#define CALL_MAX    11
#define SERIAL_BAUD 38400   // same as the Nano: the Windows program connects at 38400

#define MODE_FSK    0
#define MODE_OOK    1
#define STEP_CW     0       // what a sequence step sends
#define STEP_WSPR   1
#define STEP_RTTY   2       // 45.45 baud, 170 Hz shift (space below mark)
#define STEP_FT8    3
#define STEP_FT4    4
#define STEP_PI4    5
#define NMODE       6
#define NSTEP       16      // steps per output
#define STEP_TEXT   64      // own text of a step (CW / RTTY text, FT8 / FT4 / PI4 message)

// ---- filter outputs: I2C port expander (PCF8574: 8, MCP23017: 16 outputs) --------
#define FILT_NONE     0
#define FILT_PCF8574  1
#define FILT_MCP23017 2
#define NFILT         16
#define FILT_NAME     12
#define SETTLE_MAX    500   // ms the relays may take before the new frequency goes on

// all frequencies in 0.01 Hz
#define FRAC_C      1048575UL
#define VCO_MIN     60000000000ULL      // 600 MHz
#define VCO_MAX     90000000000ULL      // 900 MHz
#define FOUT_MIN    800000ULL           // 8 kHz
#define FOUT_MAX    20000000000ULL      // 200 MHz

// ---- network ------------------------------------------------------------------
#define DEFAULT_HOST    "si5351-beacon"
#define DEFAULT_AP_PASS "beacon5351"
#define STA_TIMEOUT_MS  20000UL         // no connection within this time: own access point
