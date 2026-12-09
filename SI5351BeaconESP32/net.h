// ============================================================================
//  SI5351 Beacon (ESP32) - WiFi: station with access point fallback, mDNS
// ============================================================================
#pragma once
#include "config.h"

void netBegin();
void netLoop();
void netRestart();             // after the WiFi settings changed
bool netApActive();
bool netStaConnected();
String netApSsid();
String netJson();              // live network state
