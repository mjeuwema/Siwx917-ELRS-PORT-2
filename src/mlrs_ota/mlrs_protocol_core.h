#pragma once

#include <stdint.h>
#include <string.h>

#define MLRS_AIR_HELLO 0x24
#define MLRS_PROTOCOL_VERSION 4U
// RC validity, bind recovery, X4, 16 channels, extended rates, FLRC frame lengths.
#define MLRS_PROTOCOL_FEATURES 0x0000003FU
#define MLRS_HELLO_LEN 8U

static inline uint8_t mlrs_pack_hello(uint8_t *p) {
  p[0] = MLRS_AIR_HELLO;
  p[1] = (uint8_t)MLRS_PROTOCOL_VERSION;
  p[2] = (uint8_t)(MLRS_PROTOCOL_VERSION >> 8);
  const uint32_t features = MLRS_PROTOCOL_FEATURES;
  for (uint8_t i = 0; i < 4; ++i) p[3 + i] = (uint8_t)(features >> (i * 8U));
  p[7] = 16;
  return MLRS_HELLO_LEN;
}

static inline bool mlrs_check_hello(const uint8_t *p, uint8_t n) {
  if (n != MLRS_HELLO_LEN || p[0] != MLRS_AIR_HELLO || p[7] != 16) return false;
  uint32_t features = 0;
  for (uint8_t i = 0; i < 4; ++i) features |= (uint32_t)p[3 + i] << (i * 8U);
  return (uint16_t)(p[1] | ((uint16_t)p[2] << 8)) == MLRS_PROTOCOL_VERSION &&
         (features & MLRS_PROTOCOL_FEATURES) == MLRS_PROTOCOL_FEATURES;
}

struct mlrs_lq_window {
  uint64_t received;
  uint8_t slots;
  uint8_t add(bool ok) {
    received = (received << 1) | (ok ? 1U : 0U);
    if (slots < 64) ++slots;
    uint64_t bits = received;
    uint8_t count = 0;
    while (bits) { bits &= bits - 1; ++count; }
    return (uint8_t)((100U * count + slots / 2U) / slots);
  }
};

static inline bool mlrs_slot_timely(uint32_t now, uint32_t deadline,
                                     uint32_t interval) {
  return (uint32_t)(now - deadline) < interval / 4U;
}

static inline bool mlrs_handset_fresh(uint32_t now, uint32_t last) {
  return last != 0 && (uint32_t)(now - last) < 500000U;
}

static inline uint8_t mlrs_next_probe(uint32_t mask, uint8_t count,
                                       uint8_t *cursor) {
  for (uint8_t n = 0; n < count; ++n) {
    *cursor = (uint8_t)((*cursor + 1U) % count);
    if (*cursor != 0 && (mask & (1UL << *cursor))) return *cursor;
  }
  return 0xFF;
}
