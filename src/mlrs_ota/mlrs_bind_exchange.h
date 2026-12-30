#pragma once

#include <stdint.h>
#include <string.h>

#define MLRS_AIR_BIND_CHANGE 0x23
enum { MLRS_BIND_IDLE, MLRS_BIND_PREPARE, MLRS_BIND_READY, MLRS_BIND_COMMIT,
       MLRS_BIND_ACK, MLRS_BIND_PROBE, MLRS_BIND_CONFIRM, MLRS_BIND_DONE };
enum { MLRS_BIND_WAIT, MLRS_BIND_SWITCH, MLRS_BIND_ABORT,
       MLRS_BIND_ROLLBACK, MLRS_BIND_STORE };

struct mlrs_bind_exchange {
  uint8_t phase;
  char phrase[7];
  uint32_t deadline;
  bool armed;
  bool finished;
};

static inline bool mlrs_bind_begin(mlrs_bind_exchange *s, const char phrase[7],
                                     uint32_t now) {
  if (s->phase != MLRS_BIND_IDLE) {
    return false;
  }
  memcpy(s->phrase, phrase, 7);
  s->phase = MLRS_BIND_PREPARE;
  s->deadline = now + 5000U;
  s->armed = false;
  s->finished = false;
  return true;
}

static inline bool mlrs_bind_trial(const mlrs_bind_exchange *s) {
  return s->phase >= MLRS_BIND_PROBE;
}

static inline bool mlrs_bind_receive(mlrs_bind_exchange *s, bool tx,
                                       const uint8_t *p, uint8_t n, uint32_t now) {
  if (n != 10 || p[0] != MLRS_AIR_BIND_CHANGE) {
    return false;
  }
  const uint8_t phase = p[1];
  if (!tx && phase == MLRS_BIND_PREPARE && s->phase == MLRS_BIND_IDLE) {
    memcpy(s->phrase, p + 2, 6);
    s->phrase[6] = 0;
    s->phase = MLRS_BIND_READY;
    s->deadline = now + 5000U;
    s->armed = false;
    s->finished = false;
    return true;
  }
  if (s->phase == MLRS_BIND_IDLE || memcmp(s->phrase, p + 2, 6) != 0) {
    return false;
  }
  if (tx && phase == MLRS_BIND_READY && s->phase == MLRS_BIND_PREPARE) {
    s->phase = MLRS_BIND_COMMIT;
    s->deadline = now + 2000U;
    return true;
  }
  if (!tx && phase == MLRS_BIND_COMMIT &&
      (s->phase == MLRS_BIND_READY || s->phase == MLRS_BIND_ACK)) {
    const uint16_t remaining = (uint16_t)(p[8] | ((uint16_t)p[9] << 8));
    if (remaining == 0 || remaining > 2000U) {
      return false;
    }
    s->phase = MLRS_BIND_ACK;
    s->deadline = now + remaining;
    return true;
  }
  if (tx && phase == MLRS_BIND_ACK && s->phase == MLRS_BIND_COMMIT) {
    s->armed = true;
    return true;
  }
  if (tx && phase == MLRS_BIND_PROBE &&
      (s->phase == MLRS_BIND_PROBE || s->phase == MLRS_BIND_CONFIRM)) {
    s->phase = MLRS_BIND_CONFIRM;
    return true;
  }
  if (!tx && phase == MLRS_BIND_CONFIRM &&
      (s->phase == MLRS_BIND_PROBE || s->phase == MLRS_BIND_DONE)) {
    s->phase = MLRS_BIND_DONE;
    return true;
  }
  if (tx && phase == MLRS_BIND_DONE && s->phase == MLRS_BIND_CONFIRM) {
    s->finished = true;
    return true;
  }
  return false;
}

static inline uint8_t mlrs_bind_packet(const mlrs_bind_exchange *s,
                                         uint32_t now, uint8_t p[10]) {
  if (s->phase == MLRS_BIND_IDLE) {
    return 0;
  }
  memset(p, 0, 10);
  p[0] = MLRS_AIR_BIND_CHANGE;
  p[1] = s->phase;
  memcpy(p + 2, s->phrase, 6);
  if (s->phase == MLRS_BIND_COMMIT && (int32_t)(s->deadline - now) > 0) {
    const uint16_t remaining = (uint16_t)(s->deadline - now);
    p[8] = (uint8_t)remaining;
    p[9] = (uint8_t)(remaining >> 8);
  }
  return 10;
}

static inline uint8_t mlrs_bind_action(mlrs_bind_exchange *s, bool tx,
                                         uint32_t now) {
  if (s->phase == MLRS_BIND_IDLE) {
    return MLRS_BIND_WAIT;
  }
  if (s->finished) {
    return MLRS_BIND_STORE;
  }
  if ((int32_t)(now - s->deadline) < 0) {
    return MLRS_BIND_WAIT;
  }
  if (s->phase == MLRS_BIND_ACK ||
      (tx && s->phase == MLRS_BIND_COMMIT && s->armed)) {
    s->phase = MLRS_BIND_PROBE;
    s->deadline = now + 5000U;
    return MLRS_BIND_SWITCH;
  }
  return mlrs_bind_trial(s) ? MLRS_BIND_ROLLBACK : MLRS_BIND_ABORT;
}
