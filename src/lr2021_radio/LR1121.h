#pragma once

#include "LR1121_Regs.h"
#include "SX12xxDriverCommon.h"
#include "targets.h"

#ifdef PLATFORM_ESP8266
#include <cstdint>
#endif

#define RADIO_SNR_SCALE 4

typedef struct {
  uint8_t hardware;
  uint8_t type;
  uint16_t version;
} __attribute__((packed)) firmware_version_t;

typedef struct {
  uint16_t commandStatus;
  uint8_t crc;
  uint8_t codingRate;
  uint8_t packetLength;
  int8_t snrRaw;
  uint16_t rssiRaw;
  uint16_t signalRssiRaw;
  uint8_t detector;
  int32_t frequencyOffsetHz;
} lr2021_lora_packet_status_diag_t;

class BufferCodec {
public:
  virtual ~BufferCodec() {}
  virtual void encode(uint8_t *out, uint8_t *in, uint32_t len);
  virtual void decode(uint8_t *out, uint8_t *in, uint32_t len);
};

class LR1121Driver : public SX12xxDriverCommon {
public:
  static LR1121Driver *instance;

  ////////////////Configuration Functions/////////////
  LR1121Driver();
  bool Begin(uint32_t minimumFrequency, uint32_t maximumFrequency);
  void End();
  void SetTxIdleMode() {
    SetMode(LR1121_MODE_FS, SX12XX_Radio_All);
  }; // set Idle mode used when switching from RX to TX
  void Config(uint8_t bw, uint8_t sf, uint8_t cr, uint32_t freq,
              uint8_t PreambleLength, bool InvertIQ, uint8_t PayloadLength,
              bool setFSKModulation, uint8_t fskSyncWord1, uint8_t fskSyncWord2,
              SX12XX_Radio_Number_t radioNumber = SX12XX_Radio_All);
  // FLRC packets are fixed length, so a link whose two directions use
  // different frame sizes (mLRS large downlink) sets the length before each
  // transmit and each receive. Rewrites SetFlrcPacketParams only; the radio
  // must be in standby or FS. Safe from the radio ISR (fast SPI path).
  bool SetFlrcPayloadLength(uint8_t length,
                            SX12XX_Radio_Number_t radioNumber = SX12XX_Radio_All);
  // FLRC (LR2021): fixed-length packets, 32-bit sync word. bitrateBw/cr/
  // pulseShape/agcPreamble take the LR20XX_FLRC_* codes. crcSeed < 0: chip CRC
  // off (mLRS: its frames carry their own check); otherwise the 24-bit CRC
  // upstream ExpressLRS uses (polynomial 0x5D6DCB, init 0xFF:seed). Config()
  // returns the radio to LoRa/GFSK.
  void ConfigFlrc(uint8_t bitrateBw, uint8_t cr, uint8_t pulseShape,
                  uint32_t freq, uint8_t agcPreamble, uint32_t syncWord,
                  uint8_t PayloadLength,
                  SX12XX_Radio_Number_t radioNumber = SX12XX_Radio_All,
                  int32_t crcSeed = -1);
  // Upstream tx_main (RadioBandMod era) passes the rate's modulation. Without
  // this overload it converted silently to bool: LORA_2G4 (1) and LORA_DUAL (2)
  // became "FSK", so every 2.4 GHz LoRa and crossband rate went out as GFSK.
  // FLRC rows (the LR2021 rates appended by the build, indices 20..23) go to
  // ConfigFlrc() with upstream ExpressLRS's UID sync word and radio CRC.
  void Config(uint8_t bw, uint8_t sf, uint8_t cr, uint32_t freq,
              uint8_t PreambleLength, bool InvertIQ, uint8_t PayloadLength,
              RadioBandMod::Combined modulation, uint8_t fskSyncWord1,
              uint8_t fskSyncWord2,
              SX12XX_Radio_Number_t radioNumber = SX12XX_Radio_All);
  void SetFrequencyReg(uint32_t freq, SX12XX_Radio_Number_t radioNumber,
                       bool doRx = false, uint32_t rxTime = 0);
  void SetOutputPower(int8_t power, bool isSubGHz = true);
  bool HasPendingOutputPower() const;
  void CommitOutputPowerForNextTx();
  void startCWTest(uint32_t freq, SX12XX_Radio_Number_t radioNumber);

