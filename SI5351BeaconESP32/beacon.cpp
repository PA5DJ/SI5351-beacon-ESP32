// ============================================================================
//  SI5351 Beacon (ESP32) - the beacon core
//
//  Same method as the Nano firmware (github.com/PA5DJ/SI5351-beacon, firmware/src/main.cpp):
//    - PLL A = crystal x an even integer (about 900 MHz, integer mode); every
//      output up to 112.5 MHz has its own fractional multisynth (+ R divider).
//    - One output above 112.5 MHz gets PLL B (integer multisynth 6 or 4) and
//      the fractional PLL B is keyed.
//    - Mark / space (CW) or the four tones (WSPR) are precomputed register sets;
//      keying writes from the first byte that differs up to and including the
//      LAST register of the block (the Si5351 latches on that one).
//  Keying runs in its own FreeRTOS task, once per millisecond (1 kHz tick):
//  the sequences, the Morse state machines, the WSPR schedule and the I2C
//  writes. Web server, WiFi, GPS and serial run elsewhere and only take the
//  lock to change things.
//
//  Sequence: every output can have up to NSTEP steps, each CW or WSPR on its own
//  frequency with its own filter output. With the time set the steps follow
//  UTC (minutes since 1970 modulo the length of the sequence: restart-proof and
//  the same on every beacon), a WSPR step is one 2 minute slot and must start on
//  an even minute. Without time the CW steps run on a timer and WSPR steps stay
//  silent. On a step change: output off, filter relays, wait (settle), new
//  frequency, start.
// ============================================================================
#include "beacon.h"
#include "timesrc.h"
#include <Wire.h>
#include <sys/time.h>

#define SI_ADDR    0x60
#define R_STATUS   0
#define R_OE       3
#define R_OEB_MASK 9
#define R_PLL_SRC  15
#define R_CLK_CTRL 16
#define R_DIS_LO   24
#define R_DIS_HI   25
#define R_PLLA     26
#define R_PLLB     34
#define R_MS0      42
#define R_SSC      149
#define R_PHASE0   165
#define R_PLL_RST  177
#define R_XTAL_CL  183

#define T_SPACE 0
#define T_MARK  1

Config cfg;
Plan plan[NB];
Run run[NB];
WRun wrun[NB];
Act act[NB];
uint32_t wsprSent = 0;
bool wmsgOk = false;
bool wmsgDirty = false;
char wlocUsed[5] = "";
uint8_t wsym[162];

bool deviceFound = false;
uint16_t keyErrors = 0;
uint8_t pllMult = 36;
uint64_t xtalAct, fpllA;
SemaphoreHandle_t chipMutex;

bool filtFound = false;
uint16_t filtMask = 0, filtTest = 0;
static uint32_t filtOut = 0x10000;   // what the expander has (0x10000 = unknown)
static uint32_t seqBase[NB];         // millis() at the start of a sequence without time

static uint8_t i2cErr = 0;
static uint8_t oeShadow = 0xFF;
static uint8_t applied[NB];
static const uint8_t keyPin[NB] = { PIN_KEY0, PIN_KEY1, PIN_KEY2 };

// ---------------------------------------------------------------------------
//  Morse
// ---------------------------------------------------------------------------

// ASCII 32..95, '<' and '>' are the prosign brackets, "" = not sent (same table as Morse.cs)
static const char *const morseTable[64] =
{
  "", "-.-.--", ".-..-.", "", "...-..-", "", ".-...", ".----.", "-.--.", "-.--.-", "", ".-.-.", "--..--", "-....-", ".-.-.-", "-..-.",
  "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----.", "---...", "-.-.-.", "", "-...-", "", "..--..",
  ".--.-.", ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--", "-.", "---",
  ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..", "", "", "", "", "..--.-"
};

uint8_t morseCode(char c)
{
  if (c >= 'a' && c <= 'z') c -= 32;
  if (c < 32 || c > 95) return 0;
  const char *p = morseTable[c - 32];
  uint8_t len = strlen(p);
  uint8_t code = 1;
  while (len) code = (uint8_t)((code << 1) | (p[--len] == '-'));
  return code;
}

bool textCharOk(char c)
{
  return c == ' ' || c == '<' || c == '>' || morseCode(c) > 1;
}

static inline void setKey(Run &r, uint8_t key, uint32_t ms)
{
  r.key = key;
  r.ticks = ms ? ms : 1;
}

