#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include "../src/mlrs_ota/mlrs_protocol_core.h"
#include "../src/mlrs_ota/mlrs_mavlink_rc.h"
#include "../src/mlrs_ota/mlrs_mavlinkx.cpp"

static uint16_t crc(const uint8_t *p, unsigned n, uint8_t extra) {
  uint16_t c = 0xFFFF;
  for (unsigned i = 0; i <= n; ++i) {
    c ^= i == n ? extra : p[i];
    for (unsigned b = 0; b < 8; ++b) c = c & 1 ? (c >> 1) ^ 0x8408 : c >> 1;
  }
  return c;
}

static void test_rc16() {
  uint16_t ch[16]; uint8_t b[46];
  for (unsigned i = 0; i < 16; ++i) ch[i] = (uint16_t)(1000 + i * 50);
  mlrs_pack_rc_override16(b, 3, 42, 17, ch, false);
  assert(b[0] == 0xFD && b[1] == 34 && b[26] == 17 && b[27] == 0);
  assert(crc(b + 1, 43, 124) == (uint16_t)(b[44] | b[45] << 8));
  for (unsigned i = 0; i < 16; ++i) {
    const unsigned at = i < 8 ? 10 + i * 2 : 28 + (i - 8) * 2;
    assert((uint16_t)(b[at] | b[at + 1] << 8) == ch[i]);
  }
  mlrs_pack_rc_override16(b, 4, 42, 17, ch, true);
  for (unsigned i = 0; i < 16; ++i) {
    const unsigned at = i < 8 ? 10 + i * 2 : 28 + (i - 8) * 2;
    assert((uint16_t)(b[at] | b[at + 1] << 8) == (i < 8 ? 0 : 65534));
  }
  assert(crc(b + 1, 43, 124) == (uint16_t)(b[44] | b[45] << 8));
}

static void test_core() {
  uint8_t p[8]; assert(mlrs_pack_hello(p) == 8 && mlrs_check_hello(p, 8));
  p[1] ^= 1; assert(!mlrs_check_hello(p, 8)); p[1] ^= 1;
  p[3] = 0; assert(!mlrs_check_hello(p, 8));
  assert(!mlrs_check_hello(p, 7));
  mlrs_lq_window w = {};
  for (unsigned i = 0; i < 64; ++i) w.add(i < 51);
  assert(w.add(false) == 78);
  for (unsigned i = 0; i < 64; ++i) w.add(false);
  assert(w.add(false) == 0);
  for (unsigned i = 0; i < 64; ++i) w.add(true);
  assert(w.add(true) == 100);
  assert(mlrs_slot_timely(4999, 0, 20000));
  assert(!mlrs_slot_timely(5000, 0, 20000));
  assert(mlrs_slot_timely(200, UINT32_MAX - 100, 32000));
  assert(!mlrs_handset_fresh(100, 0));
  assert(mlrs_handset_fresh(599999, 100000));
  assert(!mlrs_handset_fresh(600000, 100000));
  assert(mlrs_handset_fresh(100, UINT32_MAX - 100));
  uint8_t cursor = 0;
  assert(mlrs_next_probe((1U << 2) | (1U << 4), 12, &cursor) == 2);
  assert(mlrs_next_probe((1U << 2) | (1U << 4), 12, &cursor) == 4);
  assert(mlrs_next_probe((1U << 2) | (1U << 4), 12, &cursor) == 2);
}

static void test_stream() {
  uint32_t random = 1;
  for (unsigned rate = 0; rate < 3; ++rate) {
    for (unsigned len = 0; len <= 255; ++len) {
      uint8_t in[267] = {}, out[287] = {}, air[64];
      in[0] = 0xFD; in[1] = (uint8_t)len; in[4] = 42;
      in[5] = 1; in[6] = 1; in[7] = 253;
      for (unsigned i = 0; i < len; ++i) {
        random = random * 1664525U + 1013904223U;
        in[10 + i] = len & 1 ? (uint8_t)(random >> 24) : 0;
      }
      const uint16_t c = crc(in + 1, 9 + len, 83);
      in[10 + len] = (uint8_t)c; in[11 + len] = c >> 8;
      mlrs_mavlinkx_init(); mlrs_mavlinkx_set_compression(true);
      for (unsigned i = 0; i < len + 12; ++i) mlrs_mavlinkx_ingest_mav(in + i, 1);
      uint8_t n;
      while ((n = mlrs_mavlinkx_take_air(air, (uint8_t)(17 + rate * 13))) != 0)
        mlrs_mavlinkx_ingest_air(air, n);
      unsigned got = 0;
      while ((n = mlrs_mavlinkx_take_mav(out + got, 31)) != 0) got += n;
      assert(got == len + 12 && memcmp(in, out, got) == 0);
    }
  }
  uint8_t b[46] = {}; uint16_t channels[16] = {};
  mlrs_pack_rc_override16(b, 1, 255, 1, channels, false);
  mlrs_mavlinkx_init();
  for (unsigned i = 0; i < 200; ++i) mlrs_mavlinkx_ingest_mav(b, sizeof(b));
  uint32_t air_drops, host_drops; uint16_t air_peak, host_peak;
  mlrs_mavlinkx_queue_stats(&air_drops, &host_drops, &air_peak, &host_peak);
  assert(air_drops > 0 && host_drops == 0 && air_peak <= 2047);
  uint8_t tmp[64]; uint8_t n;
  while ((n = mlrs_mavlinkx_take_air(tmp, sizeof(tmp))) != 0)
    mlrs_mavlinkx_ingest_air(tmp, n);
  while (mlrs_mavlinkx_take_mav(tmp, sizeof(tmp))) {}
  mlrs_mavlinkx_ingest_mav(b, sizeof(b));
  while ((n = mlrs_mavlinkx_take_air(tmp, sizeof(tmp))) != 0)
    mlrs_mavlinkx_ingest_air(tmp, n);
  assert(mlrs_mavlinkx_take_mav(tmp, sizeof(tmp)) == sizeof(b));
  assert(memcmp(tmp, b, sizeof(b)) == 0);
}

int main() {
  test_core(); test_rc16(); test_stream();
  puts("PASS: v4 negotiation, measured LQ, deadlines, RC freshness, and rotating probes");
  puts("PASS: MAVLink2 16-channel values, release semantics, and independent CRC");
  puts("PASS: 768 X4 round trips, all rates/lengths, fragmented input, overload recovery");
}
