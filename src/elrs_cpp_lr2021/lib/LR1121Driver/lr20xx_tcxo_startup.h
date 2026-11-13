#pragma once

#include "LR20xx_Regs.h"

// LR20xx datasheet Rev. 2.2, sections 6.10 and 6.11.3. This is specifically
// the externally powered shared-clock circuit: VTCXO outputs remain separate
// and unloaded except for their local decoupling. Tune 0 selects 1.6 V on those
// unused outputs; it does NOT disable TCXO mode. The oscillator uses its own
// 3.3 V supply. A nonzero 32 MHz timeout enables the external clock input.
namespace lr20xx_tcxo {

enum class Failure : uint8_t { None, InvalidDelay, Busy, Write, Read, Status, Errors };

struct Result {
  Failure failure = Failure::None;
  uint16_t opcode = 0;
  uint16_t status = 0;
  uint16_t errors = 0xFFFFU; // Unread until a valid GetErrors response arrives.
};

inline bool statusMatches(const uint8_t *response, uint8_t commandStatus,
                          uint8_t chipMode) {
  // A zero-filled failed read or floating MISO must never count as success.
  return (response[0] & 0xF0U) == 0U &&
         ((response[0] >> 1) & 0x07U) == commandStatus &&
         (response[1] & 0x07U) == chipMode;
}

template <typename Transport, typename Radio, typename Delay>
bool start(Transport &transport, Radio radio, uint32_t startupMs,
           Delay delayMs, Result &result) {
  result = Result{};
  // Bound the host delay and prevent conversion overflow. Zero disables TCXO
  // mode and is therefore not a valid setting for this circuit.
  if (startupMs == 0U || startupMs > 1000U) {
    result.failure = Failure::InvalidDelay;
    return false;
  }

  const auto writeChecked = [&](uint16_t opcode, const uint8_t *payload,
                                uint8_t size, uint8_t expectedMode,
                                uint32_t settleMs) -> bool {
    result.opcode = opcode;
    if (!transport.WaitOnBusy(radio)) {
      result.failure = Failure::Busy;
      return false;
    }
    if (!transport.WriteCommandFastRetry(opcode, payload, size, radio)) {
      result.failure = Failure::Write;
      return false;
    }
    if (settleMs != 0U)
      delayMs(settleMs);
    // A NOP read after a write-only command returns status + IRQ. Sending a
    // separate GetStatus opcode here is unnecessary (Semtech driver API).
    uint8_t response[6] = {};
    if (!transport.ReadResponseChecked(response, sizeof(response), radio)) {
      result.failure = Failure::Read;
      return false;
    }
    result.status = (uint16_t(response[0]) << 8) | response[1];
    if (!statusMatches(response, 2U /* CMD_OK */, expectedMode)) {
      result.failure = Failure::Status;
      return false;
    }
    return true;
  };

  const uint8_t standbyRc = 0;
  const uint8_t standbyXosc = 1;
  const uint32_t ticks = startupMs * (LR20XX_XTAL_FREQ / 1000U);
  const uint8_t tcxo[5] = {0 /* unused VTCXO: 1.6 V */,
                          uint8_t(ticks >> 24), uint8_t(ticks >> 16),
                          uint8_t(ticks >> 8), uint8_t(ticks)};

  if (!writeChecked(LR20XX_SYSTEM_SET_STANDBY, &standbyRc, 1U, 1U, 0U) ||
      !writeChecked(LR20XX_SYSTEM_CLEAR_ERRORS, nullptr, 0U, 1U, 0U) ||
      !writeChecked(LR20XX_SYSTEM_SET_TCXO_MODE, tcxo, sizeof(tcxo), 1U, 0U) ||
      // Before RC calibration Semtech allows the gate delay to take twice the
      // programmed duration. Also ensures the separately powered TCXO settles.
      !writeChecked(LR20XX_SYSTEM_SET_STANDBY, &standbyXosc, 1U, 2U,
                    2U * startupMs))
    return false;

  result.opcode = LR20XX_SYSTEM_GET_ERRORS;
  if (!transport.WaitOnBusy(radio)) {
    result.failure = Failure::Busy;
    return false;
  }
  if (!transport.WriteCommandFastRetry(result.opcode, nullptr, 0U, radio)) {
    result.failure = Failure::Write;
    return false;
  }
  uint8_t response[4] = {};
  if (!transport.ReadResponseChecked(response, sizeof(response), radio)) {
    result.failure = Failure::Read;
    return false;
  }
  result.status = (uint16_t(response[0]) << 8) | response[1];
  if (!statusMatches(response, 3U /* CMD_DAT */, 2U /* STDBY_XOSC */)) {
    result.failure = Failure::Status;
    return false;
  }
  result.errors = (uint16_t(response[2]) << 8) | response[3];
  if (result.errors != 0U) {
    // Includes bit 0: HF_XOSC_START_ERR. Do not silently clear startup faults.
    result.failure = Failure::Errors;
    return false;
  }

  // The caller configures the regulator next, which requires STDBY_RC.
  return writeChecked(LR20XX_SYSTEM_SET_STANDBY, &standbyRc, 1U, 1U, 0U);
}

} // namespace lr20xx_tcxo
