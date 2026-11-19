// Host test for src/siw917_radio_timing.h: the TX_DONE gate used by the
// LR2021 driver and the SYNC de-duplication used by the receiver. The header
// is compiled as it is.
#include <cstdint>
#include <cstdio>

#include "../../src/siw917_radio_timing.h"

static int g_fail = 0;
#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::printf("FAIL line %d: %s\n", __LINE__, #cond);                      \
      ++g_fail;                                                                \
    }                                                                          \
  } while (0)

static const uint8_t R1 = SIW917_TX_GATE_RADIO_1;
static const uint8_t R2 = SIW917_TX_GATE_RADIO_2;

static void test_gate_mask() {
  CHECK(siw917_tx_gate_mask(0x03, true) == (R1 | R2)); // Radio_All, dual
  CHECK(siw917_tx_gate_mask(0x01, true) == R1);
  CHECK(siw917_tx_gate_mask(0x02, true) == R2);
  CHECK(siw917_tx_gate_mask(0x00, true) == 0);
  // Single-radio board: everything is radio 1.
  CHECK(siw917_tx_gate_mask(0x03, false) == R1);
  CHECK(siw917_tx_gate_mask(0x02, false) == R1);
  CHECK(siw917_tx_gate_mask(0x00, false) == 0);
}

static void test_gate_both_radios() {
  // Gemini TX: the slot completes at the second TX_DONE, in either order.
  for (int first = 0; first < 2; ++first) {
    volatile uint8_t pending = R1 | R2;
    const uint8_t a = first ? R2 : R1, b = first ? R1 : R2;
    CHECK(siw917_tx_gate_is_pending(&pending, a));
    CHECK(siw917_tx_gate_done(&pending, a) == SIW917_TX_GATE_WAIT);
    CHECK(!siw917_tx_gate_is_pending(&pending, a));
    CHECK(siw917_tx_gate_is_pending(&pending, b));
    // A repeat from the radio that already finished must not complete it.
    CHECK(siw917_tx_gate_done(&pending, a) == SIW917_TX_GATE_UNTRACKED);
    CHECK(pending == b);
    CHECK(siw917_tx_gate_done(&pending, b) == SIW917_TX_GATE_COMPLETE);
    CHECK(pending == 0);
  }
}

static void test_gate_single_radio() {
  volatile uint8_t pending = R2; // telemetry from radio 2 only
  // An edge from idle radio 1 is not a tracked TX_DONE (fast path must not
  // take it) and leaves the transmission pending.
  CHECK(!siw917_tx_gate_is_pending(&pending, R1));
  CHECK(siw917_tx_gate_done(&pending, R1) == SIW917_TX_GATE_UNTRACKED);
  CHECK(pending == R2);
  CHECK(siw917_tx_gate_done(&pending, R2) == SIW917_TX_GATE_COMPLETE);
  // Nothing tracked (e.g. SetMode(TX)): caller keeps its old behaviour.
  CHECK(siw917_tx_gate_done(&pending, R1) == SIW917_TX_GATE_UNTRACKED);
  CHECK(siw917_tx_gate_done(&pending, R2) == SIW917_TX_GATE_UNTRACKED);
}

static void test_sync_dedupe() {
  const uint32_t interval = 4000; // 250 Hz
  siw917_sync_dedupe_t s = {};
  // First copy handled, second radio's copy dropped, also a little later.
  CHECK(!siw917_sync_dedupe_check(&s, 10, 3, 1000000, interval));
  CHECK(siw917_sync_dedupe_check(&s, 10, 3, 1000150, interval));
  CHECK(siw917_sync_dedupe_check(&s, 10, 3, 1000000 + 7 * interval, interval));
  // A duplicate does not extend the window.
  CHECK(!siw917_sync_dedupe_check(&s, 10, 3, 1000000 + 8 * interval, interval));
  // Next genuine SYNC: different nonce, or same nonce on another channel.
  CHECK(!siw917_sync_dedupe_check(&s, 11, 3, 2000000, interval));
  CHECK(!siw917_sync_dedupe_check(&s, 11, 4, 2000100, interval));
  CHECK(siw917_sync_dedupe_check(&s, 11, 4, 2000200, interval));
  // Same nonce a full nonce cycle later (256 packets) is a new packet.
  CHECK(!siw917_sync_dedupe_check(&s, 11, 4, 2000100 + 256 * interval, interval));
  // Nonce 0 / index 0 on a fresh state is not mistaken for a duplicate.
  siw917_sync_dedupe_t z = {};
  CHECK(!siw917_sync_dedupe_check(&z, 0, 0, 0, interval));
  CHECK(siw917_sync_dedupe_check(&z, 0, 0, 10, interval));
  // Microsecond counter wrap between the two copies.
  siw917_sync_dedupe_t w = {};
  CHECK(!siw917_sync_dedupe_check(&w, 200, 7, 0xFFFFFFF0u, interval));
  CHECK(siw917_sync_dedupe_check(&w, 200, 7, 0x00000020u, interval));
  CHECK(!siw917_sync_dedupe_check(&w, 200, 7, 0x00000020u + 9 * interval, interval));
}

int main() {
  test_gate_mask();
  test_gate_both_radios();
  test_gate_single_radio();
  test_sync_dedupe();
  if (g_fail == 0) {
    std::printf("radio_timing: all tests passed\n");
    return 0;
  }
  std::printf("radio_timing: %d failure(s)\n", g_fail);
  return 1;
}