  bool GetFrequencyErrorbool(SX12XX_Radio_Number_t radioNumber);
  // bool FrequencyErrorAvailable() const { return modeSupportsFei &&
  // (LastPacketSNRRaw > 0); }
  bool FrequencyErrorAvailable() const { return false; }

  void TXnb(uint8_t *data, bool sendGeminiBuffer, uint8_t *dataGemini,
            SX12XX_Radio_Number_t radioNumber);
  void PrepareTxPayload(const uint8_t *data, uint8_t dataLength);
  bool LastTxStartSuccessful() const { return lastTxStartSuccessful; }
  void RXnb();
  void RXnbFromTxDone();
  bool TakeAutoRxAfterTxArmed();

  uint32_t GetIrqStatus(SX12XX_Radio_Number_t radioNumber);
  uint32_t PeekIrqStatus(SX12XX_Radio_Number_t radioNumber);
  void ClearIrqStatus(SX12XX_Radio_Number_t radioNumber);
  void ClearRxFifo(SX12XX_Radio_Number_t radioNumber);

  static void IsrCallback_1();
  static void IsrCallback_2();

  // For polling mode - call with pre-read IRQ status to avoid double-read
  static void IsrCallbackWithStatus(SX12XX_Radio_Number_t radioNumber,
                                    uint32_t irqStatus);

  void StartRssiInst(SX12XX_Radio_Number_t radioNumber);
  int8_t GetRssiInst(SX12XX_Radio_Number_t radioNumber);
  uint16_t GetErrors(SX12XX_Radio_Number_t radioNumber);
  uint8_t GetPacketType(SX12XX_Radio_Number_t radioNumber);
  void GetLoRaRxStats(SX12XX_Radio_Number_t radioNumber, uint16_t *pktRxTotal,
                      uint16_t *pktCrcError, uint16_t *headerCrcError,
                      uint16_t *headerValid, uint16_t *falseSync);
  void GetLoRaPacketStatusDiag(
      SX12XX_Radio_Number_t radioNumber,
      lr2021_lora_packet_status_diag_t *packetStatus);
  uint32_t
  GetLoRaCompatibilityConfigDiag(SX12XX_Radio_Number_t radioNumber);
  uint8_t GetLoRaSyncModeDiag() const { return lastLoRaSyncMode; }
  uint16_t GetLoRaSyncCommandStatusDiag() const {
    return lastLoRaSyncCommandStatus;
  }
  void GetGfskRxStats(SX12XX_Radio_Number_t radioNumber,
                      uint16_t *pktRxTotal, uint16_t *pktCrcError,
                      uint16_t *pktLenError, uint16_t *preambleDetected,
                      uint16_t *syncOk, uint16_t *syncFail,
                      uint16_t *timeout);
  void GetLastPacketStats();
  void CheckForSecondPacket();

  // Firmware update methods
  firmware_version_t
  GetFirmwareVersion(SX12XX_Radio_Number_t radioNumber,
                     uint16_t command = LR20XX_SYSTEM_GET_VERSION);
  int BeginUpdate(SX12XX_Radio_Number_t radioNumber, uint32_t expectedSize);
  int WriteUpdateBytes(const uint8_t *bytes, uint32_t size);
  int EndUpdate();

private:
  // constant used for no power change pending
  // must not be a valid power register value
  static const uint8_t PWRPENDING_NONE = 0x7f;

