// ============================================================================
//  SI5351 Beacon (ESP32) - the text protocol (same as the Nano firmware, see
//  github.com/PA5DJ/SI5351-beacon firmware/PROTOCOL.md, plus SEQ / FILT ...):
//  over USB serial and from the web page's terminal.
// ============================================================================
#pragma once
#include "config.h"

// Runs one command line; the answer is zero or more lines and then "OK" or "ERR <why>".
String runCommand(const String &line);
