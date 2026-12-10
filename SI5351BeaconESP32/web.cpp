// ============================================================================
//  SI5351 Beacon (ESP32) - web server
//
//  GET  /               the page (web\index.html, gzip, in the firmware)
//  GET  /api/state      all settings (JSON)
//  GET  /api/live       what happens now: keying, WSPR, time, GPS, WiFi (JSON, polled)
//  POST /api/cmd        c=<command line(s)> -> the text protocol's answer
//  POST /api/net        WiFi / web settings (form fields), then WiFi restarts
//  POST /api/time       time source settings
//  POST /api/settime    ms=<UTC epoch ms> from the browser
//  POST /api/update     firmware upload (OTA), then restart
//  POST /api/reboot
//  Beacon settings are changed with the same commands as over USB (/api/cmd),
//  so there is one place that checks them.
// ============================================================================
#include "web.h"
#include "web_ui.h"
#include "beacon.h"
#include "settings.h"
#include "timesrc.h"
#include "net.h"
#include "commands.h"
#include <WebServer.h>
#include <Update.h>
#include <WiFi.h>

#define STR_(x) #x
#define STR(x) STR_(x)
#define NSTEP_S STR(NSTEP)
#define NFILT_S STR(NFILT)
#define STEP_TEXT_S STR(STEP_TEXT)

static WebServer server(80);
static uint32_t restartAt = 0, netRestartAt = 0;
static bool uploadOk = false, uploadAuth = false;

static bool auth()
{
  if (!net.webPass[0] || server.authenticate("admin", net.webPass)) return true;
  server.requestAuthentication(BASIC_AUTH, "SI5351 Beacon");
  return false;
}

static void jstr(String &s, const char *v)
{
  s += '"';
  for (; *v; v++)
  {
    char c = *v;
    if (c == '"' || c == '\\') { s += '\\'; s += c; }
    else if ((uint8_t)c < 32) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); s += b; }
    else s += c;
  }
  s += '"';
}

static void ju64(String &s, uint64_t v)
{
  char b[24];
  snprintf(b, sizeof(b), "\"%llu\"", (unsigned long long)v);   // as a string: JavaScript numbers are doubles
  s += b;
}

static void sendJson(const String &s)
{
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", s);
}

static void handleState()
{
  if (!auth()) return;
  String s;
  s.reserve(9000);
  {
    Lock lock;
    s += "{\"fw\":\"" FW_VERSION "\",\"variant\":\"" FW_VARIANT "\",\"textMax\":";
    s += TEXT_MAX;
    s += ",\"ref\":{\"xtal\":";
    s += cfg.xtal;
    s += ",\"load\":";
    s += cfg.load;
    s += ",\"corr\":";
    s += cfg.corr;
    s += ",\"pllMult\":";
    s += pllMult;
    s += ",\"pllA\":";
    ju64(s, fpllA);
    s += "},\"nstep\":" NSTEP_S ",\"nfilt\":" NFILT_S ",\"stepText\":" STEP_TEXT_S;
    s += ",\"unsaved\":";
    s += cfgUnsaved() ? 1 : 0;
    s += ",\"b\":[";
    for (uint8_t i = 0; i < NB; i++)
    {
      BeaconCfg &b = cfg.b[i];
      Plan &p = plan[i];
      uint8_t nt = actTones(i);
      if (i) s += ',';
      s += "{\"en\":"; s += b.enable;
      s += ",\"mode\":"; s += b.mode;
      s += ",\"freq\":"; ju64(s, b.freq);
      s += ",\"shift\":"; s += b.shift;
      s += ",\"drive\":"; s += b.drive;
      s += ",\"wpm\":"; s += b.wpm;
      s += ",\"carrier\":"; s += b.carrier;
      s += ",\"pause\":"; s += b.pause;
      s += ",\"text\":"; jstr(s, b.text);
      s += ",\"plan\":{\"st\":"; s += p.state;
      s += ",\"pllB\":"; s += p.pllB;
      s += ",\"a\":"; ju64(s, toneAct(p, nt ? 0 : 1));
      s += ",\"b\":"; ju64(s, toneAct(p, nt ? nt - 1 : 0));
      s += ",\"nt\":"; s += nt;
      s += "},\"cycle\":"; s += seqCycle(i);
      s += ",\"mis\":"; s += seqMisaligned(i);
      s += ",\"steps\":[";
      for (uint8_t k = 0; k < b.nsteps; k++)
      {
        const StepCfg &st = b.step[k];
        if (k) s += ',';
        s += "{\"on\":"; s += st.on;
        s += ",\"mode\":"; s += st.mode;
        s += ",\"freq\":"; ju64(s, st.freq);
        s += ",\"filter\":"; s += st.filter;
        s += ",\"min\":"; s += st.minutes;
        s += ",\"every\":"; s += st.every;
        s += ",\"spread\":"; s += st.spread;
        s += ",\"text\":"; jstr(s, st.text);
        s += '}';
      }
      s += "]}";
    }
    s += "],\"wmsg\":{\"call\":"; jstr(s, cfg.call);
    s += ",\"loc\":"; jstr(s, cfg.loc);
    s += ",\"dbm\":"; s += cfg.dbm;
    s += ",\"gps\":"; s += cfg.locGps;
    s += ",\"ok\":"; s += wmsgOk ? 1 : 0;
    s += ",\"used\":"; jstr(s, wmsgOk ? wlocUsed : "");
    s += "},\"filt\":{\"type\":"; s += cfg.filt.type;
    s += ",\"addr\":"; s += cfg.filt.addr;
    s += ",\"activeLow\":"; s += cfg.filt.activeLow;
    s += ",\"settle\":"; s += cfg.filt.settle;
    s += ",\"names\":[";
    for (uint8_t k = 0; k < NFILT; k++) { if (k) s += ','; jstr(s, cfg.filt.name[k]); }
    s += "]}";
  }
  s += ",\"net\":{\"ssid\":"; jstr(s, net.ssid);
  s += ",\"host\":"; jstr(s, net.host);
  s += ",\"apAlways\":"; s += net.apAlways;
  s += ",\"passSet\":"; s += net.pass[0] ? 1 : 0;
  s += ",\"apPassSet\":"; s += net.apPass[0] ? 1 : 0;
  s += ",\"webPassSet\":"; s += net.webPass[0] ? 1 : 0;
  s += ",\"apSsid\":"; jstr(s, netApSsid().c_str());
  s += "},\"tcfg\":{\"ntp\":"; s += tcfg.ntp;
  s += ",\"server\":"; jstr(s, tcfg.ntpServer);
  s += ",\"gps\":"; s += tcfg.gps;
  s += ",\"baud\":"; s += tcfg.gpsBaud;
  s += ",\"rtc\":"; s += tcfg.rtc;
  s += "}}";
  sendJson(s);
}

