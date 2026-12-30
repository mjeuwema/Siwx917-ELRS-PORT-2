#pragma once

#include <stdint.h>

static inline bool mlrs_counter_reservation(uint32_t next, uint32_t block,
                                             uint32_t *end) {
  if (next == 0 || next == UINT32_MAX || block == 0) {
    return false;
  }
  *end = (block > UINT32_MAX - next) ? UINT32_MAX : next + block;
  return true;
}

static inline bool mlrs_counter_take(uint32_t *next, uint32_t end,
                                      uint32_t *counter) {
  if (*next == 0 || *next >= end) {
    return false;
  }
  *counter = (*next)++;
  return true;
}

static inline bool mlrs_rc_fresh(bool active, bool connected, bool have_rc,
                                  uint32_t last_rc, uint32_t now) {
  return active && connected && have_rc && (uint32_t)(now - last_rc) < 500U;
}
