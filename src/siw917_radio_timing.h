#pragma once

/* Small pieces of dual-radio timing logic, kept free of driver types so the
 * host test (tests/radio_timing) can compile them as they are.
 *
 * 1. TX_DONE gate. With two radios transmitting (Gemini), the slot is over
 *    when BOTH have finished. Re-arming receive at the first TX_DONE sends
 *    SetRx to a radio that is still on air and cuts its packet short. The
 *    driver records which radios it started and completes the slot only when
 *    the last of them reports TX_DONE. The same record tells the fast TX_DONE
 *    path (which does not read the IRQ status) whether the radio that raised
 *    the DIO edge is transmitting at all.
 *
 * 2. SYNC de-duplication. Both radios hear the same SYNC packet. Each copy is
 *    processed on its own, and the timer can tick between them, so the second
 *    copy looked like a nonce mismatch and set the nonce back one slot. A SYNC
 *    with the nonce and FHSS index just handled is the same packet again.
 */

#include <stdbool.h>
#include <stdint.h>

#if defined(__GNUC__)
#define SIW917_RADIO_TIMING_INLINE static inline __attribute__((always_inline))
#else
#define SIW917_RADIO_TIMING_INLINE static inline
#endif

/* ---- TX_DONE gate ------------------------------------------------------ */

/* Radio bits as in SX12XX_Radio_Number_t: radio 1 = 0x01, radio 2 = 0x02. */
#define SIW917_TX_GATE_RADIO_1 0x01U
#define SIW917_TX_GATE_RADIO_2 0x02U

typedef enum {
  /* This radio was not started by the tracked TX: caller keeps its old
   * behaviour (complete at once). */
  SIW917_TX_GATE_UNTRACKED = 0,
  /* TX_DONE noted; another radio is still transmitting. Do not complete. */
  SIW917_TX_GATE_WAIT = 1,
  /* Last transmitting radio finished: complete the slot. */
  SIW917_TX_GATE_COMPLETE = 2,
} siw917_tx_gate_result_t;

/* Radios a TXnb() call starts. `requested` is the radio mask it was asked
 * for; a single-radio board only ever has radio 1. */
SIW917_RADIO_TIMING_INLINE uint8_t siw917_tx_gate_mask(uint8_t requested,
                                                       bool dualRadioBoard) {
  uint8_t mask = (uint8_t)(requested &
                           (SIW917_TX_GATE_RADIO_1 | SIW917_TX_GATE_RADIO_2));
  if (!dualRadioBoard) {
    mask = (mask != 0U) ? SIW917_TX_GATE_RADIO_1 : 0U;
  }
  return mask;
}

/* True when `radioBit` is one of the radios still transmitting. */
SIW917_RADIO_TIMING_INLINE bool
siw917_tx_gate_is_pending(const volatile uint8_t *pending, uint8_t radioBit) {
  return (*pending & radioBit) != 0U;
}

/* Note TX_DONE from `radioBit`. Runs in the radio ISR; TXnb() only writes
 * `pending` before it issues SetTx, so the two do not interleave. */
SIW917_RADIO_TIMING_INLINE siw917_tx_gate_result_t
siw917_tx_gate_done(volatile uint8_t *pending, uint8_t radioBit) {
  const uint8_t before = *pending;
  if ((before & radioBit) == 0U) {
    return SIW917_TX_GATE_UNTRACKED;
  }
  const uint8_t after = (uint8_t)(before & (uint8_t)~radioBit);
  *pending = after;
  return (after == 0U) ? SIW917_TX_GATE_COMPLETE : SIW917_TX_GATE_WAIT;
}

/* ---- SYNC de-duplication ----------------------------------------------- */

typedef struct {
  bool valid;
  uint8_t nonce;
  uint8_t fhssIndex;
  uint32_t timeUs;
} siw917_sync_dedupe_t;

/* The TX's nonce advances every packet, so one nonce comes round again only
 * after 256 packet intervals. Eight intervals covers the second radio's copy
 * being handled late and is far short of a genuine repeat. */
#define SIW917_SYNC_DEDUPE_INTERVALS 8U

/* Returns true when this SYNC is the one already handled (the other radio's
 * copy). Otherwise remembers it and returns false. Unsigned subtraction
 * keeps the comparison right across the 32-bit microsecond wrap. */
SIW917_RADIO_TIMING_INLINE bool
siw917_sync_dedupe_check(siw917_sync_dedupe_t *state, uint8_t nonce,
                         uint8_t fhssIndex, uint32_t nowUs,
                         uint32_t packetIntervalUs) {
  const uint32_t windowUs = packetIntervalUs * SIW917_SYNC_DEDUPE_INTERVALS;
  if (state->valid && state->nonce == nonce &&
      state->fhssIndex == fhssIndex &&
      (uint32_t)(nowUs - state->timeUs) < windowUs) {
    return true;
  }
  state->valid = true;
  state->nonce = nonce;
  state->fhssIndex = fhssIndex;
  state->timeUs = nowUs;
  return false;
}
