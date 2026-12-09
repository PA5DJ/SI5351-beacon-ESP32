// ============================================================================
//  SI5351 Beacon (ESP32) - WiFi
//
//  - A network is set: connect as station. Not connected within 20 s (or lost
//    for 60 s): also start the own access point "SI5351-Beacon-xxxx", so the
//    web page can always be reached (http://192.168.4.1, captive portal).
//    The station keeps trying meanwhile; once it is connected for 60 s the
//    access point goes off again (unless "always" is set).
//  - No network set: only the access point.
//  - mDNS: http://<host>.local
//  The beacon itself never waits for WiFi.
// ============================================================================
#include "net.h"
#include <esp_mac.h>
#include "settings.h"
#include "timesrc.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <DNSServer.h>

static DNSServer dns;
static bool apOn = false, dnsOn = false, mdnsOn = false, wasConnected = false;
static uint32_t staSince = 0, staLostAt = 0, connectedAt = 0;

String netApSsid()
{
  // From the eFuse (the factory MAC): valid before WiFi is started, so the name is always the same.
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char s[32];
  snprintf(s, sizeof(s), "SI5351-Beacon-%02X%02X", mac[4], mac[5]);
  return String(s);
}

bool netApActive() { return apOn; }
bool netStaConnected() { return WiFi.status() == WL_CONNECTED; }

static void apStart()
{
  if (apOn) return;
  WiFi.mode(net.ssid[0] ? WIFI_AP_STA : WIFI_AP);
  bool open = strlen(net.apPass) < 8;
  WiFi.softAP(netApSsid().c_str(), open ? nullptr : net.apPass);
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dnsOn = dns.start(53, "*", WiFi.softAPIP());
  apOn = true;
}

static void apStop()
{
  if (!apOn) return;
  if (dnsOn) dns.stop();
  dnsOn = false;
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  apOn = false;
}

static void mdnsStart()
{
  if (mdnsOn) MDNS.end();
  mdnsOn = MDNS.begin(net.host);
  if (mdnsOn) MDNS.addService("http", "tcp", 80);
}

void netBegin()
{
  WiFi.persistent(false);
  WiFi.setHostname(net.host);
  WiFi.setAutoReconnect(true);
  apOn = false;
  if (net.ssid[0])
  {
    WiFi.mode(net.apAlways ? WIFI_AP_STA : WIFI_STA);
    WiFi.begin(net.ssid, net.pass);
    staSince = millis();
    if (net.apAlways) apStart();
  }
  else apStart();
  mdnsStart();
}

void netRestart()
{
  if (dnsOn) dns.stop();
  dnsOn = false;
  WiFi.disconnect(true);
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  delay(200);
  wasConnected = false;
  connectedAt = 0;
  netBegin();
}

void netLoop()
{
  if (dnsOn) dns.processNextRequest();
  if (!net.ssid[0]) return;
  uint32_t now = millis();
  bool conn = WiFi.status() == WL_CONNECTED;
  if (conn && !wasConnected)
  {
    connectedAt = now;
    mdnsStart();
    timeNetworkUp();
  }
  if (!conn && wasConnected) staLostAt = now;
  wasConnected = conn;

  if (!conn && !apOn)
  {
    bool neverYet = connectedAt == 0 && now - staSince > STA_TIMEOUT_MS;
    bool lost = connectedAt != 0 && now - staLostAt > 60000UL;
    if (neverYet || lost) apStart();
  }
  if (conn && apOn && !net.apAlways && now - connectedAt > 60000UL && WiFi.softAPgetStationNum() == 0) apStop();
}

String netJson()
{
  String s = "{\"sta\":";
  bool conn = WiFi.status() == WL_CONNECTED;
  s += conn ? "1" : "0";
  s += ",\"ssid\":\"";
  s += conn ? WiFi.SSID() : String(net.ssid);
  s += "\",\"ip\":\"";
  s += conn ? WiFi.localIP().toString() : String("");
  s += "\",\"rssi\":";
  s += conn ? WiFi.RSSI() : 0;
  s += ",\"ap\":";
  s += apOn ? "1" : "0";
  s += ",\"apSsid\":\"";
  s += netApSsid();
  s += "\",\"apIp\":\"";
  s += apOn ? WiFi.softAPIP().toString() : String("");
  s += "\",\"apClients\":";
  s += apOn ? WiFi.softAPgetStationNum() : 0;
  s += ",\"host\":\"";
  s += net.host;
  s += "\"}";
  return s;
}