static void stepBeacon(uint8_t i)
{
  Run &r = run[i];
  const BeaconCfg &b = cfg.b[i];
  const char *text = act[i].text ? act[i].text : b.text;
  uint16_t u = r.unit;
  for (uint8_t guard = 0; guard < 8; guard++)
  {
    if (r.gap)
    {
      r.gap = 0;
      setKey(r, 0, (r.code > 1 || r.prosign) ? u : 3UL * u);
      return;
    }
    if (r.code > 1)
    {
      uint8_t dah = r.code & 1;
      r.code >>= 1;
      r.gap = 1;
      setKey(r, 1, dah ? 3UL * u : u);
      return;
    }
    if (r.stage == 0)
    {
      if (r.pos < TEXT_MAX && text[r.pos])
      {
        char c = text[r.pos++];
        if (c == ' ') { setKey(r, 0, 4UL * u); return; }
        if (c == '<') { r.prosign = 1; continue; }
        if (c == '>') { r.prosign = 0; setKey(r, 0, 2UL * u); return; }
        r.code = morseCode(c);
        continue;
      }
      r.stage = 1;
      r.prosign = 0;
      setKey(r, 0, 4UL * u);
      return;
    }
    if (r.stage == 1)
    {
      r.stage = 2;
      if (b.carrier) { setKey(r, 1, b.carrier * 1000UL); return; }
      continue;
    }
    r.stage = 0;
    r.pos = 0;
    uint32_t t = b.pause * 1000UL;
    if (b.carrier && t < 7UL * u) t = 7UL * u;
    if (t) { setKey(r, 0, t); return; }
  }
  setKey(r, 0, u);
}

void stopRun(uint8_t i)
{
  run[i].active = 0;
}

void startRun(uint8_t i)
{
  Run &r = run[i];
  r.active = 0;
  r.stage = 0;
  r.pos = 0;
  r.code = 0;
  r.gap = 0;
  r.prosign = 0;
  uint8_t wpm = cfg.b[i].wpm < 5 ? 5 : cfg.b[i].wpm;
  r.unit = 1200 / wpm;
  r.ticks = 1;
  r.key = 1;
  r.active = 1;
}

// ---------------------------------------------------------------------------
//  Si5351 over I2C
// ---------------------------------------------------------------------------

static void siWrite(uint8_t reg, const uint8_t *d, uint8_t n)
{
  Wire.beginTransmission(SI_ADDR);
  Wire.write(reg);
  Wire.write(d, n);
  uint8_t e = Wire.endTransmission();
  if (e) i2cErr = e;
}

static void siWrite1(uint8_t reg, uint8_t v)
{
  siWrite(reg, &v, 1);
}

uint8_t siRead(uint8_t reg, bool *ok)
{
  Wire.beginTransmission(SI_ADDR);
  Wire.write(reg);
  bool good = Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)SI_ADDR, (uint8_t)1) == 1;
  if (ok) *ok = good;
  if (!good) { i2cErr = 4; return 0; }
  return Wire.read();
}

uint8_t siStatus()
{
  return deviceFound ? siRead(R_STATUS) : 0;
}

// a + b/c as the eight P1 / P2 / P3 registers (AN619)
static void encodeDiv(uint8_t *r, uint32_t a, uint32_t b, uint32_t c, uint8_t rdiv, uint8_t divBy4)
{
  uint32_t t = (128UL * b) / c;
  uint32_t p1 = 128UL * a + t - 512;
  uint32_t p2 = 128UL * b - c * t;
  uint32_t p3 = c;
  if (divBy4) { p1 = 0; p2 = 0; p3 = 1; }
  r[0] = (uint8_t)(p3 >> 8);
  r[1] = (uint8_t)p3;
  r[2] = (uint8_t)((rdiv << 4) | (divBy4 ? 0x0C : 0) | ((p1 >> 16) & 0x03));
  r[3] = (uint8_t)(p1 >> 8);
  r[4] = (uint8_t)p1;
  r[5] = (uint8_t)(((p3 >> 12) & 0xF0) | ((p2 >> 16) & 0x0F));
  r[6] = (uint8_t)(p2 >> 8);
  r[7] = (uint8_t)p2;
}

static void splitFrac(uint64_t num, uint64_t den, uint32_t *a, uint32_t *b)
{
  uint64_t q = num / den;
  uint64_t rem = num - q * den;
  uint64_t f = (rem * FRAC_C + den / 2) / den;
  if (f >= FRAC_C) { q++; f = 0; }
  *a = (uint32_t)q;
  *b = (uint32_t)f;
}

static bool planMs(uint64_t f, uint8_t rdiv, uint8_t *regs)
{
  uint32_t a, b;
  splitFrac(fpllA, f << rdiv, &a, &b);
  if (a < 8 || a > 2047) return false;
  encodeDiv(regs, a, b, FRAC_C, rdiv, 0);
  return true;
}

static bool planPll(uint64_t f, uint8_t n, uint8_t *regs)
{
  uint64_t vco = f * n;
  if (vco < VCO_MIN || vco > VCO_MAX) return false;
  uint32_t a, b;
  splitFrac(vco, xtalAct, &a, &b);
  encodeDiv(regs, a, b, FRAC_C, 0, 0);
  return true;
}

static void setSpan(Plan &p, uint8_t n)
{
  uint8_t first = 8;
  for (uint8_t t = 1; t < n; t++)
    for (uint8_t k = 0; k < first; k++)
      if (p.tone[t][k] != p.tone[0][k]) { first = k; break; }
  p.first = first == 8 ? 0 : first;
  p.count = first == 8 ? 0 : 8 - first;
}