static void handleLive()
{
  if (!auth()) return;
  String s;
  s.reserve(2000);
  {
    Lock lock;
    uint8_t st = siStatus();
    s += "{\"chip\":{\"found\":"; s += deviceFound ? 1 : 0;
    s += ",\"sysinit\":"; s += (st >> 7) & 1;
    s += ",\"lolA\":"; s += (st >> 5) & 1;
    s += ",\"lolB\":"; s += (st >> 6) & 1;
    s += ",\"los\":"; s += (st >> 3) & 1;
    s += ",\"keyErr\":"; s += keyErrors;
    s += "},\"unsaved\":"; s += cfgUnsaved() ? 1 : 0;
    s += ",\"filt\":{\"found\":"; s += filtFound ? 1 : 0;
    s += ",\"mask\":"; s += filtMask;
    s += ",\"test\":"; s += filtTest;
    s += '}';
    s += ",\"b\":[";
    for (uint8_t i = 0; i < NB; i++)
    {
      Run &r = run[i];
      WRun &w = wrun[i];
      if (i) s += ',';
      s += "{\"st\":"; s += plan[i].state;
      const Act &a = act[i];
      s += ",\"hold\":"; s += a.dig ? w.hold : r.hold;
      s += ",\"step\":"; s += a.step;
      s += ",\"wspr\":"; s += a.wspr;
      s += ",\"mode\":"; s += a.mode;
      s += ",\"dig\":"; s += a.dig;
      s += ",\"nt\":"; s += actTones(i);
      s += ",\"nsym\":"; s += w.nsym;
      s += ",\"mok\":"; s += w.ok;
      s += ",\"msg\":"; jstr(s, a.dig && !a.wspr ? digText[i] : "");
      s += ",\"on\":"; s += w.on;
      s += ",\"freq\":"; ju64(s, a.freq);
      s += ",\"filter\":"; s += a.filter;
      s += ",\"pending\":"; s += a.pending;
      s += ",\"skip\":"; s += a.skip;
      s += ",\"left\":"; s += a.left;
      s += ",\"timed\":"; s += a.timed;
      s += ",\"key\":"; s += r.key;
      s += ",\"stage\":"; s += r.stage;
      s += ",\"pos\":"; s += r.pos;
      s += ",\"ws\":"; s += w.state;
      s += ",\"sym\":"; s += w.sym;
      s += ",\"tone\":"; s += w.hold ? w.hold - 1 : (w.on && w.tone != 0xFF ? w.tone : -1);
      s += ",\"offs\":"; s += w.offs;
      s += '}';
    }
    s += "],\"wmsg\":{\"ok\":"; s += wmsgOk ? 1 : 0;
    s += ",\"used\":"; jstr(s, wmsgOk ? wlocUsed : "");
    s += "},\"sent\":"; s += wsprSent;
  }
  uint32_t ms = utcMsOfDay();
  s += ",\"time\":{\"set\":"; s += timeIsSet() ? 1 : 0;
  s += ",\"valid\":"; s += timeValid() ? 1 : 0;
  s += ",\"src\":"; jstr(s, timeSourceName());
  s += ",\"age\":"; s += timeAgeS();
  s += ",\"msDay\":"; s += timeIsSet() ? ms : 0;
  s += ",\"epoch\":"; s += (uint32_t)time(nullptr);
  s += ",\"next\":"; s += timeIsSet() ? (120000UL - ms % 120000UL) / 1000UL : 0;
  s += ",\"rtc\":"; s += rtcPresent() ? 1 : 0;
  s += ",\"rtcOk\":"; s += rtcValid() ? 1 : 0;
  s += "},\"gps\":{\"data\":"; s += gps.data ? 1 : 0;
  s += ",\"fix\":"; s += gps.fix ? 1 : 0;
  s += ",\"sats\":"; s += gps.sats;
  s += ",\"lat\":"; s += gps.lat;
  s += ",\"lon\":"; s += gps.lon;
  s += ",\"loc\":"; jstr(s, gps.loc);
  s += ",\"pps\":"; s += gps.pps ? 1 : 0;
  s += ",\"bad\":"; s += gps.bad;
  s += "},\"net\":"; s += netJson();
  s += ",\"heap\":"; s += ESP.getFreeHeap();
  s += ",\"up\":"; s += millis() / 1000;
  s += '}';
  sendJson(s);
}

