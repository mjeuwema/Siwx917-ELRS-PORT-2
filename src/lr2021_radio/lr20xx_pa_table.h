#pragma once

#include <stdint.h>

/*
 * LR20xx PA settings per output power, from Semtech's reference-design tables
 * (LR20xx datasheet Rev. 2.2, section 7.4.1):
 *   Table 7-19  LF PA, 915 MHz reference design, +10..+22 dBm
 *   Table 7-21  HF PA, 2445 MHz reference design, 0..+12 dBm
 * Each row gives the SetTxParams power (in dBm; the command takes 0.5 dB
 * steps, so it is sent doubled) and the SetPaConfig duty cycle / slices that
 * together reach the targeted power. The tables list half-dB targets too;
 * ExpressLRS asks for whole dBm, so only the whole-dB rows are kept.
 *
 * Outside the tables: above the top row the top row is used; below the bottom
 * row the bottom row's PA settings are kept and the SetTxParams power is
 * lowered by the difference, down to the PA's minimum (LF -9.5 dBm, HF
 * -19.5 dBm, Table 7-23). Semtech gives no values there; this is an estimate.
 *
 * The 915 MHz table is used for the whole sub-GHz band (868/915). Boards that
 * copy Semtech's matching (Gemini module and QFN boards) match the tables;
 * other matching networks (Seeed Wio-LR2021) may need their own values.
 *
 * Used only when the output power changes (WriteOutputPower, SetPaConfig),
 * which run from flash like before; the RAM-resident receive path does not
 * call it.
 */

struct Lr20xxPaSetting {
  int8_t txPowerHalfDb; // SetTxParams tx_power (0.5 dB steps)
  uint8_t paConfig[3];  // SetPaConfig bytes: pa_sel/mode, lf duty|slices, hf duty
};

static inline Lr20xxPaSetting lr20xxPaSetting(bool isSubGHz, int dbm) {
  // {tx_power dBm, duty, slices} for 22, 21, ... 10 dBm.
  static const uint8_t lf[13][3] = {
      {22, 7, 7}, {22, 5, 6}, {21, 5, 6}, {20, 5, 7}, {19, 5, 7},
      {18, 7, 3}, {17, 7, 3}, {17, 4, 5}, {17, 4, 2}, {16, 4, 2},
      {15, 4, 2}, {15, 2, 4}, {16, 1, 2},
  };
  // {tx_power dBm, hf duty} for 12, 11, ... 0 dBm.
  static const uint8_t hf[13][2] = {
      {12, 16}, {12, 27}, {12, 30}, {11, 30}, {10, 30}, {8, 27}, {7, 27},
      {6, 27},  {5, 27},  {4, 27},  {3, 27},  {2, 28},  {1, 28},
  };

  Lr20xxPaSetting s;
  if (isSubGHz) {
    const int top = 22, bottom = 10;
    const int row = dbm > top ? 0 : (dbm < bottom ? top - bottom : top - dbm);
    int tx = lf[row][0];
    if (dbm < bottom) {
      tx -= bottom - dbm;
    }
    if (tx < -9) {
      tx = -9; // -9.5 dBm is the LF minimum; keep whole dB
    }
    s.txPowerHalfDb = (int8_t)(tx * 2);
    s.paConfig[0] = 0x00; // LF PA, full single-ended mode
    s.paConfig[1] = (uint8_t)(lf[row][1] << 4 | lf[row][2]);
    s.paConfig[2] = 16;   // HF duty: unused value (7.4.1)
  } else {
    const int top = 12, bottom = 0;
    const int row = dbm > top ? 0 : (dbm < bottom ? top - bottom : top - dbm);
    int tx = hf[row][0];
    if (dbm < bottom) {
      tx -= bottom - dbm;
    }
    if (tx < -19) {
      tx = -19; // -19.5 dBm is the HF minimum; keep whole dB
    }
    s.txPowerHalfDb = (int8_t)(tx * 2);
    s.paConfig[0] = 0x80;       // HF PA
    s.paConfig[1] = 6 << 4 | 7; // LF unused: duty 6, slices 7 (7.4.1)
    s.paConfig[2] = hf[row][1];
  }
  return s;
}