// Best fraction b / c for x / y (0 <= x < y), c <= FRAC_C (continued fraction).
static void bestFrac(uint64_t x, uint64_t y, uint32_t *pb, uint32_t *pc)
{
  while (y >= (1ULL << 40)) { x >>= 1; y >>= 1; }
  uint64_t h0 = 0, k0 = 1, h1 = 1, k1 = 0, n = x, d = y;
  while (d)
  {
    uint64_t q = n / d;
    if (k1 && q > FRAC_C / k1 + 1) q = FRAC_C / k1 + 1;
    uint64_t k2 = q * k1 + k0;
    if (k2 > FRAC_C)
    {
      uint64_t t = (FRAC_C - k0) / k1;
      uint64_t hs = t * h1 + h0, ks = t * k1 + k0;
      int64_t e1 = (int64_t)(h1 * y) - (int64_t)(k1 * x);
      int64_t es = (int64_t)(hs * y) - (int64_t)(ks * x);
      if (e1 < 0) e1 = -e1;
      if (es < 0) es = -es;
      if ((uint64_t)es * k1 < (uint64_t)e1 * ks) { h1 = hs; k1 = ks; }
      break;
    }
    uint64_t h2 = q * h1 + h0;
    h0 = h1; k0 = k1; h1 = h2; k1 = k2;
    uint64_t rm = n - q * d;
    n = d;
    d = rm;
  }
  *pb = (uint32_t)h1;
  *pc = (uint32_t)k1;
}

// WSPR tone frequencies in 0.01 Hz / 512: the tone spacing 12000 / 8192 Hz is exact.
#define TONE_U 37500UL

static bool planTone(uint64_t fu, uint8_t pllB, uint8_t r, uint8_t *regs)
{
  uint64_t num, den;
  uint32_t lo, hi;
  if (pllB)
  {
    num = fu * r;
    den = xtalAct << 9;
    lo = 15; hi = 90;
    if ((num >> 9) < VCO_MIN || (num >> 9) > VCO_MAX) return false;
  }
  else
  {
    num = fpllA << 9;
    den = fu << r;
    lo = 8; hi = 2048;
  }
  uint64_t a = num / den;
  uint32_t b, c;
  bestFrac(num - a * den, den, &b, &c);
  if (b >= c) { a++; b = 0; c = 1; }
  if (a < lo || a > hi || (a == hi && b)) return false;
  encodeDiv(regs, (uint32_t)a, b, c, pllB ? 0 : r, 0);
  return true;
}

uint64_t toneAct(const Plan &p, uint8_t t)
{
  if (p.state != PS_RUN) return 0;
  const uint8_t *r = p.tone[t];
  uint64_t c = ((uint32_t)(r[5] & 0xF0) << 12) | ((uint16_t)r[0] << 8) | r[1];
  uint64_t p1 = ((uint32_t)(r[2] & 0x03) << 16) | ((uint16_t)r[3] << 8) | r[4];
  uint64_t p2 = ((uint32_t)(r[5] & 0x0F) << 16) | ((uint16_t)r[6] << 8) | r[7];
  uint64_t d = (p1 + 512) * c + p2;
  uint64_t m = 128 * c;
  if (!c || !d) return 0;
  if (p.pllB)
  {
    uint64_t q = d / m, rm = d % m;
    return (xtalAct * q + xtalAct * rm / m) / p.rdiv;
  }
  return (fpllA * m / d) >> p.rdiv;
}

// ---------------------------------------------------------------------------
//  Outputs
// ---------------------------------------------------------------------------

static void setKeyPins(uint8_t i, uint8_t k)
{
  digitalWrite(keyPin[i], k ? HIGH : LOW);
  for (uint8_t j = 0; j < NB; j++)
    if (plan[j].state == PS_RUN)
    {
      if (j == i) digitalWrite(PIN_LED, k ? HIGH : LOW);
      break;
    }
}

static void outputOff(uint8_t i)
{
  oeShadow |= (1 << i);
  if (deviceFound)
  {
    siWrite1(R_OE, oeShadow);
    siWrite1(R_CLK_CTRL + i, 0x80);
  }
  digitalWrite(keyPin[i], LOW);
}

static void applyTone(uint8_t i, uint8_t t)
{
  Plan &p = plan[i];
  uint8_t before = i2cErr;
  i2cErr = 0;
  if (p.count) siWrite(p.base + p.first, p.tone[t] + p.first, p.count);
  if (i2cErr) keyErrors++;
  else i2cErr = before;
}

static void applyKey(uint8_t i, uint8_t k)
{
  uint8_t before = i2cErr;
  i2cErr = 0;
  if (cfg.b[i].mode == MODE_OOK)
  {
    if (k) oeShadow &= ~(1 << i); else oeShadow |= (1 << i);
    siWrite1(R_OE, oeShadow);
    if (i2cErr) keyErrors++;
    else i2cErr = before;
  }
  else
  {
    i2cErr = before;
    applyTone(i, k ? T_MARK : T_SPACE);
  }
  setKeyPins(i, k);
}

static void wsprOutput(uint8_t i, bool on)
{
  if (on) oeShadow &= ~(1 << i); else oeShadow |= (1 << i);
  siWrite1(R_OE, oeShadow);
  setKeyPins(i, on);
}

static void wsprStop(uint8_t i)
{
  wrun[i].state = 0;
  wsprOutput(i, false);
}

// ---------------------------------------------------------------------------
//  WSPR
// ---------------------------------------------------------------------------