// GPS monitor: counters, PPS and the NMEA lines after ?since=n (polled by the Time tab)
static void handleGps()
{
  if (!auth()) return;
  uint32_t since = server.hasArg("since") ? (uint32_t)server.arg("since").toInt() : 0;
  uint32_t seq = nmeaLogSeq();
  String s;
  s.reserve(3200);
  s += "{\"on\":"; s += gpsRunning() ? 1 : 0;
  s += ",\"baud\":"; s += tcfg.gpsBaud;
  s += ",\"bytes\":"; s += gps.bytes;
  s += ",\"good\":"; s += gps.good;
  s += ",\"bad\":"; s += gps.bad;
  s += ",\"ppsCount\":"; s += gps.ppsCount;
  s += ",\"ppsAge\":"; s += gps.ppsAgeMs == 0xFFFFFFFFUL ? -1 : (long)gps.ppsAgeMs;
  s += ",\"ppsPeriod\":"; s += gps.ppsPeriodUs;
  s += ",\"ppsUsed\":"; s += gps.pps ? 1 : 0;
  s += ",\"seq\":"; s += seq;
  s += ",\"lines\":[";
  char buf[NMEA_LINE];
  uint32_t from = since + 1;
  if (seq >= NMEA_LOG && from <= seq - NMEA_LOG) from = seq - NMEA_LOG + 1;
  bool first = true;
  for (uint32_t n = from; n <= seq; n++)
  {
    uint8_t st = nmeaLogGet(n, buf);
    if (!st) continue;
    if (!first) s += ',';
    first = false;
    s += "{\"n\":"; s += n;
    s += ",\"st\":"; s += st;
    s += ",\"t\":"; jstr(s, buf);
    s += '}';
  }
  s += "]}";
  sendJson(s);
}

static void handleCmd()
{
  if (!auth()) return;
  String in = server.arg("c"), out;
  int start = 0;
  while (start <= (int)in.length())
  {
    int nl = in.indexOf('\n', start);
    if (nl < 0) nl = in.length();
    String line = in.substring(start, nl);
    line.trim();
    if (line.length()) out += runCommand(line);
    start = nl + 1;
  }
  server.send(200, "text/plain", out);
}

static void copyArg(const char *name, char *dst, size_t size, bool keepIfEmpty = false)
{
  if (!server.hasArg(name)) return;
  String v = server.arg(name);
  if (keepIfEmpty && !v.length()) return;
  strncpy(dst, v.c_str(), size - 1);
  dst[size - 1] = 0;
}

