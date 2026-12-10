// ============================================================================
//  SI5351 Beacon (ESP32) - the beacon core: Si5351 registers, CW and WSPR keying,
//  the sequence per output and the filter outputs
// ============================================================================
#pragma once
#include "config.h"
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// ---- configuration (NVS "cfg", SAVE / LOAD) -------------------------------------

// One step of an output's sequence: what is sent, where, how long.
struct StepCfg
{
  uint64_t freq;      // 0.01 Hz: CW mark / WSPR centre (dial + audio)
  uint8_t  on;
  uint8_t  mode;      // STEP_CW / STEP_WSPR / STEP_RTTY / STEP_FT8 / STEP_FT4 / STEP_PI4
  uint8_t  filter;    // filter output 1..NFILT while this step runs, 0 = none
  uint8_t  minutes;   // length of the step (WSPR: always one 2 minute slot)
  uint8_t  every;     // WSPR: send in 1 of this many slots (random); FT8 / FT4 / PI4: in slots n % every == 0
  uint8_t  spread;    // WSPR: Hz, each transmission on centre +- a random part of this
  char     text[STEP_TEXT + 1];   // own text / message, "" = the output's CW text or the standard message
};

// One output (CLK0..2). Without steps it sends CW on freq (as firmware 1.0).
struct BeaconCfg
{
  uint64_t freq;      // mark frequency, 0.01 Hz (no sequence)
  int32_t  shift;     // space - mark, 0.01 Hz (FSK)
  uint8_t  enable;
  uint8_t  mode;      // MODE_FSK / MODE_OOK (CW keying)
  uint8_t  drive;     // 0..3 = 2 / 4 / 6 / 8 mA
  uint8_t  wpm;       // 5..60
  uint8_t  carrier;   // s of steady mark after the text
  uint8_t  pause;     // s of space (FSK) / silence (OOK) before the next round
  uint8_t  nsteps;    // 0 = no sequence
  char     text[TEXT_MAX + 1];
  StepCfg  step[NSTEP];
};

struct FiltCfg
{
  uint8_t  type;      // FILT_NONE / FILT_PCF8574 / FILT_MCP23017
  uint8_t  addr;      // 0x20..0x27
  uint8_t  activeLow; // relay boards are often active low
  uint16_t settle;    // ms between switching the filter and the new frequency
  char     name[NFILT][FILT_NAME + 1];
};

#define CFG_MAGIC  0xBEAC
#define CFG_LAYOUT 3

struct Config
{
  uint16_t  magic;
  uint8_t   layout;
  uint8_t   load;     // crystal load: 1 = 6 pF, 2 = 8 pF, 3 = 10 pF
  uint32_t  xtal;     // Hz
  int32_t   corr;     // ppb
  BeaconCfg b[NB];
  char      call[CALL_MAX + 1];
  char      loc[7];
  uint8_t   dbm;
  uint8_t   locGps;
  FiltCfg   filt;
};

extern Config cfg;

// ---- what the chip got ------------------------------------------------------------
#define PS_RUN   0
#define PS_OFF   1
#define PS_FREQ  2
#define PS_PLLB  3
#define PS_NODEV 4

struct Plan
{
  uint8_t state;
  uint8_t pllB;
  uint8_t base;       // first register of the 8 that are keyed
  uint8_t first;      // first byte that differs between the tones
  uint8_t count;      // bytes from there up to the last register of the block
  uint8_t rdiv;       // R divider (PLL A) / integer multisynth (PLL B)
  uint8_t ntone;      // register sets in tone[]
  uint8_t tone[8][8]; // CW / RTTY: [0] space, [1] mark; WSPR / FT4: 0..3, FT8: 0..7, PI4: 0..3 + CW mark, space
};
#define PI4_MARK  4
#define PI4_SPACE 5
extern Plan plan[NB];