static const uint8_t wsprSync[162] =
{
  1,1,0,0,0,0,0,0,1,0,0,0,1,1,1,0,0,0,1,0,0,1,0,1,1,1,1,0,0,0,0,0,0,0,1,0,0,1,0,1,0,0,0,0,0,0,1,0,
  1,1,0,0,1,1,0,1,0,0,0,1,1,0,1,0,0,0,0,1,1,0,1,0,1,0,1,0,1,0,0,1,0,0,1,0,1,1,0,0,0,1,1,0,1,0,1,0,0,0,1,0,
  0,0,0,0,1,0,0,1,0,0,1,1,1,0,1,1,0,0,1,1,0,1,0,0,0,1,1,1,0,0,0,0,0,1,0,1,0,0,1,1,0,0,0,0,0,0,0,1,1,0,1,0,
  1,1,0,0,0,1,1,0,0,0
};

static uint8_t wsprChar(char c)
{
  if (c >= '0' && c <= '9') return (uint8_t)(c - '0');
  if (c >= 'A' && c <= 'Z') return (uint8_t)(c - 'A' + 10);
  return 36;
}

bool callNorm(const char *in, char *c)
{
  uint8_t n = strlen(in);
  if (n < 3 || n > 6) return false;
  uint8_t k = 0;
  bool d1 = in[1] >= '0' && in[1] <= '9', d2 = in[2] >= '0' && in[2] <= '9';
  if (!d2 && d1) { if (n > 5) return false; c[k++] = ' '; }
  for (uint8_t j = 0; j < n; j++) c[k++] = in[j];
  while (k < 6) c[k++] = ' ';
  for (uint8_t j = 0; j < 6; j++)
  {
    char x = c[j];
    bool dig = x >= '0' && x <= '9', let = x >= 'A' && x <= 'Z', sp = x == ' ';
    if (j == 0 && !(dig || let || sp)) return false;
    if (j == 1 && !(dig || let)) return false;
    if (j == 2 && !dig) return false;
    if (j >= 3 && !(let || sp)) return false;
  }
  return true;
}

bool locOk(const char *l)
{
  return strlen(l) >= 4 && l[0] >= 'A' && l[0] <= 'R' && l[1] >= 'A' && l[1] <= 'R' &&
         l[2] >= '0' && l[2] <= '9' && l[3] >= '0' && l[3] <= '9';
}

bool dbmOk(int32_t d)
{
  int r = d % 10;
  return d >= 0 && d <= 60 && (r == 0 || r == 3 || r == 7);
}

const char *wsprLocator()
{
  const char *g = gpsLocator();
  if (cfg.locGps && g[0]) return g;
  return cfg.loc;
}

bool wsprEncode()
{
  char c[6];
  const char *l = wsprLocator();
  wmsgOk = false;
  wmsgDirty = false;
  if (!callNorm(cfg.call, c) || !locOk(l) || !dbmOk(cfg.dbm)) return false;
  memcpy(wlocUsed, l, 4);
  wlocUsed[4] = 0;

  uint32_t n = wsprChar(c[0]);
  n = n * 36 + wsprChar(c[1]);
  n = n * 10 + wsprChar(c[2]);
  for (uint8_t k = 3; k < 6; k++) n = n * 27 + wsprChar(c[k]) - 10;
  uint32_t m = (179UL - 10UL * (uint8_t)(l[0] - 'A') - (uint8_t)(l[2] - '0')) * 180UL +
               10UL * (uint8_t)(l[1] - 'A') + (uint8_t)(l[3] - '0');
  m = m * 128 + cfg.dbm + 64;

  uint8_t conv[162];
  uint32_t reg = 0;
  uint8_t o = 0;
  for (uint8_t k = 0; k < 81; k++)
  {
    uint8_t bit = 0;
    if (k < 28) bit = (uint8_t)((n >> (27 - k)) & 1);
    else if (k < 50) bit = (uint8_t)((m >> (49 - k)) & 1);
    reg = (reg << 1) | bit;
    conv[o++] = (uint8_t)__builtin_parityl(reg & 0xF2D05351UL);
    conv[o++] = (uint8_t)__builtin_parityl(reg & 0xE4613C47UL);
  }
  uint8_t pi = 0;
  for (uint16_t i = 0; i < 256 && pi < 162; i++)
  {
    uint8_t j = 0, x = (uint8_t)i;
    for (uint8_t b = 0; b < 8; b++) { j = (uint8_t)((j << 1) | (x & 1)); x >>= 1; }
    if (j >= 162) continue;
    wsym[j] = (uint8_t)(wsprSync[j] | (conv[pi++] << 1));
  }
  wmsgOk = true;
  return true;
}

// The GPS locator moved to another square: encode again between transmissions.
void wsprLocatorChanged()
{
  if (cfg.locGps) wmsgDirty = true;
}

static bool wsprTones(uint8_t i, int16_t offs)
{
  Plan &p = plan[i];
  int64_t fc = ((int64_t)act[i].freq + (int32_t)offs * 100) * 512;
  for (uint8_t t = 0; t < 4; t++)
  {
    uint64_t fu = (uint64_t)(fc + (int32_t)(2 * t - 3) * (int32_t)TONE_U);
    if (!planTone(fu, p.pllB, p.rdiv, p.tone[t])) return false;
  }
  setSpan(p, 4);
  return true;
}

