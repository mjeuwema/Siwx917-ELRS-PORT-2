#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#include "../src/mlrs_ota/mlrs_safety.h"
#include "../src/mlrs_ota/mlrs_bind_exchange.h"
#include "../src/mlrs_ota/mlrs_aes_gcm.cpp"

#if defined(MLRS_TEST_RX)
#include "../src/mlrs_ota/mlrs_mavlink_rc.h"
#endif
#if defined(MLRS_TEST_TX)
#include "../src/mlrs_ota/mlrs_tx_mav_component.cpp"
static unsigned writes, forwards;
static uint8_t last_idx, last_val;
uint32_t millis() { return 100; }
uint8_t mlrs_mbridge_param_get(uint8_t) { return 0; }
void mlrs_mbridge_param_set(uint8_t idx, uint8_t val) {
  ++writes; last_idx = idx; last_val = val;
}
void mlrs_mavlinkx_ingest_mav(const uint8_t *, uint16_t) { ++forwards; }
bool siw917_mavlink_wifi_is_enabled() { return true; }
bool siw917_mavlink_wifi_enqueue_downlink(const uint8_t *, size_t) { return true; }
bool mlrs_ota_is_active() { return true; }
#endif

static uint16_t crc_oracle(const uint8_t *p, size_t n, uint8_t extra) {
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i <= n; ++i) {
    c ^= i == n ? extra : p[i];
    for (unsigned bit = 0; bit < 8; ++bit)
      c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408) : (uint16_t)(c >> 1);
  }
  return c;
}

static void test_counters() {
  uint32_t next = 1024, end = 0, c = 0;
  assert(mlrs_counter_reservation(next, 1U << 20, &end));
  const uint32_t durable_mark = end;
  for (uint32_t i = 0; i < (1U << 20); ++i) {
    assert(mlrs_counter_take(&next, end, &c));
    assert(c < durable_mark);
  }
  assert(!mlrs_counter_take(&next, end, &c));
  // A simulated power loss restarts above every counter already used.
  assert(durable_mark + 1024U > c);
  assert(mlrs_counter_reservation(next, 1U << 20, &end));
  assert(mlrs_counter_take(&next, end, &c));
  next = UINT32_MAX - 2;
  assert(mlrs_counter_reservation(next, 100, &end));
  assert(end == UINT32_MAX);
  assert(mlrs_counter_take(&next, end, &c));
  assert(mlrs_counter_take(&next, end, &c));
  assert(!mlrs_counter_take(&next, end, &c));
  assert(!mlrs_counter_reservation(next, 100, &end));
  next = 0;
  assert(!mlrs_counter_reservation(next, 100, &end));
  std::puts("PASS: durable counter boundary, crash restart, and wrap refusal");
}

static void test_rc() {
  assert(!mlrs_rc_fresh(true, true, false, 0, 0));
  assert(mlrs_rc_fresh(true, true, true, 0, 499));
  assert(!mlrs_rc_fresh(true, true, true, 0, 500));
  assert(!mlrs_rc_fresh(true, false, true, 100, 101));
  assert(!mlrs_rc_fresh(false, true, true, 100, 101));
  assert(mlrs_rc_fresh(true, true, true, UINT32_MAX - 100, 100));
#if defined(MLRS_TEST_RX)
  uint8_t b[26]; memset(b, 0xCC, sizeof(b));
  uint16_t ch[8] = {1000, 1100, 1200, 1300, 1400, 1500, 1600, 2000};
  mlrs_pack_rc_override(b, 5, 42, 17, ch);
  assert(b[3] == 42 && b[22] == 17 && b[23] == 0);
  assert(crc_oracle(b + 1, 23, 124) == (uint16_t)(b[24] | b[25] << 8));
  for (unsigned i = 0; i < 8; ++i)
    assert((uint16_t)(b[6 + i * 2] | b[7 + i * 2] << 8) == ch[i]);
  memset(ch, 0, sizeof(ch));
  mlrs_pack_rc_override(b, 6, 42, 17, ch);
  for (unsigned i = 6; i < 22; ++i) assert(b[i] == 0);
  assert(crc_oracle(b + 1, 23, 124) == (uint16_t)(b[24] | b[25] << 8));
#endif
  std::puts("PASS: RC freshness, wraparound, target IDs, and release encoding");
}

static void transfer(mlrs_bind_exchange &from, mlrs_bind_exchange &to,
                     bool receiver_is_tx, uint32_t now) {
  uint8_t p[10];
  assert(mlrs_bind_packet(&from, now, p) == 10);
  assert(mlrs_bind_receive(&to, receiver_is_tx, p, sizeof(p), now));
}

