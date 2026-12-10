// ============================================================================
//  SI5351 Beacon (ESP32) - the text protocol
// ============================================================================
#include "commands.h"
#include "beacon.h"
#include "settings.h"
#include "timesrc.h"
#include "net.h"
#include "digimodes.h"
#include <WiFi.h>

class StrOut : public Print
{
public:
  String s;
  size_t write(uint8_t c) override { s += (char)c; return 1; }
};

static void printU64(Print &o, uint64_t v)
{
  char buf[24];
  snprintf(buf, sizeof(buf), "%llu", (unsigned long long)v);
  o.print(buf);
}

static bool parseU64(const char *s, uint64_t *v)
{
  if (!s || !*s) return false;
  uint64_t x = 0;
  for (; *s; s++)
  {
    if (*s < '0' || *s > '9') return false;
    if (x > 1000000000000000000ULL) return false;
    x = x * 10 + (uint8_t)(*s - '0');
  }
  *v = x;
  return true;
}

static bool parseI32(const char *s, int32_t lo, int32_t hi, int32_t *v)
{
  if (!s || !*s) return false;
  bool neg = false;
  if (*s == '-' || *s == '+') { neg = (*s == '-'); s++; }
  uint64_t x;
  if (!parseU64(s, &x) || x > 2147483647ULL) return false;
  int32_t r = neg ? -(int32_t)x : (int32_t)x;
  if (r < lo || r > hi) return false;
  *v = r;
  return true;
}

#define MAX_TOK 12
static char *tok[MAX_TOK];
static uint8_t ntok;

static void ok(Print &o) { o.println("OK"); }
static void err(Print &o, const char *why) { o.print("ERR "); o.println(why); }

static bool needArgs(Print &o, uint8_t n)
{
  if (ntok < n + 1) { err(o, "ARGS"); return false; }
  return true;
}

static bool argBeacon(Print &o, uint8_t idx, uint8_t *i)
{
  const char *s = tok[idx];
  if (s[0] < '0' || s[0] >= '0' + NB || s[1]) { err(o, "BCN"); return false; }
  *i = (uint8_t)(s[0] - '0');
  return true;
}

static bool argNum(Print &o, uint8_t idx, int32_t lo, int32_t hi, int32_t *v)
{
  if (!parseI32(tok[idx], lo, hi, v)) { err(o, "VALUE"); return false; }
  return true;
}

static void printBeacon(Print &o, uint8_t i)
{
  BeaconCfg &b = cfg.b[i];
  Plan &p = plan[i];
  o.printf("BCN %u %u %u ", i, b.enable, b.mode);
  printU64(o, b.freq);
  o.printf(" %ld %u %u %u %u\n", (long)b.shift, b.drive, b.wpm, b.carrier, b.pause);
  o.printf("TEXT %u %s\n", i, b.text);
  uint8_t nt = actTones(i);           // slot modes: lowest and highest tone; CW / RTTY: mark and space
  o.printf("PLAN %u %u %u ", i, p.state, p.pllB);
  printU64(o, toneAct(p, nt ? 0 : 1));
  o.print(' ');
  printU64(o, toneAct(p, nt ? nt - 1 : 0));
  o.println();
}

static void printStep(Print &o, uint8_t i, uint8_t k)
{
  const StepCfg &st = cfg.b[i].step[k];
  o.printf("STP %u %u %u %s ", i, k, st.on, modeName(st.mode));
  printU64(o, st.freq);
  o.printf(" %u %u %u %u %s\n", st.filter, st.minutes, st.every, st.spread, st.text);
}

static void printSeq(Print &o, uint8_t i)
{
  const BeaconCfg &b = cfg.b[i];
  o.printf("SEQ %u %u %u %d\n", i, b.nsteps, seqCycle(i), seqMisaligned(i));
  for (uint8_t k = 0; k < b.nsteps; k++) printStep(o, i, k);
}

static void printAct(Print &o, uint8_t i)
{
  const Act &a = act[i];
  o.printf("ACT %u %d %u ", i, a.step, a.mode);
  printU64(o, a.freq);
  o.printf(" %u %u %u %lu %u\n", a.filter, a.pending, a.skip, (unsigned long)a.left, a.timed);
}