void wsprHold(uint8_t i, uint8_t t)
{
  WRun &w = wrun[i];
  w.state = 0;
  if (t == 0xFF)
  {
    w.hold = 0;
    wsprOutput(i, false);
    return;
  }
  if (w.offs) { w.offs = 0; wsprTones(i, 0); }
  w.hold = (uint8_t)(t + 1);
  applyTone(i, t);
  wsprOutput(i, true);
}

static void setupWspr(uint8_t i)
{
  Plan &p = plan[i];
  uint64_t fc = act[i].freq;
  uint64_t span = (uint64_t)act[i].spread * 100 + 300;
  if (fc < FOUT_MIN + span || fc + span > FOUT_MAX) { p.state = PS_FREQ; return; }
  uint64_t fhi = fc + span, flo = fc - span;
  uint8_t ctrl = 0x0C | (cfg.b[i].drive & 3);
  wrun[i].offs = 0;
  if (fhi * 8 <= fpllA)
  {
    uint8_t rdiv = 0;
    while (rdiv < 7 && fpllA / (flo << rdiv) > 2047) rdiv++;
    p.rdiv = rdiv;
    p.base = R_MS0 + 8 * i;
    if (!wsprTones(i, 0)) { p.state = PS_FREQ; return; }
    siWrite(p.base, p.tone[0], 8);
    siWrite1(R_CLK_CTRL + i, ctrl);
  }
  else
  {
    for (uint8_t j = 0; j < NB; j++)
      if (j != i && plan[j].state == PS_RUN && plan[j].pllB) { p.state = PS_PLLB; return; }
    p.pllB = 1;
    p.base = R_PLLB;
    p.rdiv = 6;
    if (!wsprTones(i, 0))
    {
      p.rdiv = 4;
      if (!wsprTones(i, 0)) { p.pllB = 0; p.state = PS_FREQ; return; }
    }
    uint8_t ms[8];
    encodeDiv(ms, p.rdiv, 0, 1, 0, p.rdiv == 4);
    siWrite(R_MS0 + 8 * i, ms, 8);
    siWrite(R_PLLB, p.tone[0], 8);
    siWrite1(R_CLK_CTRL + i, ctrl | 0x40 | 0x20);
    siWrite1(R_PLL_RST, 0x80);
  }
  p.state = PS_RUN;
}

static void wsprTick()
{
  if (!timeIsSet()) return;
  uint32_t now = utcMsOfDay();
  int32_t slot = (int32_t)(now / 120000UL);
  uint32_t within = now % 120000UL;
  bool busy = false;
  for (uint8_t i = 0; i < NB; i++)
  {
    Plan &p = plan[i];
    WRun &w = wrun[i];
    if (!act[i].wspr || act[i].pending || act[i].skip || p.state != PS_RUN || w.hold) continue;
    if (w.state == 2)
    {
      if (slot != w.slot || within < 1000 || within - 1000 >= 110592UL) { wsprStop(i); wsprSent++; continue; }
      uint8_t sym = (uint8_t)((within - 1000) * 3UL / 2048UL);
      if (sym > w.sym && sym < 162) { w.sym = sym; applyTone(i, wsym[sym]); }
      busy = true;
      continue;
    }
    if (w.state == 1)
    {
      if (slot != w.slot) { wsprStop(i); continue; }
      if (within >= 1000)
      {
        w.state = 2;
        w.sym = 0;
        applyTone(i, wsym[0]);
        wsprOutput(i, true);
      }
      busy = true;
      continue;
    }
    if (within < 900 && w.slot != slot && wmsgOk && timeValid())
    {
      uint8_t every = act[i].every ? act[i].every : 1;
      w.slot = slot;
      if (w.force || esp_random() % every == 0)
      {
        w.force = 0;
        int16_t offs = 0;
        uint8_t sp = act[i].spread;
        if (sp) offs = (int16_t)(esp_random() % (2U * sp + 1)) - sp;
        if (offs != w.offs) { w.offs = offs; wsprTones(i, offs); }
        w.state = 1;
        w.sym = 0;
        setKeyPins(i, 1);
        busy = true;
      }
    }
  }
  if (wmsgDirty && !busy) wsprEncode();
}

// ---------------------------------------------------------------------------
//  Set-up
// ---------------------------------------------------------------------------

