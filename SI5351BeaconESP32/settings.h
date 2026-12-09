// ============================================================================
//  SI5351 Beacon (ESP32) - settings in NVS (flash)
//    "cfg"  beacon settings: only on SAVE (like the Nano's EEPROM)
//    "net"  WiFi / web settings, "time" time sources: stored when changed
// ============================================================================
#pragma once
#include "config.h"

struct NetCfg
{
  char    ssid[33];
  char    pass[65];
  char    host[33];
  char    apPass[65];      // own access point (fallback); < 8 characters = open
  char    webPass[33];     // web page password (user "admin"), "" = none
  uint8_t apAlways;        // keep the own access point on also when the station is connected
};
extern NetCfg net;

bool cfgLoad();            // false (and defaults) when nothing valid is stored
void cfgSave();
bool cfgUnsaved();         // cfg differs from what is stored
void netLoad();
void netSave();
void timeCfgLoad();
void timeCfgSave();