static void printFilt(Print &o)
{
  o.printf("FILT %u %u %u %u %u %u\n", cfg.filt.type, cfg.filt.addr, cfg.filt.activeLow, cfg.filt.settle,
           filtFound ? 1 : 0, filtMask);
}

static void printWmsg(Print &o)
{
  o.printf("WMSG %s %s %u %u %u %s\n", cfg.call, cfg.loc, cfg.dbm, cfg.locGps, wmsgOk ? 1 : 0, wmsgOk ? wlocUsed : "-");
}

static void printGps(Print &o)
{
  char t[8] = "-";
  if (timeIsSet())
  {
    uint32_t s = utcMsOfDay() / 1000;
    snprintf(t, sizeof(t), "%02lu%02lu%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
  }
  o.printf("GPS %u %u %u %s 0 %ld %ld %s %u %u %lu 0\n", gps.data, gps.fix, gps.sats, t, (long)gps.lat, (long)gps.lon,
           gps.loc[0] ? gps.loc : "-", gps.pps, timeValid() ? 1 : 0, (unsigned long)gps.bad);
}

static void printConfig(Print &o)
{
  o.printf("REF %lu %u %ld %u ", (unsigned long)cfg.xtal, cfg.load, (long)cfg.corr, pllMult);
  printU64(o, fpllA);
  o.println();
  printWmsg(o);
  printFilt(o);
  for (uint8_t i = 0; i < NB; i++) printBeacon(o, i);
  for (uint8_t i = 0; i < NB; i++) printSeq(o, i);
}

static void printStatus(Print &o)
{
  uint8_t s = siStatus();
  o.printf("STATUS %u %u %u %u %u %u\n", deviceFound ? 1 : 0, (s >> 7) & 1, (s >> 5) & 1, (s >> 6) & 1, (s >> 3) & 1, keyErrors);
  for (uint8_t i = 0; i < NB; i++)
  {
    Run &r = run[i];
    o.printf("RUN %u %u %u %u %u %u\n", i, plan[i].state, r.hold, r.key, r.stage, r.pos);
  }
  printGps(o);
  uint32_t next = timeIsSet() ? (120000UL - utcMsOfDay() % 120000UL) / 1000UL : 0;
  for (uint8_t i = 0; i < NB; i++)
  {
    printAct(o, i);
    if (act[i].dig)
    {
      WRun &w = wrun[i];
      o.printf("WRUN %u %u %u %u %u %d %lu %lu %u %s\n", i, plan[i].state, w.state, w.hold, w.sym, w.offs,
               (unsigned long)next, (unsigned long)wsprSent, w.ok, act[i].wspr || !digText[i][0] ? "-" : digText[i]);
    }
  }
}

// TEXT i <text>: everything after "TEXT i " is the text, spaces included.
static void cmdText(Print &o, char *s)
{
  while (*s == ' ' || *s == '\t' || *s == ',') s++;
  if (*s < '0' || *s >= '0' + NB || (s[1] && s[1] != ' ' && s[1] != '\t' && s[1] != ','))
  {
    err(o, "BCN");
    return;
  }
  uint8_t i = (uint8_t)(*s - '0');
  s++;
  if (*s) s++;
  uint16_t n = 0;
  for (const char *p = s; *p; p++, n++)
  {
    if (n >= TEXT_MAX) { err(o, "LONG"); return; }
    if (!textCharOk(*p)) { err(o, "CHAR"); return; }
  }
  stopRun(i);
  memcpy(cfg.b[i].text, s, n);
  cfg.b[i].text[n] = 0;
  if (plan[i].state == PS_RUN && !act[i].dig && !act[i].pending) startRun(i);
  ok(o);
}

// ---- SEQ n ... : the sequence of output n ----------------------------------------

static char *word(char **s)
{
  char *p = *s;
  while (*p == ' ' || *p == '\t' || *p == ',') p++;
  if (!*p) { *s = p; return nullptr; }
  char *w = p;
  while (*p && *p != ' ' && *p != '\t' && *p != ',') p++;
  if (*p) *p++ = 0;
  *s = p;
  return w;
}

// on mode freq filter minutes every spread [text]
static bool parseStep(Print &o, char *s, StepCfg &st)
{
  const char *w[7];
  for (uint8_t k = 0; k < 7; k++)
    if (!(w[k] = word(&s))) { err(o, "ARGS"); return false; }
  int32_t on, filt, mins, every, spread;
  uint64_t f;
  if (!parseI32(w[0], 0, 1, &on)) { err(o, "VALUE"); return false; }
  int8_t md = modeOf(w[1]);
  if (md < 0) { err(o, "MODE"); return false; }
  uint8_t mode = (uint8_t)md;
  if (!parseU64(w[2], &f) || f < FOUT_MIN || f > FOUT_MAX) { err(o, "FREQ"); return false; }
  if (!parseI32(w[3], 0, NFILT, &filt) || !parseI32(w[4], 1, 60, &mins) || !parseI32(w[5], 1, 99, &every) ||
      !parseI32(w[6], 0, 100, &spread)) { err(o, "VALUE"); return false; }
  while (*s == ' ' || *s == '\t') s++;
  size_t n = strlen(s);
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
  if (n > STEP_TEXT) { err(o, "LONG"); return false; }
  if (!stepTextOk(mode, s)) { err(o, mode >= STEP_FT8 ? "MSG" : "CHAR"); return false; }
  memset(&st, 0, sizeof(st));
  st.on = (uint8_t)on;
  st.mode = mode;
  st.freq = f;
  st.filter = (uint8_t)filt;
  st.minutes = (uint8_t)mins;
  st.every = (uint8_t)every;
  st.spread = (uint8_t)spread;
  memcpy(st.text, s, n);
  return true;
}

static void cmdSeq(Print &o, char *s)
{
  char *w = word(&s);
  if (!w || w[0] < '0' || w[0] >= '0' + NB || w[1]) { err(o, "BCN"); return; }
  uint8_t i = (uint8_t)(w[0] - '0');
  BeaconCfg &b = cfg.b[i];
  char *op = word(&s);
  int32_t k, j;
  if (!op || !strcmp(op, "?")) { printSeq(o, i); ok(o); return; }
  if (!strcmp(op, "CLEAR")) b.nsteps = 0;
  else if (!strcmp(op, "ADD"))
  {
    if (b.nsteps >= NSTEP) { err(o, "FULL"); return; }
    StepCfg st;
    if (!parseStep(o, s, st)) return;
    b.step[b.nsteps++] = st;
  }
  else if (!strcmp(op, "SET"))
  {
    char *x = word(&s);
    if (!x || !parseI32(x, 0, b.nsteps - 1, &k)) { err(o, "STEP"); return; }
    StepCfg st;
    if (!parseStep(o, s, st)) return;
    b.step[k] = st;
  }
  else if (!strcmp(op, "DEL"))
  {
    char *x = word(&s);
    if (!x || !parseI32(x, 0, b.nsteps - 1, &k)) { err(o, "STEP"); return; }
    for (uint8_t m = (uint8_t)k; m + 1 < b.nsteps; m++) b.step[m] = b.step[m + 1];
    b.nsteps--;
    memset(&b.step[b.nsteps], 0, sizeof(StepCfg));
  }
  else if (!strcmp(op, "MOVE"))
  {
    char *x = word(&s), *y = word(&s);
    if (!x || !y || !parseI32(x, 0, b.nsteps - 1, &k) || !parseI32(y, 0, b.nsteps - 1, &j)) { err(o, "STEP"); return; }
    StepCfg st = b.step[k];
    if (k < j) for (int32_t m = k; m < j; m++) b.step[m] = b.step[m + 1];
    else for (int32_t m = k; m > j; m--) b.step[m] = b.step[m - 1];
    b.step[j] = st;
  }
  else { err(o, "UNKNOWN"); return; }
  if (b.nsteps < NSTEP) memset(&b.step[b.nsteps], 0, sizeof(StepCfg) * (NSTEP - b.nsteps));
  setupBeacon(i);
  printSeq(o, i);
  ok(o);
}

// FNAME k name: the name of filter output k (1..NFILT), spaces allowed
static void cmdFname(Print &o, char *s)
{
  char *w = word(&s);
  int32_t k;
  if (!w || !parseI32(w, 1, NFILT, &k)) { err(o, "VALUE"); return; }
  while (*s == ' ' || *s == '\t') s++;
  size_t n = strlen(s);
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
  if (n > FILT_NAME) { err(o, "LONG"); return; }
  for (size_t m = 0; m < n; m++) if (s[m] < 32 || s[m] > 126 || s[m] == '"' || s[m] == '\\') { err(o, "CHAR"); return; }
  memcpy(cfg.filt.name[k - 1], s, n);
  cfg.filt.name[k - 1][n] = 0;
  ok(o);
}

static void handle(Print &o, char *s)
{
  while (*s == ' ' || *s == '\t') s++;
  if (!*s) return;
  if (!strncasecmp(s, "FNAME", 5) && (s[5] == ' ' || s[5] == '\t'))
  {
    cmdFname(o, s + 5);                            // names keep their case
    return;
  }
  for (char *p = s; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;
  if (!strncmp(s, "SEQ", 3) && (s[3] == ' ' || s[3] == '\t'))
  {
    cmdSeq(o, s + 3);
    return;
  }
  if (!strncmp(s, "TEXT", 4) && (s[4] == ' ' || s[4] == '\t' || s[4] == ','))
  {
    cmdText(o, s + 4);
    return;
  }
  ntok = 0;
  char *save = nullptr;
  char *p = strtok_r(s, " \t,", &save);
  while (p && ntok < MAX_TOK) { tok[ntok++] = p; p = strtok_r(nullptr, " \t,", &save); }
  if (!ntok) return;
  const char *cmd = tok[0];
  uint8_t i;
  int32_t v;

  if (!strcmp(cmd, "ID?") || !strcmp(cmd, "ID"))
  {
    o.printf("ID " FW_NAME " " FW_VERSION " %u %u %u " FW_VARIANT "\n", deviceFound ? 1 : 0, NB, TEXT_MAX);
    ok(o);
  }
  else if (!strcmp(cmd, "PING")) ok(o);
  else if (!strcmp(cmd, "HELP") || !strcmp(cmd, "?"))
  {
    o.println("# ID? PING CFG? STATUS? SAVE LOAD DEFAULTS RD reg");
    o.println("# REF xtalHz load(1=6pF,2=8pF,3=10pF) corrPpb");
    o.println("# BCN n on mode(0=FSK,1=OOK) freq shift drive(0..3) wpm carrierS pauseS (0.01 Hz)");
    o.println("# TEXT n text   (<AR> = prosign)");
    o.println("# KEY n 0=run,1=hold mark,2=hold space (CW/RTTY) / 0=run,1..N=hold tone,N+1=next slot (WSPR/FT4/PI4 N=4, FT8 N=8)");
    o.println("# SEQ n [?|CLEAR|DEL k|MOVE k j|ADD step|SET k step]  step = on CW|WSPR|RTTY|FT8|FT4|PI4 freq filter minutes every spreadHz [text]");
    o.println("# SYM? FT8|FT4|PI4 message (the tones it gives)");
    o.println("# STEP? (what runs now)   WMSG call locator dBm gps(0/1)   MODE CW|WSPR   WSPR n on freqHz every spreadHz");
    o.println("# FILT type(0=none,1=PCF8574,2=MCP23017) addr activeLow settleMs   FILT?   FSCAN?   FNAME k name   FTEST mask");
    o.println("# WSYM? GPS? NMEA? (counters, PPS, last NMEA lines) TIME? NET?   TIME hhmmss[.sss] (UTC by hand)");
    ok(o);
  }
  else if (!strcmp(cmd, "CFG?") || !strcmp(cmd, "CFG")) { printConfig(o); ok(o); }
  else if (!strcmp(cmd, "STATUS?") || !strcmp(cmd, "STATUS")) { printStatus(o); ok(o); }
  else if (!strcmp(cmd, "REF"))
  {
    int32_t x, l, c;
    if (!needArgs(o, 3) || !argNum(o, 1, 10000000L, 40000000L, &x) || !argNum(o, 2, 1, 3, &l) ||
        !argNum(o, 3, -1000000L, 1000000L, &c)) return;
    cfg.xtal = (uint32_t)x;
    cfg.load = (uint8_t)l;
    cfg.corr = c;
    chipInit();
    setupAll();
    if (!deviceFound) err(o, "NODEV"); else ok(o);
  }
  else if (!strcmp(cmd, "BCN"))
  {
    uint64_t f;
    int32_t en, mode, shift, drv, wpm, car, pau;
    if (!needArgs(o, 9) || !argBeacon(o, 1, &i) || !argNum(o, 2, 0, 1, &en) || !argNum(o, 3, 0, 1, &mode)) return;
    if (!parseU64(tok[4], &f) || f > FOUT_MAX) { err(o, "VALUE"); return; }
    if (!argNum(o, 5, -10000000L, 10000000L, &shift) || !argNum(o, 6, 0, 3, &drv) || !argNum(o, 7, 5, 60, &wpm) ||
        !argNum(o, 8, 0, 255, &car) || !argNum(o, 9, 0, 255, &pau)) return;
    BeaconCfg &b = cfg.b[i];
    b.enable = (uint8_t)en;
    b.mode = (uint8_t)mode;
    b.freq = f;
    b.shift = shift;
    b.drive = (uint8_t)drv;
    b.wpm = (uint8_t)wpm;
    b.carrier = (uint8_t)car;
    b.pause = (uint8_t)pau;
    setupBeacon(i);
    printBeacon(o, i);
    ok(o);
  }
  else if (!strcmp(cmd, "KEY"))
  {
    if (!needArgs(o, 1) || !argBeacon(o, 1, &i)) return;
    uint8_t nt = actTones(i);
    if (!needArgs(o, 2) || !argNum(o, 2, 0, nt ? nt + 1 : 2, &v)) return;
    if (plan[i].state != PS_RUN) { err(o, "OFF"); return; }
    if (nt)
    {
      if (v == nt + 1) { wsprHold(i, 0xFF); wrun[i].force = 1; }
      else wsprHold(i, v ? (uint8_t)(v - 1) : 0xFF);
    }
    else if (v == 0) { run[i].hold = 0; startRun(i); }
    else run[i].hold = (uint8_t)v;
    ok(o);
  }
  else if (!strcmp(cmd, "MODE"))
  {
    // compatibility with firmware 1.1 of the Nano: CW = no sequences, WSPR = one WSPR step per output
    if (!needArgs(o, 1)) return;
    bool w;
    if (!strcmp(tok[1], "CW") || !strcmp(tok[1], "0")) w = false;
    else if (!strcmp(tok[1], "WSPR") || !strcmp(tok[1], "1")) w = true;
    else { err(o, "VALUE"); return; }
    for (uint8_t k = 0; k < NB; k++)
    {
      BeaconCfg &b = cfg.b[k];
      memset(b.step, 0, sizeof(b.step));
      b.nsteps = 0;
      if (w)
      {
        stepDefaults(b.step[0]);
        b.step[0].mode = STEP_WSPR;
        b.step[0].freq = 1409710000ULL;
        b.step[0].every = 5;
        b.nsteps = 1;
      }
    }
    setupAll();
    ok(o);
  }
  else if (!strcmp(cmd, "WSPR"))
  {
    uint64_t f;
    int32_t en, every, spread;
    if (!needArgs(o, 5) || !argBeacon(o, 1, &i) || !argNum(o, 2, 0, 1, &en)) return;
    if (!parseU64(tok[3], &f) || f < 8000 || f > 200000000ULL) { err(o, "VALUE"); return; }
    if (!argNum(o, 4, 1, 99, &every) || !argNum(o, 5, 0, 100, &spread)) return;
    // compatibility: the output gets one WSPR step (the filter of an existing first step stays)
    BeaconCfg &b = cfg.b[i];
    uint8_t filt = b.nsteps ? b.step[0].filter : 0;
    memset(b.step, 0, sizeof(b.step));
    stepDefaults(b.step[0]);
    b.step[0].mode = STEP_WSPR;
    b.step[0].freq = f * 100;
    b.step[0].every = (uint8_t)every;
    b.step[0].spread = (uint8_t)spread;
    b.step[0].filter = filt;
    b.nsteps = 1;
    b.enable = (uint8_t)en;
    setupBeacon(i);
    printSeq(o, i);
    printBeacon(o, i);
    ok(o);
  }
  else if (!strcmp(cmd, "STEP?") || !strcmp(cmd, "STEP"))
  {
    for (uint8_t k = 0; k < NB; k++) printAct(o, k);
    ok(o);
  }
  else if (!strcmp(cmd, "FILT?")) { printFilt(o); ok(o); }
  else if (!strcmp(cmd, "FILT"))
  {
    int32_t t, a, l, st;
    if (!needArgs(o, 4) || !argNum(o, 1, 0, 2, &t) || !argNum(o, 2, 0x20, 0x27, &a) || !argNum(o, 3, 0, 1, &l) ||
        !argNum(o, 4, 0, SETTLE_MAX, &st)) return;
    cfg.filt.type = (uint8_t)t;
    cfg.filt.addr = (uint8_t)a;
    cfg.filt.activeLow = (uint8_t)l;
    cfg.filt.settle = (uint16_t)st;
    filtInit();
    printFilt(o);
    if (t && !filtFound) err(o, "NODEV"); else ok(o);
  }
  else if (!strcmp(cmd, "FSCAN?") || !strcmp(cmd, "FSCAN"))
  {
    uint8_t found[8];
    uint8_t n = filtScan(found);
    o.print("FSCAN");
    for (uint8_t k = 0; k < n; k++) o.printf(" %u", found[k]);
    o.println();
    ok(o);
  }
  else if (!strcmp(cmd, "FTEST"))
  {
    if (!needArgs(o, 1) || !argNum(o, 1, 0, 65535, &v)) return;
    filtTest = (uint16_t)v;
    filtRefresh();
    printFilt(o);
    ok(o);
  }
  else if (!strcmp(cmd, "WMSG"))
  {
    char c6[6];
    int32_t d, g;
    if (!needArgs(o, 4)) return;
    if (strlen(tok[1]) > CALL_MAX || !callNorm(tok[1], c6)) { err(o, "CALL"); return; }
    size_t ll = strlen(tok[2]);
    if ((ll != 4 && ll != 6) || !locOk(tok[2])) { err(o, "LOC"); return; }
    if (!argNum(o, 3, 0, 60, &d)) return;
    if (!dbmOk(d)) { err(o, "DBM"); return; }
    if (!argNum(o, 4, 0, 1, &g)) return;
    for (uint8_t k = 0; k < NB; k++) if (wrun[k].state && act[k].wspr) wsprHold(k, 0xFF);
    strcpy(cfg.call, tok[1]);
    strcpy(cfg.loc, tok[2]);
    cfg.dbm = (uint8_t)d;
    cfg.locGps = (uint8_t)g;
    wsprEncode();
    printWmsg(o);
    ok(o);
  }
  else if (!strcmp(cmd, "WSYM?") || !strcmp(cmd, "WSYM"))
  {
    o.print("WSYM ");
    if (!wmsgOk) o.print('-');
    else for (uint8_t k = 0; k < 162; k++) o.print((char)('0' + wsym[k]));
    o.println();
    ok(o);
  }
  else if (!strcmp(cmd, "SYM?"))
  {
    // SYM? FT8|FT4|PI4 message: the tones of a message (for checking the encoders)
    if (!needArgs(o, 2)) return;
    int8_t m = modeOf(tok[1]);
    char msg[STEP_TEXT + 1] = "";
    for (uint8_t k = 2; k < ntok; k++)
    {
      if (strlen(msg) + strlen(tok[k]) + 1 > STEP_TEXT) { err(o, "LONG"); return; }
      if (k > 2) strcat(msg, " ");
      strcat(msg, tok[k]);
    }
    uint8_t t[PI4_SYMS], n = 0;
    if (m == STEP_FT8 || m == STEP_FT4) n = ftxEncode(msg, m == STEP_FT4, t);
    else if (m == STEP_PI4) n = pi4Encode(msg, t) ? PI4_SYMS : 0;
    else { err(o, "MODE"); return; }
    if (!n) { err(o, "MSG"); return; }
    o.print("SYM ");
    for (uint8_t k = 0; k < n; k++) o.print((char)('0' + t[k]));
    o.println();
    ok(o);
  }
  else if (!strcmp(cmd, "GPS?") || !strcmp(cmd, "GPS")) { printGps(o); ok(o); }
  else if (!strcmp(cmd, "NMEA?") || !strcmp(cmd, "NMEA"))
  {
    // NMEA on bytes good bad ppsCount ppsAgeMs(-1 = none) ppsPeriodUs, then the last lines: NM status text
    o.printf("NMEA %u %lu %lu %lu %lu %ld %lu\n", gpsRunning() ? 1 : 0, (unsigned long)gps.bytes, (unsigned long)gps.good,
             (unsigned long)gps.bad, (unsigned long)gps.ppsCount, gps.ppsAgeMs == 0xFFFFFFFFUL ? -1L : (long)gps.ppsAgeMs,
             (unsigned long)gps.ppsPeriodUs);
    char buf[NMEA_LINE];
    uint32_t seq = nmeaLogSeq();
    for (uint32_t n = seq > 10 ? seq - 9 : 1; n <= seq; n++)
    {
      uint8_t st = nmeaLogGet(n, buf);
      if (st) o.printf("NM %s %s\n", st == 1 ? "OK" : st == 2 ? "BAD" : "-", buf);
    }
    ok(o);
  }
  else if (!strcmp(cmd, "TIME?"))
  {
    char t[24] = "-";
    if (timeIsSet())
    {
      time_t now = time(nullptr);
      struct tm tm;
      gmtime_r(&now, &tm);
      strftime(t, sizeof(t), "%Y-%m-%dT%H:%M:%SZ", &tm);
    }
    o.printf("TIME %s %s %u %lu %u %u\n", t, timeSourceName(), timeValid() ? 1 : 0, (unsigned long)timeAgeS(),
             rtcPresent() ? 1 : 0, rtcValid() ? 1 : 0);
    ok(o);
  }
  else if (!strcmp(cmd, "TIME"))
  {
    if (!needArgs(o, 1)) return;
    const char *t = tok[1];
    uint8_t n = 0;
    while (t[n] >= '0' && t[n] <= '9') n++;
    if (n != 6) { err(o, "VALUE"); return; }
    uint8_t h = (t[0] - '0') * 10 + (t[1] - '0');
    uint8_t m = (t[2] - '0') * 10 + (t[3] - '0');
    uint8_t sc = (t[4] - '0') * 10 + (t[5] - '0');
    if (h > 23 || m > 59 || sc > 59) { err(o, "VALUE"); return; }
    uint16_t ms = 0;
    if (t[6] == '.')
      for (uint8_t k = 7, d = 100; k < 10 && t[k] >= '0' && t[k] <= '9'; k++, d /= 10) ms += (t[k] - '0') * d;
    if (timeSource() == TS_GPS && gps.fix) { err(o, "GPS"); return; }
    setManualTimeOfDay(h * 3600UL + m * 60UL + sc, ms);
    ok(o);
  }
  else if (!strcmp(cmd, "NET?"))
  {
    o.printf("NET %u %s %s %u %s %s\n", netStaConnected() ? 1 : 0, net.ssid[0] ? net.ssid : "-",
             netStaConnected() ? WiFi.localIP().toString().c_str() : "-", netApActive() ? 1 : 0,
             netApSsid().c_str(), net.host);
    ok(o);
  }
  else if (!strcmp(cmd, "RD"))
  {
    if (!needArgs(o, 1) || !argNum(o, 1, 0, 255, &v)) return;
    bool good;
    uint8_t val = siRead((uint8_t)v, &good);
    o.printf("REG %ld %u\n", (long)v, val);
    if (!good) err(o, "I2C"); else ok(o);
  }
  else if (!strcmp(cmd, "MEM?"))
  {
    o.printf("MEM %lu %lu\n", (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap());
    ok(o);
  }
  else if (!strcmp(cmd, "SAVE")) { cfgSave(); ok(o); }
  else if (!strcmp(cmd, "LOAD"))
  {
    bool stored = cfgLoad();
    wsprEncode();
    chipInit();
    filtInit();
    setupAll();
    if (!stored) err(o, "NOCFG"); else if (!deviceFound) err(o, "NODEV"); else ok(o);
  }
  else if (!strcmp(cmd, "DEFAULTS"))
  {
    cfgDefaults();
    filtTest = 0;
    wsprEncode();
    chipInit();
    filtInit();
    setupAll();
    ok(o);
  }
  else err(o, "UNKNOWN");
}

String runCommand(const String &line)
{
  StrOut o;
  char buf[TEXT_MAX + 64];
  if (line.length() >= sizeof(buf)) { err(o, "LONG"); return o.s; }
  strcpy(buf, line.c_str());
  Lock lock;
  handle(o, buf);
  return o.s;
}