static void setupCw(uint8_t i)
{
  Plan &p = plan[i];
  BeaconCfg &b = cfg.b[i];
  uint64_t f = act[i].freq;
  int64_t sp = (b.mode == MODE_OOK) ? (int64_t)f : (int64_t)f + b.shift;
  if (f < FOUT_MIN || f > FOUT_MAX || sp < (int64_t)FOUT_MIN || sp > (int64_t)FOUT_MAX)
  {
    p.state = PS_FREQ;
    return;
  }
  uint64_t fm = f, fs = (uint64_t)sp;
  uint64_t fhi = fm > fs ? fm : fs, flo = fm > fs ? fs : fm;
  uint8_t ctrl = 0x0C | (b.drive & 3);
  if (fhi * 8 <= fpllA)
  {
    uint8_t rdiv = 0;
    while (rdiv < 7 && fpllA / (flo << rdiv) > 2047) rdiv++;
    p.rdiv = rdiv;
    if (!planMs(fm, rdiv, p.tone[T_MARK]) || !planMs(fs, rdiv, p.tone[T_SPACE])) { p.state = PS_FREQ; return; }
    p.base = R_MS0 + 8 * i;
    siWrite(p.base, p.tone[T_MARK], 8);
    siWrite1(R_CLK_CTRL + i, ctrl);
  }
  else
  {
    for (uint8_t j = 0; j < NB; j++)
      if (j != i && plan[j].state == PS_RUN && plan[j].pllB) { p.state = PS_PLLB; return; }
    uint8_t n = 6;
    if (!planPll(fm, 6, p.tone[T_MARK]) || !planPll(fs, 6, p.tone[T_SPACE]))
    {
      n = 4;
      if (!planPll(fm, 4, p.tone[T_MARK]) || !planPll(fs, 4, p.tone[T_SPACE])) { p.state = PS_FREQ; return; }
    }
    uint8_t ms[8];
    encodeDiv(ms, n, 0, 1, 0, n == 4);
    siWrite(R_MS0 + 8 * i, ms, 8);
    p.pllB = 1;
    p.rdiv = n;
    p.base = R_PLLB;
    siWrite(R_PLLB, p.tone[T_MARK], 8);
    siWrite1(R_CLK_CTRL + i, ctrl | 0x40 | 0x20);
    siWrite1(R_PLL_RST, 0x80);
  }
  setSpan(p, 2);
  p.state = PS_RUN;
}

// ---------------------------------------------------------------------------
//  Filter outputs (I2C port expander)
// ---------------------------------------------------------------------------

#define MCP_IODIRA 0x00
#define MCP_OLATA  0x14

static bool filtWrite(uint16_t m)
{
  uint16_t v = cfg.filt.activeLow ? (uint16_t)~m : m;
  Wire.beginTransmission(cfg.filt.addr);
  if (cfg.filt.type == FILT_MCP23017)
  {
    Wire.write(MCP_OLATA);
    Wire.write((uint8_t)v);
    Wire.write((uint8_t)(v >> 8));
  }
  else Wire.write((uint8_t)v);
  bool good = Wire.endTransmission() == 0;
  if (good) filtOut = m;
  else { filtFound = false; filtOut = 0x10000; }
  return good;
}

static void filtUpdate()
{
  uint16_t m = filtTest;
  for (uint8_t i = 0; i < NB; i++)
    if (cfg.b[i].enable && act[i].step != -2 && act[i].filter >= 1 && act[i].filter <= NFILT)
      m |= (uint16_t)(1u << (act[i].filter - 1));
  if (cfg.filt.type != FILT_MCP23017) m &= 0xFF;
  filtMask = m;
  if (filtFound && filtOut != m) filtWrite(m);
}

void filtRefresh() { filtUpdate(); }

void filtInit()
{
  filtFound = false;
  filtOut = 0x10000;
  if (cfg.filt.type == FILT_NONE || cfg.filt.addr < 0x20 || cfg.filt.addr > 0x27) { filtUpdate(); return; }
  Wire.beginTransmission(cfg.filt.addr);
  if (Wire.endTransmission() != 0) { filtUpdate(); return; }
  filtFound = true;
  filtUpdate();                       // outputs in their state first...
  if (filtFound && cfg.filt.type == FILT_MCP23017)
  {
    Wire.beginTransmission(cfg.filt.addr);   // ...then make them outputs
    Wire.write(MCP_IODIRA);
    Wire.write(0x00);
    Wire.write(0x00);
    if (Wire.endTransmission() != 0) filtFound = false;
  }
}

uint8_t filtScan(uint8_t *found)
{
  uint8_t n = 0;
  for (uint8_t a = 0x20; a <= 0x27; a++)
  {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) found[n++] = a;
  }
  return n;
}

// ---------------------------------------------------------------------------
//  Sequence
// ---------------------------------------------------------------------------

uint8_t stepMinutes(const StepCfg &s)
{
  if (s.mode == STEP_WSPR) return 2;
  return s.minutes ? s.minutes : 1;
}

uint16_t seqCycle(uint8_t i)
{
  const BeaconCfg &b = cfg.b[i];
  uint16_t c = 0;
  for (uint8_t k = 0; k < b.nsteps && k < NSTEP; k++)
    if (b.step[k].on) c += stepMinutes(b.step[k]);
  return c;
}

static uint8_t seqOnCount(uint8_t i, int8_t *only)
{
  const BeaconCfg &b = cfg.b[i];
  uint8_t n = 0;
  for (uint8_t k = 0; k < b.nsteps && k < NSTEP; k++)
    if (b.step[k].on) { if (!n) *only = (int8_t)k; n++; }
  return n;
}

int8_t seqMisaligned(uint8_t i)
{
  const BeaconCfg &b = cfg.b[i];
  int8_t only;
  if (seqOnCount(i, &only) <= 1) return -1;
  uint16_t c = seqCycle(i), pos = 0;
  for (uint8_t k = 0; k < b.nsteps && k < NSTEP; k++)
  {
    if (!b.step[k].on) continue;
    if (b.step[k].mode == STEP_WSPR && ((pos & 1) || (c & 1))) return (int8_t)k;
    pos += stepMinutes(b.step[k]);
  }
  return -1;
}

