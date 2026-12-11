// Host test for lr20xx_pa_table.h against Semtech's LR20xx datasheet
// Rev. 2.2, Tables 7-19 (LF, 915 MHz) and 7-21 (HF, 2445 MHz). The expected
// rows below were typed from the datasheet independently of the header.
#include <cstdio>

#include "../../src/elrs_cpp_lr2021/lib/LR1121Driver/lr20xx_pa_table.h"

static int g_fail = 0;
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      std::printf("FAIL line %d: %s\n", __LINE__, #c);                         \
      ++g_fail;                                                                \
    }                                                                          \
  } while (0)

static void lf(int dbm, int tx, int duty, int slices) {
  const Lr20xxPaSetting s = lr20xxPaSetting(true, dbm);
  if (s.txPowerHalfDb != tx * 2 || s.paConfig[0] != 0x00 ||
      s.paConfig[1] != (duty << 4 | slices) || s.paConfig[2] != 16) {
    std::printf("FAIL LF %d dBm: got tx %d/2 cfg %02X %02X %02X\n", dbm,
                s.txPowerHalfDb, s.paConfig[0], s.paConfig[1], s.paConfig[2]);
    ++g_fail;
  }
}

static void hf(int dbm, int tx, int duty) {
  const Lr20xxPaSetting s = lr20xxPaSetting(false, dbm);
  if (s.txPowerHalfDb != tx * 2 || s.paConfig[0] != 0x80 ||
      s.paConfig[1] != 0x67 || s.paConfig[2] != duty) {
    std::printf("FAIL HF %d dBm: got tx %d/2 cfg %02X %02X %02X\n", dbm,
                s.txPowerHalfDb, s.paConfig[0], s.paConfig[1], s.paConfig[2]);
    ++g_fail;
  }
}

int main() {
  // Table 7-19, whole-dB rows: target, TX_POWER, PA_LF_DUTY_CYCLE, PA_LF_SLICES
  lf(22, 22, 7, 7);
  lf(21, 22, 5, 6);
  lf(20, 21, 5, 6);
  lf(19, 20, 5, 7);
  lf(18, 19, 5, 7);
  lf(17, 18, 7, 3);
  lf(16, 17, 7, 3);
  lf(15, 17, 4, 5);
  lf(14, 17, 4, 2);
  lf(13, 16, 4, 2);
  lf(12, 15, 4, 2);
  lf(11, 15, 2, 4);
  lf(10, 16, 1, 2);
  // Outside the table.
  lf(23, 22, 7, 7);
  lf(30, 22, 7, 7);
  lf(9, 15, 1, 2);
  lf(0, 6, 1, 2);
  lf(-9, -3, 1, 2);  // 16 - (10 - -9)
  lf(-20, -9, 1, 2); // clamped at the LF minimum
  // Table 7-21, whole-dB rows: target, TX_POWER, PA_HF_DUTY_CYCLE
  hf(12, 12, 16);
  hf(11, 12, 27);
  hf(10, 12, 30);
  hf(9, 11, 30);
  hf(8, 10, 30);
  hf(7, 8, 27);
  hf(6, 7, 27);
  hf(5, 6, 27);
  hf(4, 5, 27);
  hf(3, 4, 27);
  hf(2, 3, 27);
  hf(1, 2, 28);
  hf(0, 1, 28);
  // Outside the table.
  hf(13, 12, 16);
  hf(-1, 0, 28);
  hf(-10, -9, 28);
  hf(-25, -19, 28);
  // HF duty must stay in 16..31 (7.4.1) for every request.
  for (int d = -30; d <= 30; ++d) {
    const Lr20xxPaSetting s = lr20xxPaSetting(false, d);
    CHECK(s.paConfig[2] >= 16 && s.paConfig[2] <= 31);
    CHECK(s.txPowerHalfDb >= -39 && s.txPowerHalfDb <= 24);
    const Lr20xxPaSetting l = lr20xxPaSetting(true, d);
    CHECK(l.txPowerHalfDb >= -19 && l.txPowerHalfDb <= 44);
  }
  if (g_fail == 0) {
    std::printf("lr20xx_pa: all tests passed\n");
    return 0;
  }
  std::printf("lr20xx_pa: %d failure(s)\n", g_fail);
  return 1;
}
