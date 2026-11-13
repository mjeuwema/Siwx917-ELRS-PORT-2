#pragma once

#include "LR1121.h"
#include "LR1121_Regs.h"

class LR1121Hal {
public:
  static LR1121Hal *instance;

  LR1121Hal();

  void init();
  void end();
  void reset(bool bootloader = false);

  void WriteCommand(uint16_t opcode, SX12XX_Radio_Number_t radioNumber);
  void WriteCommand(uint16_t opcode, uint8_t *buffer, uint8_t size,
                    SX12XX_Radio_Number_t radioNumber);
  bool WriteCommandFastRetry(uint16_t opcode, const uint8_t *buffer,
                             uint8_t size,
                             SX12XX_Radio_Number_t radioNumber);

  void ReadCommand(uint8_t *buffer, uint8_t size,
                   SX12XX_Radio_Number_t radioNumber);

  // Startup-only read with explicit transport failure reporting. No opcode is
  // inferred from buffer contents and BUSY timeout is never ignored.
  bool ReadResponseChecked(uint8_t *buffer, uint8_t size,
                           SX12XX_Radio_Number_t radioNumber);

  bool WaitOnBusy(SX12XX_Radio_Number_t radioNumber);

  static void dioISR_1();
  static void dioISR_2();
  static void handleDeferredISR(); // Poll from main loop (SPI-safe)
  void (*IsrCallback_1)();
  void (*IsrCallback_2)();

private:
};

extern volatile uint32_t isr_1_total_count;
extern volatile bool isr_1_pending;
extern volatile bool isr_2_pending;