// Which step runs now: -1 = no sequence (output settings), -2 = nothing; *endMs = 0: no end.
static int8_t seqPick(uint8_t i, int64_t *endMs, uint8_t *timed)
{
  const BeaconCfg &b = cfg.b[i];
  *endMs = 0;
  *timed = timeIsSet() ? 1 : 0;
  if (!b.enable) return -2;
  if (!b.nsteps) return -1;
  int8_t only = -2;
  uint8_t n = seqOnCount(i, &only);
  if (n <= 1) return only;
  uint16_t c = seqCycle(i);
  int64_t t = *timed ? utcMs() : (int64_t)(uint32_t)(millis() - seqBase[i]);
  int64_t m = t / 60000;
  int64_t start = m - m % c;
  uint16_t pos = (uint16_t)(m % c), s = 0;
  for (uint8_t k = 0; k < b.nsteps && k < NSTEP; k++)
  {
    if (!b.step[k].on) continue;
    uint8_t d = stepMinutes(b.step[k]);
    if (pos < s + d)
    {
      *endMs = (start + s + d) * 60000;
      return (int8_t)k;
    }
    s += d;
  }
  return only;
}

// Put the output on air after the filter has settled.
static void startAct(uint8_t i)
{
  act[i].pending = 0;
  if (plan[i].state != PS_RUN || act[i].wspr) return;
  oeShadow &= ~(1 << i);
  siWrite1(R_OE, oeShadow);
  applied[i] = 1;
  startRun(i);
}

static void switchStep(uint8_t i, int8_t k, int64_t endMs, uint8_t timed)
{
  BeaconCfg &b = cfg.b[i];
  Act &a = act[i];
  Plan &p = plan[i];
  stopRun(i);
  wrun[i].state = 0;
  wrun[i].slot = -1;
  p.state = PS_OFF;
  p.pllB = 0;
  p.count = 0;
  outputOff(i);
  a.step = k;
  a.endMs = endMs;
  a.beginMs = endMs;
  a.timed = timed;
  a.pending = 0;
  a.skip = 0;
  a.wspr = 0;
  a.filter = 0;
  a.every = 1;
  a.spread = 0;
  a.text = b.text;
  a.freq = b.freq;
  if (k >= 0)
  {
    const StepCfg &s = b.step[k];
    a.wspr = s.mode == STEP_WSPR;
    a.freq = s.freq;
    a.filter = s.filter;
    a.every = s.every;
    a.spread = s.spread;
    if (s.text[0]) a.text = s.text;
    if (endMs) a.beginMs = endMs - (int64_t)stepMinutes(s) * 60000;
    // a WSPR step in a sequence must start on an even minute
    if (a.wspr && endMs && ((endMs / 60000 - 2) & 1)) a.skip = 1;
  }
  uint16_t before = filtMask;
  filtUpdate();
  if (k == -2) return;
  if (!deviceFound) { p.state = PS_NODEV; return; }
  if (a.wspr) setupWspr(i); else setupCw(i);
  uint16_t settle = cfg.filt.settle > SETTLE_MAX ? SETTLE_MAX : cfg.filt.settle;
  if (filtFound && filtMask != before && settle)
  {
    a.pending = 1;
    a.startAt = millis() + settle;
  }
  else startAct(i);
}

static int64_t seqNow(uint8_t i, uint8_t timed)
{
  return timed ? utcMs() : (int64_t)(uint32_t)(millis() - seqBase[i]);
}

static void seqTick(uint8_t i)
{
  Act &a = act[i];
  uint8_t timed = timeIsSet() ? 1 : 0;
  if (a.endMs)
  {
    int64_t t = seqNow(i, a.timed);
    a.left = t < a.endMs ? (uint32_t)((a.endMs - t + 999) / 1000) : 0;
    if (run[i].hold || wrun[i].hold) return;        // calibration: stay on this step
    if (a.timed == timed && t >= a.beginMs && t < a.endMs) return;
  }
  else
  {
    a.left = 0;
    return;                                         // one step or none: nothing to switch
  }
  int64_t endMs;
  int8_t k = seqPick(i, &endMs, &timed);
  if (k != a.step || endMs != a.endMs || timed != a.timed) switchStep(i, k, endMs, timed);
}

void setupBeacon(uint8_t i)
{
  seqBase[i] = millis();
  wrun[i].hold = 0;
  run[i].hold = 0;
  int64_t endMs;
  uint8_t timed;
  int8_t k = seqPick(i, &endMs, &timed);
  switchStep(i, k, endMs, timed);
}

void setupAll()
{
  for (uint8_t i = 0; i < NB; i++) { stopRun(i); plan[i].state = PS_OFF; act[i].filter = 0; }
  for (uint8_t i = 0; i < NB; i++) setupBeacon(i);
}

static void calcReference()
{
  int64_t x = (int64_t)cfg.xtal * 100;
  xtalAct = (uint64_t)(x + x * cfg.corr / 1000000000LL);
  pllMult = (uint8_t)(900000000UL / cfg.xtal);
  if (pllMult & 1) pllMult--;
  fpllA = xtalAct * pllMult;
}

