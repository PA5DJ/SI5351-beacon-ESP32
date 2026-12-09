// ============================================================================
//  SI5351 Beacon (ESP32) - settings in NVS
// ============================================================================
#include "settings.h"
#include "beacon.h"
#include "timesrc.h"
#include <Preferences.h>

NetCfg net;
static Config saved;          // what is in NVS (for "unsaved changes")

bool cfgLoad()
{
  Preferences p;
  bool good = false;
  if (p.begin("beacon", true))
  {
    if (p.getBytesLength("cfg") == sizeof(Config))
    {
      p.getBytes("cfg", &cfg, sizeof(Config));
      good = cfg.magic == CFG_MAGIC && cfg.layout == CFG_LAYOUT;
    }
    p.end();
  }
  if (!good) cfgDefaults();
  for (uint8_t i = 0; i < NB; i++)
  {
    BeaconCfg &b = cfg.b[i];
    b.text[TEXT_MAX] = 0;
    if (b.nsteps > NSTEP) b.nsteps = NSTEP;
    for (uint8_t k = 0; k < NSTEP; k++) b.step[k].text[STEP_TEXT] = 0;
  }
  for (uint8_t k = 0; k < NFILT; k++) cfg.filt.name[k][FILT_NAME] = 0;
  cfg.call[CALL_MAX] = 0;
  cfg.loc[6] = 0;
  saved = cfg;
  if (!good) memset(&saved, 0, sizeof(saved));
  return good;
}

void cfgSave()
{
  Preferences p;
  if (p.begin("beacon", false))
  {
    p.putBytes("cfg", &cfg, sizeof(Config));
    p.end();
  }
  saved = cfg;
}

bool cfgUnsaved()
{
  return memcmp(&saved, &cfg, sizeof(Config)) != 0;
}

void netLoad()
{
  memset(&net, 0, sizeof(net));
  Preferences p;
  if (p.begin("beacon", true))
  {
    if (p.getBytesLength("net") == sizeof(NetCfg)) p.getBytes("net", &net, sizeof(NetCfg));
    p.end();
  }
  net.ssid[32] = net.pass[64] = net.host[32] = net.apPass[64] = net.webPass[32] = 0;
  if (!net.host[0]) strcpy(net.host, DEFAULT_HOST);
  if (!net.apPass[0]) strcpy(net.apPass, DEFAULT_AP_PASS);
}

void netSave()
{
  Preferences p;
  if (p.begin("beacon", false))
  {
    p.putBytes("net", &net, sizeof(NetCfg));
    p.end();
  }
}

void timeCfgLoad()
{
  memset(&tcfg, 0, sizeof(tcfg));
  tcfg.ntp = 1;
  strcpy(tcfg.ntpServer, "pool.ntp.org");
  tcfg.gps = 1;
  tcfg.gpsBaud = 9600;
  tcfg.rtc = 1;
  Preferences p;
  if (p.begin("beacon", true))
  {
    if (p.getBytesLength("time") == sizeof(TimeCfg)) p.getBytes("time", &tcfg, sizeof(TimeCfg));
    p.end();
  }
  tcfg.ntpServer[63] = 0;
}

void timeCfgSave()
{
  Preferences p;
  if (p.begin("beacon", false))
  {
    p.putBytes("time", &tcfg, sizeof(TimeCfg));
    p.end();
  }
}
