// ============================================================================
//  SI5351 Beacon (ESP32) - time: GPS (+PPS), NTP, DS3231 RTC, or set by hand
//  The ESP32 system clock (UTC) is the one clock; the sources set it.
//  Priority: GPS > NTP > RTC. The RTC is set from GPS / NTP.
// ============================================================================
#pragma once
#include "config.h"

struct TimeCfg
{
  uint8_t  ntp;             // use NTP (needs WiFi to the internet)
  char     ntpServer[64];
  uint8_t  gps;             // read a GPS on UART2
  uint32_t gpsBaud;
  uint8_t  rtc;             // use a DS3231 on I2C
};
extern TimeCfg tcfg;

enum TimeSource : uint8_t { TS_NONE, TS_RTC, TS_NTP, TS_GPS, TS_MANUAL };

struct GpsInfo
{
  bool     data;            // good NMEA in the last 3 s
  bool     fix;             // RMC status A in the last 3 s
  uint8_t  sats;
  int32_t  lat, lon;        // 1/1000 minute, north / east +
  char     loc[7];          // 6 character locator, "" = none
  bool     pps;             // PPS seen in the last 3 s
  uint32_t bad;             // NMEA checksum errors
  uint32_t lastData, lastFix;
};
extern GpsInfo gps;

void timeBegin();           // after beaconBegin (needs the I2C lock)
void timeLoop();            // from loop()
void timeApplyCfg();        // after tcfg changed
void timeNetworkUp();       // WiFi station connected: start NTP

bool timeIsSet();           // the clock has a time at all
bool timeValid();           // good enough to send WSPR (synced recently)
uint32_t utcMsOfDay();      // ms of the UTC day
int64_t utcMs();            // ms since 1970 (UTC)
TimeSource timeSource();
const char *timeSourceName();
uint32_t timeAgeS();        // seconds since the last sync
void setManualTime(int64_t epochMs);
void setManualTimeOfDay(uint32_t secOfDay, uint16_t ms);

bool rtcPresent();
bool rtcValid();
const char *gpsLocator();   // "" when the GPS has no position
