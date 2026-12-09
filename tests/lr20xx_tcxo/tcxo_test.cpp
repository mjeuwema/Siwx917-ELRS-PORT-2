#include "../../src/elrs_cpp_lr2021/lib/LR1121Driver/lr20xx_tcxo_startup.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <vector>

static void check(bool condition, const char *message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
  }
}

struct Mock {
  // Golden SPI transactions derived independently from Rev. 2.2 section
  // 6.11.3. 10 ms = 320000 cycles, NOT 328 RTC cycles.
  std::vector<std::vector<uint8_t>> expected = {
      {0x01, 0x28, 0x00}, {0x01, 0x11},
      {0x01, 0x20, 0x00, 0x00, 0x04, 0xE2, 0x00},
      {0x01, 0x28, 0x01}, {0x01, 0x10}, {0x01, 0x28, 0x00}};
  std::vector<std::array<uint8_t, 6>> responses = {
      {0x04, 0x11, 0, 0, 0, 0}, {0x04, 0x11, 0, 0, 0, 0},
      {0x04, 0x11, 0, 0, 0, 0}, {0x04, 0x12, 0, 0, 0, 0},
      {0x06, 0x12, 0, 0, 0, 0}, {0x04, 0x11, 0, 0, 0, 0}};
  size_t writes = 0;
  size_t reads = 0;
  size_t waits = 0;
  int selected = 1;
  int failedWrite = -1;
  int failedRead = -1;
  int failedWait = -1;
  bool WaitOnBusy(int radio) {
    check(radio == selected, "BUSY checked on incorrect radio");
    return int(waits++) != failedWait;
  }
  bool WriteCommandFastRetry(uint16_t opcode, const uint8_t *payload,
                             uint8_t size, int radio) {
    check(radio == selected, "command sent to incorrect radio");
    std::vector<uint8_t> wire = {uint8_t(opcode >> 8), uint8_t(opcode)};
    if (size)
      wire.insert(wire.end(), payload, payload + size);
    check(writes < expected.size() && wire == expected[writes],
          "incorrect opcode, clock units, voltage, length or byte order");
    return int(writes++) != failedWrite;
  }
  bool ReadResponseChecked(uint8_t *buffer, uint8_t size, int radio) {
    check(radio == selected, "response read from incorrect radio");
    check(reads < responses.size(), "unexpected response read");
    check(size == (reads == 4 ? 4 : 6), "incorrect response length");
    std::copy_n(responses[reads].begin(), size, buffer);
    return int(reads++) != failedRead;
  }
};

int main() {
  unsigned scenarios = 0;
  lr20xx_tcxo::Result result;
  for (int radio : {1, 2}) {
    Mock transport;
    transport.selected = radio;
    std::vector<uint32_t> delays;
    check(lr20xx_tcxo::start(transport, radio, 10,
                           [&](uint32_t ms) { delays.push_back(ms); }, result),
          "valid clock startup failed");
    check(transport.writes == 6 && transport.reads == 6 &&
          delays == std::vector<uint32_t>{20}, "incomplete startup sequence");
    check(result.status == 0x0411 && result.errors == 0 &&
          result.failure == lr20xx_tcxo::Failure::None,
          "must return to RC with no startup errors");
    ++scenarios;
  }
  const auto noDelay = [](uint32_t) {};
  for (uint32_t delay : {0U, 1001U, 0xFFFFFFFFU}) {
    Mock transport;
    check(!lr20xx_tcxo::start(transport, 1, delay, noDelay, result) &&
          result.failure == lr20xx_tcxo::Failure::InvalidDelay &&
          transport.writes == 0, "invalid delay issued a command");
    ++scenarios;
  }
  for (int stage = 0; stage < 6; ++stage) {
    for (int fault = 0; fault < 3; ++fault) {
      Mock transport;
      if (fault == 0) transport.failedWait = stage;
      if (fault == 1) transport.failedWrite = stage;
      if (fault == 2) transport.failedRead = stage;
      check(!lr20xx_tcxo::start(transport, 1, 10, noDelay, result),
            "transport failure accepted");
      const auto expectedFailure = fault == 0 ? lr20xx_tcxo::Failure::Busy :
          fault == 1 ? lr20xx_tcxo::Failure::Write : lr20xx_tcxo::Failure::Read;
      check(result.failure == expectedFailure, "wrong transport diagnostic");
      check(transport.writes == size_t(stage + (fault != 0)),
            "startup continued after transport failure");
      ++scenarios;
    }
    for (uint8_t invalidStatus : {uint8_t(0), uint8_t(0xFF), uint8_t(0x02),
                                  uint8_t(0xF4)}) {
      Mock transport;
      transport.responses[stage][0] = invalidStatus;
      check(!lr20xx_tcxo::start(transport, 1, 10, noDelay, result) &&
            result.failure == lr20xx_tcxo::Failure::Status,
            "failed, invalid or floating SPI status accepted");
      check(transport.writes == size_t(stage + 1),
            "startup continued after bad status");
      ++scenarios;
    }
  }
  for (int stage : {3, 4, 5}) {
    Mock transport;
    transport.responses[stage][1] = 0; // SLEEP rather than required standby.
    check(!lr20xx_tcxo::start(transport, 1, 10, noDelay, result) &&
          result.failure == lr20xx_tcxo::Failure::Status, "wrong mode accepted");
    ++scenarios;
  }
  for (uint16_t errors : {uint16_t(1), uint16_t(0x20), uint16_t(0x1000)}) {
    Mock transport;
    transport.responses[4][2] = uint8_t(errors >> 8);
    transport.responses[4][3] = uint8_t(errors);
    check(!lr20xx_tcxo::start(transport, 1, 10, noDelay, result) &&
          result.failure == lr20xx_tcxo::Failure::Errors &&
          result.errors == errors && transport.writes == 5,
          "HF_XOSC or another startup fault accepted/cleared");
    ++scenarios;
  }
  // Wio-LR2021: the module's TCXO runs from VTCXO at 3.0 V (tune 6).
  for (int radio : {1, 2}) {
    Mock transport;
    transport.selected = radio;
    transport.expected[2][2] = 0x06;
    check(lr20xx_tcxo::start(transport, radio, 10, noDelay, result, 6) &&
          transport.writes == 6 && result.failure == lr20xx_tcxo::Failure::None,
          "3.0 V VTCXO startup failed or sent the wrong tune");
    ++scenarios;
  }
  for (uint8_t tune : {uint8_t(8), uint8_t(0xFF)}) {
    Mock transport;
    check(!lr20xx_tcxo::start(transport, 1, 10, noDelay, result, tune) &&
          result.failure == lr20xx_tcxo::Failure::InvalidTune &&
          transport.writes == 0, "invalid VTCXO tune issued a command");
    ++scenarios;
  }
  std::cout << "PASS: " << scenarios
            << " TCXO protocol/dual-radio/transport/fault scenarios\n";
}
