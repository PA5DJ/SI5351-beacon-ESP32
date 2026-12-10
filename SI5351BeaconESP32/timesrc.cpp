// ============================================================================
//  SI5351 Beacon (ESP32) - time sources
// ============================================================================
#include "timesrc.h"
#include "beacon.h"
#include <Wire.h>
#include <sys/time.h>
#include <esp_sntp.h>
#include <esp_timer.h>

TimeCfg tcfg;
GpsInfo gps;

void wsprLocatorChanged();

static TimeSource src = TS_NONE;
static uint32_t lastSync = 0;          // millis() of the last sync
static bool clockSet = false;

// valid for WSPR this long after a sync (ESP32 crystal: < 0.3 s in 2 h)
#define HOLD_MS    7200000UL
#define MANUAL_MS  3600000UL

static void markSync(TimeSource s)
{
  src = s;
  lastSync = millis();
  clockSet = true;
}

bool timeIsSet() { return clockSet; }
TimeSource timeSource() { return src; }
uint32_t timeAgeS() { return clockSet ? (millis() - lastSync) / 1000UL : 0; }

const char *timeSourceName()
{
  switch (src)
  {
    case TS_RTC: return "RTC";
    case TS_NTP: return "NTP";
    case TS_GPS: return "GPS";
    case TS_MANUAL: return "manual";
    default: return "none";
  }
}

bool timeValid()
{
  if (!clockSet) return false;
  uint32_t age = millis() - lastSync;
  if (src == TS_MANUAL) return age < MANUAL_MS;
  return age < HOLD_MS;
}

uint32_t utcMsOfDay()
{
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (uint32_t)((tv.tv_sec % 86400) * 1000 + tv.tv_usec / 1000);
}