bool chipInit()
{
  for (uint8_t i = 0; i < NB; i++) { stopRun(i); plan[i].state = PS_OFF; }
  calcReference();
  Wire.beginTransmission(SI_ADDR);
  deviceFound = (Wire.endTransmission() == 0);
  if (!deviceFound) return false;
  for (uint16_t t = 0; t < 1000 && (siRead(R_STATUS) & 0x80); t++) delay(1);
  oeShadow = 0xFF;
  siWrite1(R_OE, oeShadow);
  for (uint8_t r = 0; r < 8; r++) siWrite1(R_CLK_CTRL + r, 0x80);
  siWrite1(R_OEB_MASK, 0xFF);
  siWrite1(R_PLL_SRC, 0x00);
  siWrite1(R_DIS_LO, 0x00);
  siWrite1(R_DIS_HI, 0x00);
  uint8_t load = cfg.load < 1 || cfg.load > 3 ? 3 : cfg.load;
  siWrite1(R_XTAL_CL, (uint8_t)((load << 6) | 0x12));
  siWrite1(R_SSC, siRead(R_SSC) & 0x7F);
  for (uint8_t r = 0; r < 6; r++) siWrite1(R_PHASE0 + r, 0);
  uint8_t regs[8];
  encodeDiv(regs, pllMult, 0, 1, 0, 0);
  siWrite(R_PLLA, regs, 8);
  siWrite(R_PLLB, regs, 8);
  siWrite1(R_CLK_CTRL + 6, 0xC0);
  siWrite1(R_PLL_RST, 0xA0);
  return true;
}

void stepDefaults(StepCfg &s)
{
  memset(&s, 0, sizeof(s));
  s.on = 1;
  s.mode = STEP_CW;
  s.freq = 1000000000ULL;
  s.minutes = 1;
  s.every = 1;
}

void cfgDefaults()
{
  memset(&cfg, 0, sizeof(cfg));
  cfg.magic = CFG_MAGIC;
  cfg.layout = CFG_LAYOUT;
  cfg.load = 2;
  cfg.xtal = 25000000UL;
  for (uint8_t i = 0; i < NB; i++)
  {
    BeaconCfg &b = cfg.b[i];
    b.freq = 1000000000ULL;
    b.shift = -25000;
    b.mode = MODE_FSK;
    b.drive = 3;
    b.wpm = 12;
    b.carrier = 5;
    b.pause = 3;
    strcpy(b.text, "VVV DE NOCALL");
  }
  strcpy(cfg.call, "NOCALL");
  strcpy(cfg.loc, "JO22");
  cfg.dbm = 10;
  cfg.locGps = 1;
  cfg.filt.type = FILT_NONE;
  cfg.filt.addr = 0x20;
  cfg.filt.activeLow = 1;
  cfg.filt.settle = 50;
}

// ---------------------------------------------------------------------------
//  The keyer task: 1 ms
// ---------------------------------------------------------------------------

static void keyerTask(void *)
{
  TickType_t last = xTaskGetTickCount();
  uint32_t probe = 0, filtProbe = 0;
  uint8_t seqDiv = 0;
  for (;;)
  {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(1));
    Lock lock;
    if (!deviceFound)
    {
      // a Si5351 that comes (back) later: look every 2 s
      if (++probe >= 2000)
      {
        probe = 0;
        Wire.beginTransmission(SI_ADDR);
        if (Wire.endTransmission() == 0) { chipInit(); setupAll(); }
      }
      continue;
    }
    uint32_t now = millis();
    if (++seqDiv >= 10)
    {
      seqDiv = 0;
      for (uint8_t i = 0; i < NB; i++) seqTick(i);
    }
    for (uint8_t i = 0; i < NB; i++)
      if (act[i].pending && (int32_t)(now - act[i].startAt) >= 0) startAct(i);
    if (cfg.filt.type != FILT_NONE && !filtFound && ++filtProbe >= 2000) { filtProbe = 0; filtInit(); }
    wsprTick();
    for (uint8_t i = 0; i < NB; i++)
    {
      Run &r = run[i];
      if (act[i].wspr || !r.active || plan[i].state != PS_RUN) continue;
      if (r.hold) r.key = (r.hold == 1);
      else if (r.ticks > 1) r.ticks--;
      else stepBeacon(i);
      if (r.key != applied[i])
      {
        applied[i] = r.key;
        applyKey(i, r.key);
      }
    }
  }
}

void beaconBegin()
{
  chipMutex = xSemaphoreCreateRecursiveMutex();
  pinMode(PIN_LED, OUTPUT);
  for (uint8_t i = 0; i < NB; i++) { pinMode(keyPin[i], OUTPUT); digitalWrite(keyPin[i], LOW); }
  Wire.begin(PIN_SDA, PIN_SCL, 400000);
  Wire.setTimeOut(20);
  {
    Lock lock;
    wsprEncode();
    chipInit();
    filtInit();
    setupAll();
  }
  // core 1 with the Arduino loop, but higher priority: keying is never held up by the web server
  xTaskCreatePinnedToCore(keyerTask, "keyer", 4096, nullptr, configMAX_PRIORITIES - 2, nullptr, 1);
}
