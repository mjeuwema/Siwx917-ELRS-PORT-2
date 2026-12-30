#pragma once

#include <stdint.h>
#include <string.h>

static inline void mlrs_pack_rc_override16(uint8_t buf[46], uint8_t seq,
                                           uint8_t source, uint8_t target,
                                           const uint16_t channels[16], bool release) {
  memset(buf, 0, 46);
  buf[0] = 0xFD; buf[1] = 34; buf[4] = seq;
  buf[5] = source; buf[6] = 190; buf[7] = 70;
  for (uint8_t i = 0; i < 16; ++i) {
    const uint16_t v = release ? (i < 8 ? 0U : 65534U) : channels[i];
    const uint8_t at = (uint8_t)(i < 8 ? 10U + i * 2U : 28U + (i - 8U) * 2U);
    buf[at] = (uint8_t)v; buf[at + 1] = (uint8_t)(v >> 8);
  }
  buf[26] = target;
  uint16_t crc = 0xFFFF;
  for (uint8_t i = 1; i < 45; ++i) {
    const uint8_t byte = i == 44 ? 124 : buf[i];
    uint8_t tmp = byte ^ (uint8_t)crc;
    tmp ^= (uint8_t)(tmp << 4);
    crc = (uint16_t)((crc >> 8) ^ (tmp << 8) ^ (tmp << 3) ^ (tmp >> 4));
  }
  buf[44] = (uint8_t)crc; buf[45] = (uint8_t)(crc >> 8);
}

static inline void mlrs_pack_rc_override(uint8_t buf[26], uint8_t seq,
                                         uint8_t source, uint8_t target,
                                         const uint16_t channels[8]) {
  buf[0] = 0xFE;
  buf[1] = 18;
  buf[2] = seq;
  buf[3] = source;
  buf[4] = 190;
  buf[5] = 70;
  for (uint8_t i = 0; i < 8; ++i) {
    buf[6U + i * 2U] = (uint8_t)channels[i];
    buf[7U + i * 2U] = (uint8_t)(channels[i] >> 8);
  }
  buf[22] = target;
  buf[23] = 0; // All components of the configured target system.
  uint16_t crc = 0xFFFF;
  for (uint8_t i = 1; i < 25; ++i) {
    const uint8_t byte = (i == 24) ? 124 : buf[i];
    uint8_t tmp = byte ^ (uint8_t)crc;
    tmp ^= (uint8_t)(tmp << 4);
    crc = (uint16_t)((crc >> 8) ^ (tmp << 8) ^ (tmp << 3) ^ (tmp >> 4));
  }
  buf[24] = (uint8_t)crc;
  buf[25] = (uint8_t)(crc >> 8);
}
