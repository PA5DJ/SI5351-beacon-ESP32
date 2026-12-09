// ============================================================================
//  SI5351 Beacon - ESP32 version
//  Built by Bjorn Pasteuning PA5DJ - www.ham4life.com - www.pa5dj.nl
//
//  Up to three beacons on CLK0..CLK2 of a Si5351A, each with a sequence of up
//  to 16 steps: CW (FSK with real mark and space, or on / off) or WSPR, each
//  on its own frequency with its own filter output (I2C port expander). Set up
//  from a web page (no PC program needed), stand-alone from the settings in flash.
//
//  Hardware: ESP32 DevKit (WROOM-32). Si5351 (and optional DS3231 RTC) on I2C
//  GPIO21 / GPIO22; key / PTT outputs GPIO25 / 26 / 27; optional GPS on UART2
//  (GPIO16 <- GPS TX) with PPS on GPIO4. See config.h and README.md.
//
//  Tasks: the keyer task (1 ms, core 1, high priority) does all keying; the
//  Arduino loop runs serial, web server, WiFi and the time sources.
//  USB serial speaks the same protocol as the Nano firmware (38400 baud), so
//  the Windows program SI5351 Beacon works with it as well.
// ============================================================================
#include "config.h"
#include "beacon.h"
#include "settings.h"
#include "timesrc.h"
#include "net.h"
#include "web.h"
#include "commands.h"

static String serialLine;

void setup()
{
  Serial.begin(SERIAL_BAUD);
  netLoad();
  timeCfgLoad();
  cfgLoad();
  beaconBegin();
  timeBegin();
  netBegin();
  webBegin();
  Serial.println("\n# SI5351 Beacon ESP32 " FW_VERSION " - built by " FW_AUTHOR);
  Serial.printf("READY " FW_NAME " " FW_VERSION " %u\n", deviceFound ? 1 : 0);
}

void loop()
{
  while (Serial.available())
  {
    char c = (char)Serial.read();
    if (c == '\r' || c == '\n')
    {
      if (serialLine.length()) Serial.print(runCommand(serialLine));
      serialLine = "";
    }
    else if (serialLine.length() < TEXT_MAX + 60) serialLine += c;
  }
  timeLoop();
  netLoop();
  webLoop();
  delay(1);
}