static void test_bind() {
  mlrs_bind_exchange tx = {}, rx = {};
  assert(mlrs_bind_begin(&tx, "newkey", 100));
  assert(!mlrs_bind_begin(&tx, "other_", 101));
  assert(mlrs_bind_action(&tx, true, 1000) == MLRS_BIND_WAIT);
  // Dropped PREPARE / READY are retried without changing credentials.
  transfer(tx, rx, false, 1100);
  assert(mlrs_bind_action(&rx, false, 1200) == MLRS_BIND_WAIT);
  transfer(rx, tx, true, 1300);
  assert(tx.deadline == 3300);
  transfer(tx, rx, false, 1400);
  transfer(rx, tx, true, 1500);
  assert(tx.armed);
  assert(mlrs_bind_action(&tx, true, 3299) == MLRS_BIND_WAIT);
  assert(mlrs_bind_action(&tx, true, 3300) == MLRS_BIND_SWITCH);
  assert(mlrs_bind_action(&rx, false, 3300) == MLRS_BIND_SWITCH);
  transfer(rx, tx, true, 3400);
  transfer(tx, rx, false, 3500);
  transfer(rx, tx, true, 3600);
  assert(mlrs_bind_action(&tx, true, 3600) == MLRS_BIND_STORE);
  rx.finished = true; // RX receives regular new-key traffic after TX finishes.
  assert(mlrs_bind_action(&rx, false, 3700) == MLRS_BIND_STORE);

  tx = {}; rx = {};
  assert(mlrs_bind_begin(&tx, "newkey", UINT32_MAX - 100));
  assert(mlrs_bind_action(&tx, true, 50) == MLRS_BIND_WAIT);
  assert(mlrs_bind_action(&tx, true, 5000) == MLRS_BIND_ABORT);

  tx = {}; rx = {};
  assert(mlrs_bind_begin(&tx, "newkey", 100));
  transfer(tx, rx, false, 100);
  transfer(rx, tx, true, 200);
  transfer(tx, rx, false, 300);
  // Every COMMIT_ACK is lost: TX stays old, RX's trial rolls back.
  assert(mlrs_bind_action(&tx, true, 2200) == MLRS_BIND_ABORT);
  assert(mlrs_bind_action(&rx, false, 2200) == MLRS_BIND_SWITCH);
  assert(mlrs_bind_action(&rx, false, 7200) == MLRS_BIND_ROLLBACK);

  tx = {}; rx = {};
  assert(mlrs_bind_begin(&tx, "newkey", 100));
  transfer(tx, rx, false, 100);
  transfer(rx, tx, true, 200);
  transfer(tx, rx, false, 300);
  transfer(rx, tx, true, 400);
  assert(mlrs_bind_action(&tx, true, 2200) == MLRS_BIND_SWITCH);
  assert(mlrs_bind_action(&rx, false, 2200) == MLRS_BIND_SWITCH);
  // One-way candidate link is not enough to store either board's new key.
  transfer(rx, tx, true, 2300);
  assert(mlrs_bind_action(&tx, true, 7200) == MLRS_BIND_ROLLBACK);
  assert(mlrs_bind_action(&rx, false, 7200) == MLRS_BIND_ROLLBACK);
  std::puts("PASS: coordinated bind, lost messages, one-way link, and rollback");
}

static void test_bind_loss_simulation() {
  for (unsigned seed = 0; seed < 40; ++seed) {
    mlrs_bind_exchange tx = {}, rx = {};
    assert(mlrs_bind_begin(&tx, "newkey", 0));
    bool tx_new = false, rx_new = false, tx_stored = false, rx_stored = false;
    for (uint32_t now = 0; now < 15000; now += 20) {
      for (unsigned side = 0; side < 2; ++side) {
        auto &s = side == 0 ? tx : rx;
        const uint8_t a = mlrs_bind_action(&s, side == 0, now);
        if (a == MLRS_BIND_SWITCH) {
          (side == 0 ? tx_new : rx_new) = true;
        } else if (a == MLRS_BIND_STORE) {
          (side == 0 ? tx_stored : rx_stored) = true;
          s = {};
        } else if (a == MLRS_BIND_ABORT || a == MLRS_BIND_ROLLBACK) {
          (side == 0 ? tx_new : rx_new) = false;
          s = {};
        }
      }
      uint8_t p[10];
      const unsigned slot = now / 20;
      if (tx_new == rx_new && (slot + seed) % 7 != 0) {
        uint8_t n = mlrs_bind_packet(&tx, now, p);
        if (n) (void)mlrs_bind_receive(&rx, false, p, n, now);
        else if (rx.phase == MLRS_BIND_DONE) rx.finished = true;
      }
      if (tx_new == rx_new && slot % 3 == 0 && (slot + seed) % 5 != 0) {
        uint8_t n = mlrs_bind_packet(&rx, now, p);
        if (n) (void)mlrs_bind_receive(&tx, true, p, n, now);
      }
      if (tx_stored && rx_stored) break;
    }
    assert(tx_stored && rx_stored && tx_new && rx_new);
  }
  std::puts("PASS: 40 lossy bind exchanges at asymmetric uplink/downlink cadences");
}