// What an output does now: the clock settings or one step of its sequence.
struct Act
{
  int8_t   step;      // index in the sequence, -1 = no sequence (output settings)
  uint8_t  mode;      // STEP_CW .. STEP_PI4
  uint8_t  dig;       // 1 = sent in time slots: WSPR, FT8, FT4, PI4
  uint8_t  wspr;      // 1 = WSPR
  uint8_t  filter;    // filter output 1..NFILT, 0 = none
  uint8_t  pending;   // 1 = waiting for the filter relays
  uint8_t  skip;      // 1 = WSPR step that does not start on an even minute
  uint8_t  every, spread;
  uint64_t freq;      // 0.01 Hz
  const char *text;
  uint32_t startAt;   // millis() when the output may start (after the filter)
  int64_t  beginMs;   // when the step began (time base of the sequence)
  int64_t  endMs;     // when the step ends, 0 = never (one step or none)
  uint32_t left;      // s until the next step (for display)
  uint8_t  timed;     // 1 = the sequence runs on UTC, 0 = on its own timer
};
extern Act act[NB];

// CW state per beacon (keyer task)
struct Run
{
  uint8_t  active, key, hold, stage, pos, code, gap, prosign;   // RTTY: key 2 = output off, gap = next bit
  uint8_t  shift;     // RTTY: 0 letters, 1 figures, 2 not known
  uint16_t unit;
  uint32_t ticks;
};
extern Run run[NB];

// Time slot modes (WSPR, FT8, FT4, PI4): state per output
struct WRun
{
  uint8_t state;      // 0 idle, 1 in a slot, waiting for the start, 2 sending the symbols, 3 PI4: CW / carrier
  uint8_t sym;        // symbol being sent
  uint8_t hold;       // 0 run, 1..8 hold tone 0..7
  uint8_t force;      // send in the next slot
  uint8_t on;         // output on now
  uint8_t tone;       // tone set now, 0xFF = none
  uint8_t ok;         // 1 = the message of this step can be encoded
  uint8_t nsym;
  const uint8_t *tones;
  int32_t slot;
  int16_t offs;
};
extern WRun wrun[NB];
extern uint32_t wsprSent;
extern bool wmsgOk;
extern char wlocUsed[5];
extern uint8_t wsym[162];
extern char digText[NB][48];   // FT8 / FT4 / PI4: the message being sent (PI4: + " " + the CW identification)

extern bool deviceFound;
extern uint16_t keyErrors;
extern uint8_t pllMult;
extern uint64_t xtalAct, fpllA;

extern bool filtFound;
extern uint16_t filtMask, filtTest;

// Everything that touches the Si5351 / I2C or the beacon state runs under this lock.
extern SemaphoreHandle_t chipMutex;
struct Lock
{
  Lock() { xSemaphoreTakeRecursive(chipMutex, portMAX_DELAY); }
  ~Lock() { xSemaphoreGiveRecursive(chipMutex); }
};

// ---- functions (call with the lock held, except beaconBegin) ----------------------
void beaconBegin();                // I2C, chip, keyer task
void cfgDefaults();
void stepDefaults(StepCfg &s);
bool chipInit();
void setupAll();
void setupBeacon(uint8_t i);       // the output's settings or sequence changed
void startRun(uint8_t i);
void stopRun(uint8_t i);
void wsprHold(uint8_t i, uint8_t t);   // t = 0..tones-1, 0xFF = back to the schedule (all slot modes)
uint8_t actTones(uint8_t i);   // tones of the slot mode that runs now, 0 = CW / RTTY
const char *modeName(uint8_t m);
int8_t modeOf(const char *name);   // -1 = unknown
bool stepTextOk(uint8_t mode, const char *text);
void digMessage(uint8_t i, uint8_t mode, const char *text, char *out);   // the message a step sends
bool wsprEncode();
void wsprLocatorChanged();     // the GPS locator moved to another square
bool callNorm(const char *in, char *c6);
bool locOk(const char *l);
bool dbmOk(int32_t d);
const char *wsprLocator();
uint64_t toneAct(const Plan &p, uint8_t t);
uint8_t siRead(uint8_t reg, bool *ok = nullptr);
uint8_t siStatus();
bool textCharOk(char c);
uint8_t morseCode(char c);
uint8_t stepMinutes(const StepCfg &s);
uint16_t seqCycle(uint8_t i);      // minutes of one round of the sequence (enabled steps)
int8_t seqMisaligned(uint8_t i);   // first WSPR step that cannot start on an even minute, -1 = none
void filtInit();                   // (re)start the port expander
void filtRefresh();                // filtTest changed
uint8_t filtScan(uint8_t *found);  // addresses 0x20..0x27 that answer