int64_t utcMs()
{
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

static void setClock(int64_t epochUs)
{
  struct timeval tv;
  tv.tv_sec = (time_t)(epochUs / 1000000);
  tv.tv_usec = (suseconds_t)(epochUs % 1000000);
  settimeofday(&tv, nullptr);
}

static int64_t nowUs()
{
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (int64_t)tv.tv_sec * 1000000 + tv.tv_usec;
}

void setManualTime(int64_t epochMs)
{
  setClock(epochMs * 1000);
  markSync(TS_MANUAL);
}

void setManualTimeOfDay(uint32_t secOfDay, uint16_t ms)
{
  int64_t day = clockSet ? nowUs() / 86400000000LL : 0;
  setClock(day * 86400000000LL + (int64_t)secOfDay * 1000000 + ms * 1000);
  markSync(TS_MANUAL);
}

// days since 1970-01-01 (proleptic Gregorian)
static int64_t daysFromCivil(int y, unsigned m, unsigned d)
{
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

// ---------------------------------------------------------------------------
//  DS3231
// ---------------------------------------------------------------------------

#define RTC_ADDR 0x68
static bool rtcFound = false;
static bool rtcOk = false;            // oscillator did not stop (OSF clear)
static uint32_t rtcLastWrite = 0, rtcLastRead = 0;

static uint8_t bcd2bin(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
static uint8_t bin2bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

bool rtcPresent() { return rtcFound; }
bool rtcValid() { return rtcFound && rtcOk; }

static bool rtcReadRegs(uint8_t reg, uint8_t *buf, uint8_t n)
{
  Lock lock;
  Wire.beginTransmission(RTC_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)RTC_ADDR, n) != n) return false;
  for (uint8_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

static bool rtcWriteRegs(uint8_t reg, const uint8_t *buf, uint8_t n)
{
  Lock lock;
  Wire.beginTransmission(RTC_ADDR);
  Wire.write(reg);
  Wire.write(buf, n);
  return Wire.endTransmission() == 0;
}

static bool rtcReadEpoch(int64_t *epoch)
{
  uint8_t r[7];
  if (!rtcReadRegs(0, r, 7)) return false;
  int sec = bcd2bin(r[0] & 0x7F), min = bcd2bin(r[1] & 0x7F), hour = bcd2bin(r[2] & 0x3F);
  int day = bcd2bin(r[4] & 0x3F), mon = bcd2bin(r[5] & 0x1F), year = 2000 + bcd2bin(r[6]) + ((r[5] & 0x80) ? 100 : 0);
  *epoch = daysFromCivil(year, mon, day) * 86400 + hour * 3600 + min * 60 + sec;
  return true;
}

static void rtcWriteEpoch(int64_t epoch)
{
  time_t t = (time_t)epoch;
  struct tm tm;
  gmtime_r(&t, &tm);
  uint8_t r[7];
  r[0] = bin2bcd(tm.tm_sec);
  r[1] = bin2bcd(tm.tm_min);
  r[2] = bin2bcd(tm.tm_hour);            // 24 h
  r[3] = bin2bcd(tm.tm_wday + 1);
  r[4] = bin2bcd(tm.tm_mday);
  r[5] = bin2bcd(tm.tm_mon + 1);
  r[6] = bin2bcd((tm.tm_year + 1900) % 100);
  if (!rtcWriteRegs(0, r, 7)) return;
  uint8_t st;
  if (rtcReadRegs(0x0F, &st, 1))
  {
    st &= ~0x80;                         // clear OSF: the time is good now
    rtcWriteRegs(0x0F, &st, 1);
  }
  rtcOk = true;
  rtcLastWrite = millis();
}

static void rtcProbe()
{
  uint8_t st;
  rtcFound = tcfg.rtc && rtcReadRegs(0x0F, &st, 1);
  rtcOk = rtcFound && !(st & 0x80);
}

// Sets the clock from the RTC at the moment its seconds change (within ~10 ms).
static bool rtcSyncClock(uint32_t maxWaitMs)
{
  int64_t e0, e1;
  if (!rtcReadEpoch(&e0)) return false;
  uint32_t t0 = millis();
  while (millis() - t0 < maxWaitMs)
  {
    delay(5);
    if (!rtcReadEpoch(&e1)) return false;
    if (e1 != e0)
    {
      setClock(e1 * 1000000);
      markSync(TS_RTC);
      rtcLastRead = millis();
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------
//  NTP
// ---------------------------------------------------------------------------

static bool ntpRunning = false;

static void ntpSynced(struct timeval *)
{
  // the GPS keeps priority while it has a fix (it sets the clock every second anyway)
  if (src == TS_GPS && millis() - gps.lastFix < 10000) return;
  markSync(TS_NTP);
}

static void ntpStop()
{
  if (ntpRunning) esp_sntp_stop();
  ntpRunning = false;
}

void timeNetworkUp()
{
  if (!tcfg.ntp || ntpRunning) return;
  sntp_set_time_sync_notification_cb(ntpSynced);
  configTime(0, 0, tcfg.ntpServer[0] ? tcfg.ntpServer : "pool.ntp.org");
  ntpRunning = true;
}

// ---------------------------------------------------------------------------
//  GPS (NMEA on UART2, PPS on a pin)
// ---------------------------------------------------------------------------

static HardwareSerial gpsSerial(2);
static bool gpsOn = false;
static volatile int64_t ppsUs = 0, ppsPrevUs = 0;
static volatile uint32_t ppsCount = 0;

static void IRAM_ATTR ppsIsr()
{
  ppsPrevUs = ppsUs;
  ppsUs = esp_timer_get_time();
  ppsCount = ppsCount + 1;
}

bool gpsRunning() { return gpsOn; }

// NMEA monitor (loop task only: the web server and the serial commands run there too)
static char nlog[NMEA_LOG][NMEA_LINE];
static uint8_t nlogSt[NMEA_LOG];
static uint32_t nlogSeq = 0;
static char nraw[NMEA_LINE];
static uint8_t nrawLen = 0, nrawSt = 3;

static void nmeaLogPush()
{
  if (!nrawLen) return;
  uint8_t k = nlogSeq % NMEA_LOG;
  memcpy(nlog[k], nraw, nrawLen);
  nlog[k][nrawLen] = 0;
  nlogSt[k] = nrawSt;
  nlogSeq++;
  nrawLen = 0;
  nrawSt = 3;
}

static void nmeaLogChar(char c)
{
  if (c == '\r' || c == '\n') { nmeaLogPush(); return; }
  if (c == '$' && nrawLen) nmeaLogPush();
  if (nrawLen >= NMEA_LINE - 1) nmeaLogPush();
  nraw[nrawLen++] = (c >= 32 && c < 127) ? c : '.';
}

uint32_t nmeaLogSeq() { return nlogSeq; }

uint8_t nmeaLogGet(uint32_t n, char *buf)
{
  if (n == 0 || n > nlogSeq || n + NMEA_LOG <= nlogSeq) return 0;
  uint8_t k = (n - 1) % NMEA_LOG;
  memcpy(buf, nlog[k], NMEA_LINE);
  return nlogSt[k];
}

static char nf[16];
static uint8_t nfl, nfi, ncs, ncsRx, nstate, ntype;
static int64_t nDollarUs;
static uint32_t pTime, pDate;
static int32_t pLat, pLon;
static uint8_t pValid, pSats;

static uint8_t hexVal(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return 0xFF;
}

static int32_t nmeaAngle(const char *f)
{
  uint32_t ip = 0, frac = 0;
  uint8_t fd = 0;
  bool dot = false;
  for (; *f; f++)
  {
    if (*f == '.') { dot = true; continue; }
    if (*f < '0' || *f > '9') break;
    if (!dot) ip = ip * 10 + (uint8_t)(*f - '0');
    else if (fd < 3) { frac = frac * 10 + (uint8_t)(*f - '0'); fd++; }
  }
  while (fd < 3) { frac *= 10; fd++; }
  return (int32_t)((ip / 100) * 60000UL + (ip % 100) * 1000UL + frac);
}

static void makeLocator(int32_t lat, int32_t lon, char *l)
{
  uint32_t x = (uint32_t)(lon + 180L * 60000L);
  uint32_t y = (uint32_t)(lat + 90L * 60000L);
  l[0] = 'A' + (char)(x / 1200000UL);
  l[1] = 'A' + (char)(y / 600000UL);
  l[2] = '0' + (char)((x % 1200000UL) / 120000UL);
  l[3] = '0' + (char)((y % 600000UL) / 60000UL);
  l[4] = 'A' + (char)((x % 120000UL) / 5000UL);
  l[5] = 'A' + (char)((y % 60000UL) / 2500UL);
  l[6] = 0;
}

static void nmeaField()
{
  nf[nfl] = 0;
  if (nfi == 0)
  {
    ntype = 0;
    if (nfl >= 5 && !strcmp(nf + nfl - 3, "RMC")) ntype = 1;
    if (nfl >= 5 && !strcmp(nf + nfl - 3, "GGA")) ntype = 2;
    pValid = 0;
  }
  else if (ntype == 1)
  {
    switch (nfi)
    {
      case 1:
        if (nfl >= 6)
        {
          pTime = ((nf[0] - '0') * 10 + (nf[1] - '0')) * 3600UL + ((nf[2] - '0') * 10 + (nf[3] - '0')) * 60UL +
                  (nf[4] - '0') * 10 + (nf[5] - '0');
          pValid = 1;
        }
        break;
      case 2: if (nf[0] != 'A') pValid = 0; break;
      case 3: pLat = nmeaAngle(nf); break;
      case 4: if (nf[0] == 'S') pLat = -pLat; break;
      case 5: pLon = nmeaAngle(nf); break;
      case 6: if (nf[0] == 'W') pLon = -pLon; break;
      case 9:
        pDate = 0;
        for (uint8_t k = 0; k < nfl && k < 6; k++) pDate = pDate * 10 + (nf[k] - '0');
        if (nfl < 6) pValid = 0;
        break;
    }
  }
  else if (ntype == 2 && nfi == 7) pSats = (uint8_t)atoi(nf);
}

static void nmeaDone()
{
  gps.good++;
  gps.lastData = millis();
  if (ntype == 2) { gps.sats = pSats; return; }
  if (ntype != 1 || !pValid) return;
  gps.lastFix = millis();
  gps.lat = pLat;
  gps.lon = pLon;
  char l[7];
  makeLocator(pLat, pLon, l);
  bool moved = strncmp(l, gps.loc, 4) != 0;
  memcpy(gps.loc, l, 7);
  if (moved) { Lock lock; wsprLocatorChanged(); }

  // the time of the second that started at the PPS edge (if one came in shortly before
  // this sentence), otherwise the sentence itself marks it (some 0.1..0.5 s late)
  int dd = pDate / 10000, mm = (pDate / 100) % 100, yy = 2000 + pDate % 100;
  int64_t epoch = daysFromCivil(yy, mm, dd) * 86400 + pTime;
  noInterrupts();
  int64_t pu = ppsUs;
  uint32_t pc = ppsCount;
  interrupts();
  static uint32_t lastPc = 0;
  bool usePps = pc != lastPc && nDollarUs - pu < 1000000 && nDollarUs >= pu;
  lastPc = pc;
  int64_t mark = usePps ? pu : nDollarUs;
  int64_t target = epoch * 1000000 + (esp_timer_get_time() - mark);
  int64_t diff = target - nowUs();
  if (diff < 0) diff = -diff;
  if (!clockSet || src != TS_GPS || diff > (usePps ? 2000 : 300000)) setClock(target);
  gps.pps = usePps;
  markSync(TS_GPS);
}

static void nmeaChar(char c)
{
  gps.bytes++;
  nmeaLogChar(c);
  if (c == '$')
  {
    nstate = 1; ncs = 0; nfl = 0; nfi = 0; ntype = 0;
    nDollarUs = esp_timer_get_time();
    return;
  }
  switch (nstate)
  {
    case 1:
      if (c == '*') { nmeaField(); nstate = 2; return; }
      if (c == '\r' || c == '\n') { nstate = 0; return; }
      ncs ^= (uint8_t)c;
      if (c == ',') { nmeaField(); nfi++; nfl = 0; }
      else if (nfl < sizeof(nf) - 1) nf[nfl++] = c;
      return;
    case 2:
      ncsRx = (uint8_t)(hexVal(c) << 4);
      nstate = 3;
      return;
    case 3:
      ncsRx |= hexVal(c);
      nstate = 0;
      nrawSt = ncsRx == ncs ? 1 : 2;
      if (ncsRx == ncs) nmeaDone(); else gps.bad++;
      return;
  }
}

static void gpsStart()
{
  if (gpsOn) { gpsSerial.end(); detachInterrupt(PIN_PPS); gpsOn = false; }
  if (!tcfg.gps) return;
  gpsSerial.begin(tcfg.gpsBaud ? tcfg.gpsBaud : 9600, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);
  pinMode(PIN_PPS, INPUT);
  attachInterrupt(PIN_PPS, ppsIsr, RISING);
  gpsOn = true;
}

const char *gpsLocator()
{
  return (gps.loc[0] && millis() - gps.lastFix < 600000UL) ? gps.loc : "";
}

// ---------------------------------------------------------------------------

void timeApplyCfg()
{
  gpsStart();
  rtcProbe();
  if (!tcfg.ntp) ntpStop();
}

void timeBegin()
{
  memset(&gps, 0, sizeof(gps));
  rtcProbe();
  if (rtcValid()) rtcSyncClock(1200);
  gpsStart();
}

void timeLoop()
{
  if (gpsOn)
    while (gpsSerial.available()) nmeaChar((char)gpsSerial.read());
  uint32_t now = millis();
  noInterrupts();
  int64_t pu = ppsUs, pp = ppsPrevUs;
  uint32_t pc = ppsCount;
  interrupts();
  gps.ppsCount = pc;
  gps.ppsAgeMs = pc ? (uint32_t)((esp_timer_get_time() - pu) / 1000) : 0xFFFFFFFFUL;
  gps.ppsPeriodUs = pc >= 2 ? (uint32_t)(pu - pp) : 0;
  gps.data = gps.lastData && now - gps.lastData < 3000;
  gps.fix = gps.lastFix && now - gps.lastFix < 3000;
  if (!gps.fix) gps.pps = false;

  if (!rtcFound) return;
  // keep the RTC right from GPS / NTP (once an hour, at the start of a second)
  if ((src == TS_GPS || src == TS_NTP) && now - lastSync < 60000 &&
      (!rtcOk || now - rtcLastWrite > 3600000UL))
  {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    if (tv.tv_usec < 20000) rtcWriteEpoch(tv.tv_sec);
  }
  // only the RTC: take its time again every hour
  if ((src == TS_RTC || src == TS_NONE) && rtcOk && now - rtcLastRead > 3600000UL) rtcSyncClock(1200);
}