static void test_retry() {
  assert(mlrs_gcm_selftest());
  uint8_t uid[6] = {1, 2, 3, 4, 5, 6}, secret[32] = {};
  mlrs_gcm_ctx_t up = {}, dn = {};
  mlrs_gcm_derive(uid, secret, &up, &dn);
  uint8_t plain[70], cached[70], opened[70], aad[11] = {}, tag[16], iv[12];
  for (unsigned i = 0; i < 70; ++i) plain[i] = (uint8_t)i;
  memcpy(cached, plain, 70);
  mlrs_gcm_make_iv(&dn, MLRS_GCM_DIR_DOWNLINK, 1024, iv);
  mlrs_gcm_seal(&dn, iv, aad, 11, cached, 70, tag, 16);
  for (unsigned attempt = 0; attempt < 3; ++attempt) {
    memcpy(opened, cached, 70);
    assert(mlrs_gcm_open(&dn, iv, aad, 11, opened, 70, tag, 16));
    assert(memcmp(opened, plain, 70) == 0);
  }
  std::puts("PASS: production AES-GCM and immutable authenticated retries");
}

#if defined(MLRS_TEST_TX)
static void test_mavlink() {
  uint8_t p[23] = {}, b[64] = {};
  float value = 17; memcpy(p, &value, 4);
  p[4] = MAV_SYSID; p[5] = MAV_COMPID;
  memcpy(p + 6, "RX_TGT_SYS", 10); p[22] = 1;
  mlrs_tx_mavcomp_set_enabled(true);
  uint8_t n = pack_v2(b, sizeof(b), MSG_PARAM_SET, 168, p, sizeof(p));
  assert(n == 35);
  b[10] ^= 1;
  mlrs_tx_mavcomp_ingest_uplink(b, n);
  assert(writes == 0 && forwards == 0);
  b[10] ^= 1;
  mlrs_tx_mavcomp_ingest_uplink(b, 4);
  mlrs_tx_mavcomp_ingest_uplink(b + 4, n - 4);
  assert(writes == 1 && last_idx == MLRS_P_RX_TGT_SYS && last_val == 17);

  value = std::numeric_limits<float>::quiet_NaN(); memcpy(p, &value, 4);
  n = pack_v2(b, sizeof(b), MSG_PARAM_SET, 168, p, sizeof(p));
  mlrs_tx_mavcomp_ingest_uplink(b, n);
  assert(writes == 1);

  value = 18; memcpy(p, &value, 4);
  n = pack_v2(b, sizeof(b), MSG_PARAM_SET, 168, p, sizeof(p));
  b[2] = 1; // A signed frame must not execute without verifying its signature.
  uint16_t crc = crc_oracle(b + 1, 9 + sizeof(p), 168);
  b[n - 2] = (uint8_t)crc; b[n - 1] = (uint8_t)(crc >> 8);
  memset(b + n, 0, 13);
  mlrs_tx_mavcomp_ingest_uplink(b, n + 13);
  assert(writes == 1 && forwards == 1);

  b[0] = 0xFE; b[1] = 23; b[2] = 1; b[3] = 255; b[4] = 190; b[5] = 23;
  memcpy(b + 6, p, 23);
  crc = crc_oracle(b + 1, 28, 168);
  b[29] = (uint8_t)crc; b[30] = (uint8_t)(crc >> 8);
  mlrs_tx_mavcomp_ingest_uplink(b, 31);
  assert(writes == 2 && last_val == 18);
  b[30] ^= 1;
  mlrs_tx_mavcomp_ingest_uplink(b, 31);
  assert(writes == 2);
  std::puts("PASS: actual MAVLink parser, v1/v2 CRC, chunking, NaN, and signed commands");
}
#endif

int main() {
  test_counters(); test_rc(); test_bind(); test_bind_loss_simulation(); test_retry();
#if defined(MLRS_TEST_TX)
  test_mavlink();
#endif
  return 0;
}
