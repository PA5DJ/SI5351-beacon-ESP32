// ============================================================================
//  SI5351 Beacon (ESP32) - encoders of the digital modes besides WSPR:
//  FT8 / FT4 (77 bit message, CRC-14, LDPC (174,91)), PI4 and RTTY (ITA2)
// ============================================================================
#pragma once
#include <Arduino.h>

#define FT8_SYMS  79
#define FT4_SYMS  105     // 103 + the ramp symbol before and after (same tone as its neighbour)
#define PI4_SYMS  146
#define FTX_TEXT  40      // longest FT8 / FT4 message text

// FT8 / FT4: a standard message ("CQ PA5DJ JO22", "CQ DX PA5DJ JO22", "PA5DJ K1ABC RR73", calls with /P or /R)
// or free text of at most 13 characters (0-9 A-Z space + - . / ?). Returns the number of tones, 0 = cannot encode.
uint8_t ftxEncode(const char *msg, bool ft4, uint8_t *tones);
// PI4: at most 8 characters 0-9 A-Z space / (left justified). Returns false when it cannot be encoded.
bool pi4Encode(const char *msg, uint8_t *tones);
bool pi4MsgOk(const char *msg);

// RTTY (ITA2 / Baudot): the 5 bit code of c and the shift it needs (0 letters, 1 figures, 2 either), 0xFF = not sent
uint8_t ita2(char c, uint8_t *shift);
#define ITA2_LTRS 0x1F
#define ITA2_FIGS 0x1B