  // LR1121_RadioOperatingModes_t currOpmode;
  bool useFSK;
  bool useFLRC; // packet type FLRC (ConfigFlrc); useFSK is then false
  bool rxContinuousActive;
  bool rxFifoStageActive;
  volatile bool txInProgress;
  volatile uint32_t txArmDioSequence;  // radio 1 DIO edge count at TX arm
  volatile uint32_t txArmDioSequence2; // radio 2
  // Radios started by the current TXnb() that have not reported TX_DONE yet
  // (SX12XX_Radio_1 / _2 bits). See siw917_radio_timing.h.
  volatile uint8_t txPendingRadios;
  volatile bool lastTxStartSuccessful;
  volatile bool autoRxAfterTxArmed;
  bool modeSupportsFei;
  uint8_t pwrCurrentLF;
  uint8_t pwrPendingLF;
  uint8_t pwrCurrentHF; // HF = High Frequency
  uint8_t pwrPendingHF;
  bool pwrForceUpdate;
  bool radio1isSubGHz;
  bool radio2isSubGHz;
  uint8_t lastLoRaSyncMode;
  uint16_t lastLoRaSyncCommandStatus;
  uint32_t feCalFreqRadio1;
  uint32_t feCalFreqRadio2;
  enum { FE_CAL_CACHE_SIZE = 3 };
  uint16_t feCalWordsRadio1[FE_CAL_CACHE_SIZE];
  uint16_t feCalWordsRadio2[FE_CAL_CACHE_SIZE];
  uint8_t feCalWordCountRadio1;
  uint8_t feCalWordCountRadio2;
  lr11xx_RadioOperatingModes_t fallBackMode;
  BufferCodec *codec;

  volatile bool preparedTxValid = false;
  uint8_t preparedTxSourceLength = 0;
  WORD_ALIGNED_ATTR uint8_t preparedTxSource[16] = {};
  WORD_ALIGNED_ATTR uint8_t preparedTxEncoded[32] = {};

  // FIFO read: command phase + guard bytes + frame (mLRS large FLRC
  // downlink frames are 240 bytes).
  WORD_ALIGNED_ATTR uint8_t rx_buf[264] = {};
  WORD_ALIGNED_ATTR uint8_t rx2_buf[264] = {};

  bool CheckVersion(SX12XX_Radio_Number_t radioNumber);

  void SetMode(lr11xx_RadioOperatingModes_t OPmode,
               SX12XX_Radio_Number_t radioNumber);

  // LoRa functions
  void ConfigModParamsLoRa(uint8_t bw, uint8_t sf, uint8_t cr,
                           SX12XX_Radio_Number_t radioNumber);
  void SetPacketParamsLoRa(uint8_t PreambleLength,
                           lr11xx_RadioLoRaPacketLengthsModes_t HeaderType,
                           uint8_t PayloadLength, uint8_t InvertIQ,
                           SX12XX_Radio_Number_t radioNumber);
  void SetLoRaSyncWord(uint8_t syncWord, uint8_t sf,
                       SX12XX_Radio_Number_t radioNumber);
  void ConfigureLoRaRxDetector(uint8_t sf, uint8_t InvertIQ,
                               SX12XX_Radio_Number_t radioNumber);
  // FSK functions
  void ConfigModParamsFSK(uint32_t Bitrate, uint8_t BWF, uint32_t Fdev,
                          SX12XX_Radio_Number_t radioNumber);
  void SetPacketParamsFSK(uint8_t PreambleLength, uint8_t PayloadLength,
                          SX12XX_Radio_Number_t radioNumber);
  void SetFSKWhiteningParams(SX12XX_Radio_Number_t radioNumber);
  void SetFSKSyncWord(uint8_t fskSyncWord1, uint8_t fskSyncWord2,
                      SX12XX_Radio_Number_t radioNumber);