static void handleNet()
{
  if (!auth()) return;
  copyArg("ssid", net.ssid, sizeof(net.ssid));
  copyArg("pass", net.pass, sizeof(net.pass), true);      // empty = keep the stored one
  copyArg("host", net.host, sizeof(net.host));
  copyArg("apPass", net.apPass, sizeof(net.apPass), true);
  if (server.hasArg("webPass")) copyArg("webPass", net.webPass, sizeof(net.webPass));
  if (server.hasArg("clearPass")) net.pass[0] = 0;
  if (server.hasArg("apAlways")) net.apAlways = server.arg("apAlways").toInt() ? 1 : 0;
  if (!net.host[0]) strcpy(net.host, DEFAULT_HOST);
  if (!net.apPass[0]) strcpy(net.apPass, DEFAULT_AP_PASS);
  netSave();
  server.send(200, "text/plain", "OK");
  netRestartAt = millis() + 1000;
}

static void handleTime()
{
  if (!auth()) return;
  if (server.hasArg("ntp")) tcfg.ntp = server.arg("ntp").toInt() ? 1 : 0;
  copyArg("server", tcfg.ntpServer, sizeof(tcfg.ntpServer));
  if (server.hasArg("gps")) tcfg.gps = server.arg("gps").toInt() ? 1 : 0;
  if (server.hasArg("baud"))
  {
    long b = server.arg("baud").toInt();
    if (b >= 1200 && b <= 230400) tcfg.gpsBaud = (uint32_t)b;
  }
  if (server.hasArg("rtc")) tcfg.rtc = server.arg("rtc").toInt() ? 1 : 0;
  timeCfgSave();
  timeApplyCfg();
  if (tcfg.ntp && netStaConnected()) timeNetworkUp();
  server.send(200, "text/plain", "OK");
}

static void handleSetTime()
{
  if (!auth()) return;
  int64_t ms = atoll(server.arg("ms").c_str());
  if (ms < 1700000000000LL) { server.send(400, "text/plain", "ERR VALUE"); return; }
  if (timeSource() == TS_GPS && gps.fix) { server.send(409, "text/plain", "ERR GPS"); return; }
  setManualTime(ms);
  server.send(200, "text/plain", "OK");
}

static void handleUpdateDone()
{
  if (!uploadAuth) { server.send(401, "text/plain", "ERR AUTH"); return; }
  bool good = uploadOk && !Update.hasError();
  server.send(good ? 200 : 500, "text/plain", good ? "OK - restarting" : "ERR update failed");
  if (good) restartAt = millis() + 800;
}

static void handleUpload()
{
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START)
  {
    uploadAuth = !net.webPass[0] || server.authenticate("admin", net.webPass);
    uploadOk = uploadAuth && Update.begin(UPDATE_SIZE_UNKNOWN);
  }
  else if (up.status == UPLOAD_FILE_WRITE)
  {
    if (uploadOk && Update.write(up.buf, up.currentSize) != up.currentSize) uploadOk = false;
  }
  else if (up.status == UPLOAD_FILE_END)
  {
    if (uploadOk) uploadOk = Update.end(true);
  }
  else if (up.status == UPLOAD_FILE_ABORTED)
  {
    Update.abort();
    uploadOk = false;
  }
}

static void handleRoot()
{
  if (!auth()) return;
  server.sendHeader("Content-Encoding", "gzip");
  server.sendHeader("Cache-Control", "no-cache");
  server.send_P(200, "text/html", (const char *)WEB_UI, WEB_UI_LEN);
}

// Captive portal: on the own access point every unknown address leads to the page.
static void handleNotFound()
{
  if (netApActive())
  {
    String host = server.hostHeader();
    String ap = WiFi.softAPIP().toString();
    if (host != ap && host != String(net.host) + ".local")
    {
      server.sendHeader("Location", "http://" + ap + "/", true);
      server.send(302, "text/plain", "");
      return;
    }
  }
  server.send(404, "text/plain", "Not found");
}

void webBegin()
{
  server.on("/", HTTP_GET, handleRoot);
  server.on("/index.html", HTTP_GET, handleRoot);
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/live", HTTP_GET, handleLive);
  server.on("/api/gps", HTTP_GET, handleGps);
  server.on("/api/cmd", HTTP_POST, handleCmd);
  server.on("/api/net", HTTP_POST, handleNet);
  server.on("/api/time", HTTP_POST, handleTime);
  server.on("/api/settime", HTTP_POST, handleSetTime);
  server.on("/api/reboot", HTTP_POST, []() {
    if (!auth()) return;
    server.send(200, "text/plain", "OK");
    restartAt = millis() + 500;
  });
  server.on("/api/update", HTTP_POST, handleUpdateDone, handleUpload);
  server.onNotFound(handleNotFound);
  server.begin();
}

void webLoop()
{
  server.handleClient();
  if (netRestartAt && (int32_t)(millis() - netRestartAt) >= 0) { netRestartAt = 0; netRestart(); }
  if (restartAt && (int32_t)(millis() - restartAt) >= 0) ESP.restart();
}