  void SetDioIrqParams();
  void ConfigureRxFifoHandoff(uint8_t payloadLength, bool enable,
                              SX12XX_Radio_Number_t radioNumber);
  void ClearRxFifoIrqFlags(uint8_t flags,
                           SX12XX_Radio_Number_t radioNumber);
  void SetDioFunctionIrq(SX12XX_Radio_Number_t radioNumber);
  void ConfigureHfFemSwitch(SX12XX_Radio_Number_t radioNumber);
  void SetRxTimeoutStopOnPreamble(bool stopOnPreamble,
                                  SX12XX_Radio_Number_t radioNumber);
  void SetRxPath(bool isSubGHz, SX12XX_Radio_Number_t radioNumber);
  uint8_t flrcAgcPreamble = 0; // last ConfigFlrc() packet settings, for
  bool flrcCrc24 = false;      // SetFlrcPayloadLength()
  void SetFlrcParams(uint8_t bitrateBw, uint8_t cr, uint8_t pulseShape,
                     uint8_t agcPreamble, uint32_t syncWord, int32_t crcSeed,
                     SX12XX_Radio_Number_t radioNumber);
  void ConfigureRegulatorMode(SX12XX_Radio_Number_t radioNumber);
  void CalibrateAll(SX12XX_Radio_Number_t radioNumber);
  bool CalibrateFrontEndDefaultSet(SX12XX_Radio_Number_t radioNumber,
                                   bool force = false);
  bool CalibrateFrontEndSubGhzBand(uint32_t regfreq,
                                   SX12XX_Radio_Number_t radioNumber);
  bool CalibrateFrontEndWords(const uint16_t *calWords, uint8_t count,
                              SX12XX_Radio_Number_t radioNumber,
                              bool force = false);
  bool CalibrateFrontEndForFrequency(uint32_t freqHz,
                                     SX12XX_Radio_Number_t radioNumber,
                                     bool force = false);
  bool CalibrateFrontEnd24GSet(SX12XX_Radio_Number_t radioNumber,
                               bool force = false);
  static uint16_t FrontEndCalWordForFrequency(uint32_t freqHz);
  bool HasFrontEndCalWord(uint16_t calWord,
                          SX12XX_Radio_Number_t radioNumber) const;
  bool HasFrontEndCalCoverage(uint16_t calWord,
                              SX12XX_Radio_Number_t radioNumber) const;
  void MarkFrontEndCalWord(uint16_t calWord,
                           SX12XX_Radio_Number_t radioNumber);
  void ResetFrontEndCalCache();
  void SeedFrontEndCalibrationRange(uint32_t minimumFrequency,
                                    uint32_t maximumFrequency,
                                    SX12XX_Radio_Number_t radioNumber);
  void ClearIrqStatusMask(uint32_t irqMask, SX12XX_Radio_Number_t radioNumber);
  void WriteRegMem32(uint32_t addr, uint32_t data,
                     SX12XX_Radio_Number_t radioNumber);
  void WriteRegMem32Block(uint32_t addr, const uint32_t *data, uint8_t words,
                          SX12XX_Radio_Number_t radioNumber);
  uint32_t ReadRegMem32(uint32_t addr, SX12XX_Radio_Number_t radioNumber);
  uint16_t ReadStatusWordDiag(SX12XX_Radio_Number_t radioNumber);
  void WriteRegMemMask32(uint32_t addr, uint32_t mask, uint32_t data,
                         SX12XX_Radio_Number_t radioNumber);
  bool LoadLr2021Pram(SX12XX_Radio_Number_t radioNumber);
  void ConfigureLoraSx1276Compatibility(uint8_t sf,
                                        SX12XX_Radio_Number_t radioNumber);

  static void IsrCallback(SX12XX_Radio_Number_t radioNumber);

  void DecodeRssiSnr(SX12XX_Radio_Number_t radioNumber, const uint8_t *buf);

  bool
  RXnbISR(SX12XX_Radio_Number_t radioNumber); // ISR for non-blocking RX routine
  void TXnbISR();                             // ISR for non-blocking TX routine
  void CommitOutputPower();
  void WriteOutputPower(uint8_t pwr, bool isSubGHz,
                        SX12XX_Radio_Number_t radioNumber);
  void SetPaConfig(bool isSubGHz, SX12XX_Radio_Number_t radioNumber);
};
