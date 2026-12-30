#include "mlrs_ota.h"
#include "mlrs_key_store.h"
#include "mlrs_aes_gcm.h"
#include "mlrs_bind.h"
#include "mlrs_bind_exchange.h"
#include "mlrs_protocol_core.h"
#include "mlrs_safety.h"
#include "mlrs_mbridge_params.h"
#include "mlrs_mavlinkx.h"

#include "Arduino.h"
#include "em_device.h" /* CMSIS primask */
#include "hardware.h"
#include "FHSS.h"
#include "siw917_elrs_timing.h"
#include "LR1121.h"
#include "LR1121_Regs.h"
#if MLRS_HAVE_FLRC
#include "LR20xx_Regs.h"
#endif
#include "siw917_fhss_wide.h"
#include "common.h"
#include "crsf_protocol.h"
#include "device.h"
#include "hwTimer.h"
#include "OTA.h"
#include "options.h"

#include <stdio.h>
#include <string.h>

extern "C" {
#include "elrs_config.h"
bool lr1121_elrs_calib_image(uint32_t freq_min, uint32_t freq_max);
}

extern LR1121Driver Radio;
extern uint8_t UID[UID_LEN];
extern uint32_t ChannelData[CRSF_NUM_CHANNELS];
extern expresslrs_mod_settings_s *ExpressLRS_currAirRate_Modparams;

#if defined(SIW917_ELRS_TARGET_TX) || defined(TARGET_TX)
#define MLRS_OTA_IS_TX 1
#include "CRSFRouter.h"
#include "TXOTAConnector.h"
#include "mlrs_mbridge.h"
#include "mlrs_tx_mav_component.h"
#ifndef MinPower
#define MinPower PWR_10mW
#define MaxPower PWR_100mW
#endif
#include "POWERMGNT.h"
#include "config.h"
#include "handset.h"
#include "stubborn_sender.h"
extern StubbornSender DataUlSender;
extern CRSFRouter crsfRouter;
extern TXOTAConnector otaConnector;
extern "C" {
#include "siw917_mavlink_wifi.h"
}
extern "C" void siw917_tx_note_mlrs_downlink(uint8_t lq, int8_t rssi, int8_t snr);
extern "C" void siw917_tx_note_mlrs_link_lost(void);
extern "C" void siw917_tx_publish_mlrs_linkstats(void);
#if defined(SIW917_ELRS_USE_UPSTREAM_TX_MAIN)
// Same counters tx_main.cpp uses for a rate/model change. A cold RX only
// locks from PACKET_TYPE_SYNC on the FHSS sync channel.
extern volatile uint8_t syncSpamCounter;
extern volatile uint8_t syncSpamCounterAfterRateChange;
extern uint32_t SyncPacketLastSent;
extern volatile bool busyTransmitting;
#endif
#else
#define MLRS_OTA_IS_TX 0
#include "mlrs_mbridge_params.h"
extern "C" {
void elrs_cpp_request_wifi_mode(void);
void elrs_enter_binding_mode(void);
int elrs_config_save_with_rf_rearm(void);
int elrs_config_save(void);
void elrs_apply_bind_storage_change(uint8_t bindStorage);
void siw917_rx_set_model_match_id(uint8_t modelId);
void siw917_rx_set_force_telemetry_off(uint8_t forceOff);
void ble_remote_id_service_set_enabled(bool enabled);
int ble_remote_id_service_start(bool enabled);
}
#endif

extern elrsLinkStatistics_t linkStats;
extern bool connectionHasModelMatch;
#if !MLRS_OTA_IS_TX
extern uint8_t uplinkLQ;
#endif

#undef PACKED
#define PACKED(__Declaration__) __Declaration__ __attribute__((packed))

#define FRAME_TX_RX_LEN 99
#define FRAME_TX_RCDATA1_LEN 6
#define FRAME_TX_RCDATA2_LEN 10
#define FRAME_TX_PAYLOAD_LEN 52
#define FRAME_RX_PAYLOAD_LEN 70
/* Large downlink frame on the FLRC rates (LR2021): the 99-byte uplink stays,
 * the receiver's reply grows. Frame = 11 header + payload + 16 tag + 2 CRC.
 *   sub-GHz FLRC (CR 3/4): 211 payload, 240-byte frame
 *   2.4 GHz FLRC111 (CR 1/2): 131 payload, 160-byte frame
 * Both are about 4.1 ms on air at 650 kbps, which with the uplink fits a 9 ms
 * slot (10.2 ms at 260 kbps in FLRC50's 20 ms slot). */
#define FRAME_RX_PAYLOAD_MAX 211
#define FRAME_RX_PAYLOAD_FLRC_24 131
#define FRAME_RX_LEN_MAX (FRAME_RX_AAD_LEN + FRAME_RX_PAYLOAD_MAX + FRAME_GCM_TAG_LEN + 2)
#define FRAME_TX_AAD_LEN 13
#define FRAME_RX_AAD_LEN 11
#define FRAME_TX_SEAL_LEN (FRAME_TX_RCDATA1_LEN + FRAME_TX_RCDATA2_LEN + FRAME_TX_PAYLOAD_LEN)
#define FRAME_GCM_TAG_LEN 16
#define MLRS_CTRL_REFRESH_MS 1000
#define MLRS_OVERLAY_ID "gemini-unified-v4"
#define MLRS_MUX_MAGIC 0x5A
#define MLRS_HOP_WIN 32
#define MLRS_HOP_MIN_VIS 16
#define MLRS_HOP_FAIL_PCT 80
#define MLRS_HOP_CLEAR_OK 2
#define MLRS_HOP_MAX_SKIP 6
#define MLRS_HOP_SCORE_LQ 90
#define MLRS_GCM_CTR_BOOT_GAP 1024U
/*
 * AES-GCM IV counters (both directions, 48-bit logical).
 *
 * The wire carries the low 32 bits (pkt_counter); bits 32..47 go in IV bytes
 * 5..6 and the receiver estimates them from its highest accepted counter
 * (SRTP-style rollover). Until a counter passes 2^32 the IV and wire format
 * are exactly the original ones.
 *
 * Never transmit a counter at or past g_send_limit, the reservation that has
 * been written to flash. Each save reserves 2^24 counters (~93 h at 50 Hz);
 * the loop renews 2^16 before the limit, so a session never needs a flash
 * write in practice and a power-off can never restart below a used counter.
 */
#define MLRS_GCM_CTR_RESERVE (1ULL << 24)
#define MLRS_GCM_CTR_RENEW_MARGIN (1ULL << 16)
#define MLRS_GCM_CTR_MAX ((1ULL << 48) - 1ULL)
#define MLRS_GCM_CTR_RETRY_MS 5000U
#define FHSS_MAX_HOPS 25
#define FHSS_NUM_915 25
#define FHSS_BIND_CH_915 19
/* 1 MHz plan for the 740 kHz wide 915 MHz FLRC rate: 903.0 .. 926.0 MHz, 24
 * channels (the ELRS wide plan's grid), 915.0 MHz kept out as bind channel.
 * 18 hops leave room for the "not next to the last channel" rule. */
#define FHSS_LIST_915_WIDE_LEN 24
#define FHSS_BIND_CH_915_WIDE 12
#define FHSS_NUM_915_WIDE 18
#define FHSS_LIST_24_LEN 80
#define FHSS_BIND_CH_24 46
#define MLRS_SWITCH_CMD 0xE1
#define MLRS_RATE_CMD 0xE2
#define MLRS_BAND_CMD 0xE3
#define MLRS_ANNOUNCE_MIN_MS 4000
#define MLRS_RX_SCAN_MS 5000
#define MLRS_LOST_MS 2000

typedef struct {
  uint32_t interval_us;
  uint8_t bw;
  uint8_t sf;
  uint8_t cr;
  uint8_t preamble;
  uint8_t modem; /* MLRS_MODEM_*; FLRC rows: bw = bitrate_bw, sf = pulse
                  * shape, cr = coding rate, preamble = AGC preamble code */
  uint8_t hop_count;
  int8_t sens_dbm; /* receiver sensitivity, for TX dynamic power */
  const char *name;
} mlrs_rate_cfg_t;

enum { MLRS_MODEM_LORA = 0, MLRS_MODEM_FSK = 1, MLRS_MODEM_FLRC = 2 };

static const mlrs_rate_cfg_t kRates[MLRS_BAND_COUNT][MLRS_RATE_COUNT] = {
    {
        {32000, LR11XX_RADIO_LORA_BW_500, LR11XX_RADIO_LORA_SF5,
         LR11XX_RADIO_LORA_CR_4_5, 12, MLRS_MODEM_LORA, 25, -112, "31Hz"},
        {53000, LR11XX_RADIO_LORA_BW_500, LR11XX_RADIO_LORA_SF6,
         LR11XX_RADIO_LORA_CR_4_5, 12, MLRS_MODEM_LORA, 25, -117, "19Hz"},
#if MLRS_HAVE_FLRC
        /* LR2021 sub-GHz FLRC in place of FSK50: 260 kbps (307 kHz), CR 3/4:
         * -111 dBm (DS Table 3-12), 99 bytes in about 4.4 ms on air. 50 Hz
         * like FSK50 (-105 dBm), with LoRa SF5's range. */
        {20000, LR20XX_FLRC_BR_260_BW_307, LR20XX_FLRC_PULSE_BT_0_5,
         LR20XX_FLRC_CR_3_4, LR20XX_FLRC_AGC_PREAMBLE_32_BITS, MLRS_MODEM_FLRC,
         25, -111, "FLRC50"},
        /* 650 kbps (740 kHz), CR 3/4: -107 dBm (DS Table 3-12), 99 bytes in
         * about 1.8 ms on air; 9 ms slots as 2.4 GHz FLRC111. Wider than the
         * 600 kHz channel spacing (neighbouring channels overlap; one link
         * uses one at a time). US rules: see docs, "wide sub-GHz FLRC". */
        {9000, LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_0_5,
         LR20XX_FLRC_CR_3_4, LR20XX_FLRC_AGC_PREAMBLE_32_BITS, MLRS_MODEM_FLRC,
         FHSS_NUM_915_WIDE, -107, "FLRC111"},
        {32000, LR20XX_LORA_BW_1000, LR11XX_RADIO_LORA_SF5,
         LR11XX_RADIO_LORA_CR_4_5, 12, MLRS_MODEM_LORA, FHSS_NUM_915_WIDE,
         -108, "31Hz/1MHz"},
#else
        /* ELRS Config FSK: bw*10k=bitrate, sf=GFSK BW, cr*1k=fdev. */
        {20000, 10, LR11XX_RADIO_GFSK_BW_312000, 50, 16, MLRS_MODEM_FSK, 25,
         -105, "FSK50"},
#endif
    },
    {
        {20000, LR11XX_RADIO_LORA_BW_800, LR11XX_RADIO_LORA_SF5,
         LR11XX_RADIO_LORA_CR_LI_4_5, 12, MLRS_MODEM_LORA, 24, -105, "50Hz"},
        {32000, LR11XX_RADIO_LORA_BW_800, LR11XX_RADIO_LORA_SF6,
         LR11XX_RADIO_LORA_CR_LI_4_5, 12, MLRS_MODEM_LORA, 18, -108, "31Hz"},
        {53000, LR11XX_RADIO_LORA_BW_800, LR11XX_RADIO_LORA_SF7,
         LR11XX_RADIO_LORA_CR_LI_4_5, 12, MLRS_MODEM_LORA, 12, -112, "19Hz"},
#if MLRS_HAVE_FLRC
        /* Stock mLRS FLRC_111HZ (SX1280): 650 kbps, CR 1/2, 32-bit AGC
         * preamble and sync, fixed length, chip CRC off; mLRS gives -104 dBm.
         * 99 bytes in about 2.6 ms on air; 9 ms slots, tlm every other slot. */
        {9000, LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_0_5,
         LR20XX_FLRC_CR_1_2, LR20XX_FLRC_AGC_PREAMBLE_32_BITS, MLRS_MODEM_FLRC,
         24, -104, "FLRC111"},
        {20000, LR20XX_LORA_BW_1000, LR11XX_RADIO_LORA_SF5,
         LR11XX_RADIO_LORA_CR_LI_4_5, 12, MLRS_MODEM_LORA, 24, -104, "50Hz/1MHz"},
#endif
    },
};

enum {
  FRAME_TYPE_TX = 0x00,
  FRAME_TYPE_RX = 0x01,
  FRAME_TYPE_TX_RX_CMD = 0x02,
};

PACKED(typedef struct {
  uint32_t seq_no : 3;
  uint32_t ack : 1;
  uint32_t frame_type : 4;
  uint32_t antenna : 1;
  uint32_t rssi_u7 : 7;
  uint32_t fhss_index_band : 1;
  uint32_t fhss_index : 6;
  uint32_t spare : 2;
  uint32_t LQ_serial : 7;
  uint32_t transmit_antenna : 1;
  uint32_t payload_len : 7;
})
tTxFrameStatus;

PACKED(typedef struct {
  uint32_t seq_no : 3;
  uint32_t ack : 1;
  uint32_t frame_type : 4;
  uint32_t antenna : 1;
  uint32_t rssi_u7 : 7;
  uint32_t LQ_rc : 7;
  uint32_t LQ_serial : 7;
  uint32_t spare : 2;
  uint32_t transmit_antenna : 1;
  uint32_t payload_len : 7;
})
tRxFrameStatus;

PACKED(typedef struct {
  uint16_t ch0 : 11;
  uint16_t ch1 : 11;
  uint16_t ch2 : 11;
  uint16_t ch3 : 11;
  uint16_t ch12 : 2;
  uint16_t ch13 : 2;
})
tFrameRcData1;

PACKED(typedef struct {
  uint16_t ch4 : 11;
  uint16_t ch5 : 11;
  uint16_t ch6 : 11;
  uint16_t ch7 : 11;
  uint16_t ch14 : 2;
  uint16_t ch15 : 2;
  uint8_t ch8;
  uint8_t ch9;
  uint8_t ch10;
  uint8_t ch11;
})
tFrameRcData2;

PACKED(typedef struct {
  uint16_t sync_word;
  tTxFrameStatus status;
  uint32_t pkt_counter;
  uint16_t crc1;
  tFrameRcData1 rc1;
  tFrameRcData2 rc2;
  uint8_t payload[FRAME_TX_PAYLOAD_LEN];
  uint8_t tag[FRAME_GCM_TAG_LEN];
  uint16_t crc;
})
tTxFrame;

PACKED(typedef struct {
  uint16_t sync_word;
  tRxFrameStatus status;
  uint32_t pkt_counter;
  /* Wire layout: dl_plen() payload bytes, then the 16-byte tag, then the CRC. With the
   * standard 70-byte payload the tag and CRC sit inside this array; use
   * rx_tag() / rx_get_crc() / rx_set_crc(), not the two fields below (they
   * only line up for the largest frame). */
  uint8_t payload[FRAME_RX_PAYLOAD_MAX];
  uint8_t tag_at_max[FRAME_GCM_TAG_LEN];
  uint16_t crc_at_max;
})
tRxFrame;

static_assert(sizeof(tTxFrameStatus) == 5, "tTxFrameStatus size");
static_assert(sizeof(tRxFrameStatus) == 5, "tRxFrameStatus size");
static_assert(sizeof(tFrameRcData2) == FRAME_TX_RCDATA2_LEN, "rc2 size");
static_assert(FRAME_TX_SEAL_LEN == 68, "tx gcm seal");
static_assert(sizeof(tTxFrame) == FRAME_TX_RX_LEN, "tTxFrame size");
static_assert(sizeof(tRxFrame) == FRAME_RX_LEN_MAX, "tRxFrame size");
static_assert(FRAME_RX_AAD_LEN + FRAME_RX_PAYLOAD_LEN + FRAME_GCM_TAG_LEN + 2 ==
                  FRAME_TX_RX_LEN,
              "standard downlink frame is 99 bytes");
static_assert(FRAME_RX_LEN_MAX <= 247, "driver FIFO read length is 8 bits");

/* Downlink payload bytes for the current rate (defined after the rate table
 * helpers). */
static uint8_t dl_plen();
static inline uint8_t rx_frame_len() {
  return (uint8_t)(FRAME_RX_AAD_LEN + dl_plen() + FRAME_GCM_TAG_LEN + 2);
}
static inline uint8_t *rx_tag(tRxFrame *f) { return f->payload + dl_plen(); }
static inline uint16_t rx_get_crc(const tRxFrame *f) {
  uint16_t crc;
  memcpy(&crc, (const uint8_t *)f + rx_frame_len() - 2, sizeof(crc));
  return crc;
}
static inline void rx_set_crc(tRxFrame *f, uint16_t crc) {
  memcpy((uint8_t *)f + rx_frame_len() - 2, &crc, sizeof(crc));
}
/* Payload length: 7 bits in payload_len, 2 more in the status spare bits
 * (unused in downlink frames, zero in standard frames). */
static constexpr uint8_t rx_status_get_plen(const tRxFrameStatus &s) {
  return (uint8_t)(s.payload_len | (s.spare << 7));
}
static constexpr void rx_status_set_plen(tRxFrameStatus &s, uint8_t n) {
  s.payload_len = n & 0x7FU;
  s.spare = (n >> 7) & 0x3U;
}
static inline uint8_t rx_get_plen(const tRxFrame *f) {
  return rx_status_get_plen(f->status);
}
static inline void rx_set_plen(tRxFrame *f, uint8_t n) {
  rx_status_set_plen(f->status, n);
}
/* Checked by the target compiler (bitfield layout is compiler-specific, so a
 * host test cannot stand in): every length survives, standard lengths leave
 * the spare bits zero (same bytes as before), neighbours are untouched. */
static constexpr bool rx_plen_selfcheck() {
  for (unsigned n = 0; n <= FRAME_RX_PAYLOAD_MAX; ++n) {
    tRxFrameStatus s = {};
    s.LQ_serial = 0x55;
    s.transmit_antenna = 1;
    rx_status_set_plen(s, (uint8_t)n);
    if (rx_status_get_plen(s) != n || s.LQ_serial != 0x55 ||
        s.transmit_antenna != 1 ||
        (n <= FRAME_RX_PAYLOAD_LEN && (s.spare != 0 || s.payload_len != n))) {
      return false;
    }
  }
  return true;
}
static_assert(rx_plen_selfcheck(), "downlink payload length field");

static const uint32_t kFhss915Hz[] = {
    902400000, 903000000, 903600000, 904200000, 904800000, 905400000,
    906000000, 906600000, 907200000, 907800000, 908400000, 909000000,
    909600000, 910200000, 910800000, 911400000, 912000000, 912600000,
    913200000, 913800000, 914400000, 915000000, 915600000, 916200000,
    916800000, 917400000, 918000000, 918600000, 919200000, 919800000,
    920400000, 921000000, 921600000, 922200000, 922800000, 923400000,
    924000000, 924600000, 925200000, 925800000, 926400000, 927000000,
    927600000,
};

static constexpr uint8_t kFhssListLen =
    (uint8_t)(sizeof(kFhss915Hz) / sizeof(kFhss915Hz[0]));

static uint8_t g_protocol = ELRS_AIR_PROTOCOL_ELRS;
static uint8_t g_band = MLRS_BAND_915;
static uint8_t g_rate = MLRS_RATE_31HZ;
static bool g_active = false;
static bool g_elrs_ready = false;
static bool g_lock_first_elrs_sync = false;
static uint32_t g_apply_at_ms = 0;
static uint8_t g_pending_protocol = 0xFF;
static volatile uint8_t g_pending_rate = 0xFF;
static volatile uint8_t g_pending_band = 0xFF;
static uint32_t g_apply_rate_at_ms = 0;
static uint32_t g_apply_band_at_ms = 0;
static uint8_t g_config_dirty = 0;
static uint32_t g_mlrs_started_ms = 0;
#if !MLRS_OTA_IS_TX
static uint32_t g_rate_scan_ms = 0;
#endif
static uint16_t g_sync_word = 0;
static uint32_t g_fhss_seed = 0;
static uint32_t g_fhss_list[FHSS_MAX_HOPS] = {};
static uint8_t g_fhss_ch[FHSS_MAX_HOPS] = {};
static uint8_t g_fhss_count = FHSS_NUM_915;
static uint8_t g_fhss_i = 0;
static uint32_t g_hop_mask = 0;
static uint32_t g_hop_live = 0;
static uint8_t g_hop_gen = 0;
#if !MLRS_OTA_IS_TX
typedef struct {
  uint8_t vis;
  uint8_t fail;
  uint8_t probe_ok;
} hop_stat_t;
static hop_stat_t g_hop_stat[FHSS_MAX_HOPS] = {};
static uint32_t g_hop_proposed_mask = 0;
static uint8_t g_hop_proposed_gen = 0;
#endif
#if MLRS_OTA_IS_TX
static bool g_fhss_need_hop = false;
static bool g_logged_switch_cmd = false;
#else
static bool g_fhss_follow = false;
static volatile uint8_t g_fhss_arm_rx = 0;
static volatile uint8_t g_fhss_do_hop = 0;
static volatile uint8_t g_fhss_pending_hops = 0;
static volatile uint8_t g_slot_rx = 0;
static volatile uint8_t g_rx_need_rearm = 0;
static volatile uint8_t g_miss_streak = 0;
static bool g_had_link = false;
static uint32_t g_last_rf_ms = 0;
static uint8_t g_last_rx_spare = 0xFF;
#endif
#if MLRS_OTA_IS_TX
static uint8_t g_seq = 0;
#endif
static uint8_t g_lq = 0;
static mlrs_lq_window g_lq_window = {};
static bool g_peer_ready = false;
static bool g_have_rc = false;
static uint32_t g_last_rc_ms = 0, g_hello_ms = 0;
static mlrs_bind_exchange g_bind_exchange = {};
static mlrs_bind_journal_t g_bind_record = {};
static bool g_bind_staged = false;
static bool g_bind_journal_written = false;
static bool g_bind_candidate = false;
static bool g_bind_tx_journal_pending = false;
static bool g_bind_tx_peer_confirmed = false;
static uint32_t g_bind_storage_retry_ms = 0;
static bool g_hello_reply_pending = false;
static uint8_t g_probe_cursor = 0;
static volatile uint8_t g_valid_window = 0;
static volatile uint32_t g_last_rx_ms = 0;
static uint32_t g_last_hb_ms = 0;
static volatile uint8_t g_connected = 0;
static volatile uint8_t g_print_connected = 0;
static volatile uint8_t g_print_disconnected = 0;
static uint32_t g_tx_sent = 0;
static uint32_t g_rx_ok = 0;
static uint32_t g_rx_fail = 0;
static uint32_t g_rx_junk = 0;
static uint8_t g_last_rx_fail = 0;
#if MLRS_OTA_IS_TX
static volatile uint8_t g_tx_send_pending = 0;
static volatile uint32_t g_tx_deadline_us = 0, g_tx_slot_no = 0;
static uint32_t g_tx_slot_serviced = 0;
static volatile uint8_t g_downlink_pending = 0;
#else
static volatile uint8_t g_uplink_pending = 0;
static volatile uint8_t g_tlm_ready = 0;
static volatile uint8_t g_tlm_busy = 0;
static volatile uint32_t g_tlm_busy_ms = 0;
#endif
static tTxFrame g_tx_frame = {};
static tRxFrame g_rx_frame = {};

/* RSSI of the radio that delivered the last frame (radio 2 reports into
 * LastPacketRSSI2). Valid after Radio.GetLastPacketStats() in the RX path. */
static int8_t mlrs_last_rssi() {
  return Radio.GetProcessingPacketRadio() == SX12XX_Radio_2
             ? Radio.LastPacketRSSI2
             : Radio.LastPacketRSSI;
}

/* Transmit from one radio. Both radios tuned to one channel would send the
 * same frame twice from two antennas (nulls, double current, TX_DONE per
 * radio). Use the radio that last received, as upstream ELRS diversity does. */
static SX12XX_Radio_Number_t mlrs_tx_radio() {
#if SIW917_ELRS_UPSTREAM_DUAL_RADIO
  return Radio.GetProcessingPacketRadio() == SX12XX_Radio_2 ? SX12XX_Radio_2
                                                             : SX12XX_Radio_1;
#else
  return SX12XX_Radio_All;
#endif
}

/* Two radios hear the same frame and each raise RX_DONE microseconds apart.
 * Accept the first good copy, ignore later copies of it, and do not let a
 * corrupt second copy overwrite it or count as a miss. */
static uint32_t g_dup_last_counter = 0;
static uint32_t g_dup_last_us = 0;
static uint8_t g_dup_have = 0;
static constexpr uint32_t MLRS_DUP_WINDOW_US = 3000U;

static bool mlrs_recent_good_copy() {
  return g_dup_have != 0 && (uint32_t)(micros() - g_dup_last_us) < MLRS_DUP_WINDOW_US;
}

static bool mlrs_is_duplicate(uint32_t counter) {
  return mlrs_recent_good_copy() && counter == g_dup_last_counter;
}

/* Frames whose counter is not newer than the last authenticated one. Their
 * CRC is valid (a recorded genuine frame), but the IRQ must not let them move
 * the hop index or the ARQ state; GCM would reject them later in the task. */
static volatile uint32_t g_rx_stale = 0;

static void mlrs_note_good_copy(uint32_t counter) {
  g_dup_last_counter = counter;
  g_dup_last_us = micros();
  g_dup_have = 1;
}
static mlrs_gcm_ctx_t g_gcm_up = {};
static mlrs_gcm_ctx_t g_gcm_dn = {};
static uint64_t g_send_counter = 1;  /* next counter to hand out */
static uint64_t g_send_limit = 0;    /* durable reservation (flash) */
static uint64_t g_recv_highest = 0;
static uint8_t g_ctr_exhausted = 0;
static uint32_t g_ctr_persist_try_ms = 0;
static uint32_t g_ctr_tx_blocked = 0;
static uint8_t g_gcm_ready = 0;
static uint8_t g_secret[MLRS_GCM_SECRET_LEN] = {};
static uint8_t g_secret_ok = 0;
/* A key code is stored but this chip cannot open it (another chip's flash,
 * PUF not started). Never fall back to the UID-only key then: frames sealed
 * with it could be read by anyone who knows the UID. */
static uint8_t g_key_unreadable = 0;
static uint8_t g_last_ul_plen = 0;
static uint8_t g_last_dl_plen = 0;
#if MLRS_OTA_IS_TX
static uint8_t g_ul_hold[64] = {};
static uint8_t g_ul_hold_len = 0;
static uint8_t g_ul_prep[FRAME_TX_PAYLOAD_LEN] = {};
static uint8_t g_ul_prep_len = 0;
static uint8_t g_ul_prep_valid = 0;
static uint32_t g_tx_tuned_freq = 0;
static uint32_t g_tock_us_last = 0;
static uint32_t g_tock_us_max = 0;
static volatile uint8_t g_tx_air = 0;
static uint32_t g_tx_air_started_us = 0;
static uint8_t g_dl_miss_run = 0;
static uint8_t g_ul_hm_sent_gen = 0xFF;
static uint32_t g_ul_hm_sent_mask = 0;
static uint32_t g_ul_hm_sent_ms = 0;
#else
static uint8_t g_dn_hold[64] = {};
static uint8_t g_dn_hold_len = 0;
static uint8_t g_hm_sent_gen = 0xFF;
static uint32_t g_hm_sent_mask = 0;
static uint32_t g_hm_sent_ms = 0;
static uint8_t g_st_sent[32] = {};
static uint8_t g_st_sent_len = 0;
static uint32_t g_st_sent_ms = 0;
static uint8_t g_rx_frame_valid = 0;
static tRxFrame g_rx_sent = {};
static uint8_t g_rx_sent_valid = 0;
static volatile uint8_t g_tlm_slot_pending = 0;
static volatile uint8_t g_tlm_slot_skip = 0;
static int8_t g_rx_tlm_dbm = ELRS_TX_POWER_DEFAULT_DBM;
static void mlrs_rx_apply_tlm_power(bool commit);
#endif
static uint32_t g_arq_retry = 0;
static uint32_t g_arq_drop = 0;

/* Stock mLRS ARQ: downlink serial only. 3-bit seq, 1-bit ack, 1 retry
 * (live stock SetRetryCntAuto always ends at 1). Not compiled from Common/. */
#if MLRS_OTA_IS_TX
enum { ARQ_R_IDLE = 0, ARQ_R_MISSED, ARQ_R_WAS_IDLE, ARQ_R_RXED };
static uint8_t g_rarq_st;
static uint8_t g_rarq_seq;
static uint8_t g_rarq_last;
static uint8_t g_rarq_ack;
static uint8_t g_rarq_accept;
static uint8_t g_rarq_lost;

static void arq_init() {
  g_rarq_st = ARQ_R_IDLE;
  g_rarq_seq = 0;
  g_rarq_last = 0;
  g_rarq_ack = 0;
  g_rarq_accept = 0;
  g_rarq_lost = 0;
  g_arq_retry = 0;
  g_arq_drop = 0;
}

static void rarq_disconnected() { g_rarq_st = ARQ_R_IDLE; }

static void rarq_spin() {
  g_rarq_lost = 0;
  if (g_rarq_st == ARQ_R_WAS_IDLE) {
    g_rarq_accept = 1;
    g_rarq_lost = 1;
    g_rarq_last = g_rarq_seq;
    g_rarq_ack = g_rarq_seq;
  } else if (g_rarq_st == ARQ_R_RXED) {
    g_rarq_accept = (g_rarq_seq != g_rarq_last) ? 1 : 0;
    if (((g_rarq_seq - g_rarq_last) & 7U) > 1U) {
      g_rarq_lost = 1;
    }
    g_rarq_last = g_rarq_seq;
    g_rarq_ack = g_rarq_seq;
  } else {
    g_rarq_accept = 0;
  }
  if (g_rarq_lost) {
    ++g_arq_drop;
  }
}

static void rarq_missed() {
  g_rarq_st = ARQ_R_MISSED;
  rarq_spin();
}

static void rarq_received(uint8_t seq) {
  g_rarq_seq = seq & 7U;
  g_rarq_st = (g_rarq_st == ARQ_R_IDLE) ? ARQ_R_WAS_IDLE : ARQ_R_RXED;
  rarq_spin();
}
#else
enum { ARQ_T_IDLE = 0, ARQ_T_MISSED, ARQ_T_RXED };
static uint8_t g_tarq_st;
static uint8_t g_tarq_ack_bit;
static uint8_t g_tarq_seq;
static uint8_t g_tarq_retries;

static void arq_init() {
  g_tarq_st = ARQ_T_IDLE;
  g_tarq_ack_bit = 0;
  g_tarq_seq = 0;
  g_tarq_retries = 0;
  g_rx_sent_valid = 0;
  g_tlm_slot_pending = 0;
  g_tlm_slot_skip = 0;
  g_arq_retry = 0;
  g_arq_drop = 0;
}

static void tarq_disconnected() { g_tarq_st = ARQ_T_IDLE; }
static void tarq_missed() { g_tarq_st = ARQ_T_MISSED; }
static void tarq_ack(uint8_t ack_bit) {
  g_tarq_ack_bit = ack_bit & 1U;
  g_tarq_st = ARQ_T_RXED;
}

/* Compare ACK against last *sent* seq. Overlay sends in the RX ISR
 * before the next payload is packed, so ACK in this uplink is for the
 * previous downlink, not a not-yet-incremented next seq. */
static bool tarq_should_retry() {
  if (g_rx_sent_valid == 0) {
    return false;
  }
  const uint8_t lim = 1;
  bool nack = false;
  switch (g_tarq_st) {
  case ARQ_T_RXED:
    nack = ((g_tarq_ack_bit & 1U) != (g_tarq_seq & 1U));
    break;
  case ARQ_T_MISSED:
    nack = true;
    break;
  default:
    return false;
  }
  if (!nack) {
    return false;
  }
  if (g_tarq_retries >= lim) {
    return false;
  }
  ++g_tarq_retries;
  ++g_arq_retry;
  return true;
}

static uint8_t tarq_next_seq() {
  return (uint8_t)((g_tarq_seq + 1U) & 7U);
}

static void tarq_note_sent(uint8_t seq) {
  g_tarq_seq = seq & 7U;
  g_tarq_retries = 0;
}
#endif

static uint8_t mux_append(uint8_t *dst, uint8_t used, uint8_t max,
                         const uint8_t *frame, uint8_t flen) {
  if (dst == nullptr || frame == nullptr || flen == 0) {
    return used;
  }
  const uint8_t hdr = (used == 0) ? 2 : 0;
  if ((uint16_t)used + hdr + 1U + flen > max) {
    return used;
  }
  if (used == 0) {
    dst[0] = MLRS_MUX_MAGIC;
    dst[1] = 0;
    used = 2;
  }
  dst[used++] = flen;
  memcpy(dst + used, frame, flen);
  used = (uint8_t)(used + flen);
  dst[1]++;
  return used;
}

static hwTimerCallback_t g_saved_tick = nullptr;
static hwTimerCallback_t g_saved_tock = nullptr;
static bool (*g_saved_rx_cb)(SX12xxDriverCommon::rx_status) = nullptr;
static void (*g_saved_tx_cb)() = nullptr;
static uint32_t g_saved_interval_us = 0;

static void crc_init(uint16_t *crc) { *crc = 0xFFFF; }

static void crc_accumulate(uint8_t data, uint16_t *crcAccum) {
  uint8_t tmp = data ^ (uint8_t)(*crcAccum & 0xFF);
  tmp ^= (tmp << 4);
  *crcAccum = (*crcAccum >> 8) ^ (tmp << 8) ^ (tmp << 3) ^ (tmp >> 4);
}

static void crc_accumulate_buf(uint16_t *crc, const uint8_t *buf, uint16_t len) {
  for (uint16_t i = 0; i < len; ++i) {
    crc_accumulate(buf[i], crc);
  }
}

static uint16_t crc_calculate(const uint8_t *buf, uint16_t len) {
  uint16_t crc;
  crc_init(&crc);
  crc_accumulate_buf(&crc, buf, len);
  return crc;
}

static uint32_t u32_le(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static void put_u32_le(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

static uint16_t u16_le(const uint8_t *p) {
  return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static void put_u16_le(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}

static void put_ctr48(elrs_config_t *cfg, uint8_t lo_off, uint8_t hi_off,
                      uint64_t v) {
  put_u32_le(&cfg->reserved[lo_off], (uint32_t)v);
  put_u16_le(&cfg->reserved[hi_off], (uint16_t)(v >> 32));
}

static uint64_t get_ctr48(const elrs_config_t *cfg, uint8_t lo_off,
                          uint8_t hi_off) {
  return (uint64_t)u32_le(&cfg->reserved[lo_off]) |
         ((uint64_t)u16_le(&cfg->reserved[hi_off]) << 32);
}

/* Reserve counters up to g_send_counter + RESERVE in flash. Only a successful
 * save moves g_send_limit, so transmission stays held if flash fails.
 * elrs_config_save() stalls ~50 ms: called at mLRS start/stop and, rarely,
 * by mlrs_ctr_service() when the reservation runs low. */
static bool persist_gcm_counters() {
  elrs_config_t *cfg = elrs_config_get();
  if (cfg == nullptr) {
    return false;
  }
  uint64_t mark = g_send_counter + MLRS_GCM_CTR_RESERVE;
  if (mark > MLRS_GCM_CTR_MAX) {
    mark = MLRS_GCM_CTR_MAX;
  }
  const uint64_t stored = get_ctr48(cfg, ELRS_RESERVED_MLRS_GCM_SEND_OFFSET,
                                   ELRS_RESERVED_MLRS_GCM_SEND_HI_OFFSET);
  if (mark < stored) mark = stored;
  put_ctr48(cfg, ELRS_RESERVED_MLRS_GCM_SEND_OFFSET,
            ELRS_RESERVED_MLRS_GCM_SEND_HI_OFFSET, mark);
  put_ctr48(cfg, ELRS_RESERVED_MLRS_GCM_RECV_OFFSET,
            ELRS_RESERVED_MLRS_GCM_RECV_HI_OFFSET, g_recv_highest);
  if (elrs_config_save() != 0) {
    return false;
  }
  g_send_limit = mark;
  return true;
}

static void load_gcm_counters() {
  elrs_config_t *cfg = elrs_config_get();
  uint64_t send = 0;
  uint64_t recv = 0;
  if (cfg != nullptr) {
    send = get_ctr48(cfg, ELRS_RESERVED_MLRS_GCM_SEND_OFFSET,
                     ELRS_RESERVED_MLRS_GCM_SEND_HI_OFFSET);
    recv = get_ctr48(cfg, ELRS_RESERVED_MLRS_GCM_RECV_OFFSET,
                     ELRS_RESERVED_MLRS_GCM_RECV_HI_OFFSET);
  }
  /* The stored mark is above every counter used so far. Nothing above it is
   * reserved until persist_gcm_counters() succeeds. */
  g_send_counter = send + MLRS_GCM_CTR_BOOT_GAP;
  if (g_send_counter > MLRS_GCM_CTR_MAX) g_send_counter = MLRS_GCM_CTR_MAX;
  g_ctr_exhausted = (g_send_counter >= MLRS_GCM_CTR_MAX) ? 1 : 0;
  g_send_limit = send;
  g_recv_highest = recv;
}

/* True while every counter handed out is inside the durable reservation. */
static bool mlrs_send_counter_reserved() {
  return g_key_unreadable == 0 && g_ctr_exhausted == 0 &&
         g_send_counter < g_send_limit;
}

/* Low 32 bits on the wire; estimate bits 32..47 from the highest accepted
 * counter. A value far below the last one means the sender crossed 2^32. */
static uint64_t estimate_recv_counter(uint32_t lo) {
  const uint64_t hi = g_recv_highest >> 32;
  const uint32_t last_lo = (uint32_t)g_recv_highest;
  uint64_t est = (hi << 32) | lo;
  if (lo < last_lo && (uint32_t)(last_lo - lo) > 0x80000000UL &&
      est + (1ULL << 32) <= MLRS_GCM_CTR_MAX) {
    est += (1ULL << 32);
  }
  return est;
}

static bool replay_ok(uint64_t counter, bool allow_last) {
  if (allow_last) {
    if (counter < g_recv_highest) {
      return false;
    }
    if (counter > g_recv_highest) {
      g_recv_highest = counter;
    }
    return true;
  }
  if (counter <= g_recv_highest) {
    return false;
  }
  g_recv_highest = counter;
  return true;
}

/* New UID/secret means a new key: the peer's counters start over. Keeping the
 * old high-water mark rejected every frame from a new partner (fail 6) until
 * it had caught up. Frames recorded under the old key cannot authenticate
 * under the new one, so clearing it does not weaken replay protection.
 * Called before the caller's elrs_config_save(). */
extern "C" void mlrs_ota_reset_replay_window(void) {
  g_recv_highest = 0;
  elrs_config_t *cfg = elrs_config_get();
  if (cfg != nullptr) {
    put_ctr48(cfg, ELRS_RESERVED_MLRS_GCM_RECV_OFFSET,
              ELRS_RESERVED_MLRS_GCM_RECV_HI_OFFSET, 0);
  }
}

static uint64_t next_send_counter() {
  if (g_send_counter >= MLRS_GCM_CTR_MAX) {
    /* 2^48 frames: never reached in practice. Hold transmission rather than
     * reuse an IV; a rebind (new key) starts a fresh counter space. */
    g_ctr_exhausted = 1;
    return 0;
  }
  if (!mlrs_send_counter_reserved()) return 0;
  return g_send_counter++;
}

/* Renew the reservation from the task loop before it runs out. Rare: once per
 * ~2^24 frames, or every 5 s while a save keeps failing. */
static void mlrs_ctr_service() {
  if (g_ctr_exhausted || g_send_counter + MLRS_GCM_CTR_RENEW_MARGIN <= g_send_limit) {
    return;
  }
  const uint32_t now = millis();
  if (g_ctr_persist_try_ms != 0 &&
      (uint32_t)(now - g_ctr_persist_try_ms) < MLRS_GCM_CTR_RETRY_MS) {
    return;
  }
  g_ctr_persist_try_ms = (now != 0) ? now : 1;
  if (persist_gcm_counters()) {
    printf("[mLRS] GCM counter reservation renewed to %lu:%lu\n",
           (unsigned long)(g_send_limit >> 32), (unsigned long)g_send_limit);
  } else {
    printf("[mLRS] GCM counter reservation save failed; TX held (%lu)\n",
           (unsigned long)g_ctr_tx_blocked);
  }
}

static void load_or_make_secret() {
  memset(g_secret, 0, sizeof(g_secret));
  g_secret_ok = 0;
  if (elrs_config_get_mlrs_secret(g_secret) == 0) {
    g_secret_ok = 1;
    return;
  }
  /* No silent key generation: a key made here could only reach the other
   * radio over RF. Keys come from WiFi provisioning or the bind phrase. */
}

static uint8_t g_key_peer_state = MLRS_KEY_PEER_UNKNOWN;
static constexpr uint8_t MLRS_KEY_ID_TAG = 'K';

/* Reads the stored key into a local buffer: the web page calls this from the
 * HTTP task, so it must not touch g_secret, which the ELRS task uses. A
 * missing key counts as zeros, as in derive_crypto_from_uid(). */
static bool current_key_id(uint8_t id[4]) {
  uint8_t secret[MLRS_GCM_SECRET_LEN] = {};
  const bool have = elrs_config_get_mlrs_secret(secret) == 0;
  if (!have) {
    memset(secret, 0, sizeof(secret));
  }
  mlrs_gcm_key_id(UID, secret, id);
  memset(secret, 0, sizeof(secret));
  return have;
}

extern "C" void mlrs_ota_get_key_info(uint8_t id[4], uint8_t *source,
                                      uint8_t *peer) {
  uint8_t tmp[4];
  const bool have = current_key_id(id != nullptr ? id : tmp);
  if (source != nullptr) {
    uint8_t s = MLRS_KEY_SOURCE_NONE;
    if (elrs_config_get_mlrs_key_source(&s) != 0) {
      s = have ? MLRS_KEY_SOURCE_LEGACY : MLRS_KEY_SOURCE_NONE;
    } else if (!have) {
      s = MLRS_KEY_SOURCE_NONE;
    }
    *source = s;
  }
  if (peer != nullptr) {
    *peer = g_key_peer_state;
  }
}

static int store_key(const uint8_t key[MLRS_GCM_SECRET_LEN], uint8_t source) {
  if (g_active) {
    return -2;
  }
  if (elrs_config_set_mlrs_secret(key) != 0 ||
      elrs_config_set_mlrs_key_source(source) != 0) {
    return -1;
  }
  mlrs_ota_reset_replay_window(); /* caller saves the config */
  g_key_peer_state = MLRS_KEY_PEER_UNKNOWN;
  load_or_make_secret();
  return 0;
}

extern "C" int mlrs_ota_install_key(const uint8_t key[MLRS_KEY_LEN]) {
  return store_key(key, MLRS_KEY_SOURCE_PROVISIONED);
}

extern "C" int mlrs_ota_generate_key(uint8_t key_out[MLRS_KEY_LEN]) {
  if (g_active) {
    return -2;
  }
  uint8_t k[MLRS_GCM_SECRET_LEN];
  if (!mlrs_gcm_random(k, sizeof(k))) {
    return -1;
  }
  const int rc = store_key(k, MLRS_KEY_SOURCE_PROVISIONED);
  if (rc == 0 && key_out != nullptr) {
    memcpy(key_out, k, sizeof(k));
  }
  memset(k, 0, sizeof(k));
  return rc;
}

extern "C" int mlrs_ota_remove_key(void) {
  if (g_active) {
    return -2;
  }
  uint8_t k[MLRS_GCM_SECRET_LEN];
  int rc;
  if (mlrs_bind_phrase_secret(k)) {
    rc = store_key(k, MLRS_KEY_SOURCE_PHRASE);
  } else {
    rc = (elrs_config_clear_mlrs_secret() == 0 &&
          elrs_config_set_mlrs_key_source(MLRS_KEY_SOURCE_NONE) == 0)
             ? 0
             : -1;
    if (rc == 0) {
      mlrs_ota_reset_replay_window();
      g_key_peer_state = MLRS_KEY_PEER_UNKNOWN;
      load_or_make_secret();
    }
  }
  memset(k, 0, sizeof(k));
  return rc;
}

static void derive_crypto_from_uid() {
  g_gcm_ready = mlrs_gcm_selftest() ? 1 : 0;
  load_or_make_secret();
  g_key_unreadable = !g_secret_ok;
  uint8_t zeros[MLRS_GCM_SECRET_LEN] = {};
  mlrs_gcm_derive(UID, g_secret_ok ? g_secret : zeros, &g_gcm_up, &g_gcm_dn);
}

static bool bind_has_provisioned_key() {
  uint8_t source = MLRS_KEY_SOURCE_NONE;
  return g_secret_ok && elrs_config_get_mlrs_key_source(&source) == 0 &&
         source == MLRS_KEY_SOURCE_PROVISIONED;
}

static void snapshot_bind_credentials() {
  g_bind_journal_written = false;
  g_bind_storage_retry_ms = millis();
  g_bind_record = {};
  g_bind_record.magic = 0x4D425234U;
  g_bind_record.band = g_band;
  g_bind_record.rate = g_rate;
  memcpy(g_bind_record.previous_uid, UID, 6);
  (void)elrs_config_get_bind_phrase(g_bind_record.previous_phrase,
                                  sizeof(g_bind_record.previous_phrase));
}

static void receive_bind_change(const uint8_t *p, uint8_t n) {
  if (!bind_has_provisioned_key() || n != 10) return;
#if !MLRS_OTA_IS_TX
  const elrs_config_t *cfg = elrs_config_get();
  if (cfg && cfg->bind_storage == ELRS_BIND_STORAGE_ADMINISTERED) return;
#endif
  if (g_bind_exchange.phase == MLRS_BIND_IDLE) {
    snapshot_bind_credentials();
#if MLRS_OTA_IS_TX
    if (p[1] == MLRS_BIND_READY) {
      char phrase[7] = {};
      memcpy(phrase, p + 2, 6);
      mlrs_bind_begin(&g_bind_exchange, phrase, millis());
    }
#endif
  }
  const uint8_t phase = g_bind_exchange.phase;
  if (mlrs_bind_receive(&g_bind_exchange, MLRS_OTA_IS_TX != 0, p, n, millis())) {
#if !MLRS_OTA_IS_TX
    if (phase != g_bind_exchange.phase) {
      g_tlm_ready = 0;
      g_rx_sent_valid = 0;
    }
#endif
  }
}

#if MLRS_OTA_IS_TX
static uint16_t clip_rc(int32_t x) {
  if (x < 1) {
    return 1;
  }
  if (x > 2047) {
    return 2047;
  }
  return (uint16_t)x;
}

static uint16_t rc_from_crsf(uint16_t crsf_ch) {
  return clip_rc((((int32_t)crsf_ch - 992) * 2047) / 1966 + 1024);
}
#else
static uint16_t rc_to_crsf(uint16_t rc_ch) {
  return (uint16_t)((((int32_t)rc_ch - 1024) * 1920) / 2047 + 992);
}
#endif

static int8_t rssi_i8_from_u7(uint8_t u7);
static const mlrs_rate_cfg_t *current_rate_cfg();
#if !MLRS_OTA_IS_TX
static bool rx_serial_is_mavlink();
#endif

static int8_t g_rs_local_rssi = 0;
static int8_t g_rs_local_snr = 0;
static int8_t g_rs_rem_rssi = 0;
static bool g_rs_have_local = false;
static bool g_rs_have_rem = false;
static uint32_t g_rs_last_ms = 0;
#if !MLRS_OTA_IS_TX
static uint32_t g_rs_bytes_link_out = 0;
static uint8_t g_rs_txbuf_state = 0;
enum { RS_TXBUF_NORMAL = 0, RS_TXBUF_BURST = 1, RS_TXBUF_BURST_HIGH = 2 };
extern "C" uint32_t crsf_serial_rx_available(void);
#endif

static uint8_t rssi_i8_to_ap(int8_t rssi_i8, bool have) {
  if (!have) {
    return 255;
  }
  if (rssi_i8 > -50) {
    return 254;
  }
  if (rssi_i8 < -120) {
    return 0;
  }
  const int32_t r = (int32_t)rssi_i8 + 120;
  return (uint8_t)((r * 254 + 35) / 70);
}

static uint8_t snr_to_noise(int8_t snr, bool have) {
  if (!have) {
    return 255;
  }
  int16_t n = (int16_t)(-snr) + 10;
  if (n < 0) {
    return 0;
  }
  if (n > 127) {
    return 127;
  }
  return (uint8_t)n;
}

static void radio_status_note_local(void) {
  g_rs_local_rssi = mlrs_last_rssi();
  g_rs_local_snr = (int8_t)SNR_DESCALE(Radio.LastPacketSNRRaw);
  g_rs_have_local = true;
}

static void radio_status_note_rem(uint8_t rssi_u7) {
  g_rs_rem_rssi = rssi_i8_from_u7(rssi_u7);
  g_rs_have_rem = true;
}

#if !MLRS_OTA_IS_TX
static uint8_t radio_status_txbuf_ardupilot(uint32_t tnow_ms, bool *inject) {
  uint8_t last = g_rs_txbuf_state;
  uint32_t avail = mlrs_mavlinkx_air_pending() + crsf_serial_rx_available();
  *inject = false;
  if ((tnow_ms - g_rs_last_ms) >= 1000U) {
    g_rs_last_ms = tnow_ms;
    *inject = true;
  } else if ((tnow_ms - g_rs_last_ms) >= 100U) {
    if (g_rs_txbuf_state == RS_TXBUF_NORMAL && avail > 256U) {
      g_rs_txbuf_state = RS_TXBUF_BURST;
      g_rs_last_ms = tnow_ms;
      *inject = true;
    } else if (g_rs_txbuf_state == RS_TXBUF_BURST && avail > 256U) {
      g_rs_txbuf_state = RS_TXBUF_BURST_HIGH;
      g_rs_last_ms = tnow_ms;
      *inject = true;
    } else if (g_rs_txbuf_state == RS_TXBUF_BURST && avail < 96U) {
      g_rs_txbuf_state = RS_TXBUF_NORMAL;
      g_rs_last_ms = tnow_ms;
      *inject = true;
    } else if (g_rs_txbuf_state == RS_TXBUF_BURST_HIGH) {
      if (avail < 256U) {
        g_rs_txbuf_state = RS_TXBUF_BURST;
      }
      g_rs_last_ms = tnow_ms;
      *inject = true;
    }
  }
  if (!*inject) {
    return 50;
  }
  uint32_t interval_ms = current_rate_cfg()->interval_us / 1000U;
  if (interval_ms == 0) {
    interval_ms = 52;
  }
  uint32_t frame_cnt = (uint32_t)g_lq * 10U;
  if (frame_cnt < 500U) {
    frame_cnt = 500U;
  }
  uint32_t rate_max = (frame_cnt * dl_plen()) / interval_ms;
  if (rate_max == 0) {
    rate_max = 1;
  }
  uint32_t pct = (g_rs_bytes_link_out * 100U) / rate_max;
  uint8_t txbuf = 50;
  if (pct > 95U) {
    txbuf = 0;
  } else if (pct > 85U) {
    txbuf = 30;
  } else if (pct < 60U) {
    txbuf = 100;
  } else if (pct < 75U) {
    txbuf = 91;
  }
  if (g_rs_txbuf_state == RS_TXBUF_BURST_HIGH) {
    txbuf = 0;
  } else if (g_rs_txbuf_state == RS_TXBUF_BURST) {
    txbuf = 50;
  } else if (g_rs_txbuf_state == RS_TXBUF_NORMAL && last > RS_TXBUF_NORMAL) {
    txbuf = 51;
  }
  if (g_rs_txbuf_state == RS_TXBUF_NORMAL && txbuf == 100) {
    g_rs_last_ms -= 800U;
    g_rs_bytes_link_out = (g_rs_bytes_link_out * 4U) / 5U;
  } else {
    g_rs_bytes_link_out = 0;
  }
  return txbuf;
}
#endif

static void radio_status_service(void) {
  if (!g_active) {
    return;
  }
#if MLRS_OTA_IS_TX
  if (!siw917_mavlink_wifi_is_enabled()) {
    return;
  }
#else
  if (!rx_serial_is_mavlink()) {
    return;
  }
#endif
  const uint32_t now = millis();
  uint8_t txbuf = 100;
  bool inject = false;
#if MLRS_OTA_IS_TX
  if (!g_connected) {
    g_rs_last_ms = now;
    return;
  }
  if ((now - g_rs_last_ms) >= 1000U) {
    g_rs_last_ms = now;
    inject = true;
  }
#else
  if (!g_connected) {
    if ((now - g_rs_last_ms) >= 1000U) {
      g_rs_last_ms = now;
      inject = true;
      txbuf = 50;
    }
  } else {
    txbuf = radio_status_txbuf_ardupilot(now, &inject);
  }
#endif
  if (!inject) {
    return;
  }
  uint8_t buf[21];
  const uint8_t n = mlrs_pack_radio_status(
      buf, sizeof(buf), rssi_i8_to_ap(g_rs_local_rssi, g_rs_have_local),
      rssi_i8_to_ap(g_rs_rem_rssi, g_rs_have_rem), txbuf,
      snr_to_noise(g_rs_local_snr, g_rs_have_local));
  if (n == 0) {
    return;
  }
#if MLRS_OTA_IS_TX
  (void)siw917_mavlink_wifi_enqueue_downlink(buf, n);
#else
  mlrs_elrs_rx_write_serial(buf, n);
#endif
}

static uint8_t rssi_u7_from_i8(int8_t rssi_i8) {
  if (rssi_i8 > -1) {
    return 1;
  }
  if (rssi_i8 < -127) {
    return 127;
  }
  return (uint8_t)(-rssi_i8);
}

static uint32_t fhss_prng_next(uint32_t *seed) {
  const uint32_t a = 214013;
  const uint32_t c = 2531011;
  const uint32_t m = 2147483648U;
  *seed = (a * (*seed) + c) % m;
  return *seed >> 16;
}

static uint8_t sanitize_band(uint8_t band) {
  if (band >= MLRS_BAND_COUNT) {
    return MLRS_BAND_915;
  }
  return band;
}

static uint8_t sanitize_rate(uint8_t rate) {
  /* EdgeTX native CRSF dialogs are 1-based; last option arrives as COUNT. */
  if (rate == MLRS_RATE_COUNT) {
    return (uint8_t)(MLRS_RATE_COUNT - 1U);
  }
  if (rate >= MLRS_RATE_COUNT) {
    return MLRS_RATE_31HZ;
  }
  return rate;
}

static void mavlinkx_sync_compression() {
  // X4 is used only when the compressed payload is smaller.
  mlrs_mavlinkx_set_compression(true);
}

static uint8_t mavlinkx_fill_mux(uint8_t *payload, uint8_t payload_len,
                                 uint8_t max) {
  for (;;) {
    const uint8_t hdr = (payload_len == 0) ? 2 : 0;
    if ((uint16_t)payload_len + hdr + 1U + 2U > max) {
      break;
    }
    uint8_t tmp[64];
    tmp[0] = MLRS_AIR_MAVLINKX;
    uint8_t room = (uint8_t)(max - payload_len - hdr - 2U);
    if (room > 62U) {
      room = 62U;
    }
    const uint8_t n = mlrs_mavlinkx_take_air(tmp + 1, room);
    if (n == 0) {
      break;
    }
    const uint8_t next =
        mux_append(payload, payload_len, max, tmp, (uint8_t)(n + 1U));
    if (next == payload_len) {
      break;
    }
    payload_len = next;
  }
  return payload_len;
}

static uint8_t advertised_rate() {
  if (g_pending_rate != 0xFF) {
    return sanitize_rate(g_pending_rate);
  }
  return sanitize_rate(g_rate);
}

static uint8_t advertised_band() {
  if (g_pending_band != 0xFF) {
    return sanitize_band(g_pending_band);
  }
  return sanitize_band(g_band);
}

#if !MLRS_OTA_IS_TX
static uint8_t next_scan_rate(uint8_t rate) {
  return (uint8_t)((sanitize_rate(rate) + 1U) % MLRS_RATE_COUNT);
}
#endif

static const mlrs_rate_cfg_t *current_rate_cfg() {
  return &kRates[sanitize_band(g_band)][sanitize_rate(g_rate)];
}

static uint8_t dl_plen() {
#if MLRS_HAVE_FLRC
  if (current_rate_cfg()->modem == MLRS_MODEM_FLRC) {
    return (sanitize_band(g_band) == MLRS_BAND_24) ? FRAME_RX_PAYLOAD_FLRC_24
                                                    : FRAME_RX_PAYLOAD_MAX;
  }
#endif
  return FRAME_RX_PAYLOAD_LEN;
}

/* FLRC packets are fixed length and the two directions now differ, so the
 * radio's packet length is set for the direction about to be used. No-op on
 * the other modems and when the radio already holds the right length.
 * in_fs: the radio is known to be in FS (straight after TX_DONE); otherwise
 * it is put there first, since packet parameters are not accepted in RX. */
static uint8_t g_radio_len = FRAME_TX_RX_LEN;
static bool mlrs_radio_len(bool transmit, bool in_fs) {
#if MLRS_HAVE_FLRC
  if (dl_plen() == FRAME_RX_PAYLOAD_LEN) {
    return true;
  }
#if MLRS_OTA_IS_TX
  const uint8_t want = transmit ? (uint8_t)FRAME_TX_RX_LEN : rx_frame_len();
#else
  const uint8_t want = transmit ? rx_frame_len() : (uint8_t)FRAME_TX_RX_LEN;
#endif
  if (want == g_radio_len) {
    return true;
  }
  if (!in_fs) {
    Radio.SetTxIdleMode();
  }
  if (Radio.SetFlrcPayloadLength(want, SX12XX_Radio_All)) {
    g_radio_len = want;
    return true;
  }
  return false;
#else
  (void)transmit;
  (void)in_fs;
  return true;
#endif
}

static int8_t rssi_i8_from_u7(uint8_t u7) {
  if (u7 == 0) {
    return -1;
  }
  return (int8_t)(-(int)u7);
}

#if MLRS_OTA_IS_TX
#define MLRS_DYN_LQ_BOOST_DIFF 20
#define MLRS_DYN_LQ_BOOST_MIN 50
#define MLRS_DYN_LQ_THRESH_UP 85
#define MLRS_DYN_LQ_THRESH_DN 95
#define MLRS_DYN_RSSI_CNT 5
#define MLRS_DYN_RSSI_THRESH_UP 15
#define MLRS_DYN_RSSI_THRESH_DN 21

static uint8_t g_dyn_lq_avg = 100;
static int16_t g_dyn_rssi_acc = 0;
static uint8_t g_dyn_rssi_n = 0;
static uint32_t g_dyn_last_tlm_ms = 0;
static uint8_t g_dyn_rate = 0xFF;

static int8_t mlrs_rx_sensitivity() {
  return current_rate_cfg()->sens_dbm;
}

extern bool isArmed;

static void mlrs_dynpower_set_config() {
  POWERMGNT::setPower((PowerLevels_e)config.GetPower());
}

static void mlrs_dynpower_reset() {
  g_dyn_lq_avg = 100;
  g_dyn_rssi_acc = 0;
  g_dyn_rssi_n = 0;
  g_dyn_last_tlm_ms = 0;
  g_dyn_rate = 0xFF;
}

static void mlrs_dynpower_begin() {
  mlrs_dynpower_reset();
  if (config.GetDynamicPower() && !isArmed) {
    POWERMGNT::setPower(MinPower);
  } else {
    mlrs_dynpower_set_config();
  }
}

static void mlrs_dynpower_end() { mlrs_dynpower_set_config(); }

static void mlrs_dynpower_on_event(bool tlm_ok, uint8_t rx_lq, int8_t rx_rssi) {
  const PowerLevels_e before = POWERMGNT::currPower();
  const char *why = nullptr;

  /* Official DynamicPower_Update is already skipped while mLRS is up.
   * The stock "restore" fights MBridge Tx Power and only changed the
   * POWERMGNT enum: TXnb does not CommitOutputPower. Do not touch PA
   * from the downlink handler. */
  if (!config.GetDynamicPower()) {
    return;
  }

  const uint8_t boostChannel = config.GetBoostChannel();
  if ((connectionState == disconnected && isArmed) ||
      (boostChannel != 0 &&
       CRSF_to_BIT(ChannelData[AUX9 + boostChannel - 1]) == 0)) {
    mlrs_dynpower_set_config();
    if (POWERMGNT::currPower() != before) {
      printf("[mLRS] dynpower boost -> %d dBm\n",
             (int)POWERMGNT::getPowerIndBm());
    }
    return;
  }

  if (!isArmed) {
    if (before != MinPower) {
      POWERMGNT::setPower(MinPower);
      printf("[mLRS] dynpower disarm -> %d dBm\n",
             (int)POWERMGNT::getPowerIndBm());
    }
    return;
  }

  if (!tlm_ok) {
    if (before < (PowerLevels_e)config.GetPower() && g_dyn_last_tlm_ms != 0) {
      const uint32_t interval_ms = current_rate_cfg()->interval_us / 1000U;
      if ((millis() - g_dyn_last_tlm_ms) > (interval_ms + 8U)) {
        POWERMGNT::incPower();
        if (POWERMGNT::currPower() != before) {
          printf("[mLRS] dynpower tlm-miss -> %d dBm\n",
                 (int)POWERMGNT::getPowerIndBm());
        }
      }
    }
    return;
  }

  g_dyn_last_tlm_ms = millis();
  if (rx_rssi >= -5) {
    POWERMGNT::decPower();
    if (POWERMGNT::currPower() != before) {
      printf("[mLRS] dynpower overload -> %d dBm\n",
             (int)POWERMGNT::getPowerIndBm());
    }
  }

  if (g_dyn_rate != sanitize_rate(g_rate)) {
    g_dyn_rate = sanitize_rate(g_rate);
    g_dyn_lq_avg = rx_lq;
    g_dyn_rssi_n = 0;
    g_dyn_rssi_acc = 0;
  }

  const uint8_t lq_avg = g_dyn_lq_avg;
  const int32_t lq_diff = (int32_t)lq_avg - (int32_t)rx_lq;
  g_dyn_lq_avg = (uint8_t)(((uint16_t)g_dyn_lq_avg * 7U + rx_lq) / 8U);
  if (lq_diff >= MLRS_DYN_LQ_BOOST_DIFF || rx_lq <= MLRS_DYN_LQ_BOOST_MIN) {
    mlrs_dynpower_set_config();
    if (POWERMGNT::currPower() != before) {
      printf("[mLRS] dynpower lq-boost lq=%u -> %d dBm\n", (unsigned)rx_lq,
             (int)POWERMGNT::getPowerIndBm());
    }
    return;
  }

  const uint8_t configPower = (uint8_t)config.GetPower();
  const uint8_t currPower = (uint8_t)POWERMGNT::currPower();
  uint8_t headroom =
      (configPower > currPower) ? (uint8_t)(configPower - currPower) : 0;
  const PowerLevels_e start = POWERMGNT::currPower();
  const int8_t sens = mlrs_rx_sensitivity();
  g_dyn_rssi_acc = (int16_t)(g_dyn_rssi_acc + rx_rssi);
  ++g_dyn_rssi_n;
  if (g_dyn_rssi_n >= MLRS_DYN_RSSI_CNT) {
    const int8_t avg =
        (int8_t)(g_dyn_rssi_acc / (int16_t)g_dyn_rssi_n);
    g_dyn_rssi_acc = 0;
    g_dyn_rssi_n = 0;
    if ((avg < (int8_t)(sens + MLRS_DYN_RSSI_THRESH_UP)) && headroom > 0) {
      POWERMGNT::incPower();
      why = "rssi-up";
    } else if (avg > (int8_t)(sens + MLRS_DYN_RSSI_THRESH_DN) &&
               lq_avg >= MLRS_DYN_LQ_THRESH_DN) {
      POWERMGNT::decPower();
      why = "rssi-dn";
    }
  }

  headroom = ((uint8_t)config.GetPower() > (uint8_t)POWERMGNT::currPower())
                 ? (uint8_t)((uint8_t)config.GetPower() -
                             (uint8_t)POWERMGNT::currPower())
                 : 0;
  if (headroom > 0 && start == POWERMGNT::currPower() &&
      rx_lq <= MLRS_DYN_LQ_THRESH_UP) {
    POWERMGNT::incPower();
    why = "lq-up";
  }
  if (POWERMGNT::currPower() != before) {
    printf("[mLRS] dynpower %s rssi=%d lq=%u -> %d dBm\n",
           why != nullptr ? why : "adj", (int)rx_rssi, (unsigned)rx_lq,
           (int)POWERMGNT::getPowerIndBm());
  }
}
#endif

static bool tight_slot() {
  return current_rate_cfg()->interval_us <= 20000U;
}

#if MLRS_OTA_IS_TX
static uint32_t announce_ms() {
  const uint32_t slot_ms = current_rate_cfg()->interval_us / 1000U;
  uint32_t hold_ms =
      MLRS_LOST_MS + (uint32_t)g_fhss_count * slot_ms * 2U;
  if (hold_ms < MLRS_ANNOUNCE_MIN_MS) {
    hold_ms = MLRS_ANNOUNCE_MIN_MS;
  }
  return hold_ms;
}

static bool announcing() {
  return g_pending_protocol != 0xFF || g_pending_rate != 0xFF ||
         g_pending_band != 0xFF;
}
#endif

static void calib_image_for_freq(uint32_t freq) {
#if MLRS_HAVE_FLRC
  // LR20xx has no CalibImage; the LR1121 helper would send an LR11xx opcode.
  // Radio.Config() has already run LR20xx CalibFE for this band.
  (void)freq;
  return;
#endif
  uint32_t lo;
  uint32_t hi;
  if (freq >= 1000000000UL) {
    lo = 2400000000UL;
    hi = 2480000000UL;
  } else {
    lo = 900000000UL;
    hi = 931000000UL;
  }
  (void)lr1121_elrs_calib_image(lo, hi);
}

static void hop_reset_adapt() {
  g_probe_cursor = 0;
  g_hop_mask = 0;
  g_hop_live = 0;
  g_hop_gen = 0;
#if MLRS_OTA_IS_TX
  g_ul_hm_sent_gen = 0xFF;
  g_ul_hm_sent_mask = 0;
  g_ul_hm_sent_ms = 0;
#else
  memset(g_hop_stat, 0, sizeof(g_hop_stat));
  g_hop_proposed_mask = 0;
  g_hop_proposed_gen = 0;
  g_hm_sent_gen = 0xFF;
  g_hm_sent_mask = 0;
  g_hm_sent_ms = 0;
#endif
}

/* The 915 MHz rate whose signal is wider than the 600 kHz channel list. */
static bool mlrs_wide_915() {
#if MLRS_HAVE_FLRC
  const mlrs_rate_cfg_t *rate = current_rate_cfg();
  return g_band != MLRS_BAND_24 &&
         ((rate->modem == MLRS_MODEM_FLRC && rate->bw == LR20XX_FLRC_BR_650_BW_740) ||
          (rate->modem == MLRS_MODEM_LORA && rate->bw == LR20XX_LORA_BW_1000));
#else
  return false;
#endif
}

static void fhss_generate() {
  const bool wide915 = mlrs_wide_915();
  const uint8_t list_len =
      (g_band == MLRS_BAND_24) ? FHSS_LIST_24_LEN
      : wide915                ? FHSS_LIST_915_WIDE_LEN
                               : kFhssListLen;
  const uint8_t bind_ch =
      (g_band == MLRS_BAND_24) ? FHSS_BIND_CH_24
      : wide915                ? FHSS_BIND_CH_915_WIDE
                               : FHSS_BIND_CH_915;
  g_fhss_count = current_rate_cfg()->hop_count;
  if (g_fhss_count > FHSS_MAX_HOPS) {
    g_fhss_count = FHSS_MAX_HOPS;
  }
  uint32_t seed = g_fhss_seed;
  bool used[FHSS_LIST_24_LEN] = {};
  uint8_t k = 0;
  // Bound the search even if a pathological seed leaves no nonadjacent choice.
  for (uint32_t attempts = 0; k < g_fhss_count && attempts < 4096; ++attempts) {
    uint8_t remaining = (uint8_t)(list_len - k);
    if (remaining == 0) {
      break;
    }
    uint8_t rn = (uint8_t)(fhss_prng_next(&seed) % remaining);
    uint8_t i = 0;
    uint8_t ch = 0;
    for (ch = 0; ch < list_len; ++ch) {
      if (used[ch]) {
        continue;
      }
      if (i == rn) {
        break;
      }
      ++i;
    }
    if (ch >= list_len) {
      ch = 0;
    }
    if (ch == bind_ch) {
      continue;
    }
    bool too_close = false;
    if (k > 0) {
      int8_t last = (int8_t)g_fhss_ch[k - 1];
      if (last == 0) {
        if (ch < 2) {
          too_close = true;
        }
      } else if ((ch >= last - 1) && (ch <= last + 1)) {
        too_close = true;
      }
    }
    if (too_close) {
      continue;
    }
    g_fhss_ch[k] = ch;
    if (g_band == MLRS_BAND_24) {
      g_fhss_list[k] = 2401000000UL + (uint32_t)ch * 1000000UL;
    } else if (wide915) {
      g_fhss_list[k] = 903000000UL + (uint32_t)ch * 1000000UL;
    } else {
      g_fhss_list[k] = kFhss915Hz[ch];
    }
    used[ch] = true;
    ++k;
  }
  if (k > 0) {
    g_fhss_count = k;
  }
  g_fhss_i = 0;
  hop_reset_adapt();
#if MLRS_OTA_IS_TX
  g_fhss_need_hop = false;
#else
  g_fhss_follow = false;
  g_fhss_arm_rx = 0;
  g_fhss_do_hop = 0;
  g_fhss_pending_hops = 0;
  g_slot_rx = 0;
  g_rx_need_rearm = 0;
  g_miss_streak = 0;
#endif
}

static uint32_t fhss_curr() { return g_fhss_list[g_fhss_i]; }

static uint8_t hop_bitcount(uint32_t mask) {
  uint8_t n = 0;
  while (mask != 0) {
    mask &= mask - 1U;
    ++n;
  }
  return n;
}

static uint8_t hop_max_skip() {
  if (g_fhss_count < 8) {
    return 0;
  }
  uint8_t n = (uint8_t)(g_fhss_count / 4U);
  if (n > MLRS_HOP_MAX_SKIP) {
    n = MLRS_HOP_MAX_SKIP;
  }
  return n;
}

static uint32_t hop_sanitize_mask(uint32_t mask) {
  mask &= ~1U;
  if (g_fhss_count == 0) {
    return 0;
  }
  if (g_fhss_count < 32) {
    mask &= ((1UL << g_fhss_count) - 1UL);
  }
  const uint8_t max_skip = hop_max_skip();
  while (hop_bitcount(mask) > max_skip) {
    for (int i = (int)g_fhss_count - 1; i > 0; --i) {
      const uint32_t bit = 1UL << i;
      if ((mask & bit) != 0) {
        mask &= ~bit;
        break;
      }
    }
  }
  return mask;
}

static bool hop_is_skipped(uint8_t i) {
  if (i == 0 || i >= g_fhss_count) {
    return false;
  }
  return (g_hop_live & (1UL << i)) != 0;
}

static uint8_t hop_probe_pick() {
  return mlrs_next_probe(g_hop_live, g_fhss_count, &g_probe_cursor);
}

static void hopmask_apply(uint8_t gen, uint32_t mask) {
  mask = hop_sanitize_mask(mask);
  if (mask == g_hop_mask && gen == g_hop_gen) {
    return;
  }
  g_hop_mask = mask;
  g_hop_gen = gen;
  if (g_fhss_i == 0) {
    g_hop_live = mask;
  }
  printf("[mLRS] hopmask gen=%u skip=%u/%u bits=0x%08lx%s\n", (unsigned)gen,
         (unsigned)hop_bitcount(mask), (unsigned)g_fhss_count,
         (unsigned long)mask, (g_hop_live == mask) ? "" : " (at hop 0)");
}

static bool ctrl_refresh_due(uint32_t last_ms, uint32_t now) {
  return last_ms == 0 ||
         (int32_t)(now - last_ms) >= (int32_t)MLRS_CTRL_REFRESH_MS;
}

static uint8_t hopmask_pack(uint8_t *dst, uint8_t gen, uint32_t mask) {
  dst[0] = MLRS_AIR_HOPMASK;
  dst[1] = gen;
  dst[2] = (uint8_t)mask;
  dst[3] = (uint8_t)(mask >> 8);
  dst[4] = (uint8_t)(mask >> 16);
  dst[5] = (uint8_t)(mask >> 24);
  return 6;
}

static bool hopmask_parse(const uint8_t *f, uint8_t n, uint8_t *gen,
                          uint32_t *mask) {
  if (f == nullptr || n < 6 || f[0] != MLRS_AIR_HOPMASK || gen == nullptr ||
      mask == nullptr) {
    return false;
  }
  *gen = f[1];
  *mask = (uint32_t)f[2] | ((uint32_t)f[3] << 8) | ((uint32_t)f[4] << 16) |
          ((uint32_t)f[5] << 24);
  return true;
}

static void fhss_hop() {
  if (g_fhss_count == 0) {
    return;
  }
  if (g_fhss_i == 0 && g_hop_live != g_hop_mask) {
    g_hop_live = g_hop_mask;
    printf("[mLRS] hop live skip=%u/%u bits=0x%08lx\n",
           (unsigned)hop_bitcount(g_hop_live), (unsigned)g_fhss_count,
           (unsigned long)g_hop_live);
  }
  if (hop_is_skipped(g_fhss_i)) {
    uint8_t i = 0;
    for (uint8_t n = 0; n < g_fhss_count; ++n) {
      i = (uint8_t)((i + 1) % g_fhss_count);
      if (!hop_is_skipped(i)) {
        g_fhss_i = i;
        return;
      }
    }
    g_fhss_i = 0;
    return;
  }
  if (g_fhss_i == 0) {
    const uint8_t probe = hop_probe_pick();
    if (probe < g_fhss_count) {
      g_fhss_i = probe;
      return;
    }
  }
  uint8_t i = g_fhss_i;
  for (uint8_t n = 0; n < g_fhss_count; ++n) {
    i = (uint8_t)((i + 1) % g_fhss_count);
    if (!hop_is_skipped(i)) {
      g_fhss_i = i;
      return;
    }
  }
  g_fhss_i = 0;
}

#if !MLRS_OTA_IS_TX
static void fhss_set_index(uint8_t index) {
  if (index < g_fhss_count) {
    g_fhss_i = index;
    if (hop_is_skipped(index)) g_probe_cursor = index;
  }
}

static bool hop_scoring_ok() {
  return g_connected && !tight_slot() && g_lq >= MLRS_HOP_SCORE_LQ &&
         g_valid_window >= 50 && g_hop_live == g_hop_mask;
}

static void hop_note(uint8_t idx, bool ok) {
  if (idx >= g_fhss_count || idx >= FHSS_MAX_HOPS) {
    return;
  }
  if (!hop_scoring_ok()) {
    return;
  }
  hop_stat_t *s = &g_hop_stat[idx];
  if (s->vis < 254) {
    ++s->vis;
  }
  if (!ok && s->fail < 254) {
    ++s->fail;
  }
  if (ok && (g_hop_proposed_mask & (1UL << idx)) != 0) {
    if (s->probe_ok < 4) {
      ++s->probe_ok;
    }
  } else if (!ok) {
    s->probe_ok = 0;
  }
}

static void hop_rebuild_mask() {
  if (!hop_scoring_ok() || g_fhss_count < 8) {
    return;
  }
  uint32_t mask = g_hop_proposed_mask;
  const uint8_t max_skip = hop_max_skip();
  uint8_t added = 0;
  for (uint8_t i = 1; i < g_fhss_count; ++i) {
    hop_stat_t *s = &g_hop_stat[i];
    if (s->vis >= MLRS_HOP_WIN) {
      s->vis = (uint8_t)(s->vis / 2);
      s->fail = (uint8_t)(s->fail / 2);
    }
    if (s->vis < MLRS_HOP_MIN_VIS) {
      continue;
    }
    const uint16_t fail_pct = (uint16_t)((uint16_t)s->fail * 100U / s->vis);
    if ((mask & (1UL << i)) != 0) {
      if (s->probe_ok >= MLRS_HOP_CLEAR_OK) {
        mask &= ~(1UL << i);
        s->probe_ok = 0;
        s->vis = 0;
        s->fail = 0;
      }
    } else if (added == 0 && fail_pct >= MLRS_HOP_FAIL_PCT &&
               hop_bitcount(mask) < max_skip) {
      mask |= (1UL << i);
      s->probe_ok = 0;
      added = 1;
    }
  }
  mask = hop_sanitize_mask(mask);
  if (mask == g_hop_proposed_mask) {
    return;
  }
  g_hop_proposed_mask = mask;
  g_hop_proposed_gen = (uint8_t)(g_hop_proposed_gen + 1U);
  if (g_hop_proposed_gen == 0) {
    g_hop_proposed_gen = 1;
  }
  printf("[mLRS] rx hopmask gen=%u skip=%u/%u bits=0x%08lx\n",
         (unsigned)g_hop_proposed_gen, (unsigned)hop_bitcount(mask),
         (unsigned)g_fhss_count, (unsigned long)mask);
}
#endif

static void derive_sync_from_uid() {
  uint32_t bind_dword = ((uint32_t)UID[0]) | ((uint32_t)UID[1] << 8) |
                        ((uint32_t)UID[2] << 16) | ((uint32_t)UID[3] << 24);
  g_sync_word = crc_calculate((const uint8_t *)&bind_dword, 4);
  g_sync_word ^= (uint16_t)(0xA300U | MLRS_PROTOCOL_VERSION);
  g_fhss_seed = g_sync_word;
}

static uint8_t config_protocol() {
  elrs_config_t *cfg = elrs_config_get();
  if (cfg == nullptr) {
    return ELRS_AIR_PROTOCOL_ELRS;
  }
  uint8_t proto = cfg->reserved[ELRS_RESERVED_AIR_PROTOCOL_OFFSET];
  if (proto > ELRS_AIR_PROTOCOL_MLRS) {
    proto = ELRS_AIR_PROTOCOL_ELRS;
  }
  return proto;
}

static void save_protocol(uint8_t protocol) {
  elrs_config_t *cfg = elrs_config_get();
  if (cfg == nullptr) {
    return;
  }
  /* Do not persist mLRS across reboot until the overlay is stable. */
  (void)protocol;
  cfg->reserved[ELRS_RESERVED_AIR_PROTOCOL_OFFSET] = ELRS_AIR_PROTOCOL_ELRS;
  g_config_dirty = 1;
}

static uint8_t config_rate() {
  elrs_config_t *cfg = elrs_config_get();
  if (cfg == nullptr) {
    return 0;
  }
  return sanitize_rate(cfg->reserved[ELRS_RESERVED_MLRS_RATE_OFFSET]);
}

static void save_rate(uint8_t rate) {
  elrs_config_t *cfg = elrs_config_get();
  if (cfg == nullptr) {
    return;
  }
  cfg->reserved[ELRS_RESERVED_MLRS_RATE_OFFSET] = sanitize_rate(rate);
  g_config_dirty = 1;
}

static uint8_t config_band() {
  elrs_config_t *cfg = elrs_config_get();
  if (cfg == nullptr) {
    return MLRS_BAND_915;
  }
  return sanitize_band(cfg->reserved[ELRS_RESERVED_MLRS_BAND_OFFSET]);
}

static void save_band(uint8_t band) {
  elrs_config_t *cfg = elrs_config_get();
  if (cfg == nullptr) {
    return;
  }
  cfg->reserved[ELRS_RESERVED_MLRS_BAND_OFFSET] = sanitize_band(band);
  g_config_dirty = 1;
}

static void flush_mlrs_config() {
  if (g_config_dirty == 0 || g_active) {
    return;
  }
  g_config_dirty = 0;
  (void)elrs_config_save();
}

static uint8_t remap_rate_for_band(uint8_t from_band, uint8_t to_band,
                                   uint8_t rate) {
  rate = sanitize_rate(rate);
  from_band = sanitize_band(from_band);
  to_band = sanitize_band(to_band);
#if MLRS_HAVE_FLRC
  if (rate == MLRS_RATE_1MHZ || rate == MLRS_RATE_FLRC) return rate;
#endif
  if (from_band == to_band) {
    return rate;
  }
  if (from_band == MLRS_BAND_915 && to_band == MLRS_BAND_24) {
    if (rate == 0) {
      return 1;
    }
    if (rate == 1) {
      return 2;
    }
    return 0;
  }
  if (rate == 0) {
    return 2;
  }
  if (rate == 1) {
    return 0;
  }
  return 1;
}

#if MLRS_OTA_IS_TX
static void pack_tx_frame(tTxFrame *frame, const uint16_t rc[16],
                          uint8_t fhss_index, uint8_t seq, uint8_t lq, bool ack,
                          const uint8_t *payload, uint8_t payload_len) {
  memset(frame, 0, sizeof(*frame));
  if (payload_len > FRAME_TX_PAYLOAD_LEN) {
    payload_len = FRAME_TX_PAYLOAD_LEN;
  }
  frame->sync_word = g_sync_word;
  const uint64_t send_ctr = next_send_counter();
  if (send_ctr == 0) return;
  frame->pkt_counter = (uint32_t)send_ctr;
  frame->status.seq_no = seq & 0x7;
  frame->status.ack = ack ? 1 : 0;
  frame->status.frame_type = (g_pending_protocol == ELRS_AIR_PROTOCOL_ELRS)
                                 ? FRAME_TYPE_TX_RX_CMD
                                 : FRAME_TYPE_TX;
  frame->status.antenna = handset != nullptr &&
      mlrs_handset_fresh(micros(), handset->GetRCdataLastRecv()) ? 1 : 0;
  frame->status.transmit_antenna = (advertised_rate() >> 2) & 1U;
  frame->status.rssi_u7 = rssi_u7_from_i8(mlrs_last_rssi());
  frame->status.fhss_index_band = advertised_band() & 0x1;
  frame->status.fhss_index = fhss_index & 0x3F;
  frame->status.LQ_serial = lq;
  frame->status.spare = advertised_rate() & 0x3;
  frame->status.payload_len = payload_len;
  frame->rc1.ch0 = rc[0];
  frame->rc1.ch1 = rc[1];
  frame->rc1.ch2 = rc[2];
  frame->rc1.ch3 = rc[3];
  frame->rc2.ch4 = rc[4];
  frame->rc2.ch5 = rc[5];
  frame->rc2.ch6 = rc[6];
  frame->rc2.ch7 = rc[7];
  frame->rc2.ch8 = (uint8_t)(rc[8] / 8);
  frame->rc2.ch9 = (uint8_t)(rc[9] / 8);
  frame->rc2.ch10 = (uint8_t)(rc[10] / 8);
  frame->rc2.ch11 = (uint8_t)(rc[11] / 8);
  frame->rc1.ch12 = (rc[12] >= 1536) ? 2 : ((rc[12] <= 512) ? 0 : 1);
  frame->rc1.ch13 = (rc[13] >= 1536) ? 2 : ((rc[13] <= 512) ? 0 : 1);
  frame->rc2.ch14 = (rc[14] >= 1536) ? 2 : ((rc[14] <= 512) ? 0 : 1);
  frame->rc2.ch15 = (rc[15] >= 1536) ? 2 : ((rc[15] <= 512) ? 0 : 1);
  if (payload != nullptr && payload_len > 0) {
    memcpy(frame->payload, payload, payload_len);
  }
  g_last_ul_plen = payload_len;
  uint16_t crc;
  crc_init(&crc);
  crc_accumulate_buf(&crc, (uint8_t *)frame, 11);
  frame->crc1 = crc;
  uint8_t iv[MLRS_GCM_IV_LEN];
  mlrs_gcm_make_iv48(&g_gcm_up, MLRS_GCM_DIR_UPLINK, send_ctr, iv);
  mlrs_gcm_seal(&g_gcm_up, iv, (uint8_t *)frame, FRAME_TX_AAD_LEN,
                (uint8_t *)&frame->rc1, FRAME_TX_SEAL_LEN, frame->tag,
                FRAME_GCM_TAG_LEN);
  crc_init(&crc);
  crc_accumulate_buf(&crc, (uint8_t *)frame, FRAME_TX_RX_LEN - 2);
  frame->crc = crc;
}
#else
static uint8_t check_tx_crc(const tTxFrame *frame) {
  if (frame->sync_word != g_sync_word) {
    return 1;
  }
  if ((frame->status.frame_type != FRAME_TYPE_TX) &&
      (frame->status.frame_type != FRAME_TYPE_TX_RX_CMD)) {
    return 2;
  }
  uint16_t crc;
  crc_init(&crc);
  crc_accumulate_buf(&crc, (const uint8_t *)frame, 11);
  if (crc != frame->crc1) {
    return 3;
  }
  crc_init(&crc);
  crc_accumulate_buf(&crc, (const uint8_t *)frame, FRAME_TX_RX_LEN - 2);
  if (crc != frame->crc) {
    return 4;
  }
  return 0;
}

static uint8_t open_tx_gcm(tTxFrame *frame) {
  uint8_t iv[MLRS_GCM_IV_LEN];
  uint64_t ctr = estimate_recv_counter(frame->pkt_counter);
  /* A failed open may zero the data; keep a copy for the one retry. */
  uint8_t sealed[FRAME_TX_SEAL_LEN];
  memcpy(sealed, &frame->rc1, sizeof(sealed));
  mlrs_gcm_make_iv48(&g_gcm_up, MLRS_GCM_DIR_UPLINK, ctr, iv);
  if (!mlrs_gcm_open(&g_gcm_up, iv, (const uint8_t *)frame, FRAME_TX_AAD_LEN,
                     (uint8_t *)&frame->rc1, FRAME_TX_SEAL_LEN, frame->tag,
                     FRAME_GCM_TAG_LEN)) {
    /* The sender may have crossed 2^32 while we were not listening. */
    if (ctr + (1ULL << 32) > MLRS_GCM_CTR_MAX) {
      return 5;
    }
    ctr += (1ULL << 32);
    memcpy(&frame->rc1, sealed, sizeof(sealed));
    mlrs_gcm_make_iv48(&g_gcm_up, MLRS_GCM_DIR_UPLINK, ctr, iv);
    if (!mlrs_gcm_open(&g_gcm_up, iv, (const uint8_t *)frame, FRAME_TX_AAD_LEN,
                       (uint8_t *)&frame->rc1, FRAME_TX_SEAL_LEN, frame->tag,
                       FRAME_GCM_TAG_LEN)) {
      return 5;
    }
  }
  if (!replay_ok(ctr, false)) {
    return 6;
  }
  return 0;
}

static void unpack_tx_rc(const tTxFrame *frame, uint16_t rc[16]) {
  rc[0] = frame->rc1.ch0;
  rc[1] = frame->rc1.ch1;
  rc[2] = frame->rc1.ch2;
  rc[3] = frame->rc1.ch3;
  rc[4] = frame->rc2.ch4;
  rc[5] = frame->rc2.ch5;
  rc[6] = frame->rc2.ch6;
  rc[7] = frame->rc2.ch7;
  rc[8] = (uint16_t)(frame->rc2.ch8 * 8);
  rc[9] = (uint16_t)(frame->rc2.ch9 * 8);
  rc[10] = (uint16_t)(frame->rc2.ch10 * 8);
  rc[11] = (uint16_t)(frame->rc2.ch11 * 8);
  rc[12] = (frame->rc1.ch12 > 1) ? 2047 : ((frame->rc1.ch12 < 1) ? 0 : 1024);
  rc[13] = (frame->rc1.ch13 > 1) ? 2047 : ((frame->rc1.ch13 < 1) ? 0 : 1024);
  rc[14] = (frame->rc2.ch14 > 1) ? 2047 : ((frame->rc2.ch14 < 1) ? 0 : 1024);
  rc[15] = (frame->rc2.ch15 > 1) ? 2047 : ((frame->rc2.ch15 < 1) ? 0 : 1024);
}

static void pack_rx_frame(tRxFrame *frame, uint8_t seq, uint8_t lq, bool ack,
                          const uint8_t *payload, uint8_t payload_len) {
  memset(frame, 0, sizeof(*frame));
  if (payload_len > dl_plen()) {
    payload_len = dl_plen();
  }
  frame->sync_word = g_sync_word;
  const uint64_t send_ctr = next_send_counter();
  if (send_ctr == 0) return;
  frame->pkt_counter = (uint32_t)send_ctr;
  frame->status.seq_no = seq & 0x7;
  frame->status.ack = ack ? 1 : 0;
  frame->status.frame_type = FRAME_TYPE_RX;
  frame->status.antenna = 0;
  frame->status.transmit_antenna = 0;
  frame->status.rssi_u7 = rssi_u7_from_i8(mlrs_last_rssi());
  frame->status.LQ_rc = lq;
  frame->status.LQ_serial = lq;
  rx_set_plen(frame, payload_len);
  if (payload != nullptr && payload_len > 0) {
    memcpy(frame->payload, payload, payload_len);
  }
  g_last_dl_plen = payload_len;
  uint8_t iv[MLRS_GCM_IV_LEN];
  mlrs_gcm_make_iv48(&g_gcm_dn, MLRS_GCM_DIR_DOWNLINK, send_ctr, iv);
  mlrs_gcm_seal(&g_gcm_dn, iv, (uint8_t *)frame, FRAME_RX_AAD_LEN, frame->payload,
                dl_plen(), rx_tag(frame), FRAME_GCM_TAG_LEN);
  uint16_t crc;
  crc_init(&crc);
  crc_accumulate_buf(&crc, (uint8_t *)frame, rx_frame_len() - 2);
  rx_set_crc(frame, crc);
}

#endif

#if MLRS_OTA_IS_TX
static uint8_t check_rx_crc(const tRxFrame *frame) {
  if (frame->sync_word != g_sync_word) {
    return 1;
  }
  if (frame->status.frame_type != FRAME_TYPE_RX) {
    return 2;
  }
  uint16_t crc;
  crc_init(&crc);
  crc_accumulate_buf(&crc, (const uint8_t *)frame, rx_frame_len() - 2);
  if (crc != rx_get_crc(frame)) {
    return 4;
  }
  return 0;
}

static uint8_t open_rx_gcm(tRxFrame *frame) {
  uint8_t iv[MLRS_GCM_IV_LEN];
  uint64_t ctr = estimate_recv_counter(frame->pkt_counter);
  static uint8_t sealed[FRAME_RX_PAYLOAD_MAX]; /* static: keep 211 bytes off the RX-done stack */
  memcpy(sealed, frame->payload, sizeof(sealed));
  mlrs_gcm_make_iv48(&g_gcm_dn, MLRS_GCM_DIR_DOWNLINK, ctr, iv);
  if (!mlrs_gcm_open(&g_gcm_dn, iv, (const uint8_t *)frame, FRAME_RX_AAD_LEN,
                     frame->payload, dl_plen(), rx_tag(frame),
                     FRAME_GCM_TAG_LEN)) {
    if (ctr + (1ULL << 32) > MLRS_GCM_CTR_MAX) {
      return 5;
    }
    ctr += (1ULL << 32);
    memcpy(frame->payload, sealed, sizeof(sealed));
    mlrs_gcm_make_iv48(&g_gcm_dn, MLRS_GCM_DIR_DOWNLINK, ctr, iv);
    if (!mlrs_gcm_open(&g_gcm_dn, iv, (const uint8_t *)frame, FRAME_RX_AAD_LEN,
                       frame->payload, dl_plen(), rx_tag(frame),
                       FRAME_GCM_TAG_LEN)) {
      return 5;
    }
  }
  if (!replay_ok(ctr, true)) {
    return 6;
  }
  return 0;
}
#endif

#if MLRS_HAVE_FLRC
/* 32-bit FLRC sync word from the bind-derived 16-bit one: the word and its
 * complement, so it always has 16 ones and 16 zeros. (The driver applies the
 * SX1280 FLRC errata byte swap, as upstream ExpressLRS does.) */
static uint32_t flrc_sync_word() {
  return ((uint32_t)g_sync_word << 16) | (uint16_t)~g_sync_word;
}
#endif

static void configure_mlrs_radio() {
  const mlrs_rate_cfg_t *rate = current_rate_cfg();
  g_radio_len = FRAME_TX_RX_LEN; /* every Config sets 99 bytes */
  const uint32_t freq = fhss_curr();
  const uint8_t sync1 = (uint8_t)(g_sync_word >> 8);
  const uint8_t sync2 = (uint8_t)(g_sync_word & 0xFF);
  const bool fsk = rate->modem == MLRS_MODEM_FSK;
#if MLRS_HAVE_FLRC
  if (rate->modem == MLRS_MODEM_FLRC) {
    const uint32_t sw = flrc_sync_word();
    Radio.ConfigFlrc(rate->bw, rate->cr, rate->sf, freq, rate->preamble, sw,
                     FRAME_TX_RX_LEN, SX12XX_Radio_All);
    Radio.SetFrequencyReg(freq, SX12XX_Radio_All, false, 0);
    printf("[mLRS] FLRC %s plen=%u sync=%08lX freq=%lu\n", rate->name,
           (unsigned)FRAME_TX_RX_LEN, (unsigned long)sw, (unsigned long)freq);
    return;
  }
#endif
  if (fsk) {
    delay(5);
  }
#if defined(SIW917_ELRS_USE_UPSTREAM_TX_MAIN) || defined(SIW917_ELRS_TARGET_TX)
  RadioBandMod::Combined modulation = RadioBandMod::Combined::LORA_900;
  if (fsk) {
    modulation = RadioBandMod::Combined::GFSK_900;
  } else if (g_band == MLRS_BAND_24) {
    modulation = RadioBandMod::Combined::LORA_2G4;
  }
  Radio.Config(rate->bw, rate->sf, rate->cr, freq, rate->preamble, false,
               FRAME_TX_RX_LEN, modulation, sync1, sync2, SX12XX_Radio_All);
#else
  Radio.Config(rate->bw, rate->sf, rate->cr, freq, rate->preamble, false,
               FRAME_TX_RX_LEN, fsk, sync1, sync2,
               SX12XX_Radio_All);
#endif
  calib_image_for_freq(freq);
  Radio.SetFrequencyReg(freq, SX12XX_Radio_All, false, 0);
  if (fsk) {
    delay(5);
    printf("[mLRS] GFSK 100kbps BW=312k fdev=50k plen=%u\n",
           (unsigned)FRAME_TX_RX_LEN);
  } else if (g_band == MLRS_BAND_24) {
    printf("[mLRS] 2.4G LoRa BW=800k SF=%u CR=LI4/5 plen=%u freq=%lu\n",
           (unsigned)rate->sf, (unsigned)FRAME_TX_RX_LEN,
           (unsigned long)freq);
  }
}

static void apply_mlrs_rate() {
  if (!g_active) {
    return;
  }
  hwTimer::stop();
  Radio.SetTxIdleMode();
  arq_init();
  g_lq_window = {};
  g_peer_ready = false;
  g_have_rc = false;
  g_hello_ms = 0;
  g_hello_reply_pending = false;
#if MLRS_OTA_IS_TX
  g_tx_send_pending = 0;
  g_tx_slot_serviced = g_tx_slot_no;
  g_downlink_pending = 0;
  g_tx_tuned_freq = 0;
  g_tx_air = 0;
#else
  g_tlm_ready = 0;
  g_tlm_busy = 0;
  g_uplink_pending = 0;
#endif
  delay(5);
  fhss_generate();
  configure_mlrs_radio();
#if !MLRS_OTA_IS_TX
  mlrs_rx_apply_tlm_power(true);
#endif
  hwTimer::updateInterval(current_rate_cfg()->interval_us);
  hwTimer::resume();
#if !MLRS_OTA_IS_TX
  g_valid_window = 0;
  g_lq = 0;
  g_connected = 0;
  g_miss_streak = 0;
  g_fhss_pending_hops = 0;
  mlrs_radio_len(false, false);
  Radio.RXnb();
#endif
  printf("[mLRS] %s / %s (%u us, %u hops%s)\n",
         g_band == MLRS_BAND_24 ? "2.4GHz" : "915MHz", current_rate_cfg()->name,
         (unsigned)current_rate_cfg()->interval_us, (unsigned)g_fhss_count,
         tight_slot() ? ", tlm/2" : "");
  mavlinkx_sync_compression();
  printf("[mLRS] mavlinkx X4 opportunistic, all rates\n");
}

static void restore_elrs_radio() {
  const expresslrs_mod_settings_s *mod = ExpressLRS_currAirRate_Modparams;
  if (mod == nullptr) {
    return;
  }
  const uint32_t freq = FHSSgetInitialFreq();
  // Match ELRS SetRFLinkRate: invertIQ from UID[5], sync bytes UID[5], UID[4].
  // Using UID[4], UID[5] here made a restored TX unhearable to a fresh RX.
  const bool invertIQ = (UID[5] & 0x01) != 0;
#if defined(SIW917_ELRS_USE_UPSTREAM_TX_MAIN) || defined(SIW917_ELRS_TARGET_TX)
  Radio.Config(mod->bw, mod->sf, mod->cr, freq, mod->PreambleLen, invertIQ,
               mod->PayloadLength,
               static_cast<RadioBandMod::Combined>(mod->radio_type),
               (uint8_t)UID[5], (uint8_t)UID[4], SX12XX_Radio_All);
#else
#if MLRS_HAVE_FLRC
  if (isLr2021FlrcRadioType(mod->radio_type)) {
    // Same setup as elrs_main SetRFLinkRate (upstream ExpressLRS FLRC).
    Radio.ConfigFlrc(mod->bw, mod->cr, mod->sf, freq,
                     (uint8_t)(mod->PreambleLen / 4U - 1U),
                     ((uint32_t)UID[2] << 24) | ((uint32_t)UID[3] << 16) |
                         ((uint32_t)UID[4] << 8) | (UID[5] ^ (uint8_t)OTA_VERSION_ID),
                     mod->PayloadLength, SX12XX_Radio_All,
                     (int32_t)OtaCrcInitializer);
    Radio.SetFrequencyReg(freq, SX12XX_Radio_All, false, 0);
    return;
  }
#endif
  const bool fsk = (mod->radio_type == RADIO_TYPE_LR1121_GFSK_900) ||
                   (mod->radio_type == RADIO_TYPE_LR1121_GFSK_2G4);
  Radio.Config(mod->bw, mod->sf, mod->cr, freq, mod->PreambleLen, invertIQ,
               mod->PayloadLength, fsk, (uint8_t)UID[5], (uint8_t)UID[4],
               SX12XX_Radio_All);
#endif
  calib_image_for_freq(freq);
  Radio.SetFrequencyReg(freq, SX12XX_Radio_All, false, 0);
}

static bool mlrs_rx_age_lost(uint32_t then_ms) {
  if (then_ms == 0) {
    return false;
  }
  return (int32_t)(millis() - then_ms) > (int32_t)MLRS_LOST_MS;
}

static void mlrs_declare_lost() {
  if (!g_connected) {
    return;
  }
  g_connected = 0;
  g_have_rc = false;
  g_peer_ready = false;
  g_lq_window = {};
  hop_reset_adapt();
  setConnectionState(disconnected);
  g_print_disconnected = 1;
#if MLRS_OTA_IS_TX
  rarq_disconnected();
  siw917_tx_note_mlrs_link_lost();
#else
  tarq_disconnected();
#endif
}

static void note_valid_rx() {
  g_last_rx_ms = millis();
  if (!g_peer_ready) return;
#if MLRS_OTA_IS_TX
  /* Search/connect accumulates tock-misses; only report mid-link holes. */
  if (g_connected && g_dl_miss_run >= 4) {
    printf("[mLRS] dl hole %u\n", (unsigned)g_dl_miss_run);
  }
  g_dl_miss_run = 0;
#endif
  if (g_valid_window < 250) {
    ++g_valid_window;
  }
  g_lq = g_lq_window.add(true);
  radio_status_note_local();
#if MLRS_OTA_IS_TX
  siw917_tx_note_mlrs_downlink(
      g_lq, mlrs_last_rssi(), (int8_t)SNR_DESCALE(Radio.LastPacketSNRRaw));
#else
  uplinkLQ = g_lq;
  linkStats.uplink_Link_quality = g_lq;
  linkStats.uplink_RSSI_1 = mlrs_last_rssi();
  linkStats.uplink_SNR = (int8_t)SNR_DESCALE(Radio.LastPacketSNRRaw);
  connectionHasModelMatch = true;
  g_rate_scan_ms = g_last_rx_ms;
#endif
  if (!g_connected && g_valid_window >= 3) {
    g_connected = 1;
    setConnectionState(connected);
    g_print_connected = 1;
#if !MLRS_OTA_IS_TX
    g_had_link = true;
#endif
  } else if (g_connected) {
    connectionState = connected;
  }
}

#if MLRS_OTA_IS_TX
/* Misses are noted from the radio IRQ; mlrs_dynpower_on_event() can change
 * power and printf, so the task loop runs it once per queued miss. */
static volatile uint8_t g_dyn_miss_pending = 0;
#endif

static void note_missed_rx() {
#if MLRS_OTA_IS_TX
  if (g_connected && g_dl_miss_run < 255) {
    ++g_dl_miss_run;
  }
#endif
  if (g_valid_window > 0) {
    --g_valid_window;
  }
  g_lq = g_lq_window.add(false);
#if MLRS_OTA_IS_TX
  if (g_dyn_miss_pending < 255U) {
    ++g_dyn_miss_pending;
  }
#endif
  /* LQ only. Declaring lost from the timer tock races millis() against
   * the last CRC and flaps connected while the RF path is still fine. */
}

#if MLRS_OTA_IS_TX
static void fill_rc_from_handset(uint16_t rc[16]) {
  for (uint8_t i = 0; i < 16; ++i) {
    rc[i] = rc_from_crsf((uint16_t)ChannelData[i]);
  }
}

static bool mlrs_tx_cmd_pending() {
  return mlrs_ota_bind_change_pending() || g_pending_protocol == ELRS_AIR_PROTOCOL_ELRS ||
         g_pending_band != 0xFF || g_pending_rate != 0xFF;
}

/* Mux + X4 off the tock. 19 Hz SF6 99-byte UL+DL leaves ~5 ms; doing
 * this on the tock delayed TXnb so the downlink missed the RX window. */
static uint8_t mlrs_tx_fill_uplink(uint8_t *payload) {
  uint8_t payload_len = 0;
  {
    const uint32_t now = millis();
    const bool hm_due = (g_ul_hm_sent_gen == 0xFF) ||
                        (g_hop_gen != g_ul_hm_sent_gen) ||
                        (g_hop_mask != g_ul_hm_sent_mask) ||
                        ctrl_refresh_due(g_ul_hm_sent_ms, now);
    if (hm_due) {
      uint8_t hm[6];
      hopmask_pack(hm, g_hop_gen, g_hop_mask);
      const uint8_t next =
          mux_append(payload, payload_len, FRAME_TX_PAYLOAD_LEN, hm, 6);
      if (next != payload_len) {
        payload_len = next;
        g_ul_hm_sent_gen = g_hop_gen;
        g_ul_hm_sent_mask = g_hop_mask;
        g_ul_hm_sent_ms = now;
      }
    }
  }
  for (uint8_t items = 0; items < 2; ++items) {
    if ((g_tx_sent & 3U) == 3U && mlrs_mavlinkx_air_pending()) break;
    uint8_t tmp[64];
    uint8_t n = g_ul_hold_len;
    if (n != 0) {
      memcpy(tmp, g_ul_hold, n);
      g_ul_hold_len = 0;
    } else if (mlrs_mbridge_take_air(
                   tmp, &n, (uint8_t)(FRAME_TX_PAYLOAD_LEN - 3U))) {
      /* native mLRS Lua / MBridge, ahead of leftover ELRS CRSF */
    } else if (!otaConnector.takeQueuedPayload(
                   tmp, &n, (uint8_t)(FRAME_TX_PAYLOAD_LEN - 3U)) ||
               n == 0) {
      break;
    }
    const uint8_t next =
        mux_append(payload, payload_len, FRAME_TX_PAYLOAD_LEN, tmp, n);
    if (next == payload_len) {
      memcpy(g_ul_hold, tmp, n);
      g_ul_hold_len = n;
      break;
    }
    payload_len = next;
  }
  {
    uint8_t mav[64];
    for (uint8_t reads = 0; reads < 2; ++reads) {
      const uint8_t n =
          (uint8_t)siw917_mavlink_wifi_uplink_read_bytes(mav, sizeof(mav));
      if (n == 0) {
        break;
      }
      mlrs_tx_mavcomp_ingest_uplink(mav, n);
    }
  }
  return mavlinkx_fill_mux(payload, payload_len, FRAME_TX_PAYLOAD_LEN);
}

static void mlrs_tx_prepare_uplink() {
  if (g_ul_prep_valid || mlrs_tx_cmd_pending()) {
    return;
  }
  memset(g_ul_prep, 0, sizeof(g_ul_prep));
  g_ul_prep_len = mlrs_tx_fill_uplink(g_ul_prep);
  g_ul_prep_valid = 1;
}

static void mlrs_tx_send_frame() {
  const uint32_t tock_t0 = micros();
  if (announcing()) {
    g_fhss_i = 0;
    g_fhss_need_hop = false;
  } else if (g_fhss_need_hop) {
    fhss_hop();
    g_fhss_need_hop = false;
  }
  const uint32_t interval_ms = current_rate_cfg()->interval_us / 1000U;
  /* FSK50 / 2.4 50Hz send tlm every other slot. Scoring the skip
   * slot as a miss pins TX LQ at 50 with a perfect uplink. */
  uint32_t miss_ms = interval_ms + 8U;
  if (tight_slot()) {
    miss_ms = (interval_ms * 2U) + 8U;
  }
  if (g_last_rx_ms != 0 && (millis() - g_last_rx_ms) > miss_ms) {
    note_missed_rx();
    rarq_missed();
  }
  uint16_t rc[16];
  fill_rc_from_handset(rc);
  uint8_t payload[FRAME_TX_PAYLOAD_LEN] = {};
  uint8_t payload_len = 0;
  if (mlrs_ota_bind_change_pending()) {
    payload_len = mlrs_bind_packet(&g_bind_exchange, millis(), payload);
  } else if (g_pending_protocol == ELRS_AIR_PROTOCOL_ELRS) {
    payload[0] = MLRS_SWITCH_CMD;
    payload_len = 1;
    g_ul_prep_valid = 0;
  } else if (g_pending_band != 0xFF) {
    payload[0] = MLRS_BAND_CMD;
    payload[1] = sanitize_band(g_pending_band);
    payload[2] = sanitize_rate(g_pending_rate != 0xFF ? g_pending_rate : g_rate);
    payload_len = 3;
    g_ul_prep_valid = 0;
  } else if (g_pending_rate != 0xFF) {
    payload[0] = MLRS_RATE_CMD;
    payload[1] = sanitize_rate(g_pending_rate);
    payload_len = 2;
    g_ul_prep_valid = 0;
  } else if (!g_peer_ready || (uint32_t)(millis() - g_hello_ms) >= 1000U) {
    payload_len = mlrs_pack_hello(payload);
    g_hello_ms = millis();
  } else if (g_ul_prep_valid) {
    memcpy(payload, g_ul_prep, g_ul_prep_len);
    payload_len = g_ul_prep_len;
    g_ul_prep_valid = 0;
    g_ul_prep_len = 0;
  } else {
    payload_len = mlrs_tx_fill_uplink(payload);
  }
  if (!mlrs_send_counter_reserved()) {
    ++g_ctr_tx_blocked;
    g_fhss_need_hop = true;
    return;
  }
  pack_tx_frame(&g_tx_frame, rc, g_fhss_i, g_seq++, g_lq,
                (g_rarq_ack & 1U) != 0U, payload, payload_len);
  {
    const uint32_t freq = fhss_curr();
    if (freq != g_tx_tuned_freq) {
      Radio.SetFrequencyReg(freq, SX12XX_Radio_All, false, 0);
      g_tx_tuned_freq = freq;
    }
  }
  if (!mlrs_send_counter_reserved()) {
    /* No durable IV reservation for this counter: do not transmit. Keep
     * hopping so the RX stays in step until the save succeeds. */
    ++g_ctr_tx_blocked;
    g_fhss_need_hop = true;
    return;
  }
  g_tx_air = 1;
  g_tx_air_started_us = micros();
  if (!mlrs_radio_len(true, false)) {
    g_tx_air = 0;
    g_fhss_need_hop = true;
    if (mlrs_radio_len(false, false)) Radio.RXnb();
    return;
  }
  Radio.TXnb((uint8_t *)&g_tx_frame, false, nullptr, mlrs_tx_radio());
#if MLRS_HAVE_FLRC
  if (!Radio.LastTxStartSuccessful()) {
    g_tx_air = 0;
    mlrs_radio_len(false, false);
    Radio.RXnb();
  }
#endif
  ++g_tx_sent;
  g_fhss_need_hop = true;
  if (g_pending_protocol == ELRS_AIR_PROTOCOL_ELRS && !g_logged_switch_cmd) {
    g_logged_switch_cmd = true;
    printf("[mLRS] tx switch cmd hop=%u plen=%u\n", (unsigned)g_fhss_i,
           (unsigned)payload_len);
  }
  if (g_tx_sent == 1) {
    printf("[mLRS] first TX hop=%u freq=%lu Hz plen=%u\n", (unsigned)g_fhss_i,
           (unsigned long)fhss_curr(), (unsigned)FRAME_TX_RX_LEN);
  }
  {
    const uint32_t dt = micros() - tock_t0;
    g_tock_us_last = dt;
    if (dt > g_tock_us_max) {
      g_tock_us_max = dt;
    }
  }
}

static void mlrs_tx_tock() {
  g_tx_deadline_us = micros();
  ++g_tx_slot_no;
  g_tx_send_pending = 1;
}

static void mlrs_tx_done() {
  g_tx_air = 0;
  if (mlrs_radio_len(false, true)) Radio.RXnb();
}

static bool mlrs_tx_rx_done(SX12xxDriverCommon::rx_status) {
  tRxFrame copy = {};
  memcpy(&copy, Radio.RXdataBuffer, rx_frame_len());
  const uint8_t fail = check_rx_crc(&copy);
  if (fail != 0 && mlrs_recent_good_copy()) {
    return true; /* other radio's corrupt copy of a frame we already have */
  }
  if (fail == 0 && mlrs_is_duplicate(copy.pkt_counter)) {
    return true; /* other radio's copy: do not re-run ARQ for the same seq */
  }
  if (fail == 0 && estimate_recv_counter(copy.pkt_counter) < g_recv_highest) {
    ++g_rx_stale; /* replayed or stale downlink */
    return true;
  }
  memcpy(&g_rx_frame, &copy, sizeof(g_rx_frame));
  if (fail != 0) {
    g_last_rx_fail = fail;
    if (fail == 1) {
      ++g_rx_junk;
    } else {
      ++g_rx_fail;
      note_missed_rx();
      rarq_missed();
    }
    return true;
  }
  /* Seq is in the CRC'd header. Apply ACK here so the next uplink
   * (often packed in this same task pass after deferred ISR) is not
   * one seq late — that was 50% arq r at 31 Hz. Do not GCM here. */
  mlrs_note_good_copy(g_rx_frame.pkt_counter);
  Radio.GetLastPacketStats(); /* RSSI/SNR for linkstats and dynamic power */
  g_downlink_pending = 1;
  return true;
}

static void mlrs_tx_process_downlink() {
  const uint64_t previous_counter = g_recv_highest;
  const uint8_t fail = open_rx_gcm(&g_rx_frame);
  if (fail != 0) {
    g_last_rx_fail = fail;
    ++g_rx_fail;
    note_missed_rx();
    rarq_missed();
    return;
  }
  ++g_rx_ok;
  const bool new_counter = g_recv_highest > previous_counter;
  rarq_received((uint8_t)g_rx_frame.status.seq_no);
  if (!new_counter) return; // ACK an ARQ retry; do not refresh liveness or deliver again.
  if (rx_get_plen(&g_rx_frame) == MLRS_HELLO_LEN &&
      g_rx_frame.payload[0] == MLRS_AIR_HELLO) {
    g_peer_ready = mlrs_check_hello(g_rx_frame.payload, MLRS_HELLO_LEN);
    if (g_peer_ready && g_bind_tx_journal_pending && !mlrs_ota_bind_change_pending())
      g_bind_tx_peer_confirmed = true;
    note_valid_rx();
    return;
  }
  if (rx_get_plen(&g_rx_frame) == 10 && g_rx_frame.payload[0] == MLRS_AIR_BIND_CHANGE) {
    receive_bind_change(g_rx_frame.payload, 10);
    note_valid_rx();
    return;
  }
  note_valid_rx();
  if (!g_peer_ready || mlrs_ota_bind_change_pending()) return;
  if (g_rarq_lost) {
    mlrs_mavlinkx_air_lost();
  }
  g_last_dl_plen = (uint8_t)rx_get_plen(&g_rx_frame);
  radio_status_note_rem((uint8_t)g_rx_frame.status.rssi_u7);
  mlrs_dynpower_on_event(true, (uint8_t)g_rx_frame.status.LQ_rc,
                         rssi_i8_from_u7((uint8_t)g_rx_frame.status.rssi_u7));
  if (g_rarq_accept && rx_get_plen(&g_rx_frame) > 0) {
    const uint8_t *p = g_rx_frame.payload;
    uint8_t len = (uint8_t)rx_get_plen(&g_rx_frame);
    if (len > dl_plen()) {
      len = dl_plen();
    }
    auto deliver = [](const uint8_t *f, uint8_t n) {
      if (f == nullptr || n == 0) {
        return;
      }
      if (f[0] == MLRS_AIR_HOPMASK) {
        uint8_t gen = 0;
        uint32_t mask = 0;
        if (hopmask_parse(f, n, &gen, &mask)) {
          hopmask_apply(gen, mask);
        }
      } else if (f[0] == MLRS_AIR_MBRIDGE) {
        mlrs_mbridge_accept_downlink(f, n);
      } else if (f[0] == MLRS_AIR_MAVLINKX) {
        mlrs_mavlinkx_ingest_air(f + 1, (uint8_t)(n - 1U));
        uint8_t mav[64];
        uint8_t k;
        while ((k = mlrs_mavlinkx_take_mav(mav, sizeof(mav))) != 0) {
          (void)siw917_mavlink_wifi_enqueue_downlink(mav, k);
        }
      } else if (f[0] == 0xFD || f[0] == 0xFE) {
        (void)siw917_mavlink_wifi_enqueue_downlink(f, n);
      } else {
        uint8_t tmp[64];
        // RF telemetry must not enter the handset RC decoder or expose
        // bytes beyond the authenticated payload to the CRSF router.
        if (n < CRSF_MIN_PACKET_LEN || n > sizeof(tmp) ||
            f[1] < 2 || (uint16_t)f[1] + CRSF_FRAME_NOT_COUNTED_BYTES != n ||
            f[2] == CRSF_FRAMETYPE_RC_CHANNELS_PACKED ||
            (f[2] >= CRSF_FRAMETYPE_DEVICE_PING &&
             f[1] < CRSF_FRAME_LENGTH_EXT_TYPE_CRC)) return;
        memcpy(tmp, f, n);
        crsfRouter.processMessage(&otaConnector, (crsf_header_t *)tmp);
      }
    };
    if (len >= 2 && p[0] == MLRS_MUX_MAGIC) {
      uint8_t n = p[1];
      uint8_t i = 2;
      while (n-- != 0 && i < len) {
        const uint8_t fl = p[i++];
        if (fl == 0 || (uint16_t)i + fl > len) {
          break;
        }
        deliver(p + i, fl);
        i = (uint8_t)(i + fl);
      }
    } else {
      deliver(p, len);
    }
  }
}

static void notify_rx_protocol(uint8_t protocol) {
  static uint8_t payload[4 + 1 + 4];
  memset(payload, 0, sizeof(payload));
  payload[0] = MSP_ELRS_SET_AIR_PROTOCOL;
  payload[1] = protocol;
  payload[2] = advertised_rate();
  payload[3] = sanitize_band(g_band);
  uint8_t n = 4;
  if (protocol == ELRS_AIR_PROTOCOL_MLRS) {
    /* The key itself never goes over RF (it used to be sent here in clear).
     * Send its ID so the RX can refuse a switch it could not decrypt. */
    payload[4] = MLRS_KEY_ID_TAG;
    current_key_id(payload + 5);
    n = (uint8_t)(4 + 1 + 4);
  }
  DataUlSender.SetDataToTransmit(payload, n);
}
#else
static void apply_rc_to_elrs(const uint16_t rc[16]) {
  for (uint8_t i = 0; i < 16; ++i) {
    ChannelData[i] = rc_to_crsf(rc[i]);
  }
}

static void mlrs_rx_hop_listen() {
  if (g_fhss_follow) {
    fhss_hop();
  }
  if (mlrs_radio_len(false, false))
    Radio.SetFrequencyReg(fhss_curr(), SX12XX_Radio_All, true, 0);
  else g_fhss_arm_rx = 1;
}

static uint8_t mlrs_rx_pack_state(uint8_t *dst, uint8_t max) {
  const uint8_t nvals = (uint8_t)(MLRS_P_COUNT - MLRS_P_RX_PROTOCOL);
  const uint8_t n = (uint8_t)(2 + nvals);
  if (dst == nullptr || max < n) {
    return 0;
  }
  dst[0] = MLRS_AIR_MBRIDGE;
  dst[1] = MLRS_AIR_RX_STATE;
  memset(dst + 2, 0, nvals);
  elrs_config_t *cfg = elrs_config_get();
  if (cfg == nullptr) {
    return n;
  }
  const uint8_t proto =
      elrs_serial_protocol_to_lua_selection(cfg->serial_protocol);
  dst[2 + (MLRS_P_RX_PROTOCOL - MLRS_P_RX_PROTOCOL)] = proto;
  dst[2 + (MLRS_P_RX_ACTIVE - MLRS_P_RX_PROTOCOL)] = proto;
  dst[2 + (MLRS_P_RX_SBUS_FS - MLRS_P_RX_PROTOCOL)] =
      (cfg->failsafe_mode > 1) ? 1 : cfg->failsafe_mode;
  dst[2 + (MLRS_P_RX_TGT_SYS - MLRS_P_RX_PROTOCOL)] =
      cfg->mavlink_target_sys_id;
  dst[2 + (MLRS_P_RX_SRC_SYS - MLRS_P_RX_PROTOCOL)] =
      cfg->mavlink_source_sys_id;
  dst[2 + (MLRS_P_RX_TLM_OFF - MLRS_P_RX_PROTOCOL)] = cfg->force_tlm ? 1 : 0;
  {
    uint8_t pwr = 4;
    if (cfg->tx_power != ELRS_TX_POWER_MATCH_TX_DBM) {
      static const int8_t kDbm[] = {10, 14, 17, 20};
      for (uint8_t i = 0; i < 4; ++i) {
        if (kDbm[i] == cfg->tx_power) {
          pwr = i;
          break;
        }
      }
    }
    dst[2 + (MLRS_P_RX_TLM_PWR - MLRS_P_RX_PROTOCOL)] = pwr;
  }
  dst[2 + (MLRS_P_RX_BLE_RID - MLRS_P_RX_PROTOCOL)] =
      elrs_config_get_ble_remote_id() ? 1 : 0;
  dst[2 + (MLRS_P_RX_WIFI - MLRS_P_RX_PROTOCOL)] = 0;
  dst[2 + (MLRS_P_RX_TEAM_CH - MLRS_P_RX_PROTOCOL)] =
      (cfg->teamrace_channel > 10) ? 10 : cfg->teamrace_channel;
  dst[2 + (MLRS_P_RX_TEAM_POS - MLRS_P_RX_PROTOCOL)] =
      (cfg->teamrace_position > 7) ? 7 : cfg->teamrace_position;
  dst[2 + (MLRS_P_RX_BIND_STOR - MLRS_P_RX_PROTOCOL)] =
      (cfg->bind_storage > 3) ? 0 : cfg->bind_storage;
  dst[2 + (MLRS_P_RX_BIND_MODE - MLRS_P_RX_PROTOCOL)] = 0;
  dst[2 + (MLRS_P_RX_MODEL_ID - MLRS_P_RX_PROTOCOL)] =
      (cfg->model_id == 0xFF) ? 0
      : (cfg->model_id >= 63) ? 64
                              : (uint8_t)(cfg->model_id + 1);
  return n;
}

static bool rx_serial_is_mavlink() {
  elrs_config_t *cfg = elrs_config_get();
  return cfg != nullptr &&
         elrs_serial_protocol_to_lua_selection(cfg->serial_protocol) ==
             ELRS_SERIAL_PROTOCOL_LUA_SELECTION_MAVLINK;
}

static bool mavlinkx_try_mux_item(uint8_t *payload, uint8_t *payload_len,
                                  const uint8_t *tmp, uint8_t n) {
  const uint8_t next =
      mux_append(payload, *payload_len, dl_plen(), tmp, n);
  if (next == *payload_len) {
    memcpy(g_dn_hold, tmp, n);
    g_dn_hold_len = n;
    return false;
  }
  *payload_len = next;
  return true;
}

static void mlrs_rx_prepare_tlm() {
  /* May run while g_tlm_busy: TXnb copies the buffer onto the chip
   * before returning, so g_rx_frame is free for the next seq. */
  if (g_tlm_ready || !mlrs_send_counter_reserved()) {
    return;
  }
  const uint8_t seq = tarq_next_seq();
  uint8_t payload[FRAME_RX_PAYLOAD_MAX] = {};
  uint8_t payload_len = 0;
  if (mlrs_ota_bind_change_pending() || g_hello_reply_pending || !g_peer_ready ||
      (uint32_t)(millis() - g_hello_ms) >= 1000U) {
    if (mlrs_ota_bind_change_pending()) {
      // DONE is acknowledged only after durable storage succeeds.
      if (g_bind_exchange.phase == MLRS_BIND_DONE && !g_bind_staged) return;
      payload_len = mlrs_bind_packet(&g_bind_exchange, millis(), payload);
    } else {
      payload_len = mlrs_pack_hello(payload);
      g_hello_ms = millis();
      g_hello_reply_pending = false;
    }
    pack_rx_frame(&g_rx_frame, seq, g_lq, false, payload, payload_len);
    g_rx_frame_valid = g_tlm_ready = 1;
    return;
  }
  hop_rebuild_mask();
  const uint32_t now = millis();
  {
    const bool hm_due = (g_hm_sent_gen == 0xFF) ||
                        (g_hop_proposed_gen != g_hm_sent_gen) ||
                        (g_hop_proposed_mask != g_hm_sent_mask) ||
                        ctrl_refresh_due(g_hm_sent_ms, now);
    if (hm_due) {
      uint8_t hm[6];
      hopmask_pack(hm, g_hop_proposed_gen, g_hop_proposed_mask);
      const uint8_t next =
          mux_append(payload, payload_len, dl_plen(), hm, 6);
      if (next != payload_len) {
        payload_len = next;
        g_hm_sent_gen = g_hop_proposed_gen;
        g_hm_sent_mask = g_hop_proposed_mask;
        g_hm_sent_ms = now;
      }
    }
  }
  uint8_t st[32];
  const uint8_t sn = mlrs_rx_pack_state(st, sizeof(st));
  if (sn != 0) {
    const bool st_due =
        (g_st_sent_len != sn) || (memcmp(g_st_sent, st, sn) != 0) ||
        ctrl_refresh_due(g_st_sent_ms, now);
    if (st_due) {
      const uint8_t next =
          mux_append(payload, payload_len, dl_plen(), st, sn);
      if (next != payload_len) {
        payload_len = next;
        memcpy(g_st_sent, st, sn);
        g_st_sent_len = sn;
        g_st_sent_ms = now;
      }
    }
  }
  const bool mavlink_uart = rx_serial_is_mavlink();
  /* Held leftover is always a mux candidate (CRSF), never mid-MAVLink. */
  if (g_dn_hold_len != 0) {
    uint8_t tmp[64];
    const uint8_t n = g_dn_hold_len;
    memcpy(tmp, g_dn_hold, n);
    g_dn_hold_len = 0;
    if (tmp[0] == 0xFD || tmp[0] == 0xFE) {
      mlrs_mavlinkx_ingest_mav(tmp, n);
    } else if (!mavlinkx_try_mux_item(payload, &payload_len, tmp, n)) {
      payload_len =
          mavlinkx_fill_mux(payload, payload_len, dl_plen());
      pack_rx_frame(&g_rx_frame, seq, g_lq, false, payload, payload_len);
      g_rx_frame_valid = 1;
      g_tlm_ready = 1;
      return;
    }
  }
  for (uint8_t reads = 0; reads < 3; ++reads) {
    uint8_t tmp[64];
    const uint8_t n = mlrs_elrs_rx_take_downlink(tmp, sizeof(tmp));
    if (n == 0) {
      break;
    }
    if (tmp[0] == 0xFD || tmp[0] == 0xFE) {
      mlrs_mavlinkx_ingest_mav(tmp, n);
      continue;
    }
    if (!mavlinkx_try_mux_item(payload, &payload_len, tmp, n)) {
      break;
    }
  }
  for (uint8_t reads = 0; reads < 3; ++reads) {
    uint8_t tmp[64];
    const uint8_t n = mlrs_elrs_rx_take_serial(tmp, sizeof(tmp));
    if (n == 0) {
      break;
    }
    if (mavlink_uart || tmp[0] == 0xFD || tmp[0] == 0xFE) {
      g_rs_bytes_link_out += n;
      mlrs_mavlinkx_ingest_mav(tmp, n);
      continue;
    }
    if (!mavlinkx_try_mux_item(payload, &payload_len, tmp, n)) {
      break;
    }
  }
  payload_len =
      mavlinkx_fill_mux(payload, payload_len, dl_plen());
  pack_rx_frame(&g_rx_frame, seq, g_lq, false, payload, payload_len);
  g_rx_frame_valid = 1;
  g_tlm_ready = 1;
}

static int8_t mlrs_rx_clamp_tlm_dbm(int8_t dbm, bool subghz) {
  const int8_t max_dbm =
      subghz ? ELRS_TX_POWER_SUBGHZ_MAX_DBM : ELRS_TX_POWER_2G4_MAX_DBM;
  if (dbm < ELRS_TX_POWER_MIN_DBM) {
    return ELRS_TX_POWER_MIN_DBM;
  }
  if (dbm > max_dbm) {
    return max_dbm;
  }
  return dbm;
}

static int8_t mlrs_rx_desired_tlm_dbm() {
  elrs_config_t *cfg = elrs_config_get();
  int8_t dbm = (cfg != nullptr) ? cfg->tx_power : ELRS_TX_POWER_DEFAULT_DBM;
  if (dbm == ELRS_TX_POWER_MATCH_TX_DBM) {
    /* Overlay frames do not carry TX dBm. MatchTX uses the 20 dBm default. */
    dbm = ELRS_TX_POWER_DEFAULT_DBM;
  }
  return dbm;
}

static void mlrs_rx_apply_tlm_power(bool commit) {
  const int8_t want = mlrs_rx_desired_tlm_dbm();
  const int8_t lf = mlrs_rx_clamp_tlm_dbm(want, true);
  const int8_t hf = mlrs_rx_clamp_tlm_dbm(want, false);
  Radio.SetOutputPower(lf, true);
  Radio.SetOutputPower(hf, false);
  g_rx_tlm_dbm = (sanitize_band(g_band) == MLRS_BAND_24) ? hf : lf;
  if (commit && !g_tlm_busy) {
    Radio.CommitOutputPowerForNextTx();
  }
}

static void mlrs_rx_air_tx(tRxFrame *frame) {
  if (g_tlm_busy) {
    return;
  }
  if (!mlrs_send_counter_reserved()) {
    ++g_ctr_tx_blocked; /* no durable IV reservation: do not transmit */
    return;
  }
  if (Radio.HasPendingOutputPower()) {
    Radio.CommitOutputPowerForNextTx();
  }
  g_tlm_busy = 1;
  g_tlm_busy_ms = millis();
  if (!mlrs_radio_len(true, false)) {
    g_tlm_busy = 0;
    g_tlm_busy_ms = 0;
    mlrs_rx_hop_listen();
    return;
  }
  Radio.TXnb((uint8_t *)frame, false, nullptr, mlrs_tx_radio());
#if MLRS_HAVE_FLRC
  if (!Radio.LastTxStartSuccessful()) {
    g_tlm_busy = 0;
    g_tlm_busy_ms = 0;
    mlrs_rx_hop_listen();
  }
#endif
  ++g_tx_sent;
}

static void mlrs_rx_send_tlm() {
  if (g_tlm_busy) {
    /* Do not hop/listen over an in-flight telemetry TX. That aborts the
     * radio before TXdone, so g_tlm_busy never clears. */
    return;
  }
  if (tarq_should_retry()) {
    // Retry the sealed packet and keep the next prepared payload intact.
    mlrs_rx_air_tx(&g_rx_sent);
    return;
  }
  /* Do not GCM-seal the current seq here. A late first-time seal
   * misses the TX RX window. Skip this slot if it is not packed. */
  if (!g_tlm_ready) {
    mlrs_rx_hop_listen();
    return;
  }
  memcpy(&g_rx_sent, &g_rx_frame, sizeof(g_rx_sent));
  g_rx_sent_valid = 1;
  tarq_note_sent((uint8_t)g_rx_frame.status.seq_no);
  g_tlm_ready = 0;
  mlrs_rx_air_tx(&g_rx_frame);
  mlrs_rx_prepare_tlm();
}

static void mlrs_rx_done_tx() {
  g_tlm_busy = 0;
  g_tlm_busy_ms = 0;
  g_fhss_do_hop = 1;
  g_fhss_arm_rx = 1;
}

static uint8_t mlrs_clamp_u8(uint8_t v, uint8_t lo, uint8_t hi) {
  if (v < lo) {
    return lo;
  }
  if (v > hi) {
    return hi;
  }
  return v;
}

static int8_t mlrs_tlm_power_to_dbm(uint8_t sel) {
  static const int8_t kDbm[] = {10, 14, 17, 20};
  if (sel >= 4) {
    return ELRS_TX_POWER_MATCH_TX_DBM;
  }
  return kDbm[sel];
}

static void mlrs_rx_apply_mbridge(const uint8_t *f, uint8_t n) {
  if (f == nullptr || n < 2 || f[0] != MLRS_AIR_MBRIDGE) {
    return;
  }
  const uint8_t cmd = f[1];
  if (cmd == 13) {
    (void)elrs_config_save();
    printf("[mLRS] rx MBridge PARAM_STORE\n");
    return;
  }
  if (cmd == 12 && n >= 8 && f[2] == MLRS_P_BIND) {
    printf("[mLRS] legacy bind request ignored; use coordinated bind\n");
    return;
  }
  if (cmd != 12 || n < 4) {
    return;
  }
  const uint8_t idx = f[2];
  const uint8_t val = f[3];
  static uint8_t last_idx = 0xFF;
  static uint8_t last_val = 0xFF;
  const bool dup = (idx == last_idx && val == last_val);
  last_idx = idx;
  last_val = val;
  printf("[mLRS] rx MBridge PARAM_SET idx=%u val=%u%s\n", (unsigned)idx,
         (unsigned)val, dup ? " (repeat)" : "");
  if (dup && idx != MLRS_P_RX_BLE_RID && idx != MLRS_P_RX_WIFI &&
      idx != MLRS_P_RX_BIND_MODE) {
    return;
  }
  elrs_config_t *cfg = elrs_config_get();
  if (cfg == nullptr) {
    printf("[mLRS] rx MBridge PARAM_SET dropped, no config\n");
    return;
  }
  switch (idx) {
  case MLRS_P_RX_PROTOCOL:
    cfg->serial_protocol = elrs_serial_protocol_from_lua_selection(
        mlrs_clamp_u8(val, 0, ELRS_SERIAL_PROTOCOL_LUA_SELECTION_MAX));
    (void)elrs_config_save_with_rf_rearm();
    break;
  case MLRS_P_RX_SBUS_FS:
    cfg->failsafe_mode =
        mlrs_clamp_u8(val, ELRS_FAILSAFE_NO_PULSES, ELRS_FAILSAFE_LAST);
    break;
  case MLRS_P_RX_TGT_SYS:
    cfg->mavlink_target_sys_id = mlrs_clamp_u8(val, 1, 255);
    break;
  case MLRS_P_RX_SRC_SYS:
    cfg->mavlink_source_sys_id = mlrs_clamp_u8(val, 1, 255);
    break;
  case MLRS_P_RX_TLM_OFF:
    cfg->force_tlm = val != 0 ? 1 : 0;
    siw917_rx_set_force_telemetry_off(cfg->force_tlm);
    break;
  case MLRS_P_RX_TLM_PWR:
    cfg->tx_power = mlrs_tlm_power_to_dbm(val);
    mlrs_rx_apply_tlm_power(!g_tlm_busy);
    printf("[mLRS] rx tlm power -> %d dBm\n", (int)g_rx_tlm_dbm);
    break;
  case MLRS_P_RX_BLE_RID: {
    const bool enabled = val != 0;
    elrs_config_set_ble_remote_id(enabled);
    (void)ble_remote_id_service_start(enabled);
    printf("[mLRS] rx BLE RemoteID %s\n", enabled ? "On" : "Off");
    break;
  }
  case MLRS_P_RX_WIFI:
    if (val != 0) {
      elrs_cpp_request_wifi_mode();
    }
    break;
  case MLRS_P_RX_TEAM_CH:
    cfg->teamrace_channel = mlrs_clamp_u8(val, 0, 10);
    break;
  case MLRS_P_RX_TEAM_POS:
    cfg->teamrace_position = mlrs_clamp_u8(val, 0, 7);
    break;
  case MLRS_P_RX_BIND_STOR:
    elrs_apply_bind_storage_change(mlrs_clamp_u8(val, 0, 3));
    break;
  case MLRS_P_RX_BIND_MODE:
    if (val != 0 && cfg->bind_storage != ELRS_BIND_STORAGE_ADMINISTERED) {
      elrs_enter_binding_mode();
    }
    break;
  case MLRS_P_RX_MODEL_ID: {
    const uint8_t selection = mlrs_clamp_u8(val, 0, 64);
    cfg->model_id = (selection == 0) ? (uint8_t)0xFF : (uint8_t)(selection - 1);
    siw917_rx_set_model_match_id(cfg->model_id);
    break;
  }
  default:
    break;
  }
}

static void mlrs_rx_process_uplink() {
  /* Work on a snapshot. deliver() can save config (MBridge params, bind:
   * ~50 ms), and the next uplink's RX_DONE then overwrote g_tx_frame while
   * its mux items were still being parsed. */
  tTxFrame frame;
  {
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    memcpy(&frame, &g_tx_frame, sizeof(frame));
    __set_PRIMASK(primask);
  }
  const uint8_t fail = open_tx_gcm(&frame);
  if (fail != 0) {
    g_last_rx_fail = fail;
    ++g_rx_fail;
    g_rx_need_rearm = 1;
    g_fhss_arm_rx = 1;
    return;
  }
  g_slot_rx = 1;
  g_miss_streak = 0;
  fhss_set_index(frame.status.fhss_index);
  g_fhss_follow = true;
  tarq_ack((uint8_t)frame.status.ack);
  g_tlm_slot_skip = tight_slot() && ((g_rx_ok & 1U) != 0U);
  g_tlm_slot_pending = 1;
  ++g_rx_ok;
  if (frame.status.payload_len == MLRS_HELLO_LEN && frame.payload[0] == MLRS_AIR_HELLO) {
    g_peer_ready = mlrs_check_hello(frame.payload, MLRS_HELLO_LEN);
    if (g_peer_ready) g_hello_reply_pending = true;
  }
  if (g_bind_exchange.phase == MLRS_BIND_DONE && g_bind_staged &&
      (!frame.status.payload_len || frame.payload[0] != MLRS_AIR_BIND_CHANGE)) {
    g_bind_exchange.finished = g_bind_candidate;
  }
  note_valid_rx();
  if (frame.status.payload_len == 10 && frame.payload[0] == MLRS_AIR_BIND_CHANGE) {
    receive_bind_change(frame.payload, 10);
    g_have_rc = false;
    return;
  }
  if (!g_peer_ready || mlrs_ota_bind_change_pending()) return;
  radio_status_note_rem((uint8_t)frame.status.rssi_u7);
  hop_note((uint8_t)frame.status.fhss_index, true);
  if ((frame.status.fhss_index_band != g_band) &&
      (frame.status.fhss_index_band < MLRS_BAND_COUNT)) {
    g_pending_band = (uint8_t)frame.status.fhss_index_band;
  }
  const uint8_t advertised = (uint8_t)(frame.status.spare | (frame.status.transmit_antenna << 2));
  g_last_rx_spare = advertised;
  if (frame.status.payload_len >= 2 &&
      frame.payload[0] == MLRS_RATE_CMD &&
      frame.payload[1] < MLRS_RATE_COUNT) {
    g_pending_rate = frame.payload[1];
  } else if (frame.status.payload_len >= 3 &&
             frame.payload[0] == MLRS_BAND_CMD) {
    if (frame.payload[1] < MLRS_BAND_COUNT) {
      g_pending_band = frame.payload[1];
    }
    if (frame.payload[2] < MLRS_RATE_COUNT) {
      g_pending_rate = frame.payload[2];
    }
  } else if (advertised != g_rate && advertised < MLRS_RATE_COUNT) {
    g_pending_rate = advertised;
  }
  uint16_t rc[16];
  unpack_tx_rc(&frame, rc);
  g_have_rc = g_peer_ready && frame.status.antenna && !mlrs_ota_bind_change_pending();
  if (g_have_rc) {
    apply_rc_to_elrs(rc);
    g_last_rc_ms = millis();
  }
  if (frame.status.payload_len == MLRS_HELLO_LEN && frame.payload[0] == MLRS_AIR_HELLO) return;
  if (frame.status.frame_type == FRAME_TYPE_TX_RX_CMD ||
      (frame.status.payload_len == 1 &&
       frame.payload[0] == MLRS_SWITCH_CMD)) {
    if (g_pending_protocol != ELRS_AIR_PROTOCOL_ELRS) {
      printf("[mLRS] rx switch cmd -> ELRS type=%u plen=%u\n",
             (unsigned)frame.status.frame_type,
             (unsigned)frame.status.payload_len);
      g_pending_protocol = ELRS_AIR_PROTOCOL_ELRS;
    }
    g_apply_at_ms = millis() + 100;
    g_fhss_follow = false;
  } else if (frame.status.payload_len >= 3 &&
             frame.payload[0] == MLRS_BAND_CMD) {
    static uint8_t logged_band = 0xFF;
    static uint8_t logged_band_rate = 0xFF;
    if (logged_band != frame.payload[1] ||
        logged_band_rate != frame.payload[2]) {
      logged_band = frame.payload[1];
      logged_band_rate = frame.payload[2];
      printf("[mLRS] rx band cmd -> %s / %s\n",
             frame.payload[1] == MLRS_BAND_24 ? "2.4GHz" : "915MHz",
             kRates[sanitize_band(frame.payload[1])]
                   [sanitize_rate(frame.payload[2])]
                       .name);
    }
  } else if (frame.status.payload_len >= 2 &&
             frame.payload[0] == MLRS_RATE_CMD) {
    static uint8_t logged_rate = 0xFF;
    if (logged_rate != frame.payload[1]) {
      logged_rate = frame.payload[1];
      printf("[mLRS] rx rate cmd -> %s spare=%u\n",
             kRates[sanitize_band(g_band)][sanitize_rate(frame.payload[1])]
                 .name,
             (unsigned)g_last_rx_spare);
    }
  } else if (frame.status.payload_len > 0) {
    const uint8_t *p = frame.payload;
    uint8_t len = (uint8_t)frame.status.payload_len;
    if (len > FRAME_TX_PAYLOAD_LEN) {
      len = FRAME_TX_PAYLOAD_LEN;
    }
    auto deliver = [](const uint8_t *f, uint8_t n) {
      if (f == nullptr || n == 0) {
        return;
      }
      if (f[0] == MLRS_AIR_HOPMASK) {
        uint8_t gen = 0;
        uint32_t mask = 0;
        if (hopmask_parse(f, n, &gen, &mask)) {
          hopmask_apply(gen, mask);
        }
        return;
      }
      if (f[0] == MLRS_AIR_MBRIDGE) {
        mlrs_rx_apply_mbridge(f, n);
        return;
      }
      if (f[0] == MLRS_AIR_MAVLINKX) {
        mlrs_mavlinkx_ingest_air(f + 1, (uint8_t)(n - 1U));
        uint8_t mav[64];
        uint8_t k;
        while ((k = mlrs_mavlinkx_take_mav(mav, sizeof(mav))) != 0) {
          mlrs_elrs_rx_write_serial(mav, k);
        }
        return;
      }
      mlrs_elrs_rx_accept_uplink(f, n);
    };
    if (len >= 2 && p[0] == MLRS_MUX_MAGIC) {
      uint8_t n = p[1];
      uint8_t i = 2;
      while (n-- != 0 && i < len) {
        const uint8_t fl = p[i++];
        if (fl == 0 || (uint16_t)i + fl > len) {
          break;
        }
        deliver(p + i, fl);
        i = (uint8_t)(i + fl);
      }
    } else {
      deliver(p, len);
    }
  }
}

static bool mlrs_rx_rx_done(SX12xxDriverCommon::rx_status) {
  tTxFrame copy;
  memcpy(&copy, Radio.RXdataBuffer, sizeof(copy));
  const uint8_t fail = check_tx_crc(&copy);
  if (fail != 0 && fail != 4 && mlrs_recent_good_copy()) {
    return false; /* other radio's corrupt copy of a frame we already have */
  }
  if ((fail == 0 || fail == 4) && mlrs_is_duplicate(copy.pkt_counter)) {
    return false; /* other radio's copy: already being processed */
  }
  if ((fail == 0 || fail == 4) &&
      estimate_recv_counter(copy.pkt_counter) <= g_recv_highest) {
    ++g_rx_stale; /* replayed or stale uplink: keep the hop index */
    return false;
  }
  memcpy(&g_tx_frame, &copy, sizeof(g_tx_frame));
  if (fail != 0 && fail != 4) {
    g_last_rf_ms = millis();
    g_last_rx_fail = fail;
    if (fail == 1) {
      ++g_rx_junk;
    } else {
      ++g_rx_fail;
      tarq_missed();
    }
    g_rx_need_rearm = 1;
    return false;
  }
  /* fail 0 = full frame, fail 4 = CRC1 ok / payload CRC bad (stock CRC1_VALID). */
  mlrs_note_good_copy(g_tx_frame.pkt_counter);
  Radio.GetLastPacketStats(); /* RSSI/SNR for linkstats and the TX's dynpower */
  g_last_rf_ms = millis();
  g_rx_need_rearm = (fail == 4) ? 1 : 0;
  if (fail == 0) {
    g_last_rx_fail = 0;
    g_uplink_pending = 1;
  } else {
    g_last_rx_fail = fail;
    ++g_rx_fail;
    g_rx_need_rearm = 1;
    g_fhss_arm_rx = 1;
  }
  return fail == 0;
}

static void mlrs_rx_tock() {
  if (g_tlm_busy) {
    /* Downlink TX occupies this slot. Lua/CRSF can delay TXdone past the
     * 32 ms interval; those tocks are not missed RX hops. Keep slot_rx
     * so the next tock does not count the packet we already got. */
    return;
  }
  if (!g_fhss_follow) {
    /* Search/listen: re-arm only after junk put the radio in FS. */
    if (g_rx_need_rearm) {
      g_fhss_do_hop = 0;
      g_fhss_arm_rx = 1;
    }
    return;
  }
  /* Hop once per missed slot on the same cadence as TX. Waiting
   * interval+8 ms hopped late (TX already on n+1) and desynced 50 Hz. */
  if (g_slot_rx) {
    g_slot_rx = 0;
    if (g_rx_need_rearm) {
      g_fhss_do_hop = 0;
      g_fhss_arm_rx = 1;
    }
  } else {
    note_missed_rx();
    tarq_missed();
    hop_note(g_fhss_i, false);
    if (g_miss_streak < 255) {
      ++g_miss_streak;
    }
    if (g_fhss_count > 0 && g_miss_streak >= g_fhss_count) {
      /* Full hop cycle with no lock: sit hop 0 and reacquire. */
      g_fhss_follow = false;
      g_fhss_i = 0;
      g_fhss_pending_hops = 0;
      g_miss_streak = 0;
      g_fhss_do_hop = 0;
      g_fhss_arm_rx = 1;
      return;
    }
    ++g_fhss_pending_hops;
    g_fhss_do_hop = 0;
    g_fhss_arm_rx = 1;
  }
}
#endif

static void start_mlrs() {
  if (g_active) {
    return;
  }
  derive_sync_from_uid();
  derive_crypto_from_uid();
  if (!g_gcm_ready) {
    printf("[mLRS] AES-GCM selftest failed, not starting\n");
    return;
  }
  if (g_key_unreadable) {
    printf("[mLRS] no usable encryption key; install a key at /mlrs-key\n");
    return;
  }
  load_gcm_counters();
  if (!persist_gcm_counters()) {
    printf("[mLRS] GCM counter reservation save failed; TX held until it succeeds\n");
  }
  fhss_generate();
  g_saved_tick = hwTimer::callbackTick;
  g_saved_tock = hwTimer::callbackTock;
  g_saved_rx_cb = Radio.RXdoneCallback;
  g_saved_tx_cb = Radio.TXdoneCallback;
  g_saved_interval_us = hwTimer::getInterval();

  hwTimer::stop();
  Radio.SetTxIdleMode();
  delay(5);
  Radio.ClearIrqStatus(SX12XX_Radio_All);
  configure_mlrs_radio();
#if !MLRS_OTA_IS_TX
  mlrs_rx_apply_tlm_power(true);
#endif
  delay(5);

#if MLRS_OTA_IS_TX
  Radio.TXdoneCallback = mlrs_tx_done;
  Radio.RXdoneCallback = mlrs_tx_rx_done;
  hwTimer::callbackTock = mlrs_tx_tock;
  DataUlSender.ResetState();
  otaConnector.resetOutputQueue();
  busyTransmitting = false;
#else
  Radio.TXdoneCallback = mlrs_rx_done_tx;
  Radio.RXdoneCallback = mlrs_rx_rx_done;
  hwTimer::callbackTock = mlrs_rx_tock;
#endif
  hwTimer::callbackTick = nullptr;
  hwTimer::updateInterval(current_rate_cfg()->interval_us);
#if MLRS_OTA_IS_TX
  g_seq = 0;
#endif
  g_valid_window = 0;
  g_lq_window = {};
  g_peer_ready = false;
  g_have_rc = false;
  g_hello_ms = 0;
  g_hello_reply_pending = false;
  g_connected = 0;
  g_tx_sent = 0;
  g_rx_ok = 0;
  g_rx_fail = 0;
  g_rx_junk = 0;
  g_last_rx_fail = 0;
  g_mlrs_started_ms = millis();
  g_last_rx_ms = 0;
#if MLRS_OTA_IS_TX
  g_tx_send_pending = 0;
  g_tx_slot_serviced = g_tx_slot_no;
  g_downlink_pending = 0;
  g_logged_switch_cmd = false;
  g_ul_prep_valid = 0;
  g_ul_prep_len = 0;
  g_tx_tuned_freq = 0;
  g_tock_us_last = 0;
  g_tock_us_max = 0;
  g_tx_air = 0;
  g_dl_miss_run = 0;
  g_ul_hm_sent_gen = 0xFF;
  g_ul_hm_sent_mask = 0;
  g_ul_hm_sent_ms = 0;
#else
  g_uplink_pending = 0;
  g_hm_sent_gen = 0xFF;
  g_hm_sent_mask = 0;
  g_hm_sent_ms = 0;
  g_st_sent_len = 0;
  g_st_sent_ms = 0;
  g_tlm_ready = 0;
  g_tlm_busy = 0;
  g_tlm_busy_ms = 0;
  g_had_link = false;
  g_last_rf_ms = 0;
  g_slot_rx = 0;
  g_rx_need_rearm = 0;
  g_fhss_do_hop = 0;
  g_fhss_pending_hops = 0;
  g_miss_streak = 0;
#endif
  g_active = true;
  g_protocol = ELRS_AIR_PROTOCOL_MLRS;
  mlrs_mavlinkx_init();
  mavlinkx_sync_compression();
  arq_init();
#if MLRS_OTA_IS_TX
  mlrs_dynpower_begin();
  /* Keep the last ELRS RQly during the first grace window. If no mLRS
   * downlink arrives, siw917_tx_note_mlrs_link_lost() sends LQ=0. */
  siw917_tx_publish_mlrs_linkstats();
#else
  setConnectionState(disconnected);
#endif
  hwTimer::resume();
#if MLRS_OTA_IS_TX
  if (g_tx_send_pending) {
    g_tx_send_pending = 0;
    g_tx_slot_serviced = g_tx_slot_no;
    mlrs_tx_send_frame();
  }
#endif
#if !MLRS_OTA_IS_TX
  g_rx_frame_valid = 0;
  g_tlm_slot_pending = 0;
  mlrs_radio_len(false, false);
  Radio.RXnb();
#endif
  printf("[mLRS] air protocol started (%s/%s, sync=0x%04X freq=%lu hop=0/%u)\n",
         g_band == MLRS_BAND_24 ? "2.4GHz" : "915MHz", current_rate_cfg()->name,
         (unsigned)g_sync_word, (unsigned long)fhss_curr(),
         (unsigned)g_fhss_count);
  printf("[mLRS] overlay %s payload TX=%u RX=%u tag=%u ctr=%lu\n",
         MLRS_OVERLAY_ID, (unsigned)FRAME_TX_PAYLOAD_LEN,
         (unsigned)dl_plen(), (unsigned)FRAME_GCM_TAG_LEN,
         (unsigned long)g_send_counter);
  printf("[mLRS] AES-GCM backend=%s secret=%s\n", mlrs_gcm_backend_name(),
         g_secret_ok ? "ok" : "MISSING");
  printf("[mLRS] mux MBridge Lua + CRSF + MAVLinkX in %u/%u-byte payloads\n",
         (unsigned)FRAME_TX_PAYLOAD_LEN, (unsigned)dl_plen());
  printf("[mLRS] mavlinkx X4 opportunistic, protocol v%u\n", MLRS_PROTOCOL_VERSION);
  printf("[mLRS] arq downlink retry=1 (stock), prep-ahead\n");
#if MLRS_OTA_IS_TX
  printf("[mLRS] ul prep-ahead (19Hz slot)\n");
#endif
  printf("[mLRS] radio_status 1Hz (stock #109, local inject)\n");
  printf("[mLRS] bind phrase Lua (ELRS UID + mLRS keys)\n");
  printf("[mLRS] hopmask on change + %ums, apply at hop 0, off FSK50\n",
         (unsigned)MLRS_CTRL_REFRESH_MS);
#if MLRS_OTA_IS_TX
  printf("[mLRS] mav component 51/68 (Lua Tx Mav Component, local)\n");
#endif
#if !MLRS_OTA_IS_TX
  {
    elrs_config_t *cfg = elrs_config_get();
    const bool match = cfg != nullptr &&
                       cfg->tx_power == ELRS_TX_POWER_MATCH_TX_DBM;
    printf("[mLRS] tlm power=%d dBm%s\n", (int)g_rx_tlm_dbm,
           match ? " (match-tx)" : "");
  }
#endif
  g_rs_last_ms = millis();
  g_rs_have_local = false;
  g_rs_have_rem = false;
#if !MLRS_OTA_IS_TX
  g_rs_bytes_link_out = 0;
  g_rs_txbuf_state = RS_TXBUF_NORMAL;
#endif
}

static void stop_mlrs() {
  if (!g_active) {
    return;
  }
  mlrs_mavlinkx_reset();
  arq_init();
  hwTimer::stop();
  (void)persist_gcm_counters();
  Radio.SetTxIdleMode();
  Radio.ClearIrqStatus(SX12XX_Radio_All);
  Radio.RXdoneCallback = g_saved_rx_cb;
  Radio.TXdoneCallback = g_saved_tx_cb;
  hwTimer::callbackTick = g_saved_tick;
  hwTimer::callbackTock = g_saved_tock;
  if (ExpressLRS_currAirRate_Modparams != nullptr &&
      ExpressLRS_currAirRate_Modparams->interval != 0) {
    hwTimer::updateInterval(ExpressLRS_currAirRate_Modparams->interval);
  } else if (g_saved_interval_us != 0) {
    hwTimer::updateInterval(g_saved_interval_us);
  }
  restore_elrs_radio();
#if MLRS_OTA_IS_TX
  mlrs_dynpower_end();
  DataUlSender.ResetState();
  otaConnector.resetOutputQueue();
  FHSSsetCurrIndex(0);
  OtaNonce = 0;
#if defined(SIW917_ELRS_USE_UPSTREAM_TX_MAIN)
  // Same as an ELRS rate change: SYNC on nonce slots 1/2 even off hop 0
  // so a tentative RX keeps hearing packets at 1000 Hz.
  syncSpamCounter = 3;
  syncSpamCounterAfterRateChange = 10;
  SyncPacketLastSent = 0;
#endif
  // Drop mLRS downlink age so ELRS does not fake "connected" and skip SYNC.
  siw917_tx_note_mlrs_link_lost();
#endif
  delay(5);
  g_active = false;
  g_protocol = ELRS_AIR_PROTOCOL_ELRS;
  flush_mlrs_config();
  setConnectionState(disconnected);
#if MLRS_OTA_IS_TX
  hwTimer::resume();
#else
  // Stock ELRS keeps the RX timer stopped while disconnected so the next
  // SYNC can start it in phase. Resuming here hops on a leftover nonce and
  // the RX hears one SYNC, goes tentative, then misses every later packet.
  FHSSsetCurrIndex(0);
  OtaNonce = 0;
  g_lock_first_elrs_sync = true;
  Radio.RXnb();
#endif
  printf("[mLRS] restored ELRS air protocol\n");
}

static void apply_protocol(uint8_t protocol) {
  g_pending_protocol = 0xFF;
  g_apply_at_ms = 0;
  if (protocol == ELRS_AIR_PROTOCOL_MLRS) {
    start_mlrs();
  } else {
    stop_mlrs();
  }
  save_protocol(g_protocol);
}

extern "C" bool mlrs_ota_is_active(void) { return g_active; }

extern "C" bool mlrs_ota_tlm_busy(void) {
#if MLRS_OTA_IS_TX
  return false;
#else
  return g_tlm_busy != 0;
#endif
}

extern "C" bool mlrs_ota_tx_air(void) {
#if MLRS_OTA_IS_TX
  return g_tx_air != 0;
#else
  return false;
#endif
}

extern "C" uint32_t mlrs_ota_tlm_busy_timeout_ms(void) {
  /* Cap only. TXdone usually arrives in a few ms. 40 ms was sized for
   * 31 Hz; 19 Hz LoRa SF6 99-byte frames are still on air past that. */
  return current_rate_cfg()->interval_us / 1000U + 15U;
}

extern "C" void mlrs_ota_rx_send_slot(void) {
#if !MLRS_OTA_IS_TX
  if (g_active && g_uplink_pending) {
    g_uplink_pending = 0;
    mlrs_rx_process_uplink();
  }
  if (!g_active || g_tlm_slot_pending == 0) {
    return;
  }
  g_tlm_slot_pending = 0;
  if (g_tlm_slot_skip) {
    if (!g_tlm_busy) {
      mlrs_rx_hop_listen();
    }
    return;
  }
  /* Stock order: ACK already applied in RXdone, then GetFreshPayload,
   * pack or update last frame, send. GCM runs after DIO/SPI returns. */
  mlrs_rx_send_tlm();
#endif
}

extern "C" bool mlrs_ota_take_elrs_first_sync(void) {
  if (!g_lock_first_elrs_sync) {
    return false;
  }
  g_lock_first_elrs_sync = false;
  return true;
}

extern "C" bool mlrs_ota_is_connected(void) { return g_active && g_connected; }
extern "C" bool mlrs_ota_rc_is_fresh(void) {
  return !mlrs_ota_bind_change_pending() &&
         mlrs_rc_fresh(g_active, g_connected, g_have_rc, g_last_rc_ms, millis());
}

extern "C" void mlrs_ota_hop_skip_info(uint8_t *skip_count, uint8_t *hop_count,
                                       uint32_t *mask) {
  if (skip_count != nullptr) {
    *skip_count = hop_bitcount(g_hop_mask);
  }
  if (hop_count != nullptr) {
    *hop_count = g_fhss_count;
  }
  if (mask != nullptr) {
    *mask = g_hop_mask;
  }
}

extern "C" void mlrs_ota_link_rate_info(uint8_t *rate, uint8_t *band,
                                        uint8_t *ul_plen, uint8_t *dl_plen) {
  if (rate != nullptr) {
    *rate = sanitize_rate(g_rate);
  }
  if (band != nullptr) {
    *band = sanitize_band(g_band);
  }
  if (ul_plen != nullptr) {
    *ul_plen = g_last_ul_plen;
  }
  if (dl_plen != nullptr) {
    *dl_plen = g_last_dl_plen;
  }
}

extern "C" uint8_t mlrs_ota_get_protocol(void) {
  if (g_pending_protocol != 0xFF) {
    return g_pending_protocol;
  }
  return g_protocol;
}

extern "C" bool mlrs_ota_set_protocol(uint8_t protocol) {
  if (mlrs_ota_bind_change_pending() || g_bind_tx_journal_pending) return false;
  if (protocol > ELRS_AIR_PROTOCOL_MLRS) {
    return false;
  }
  if (protocol == ELRS_AIR_PROTOCOL_MLRS && !g_active) {
    uint8_t id[4];
    if (!current_key_id(id)) return false;
  }
  if (protocol == g_protocol && g_pending_protocol == 0xFF) {
    return true;
  }
  printf("[mLRS] lua/air protocol -> %s\n",
         protocol == ELRS_AIR_PROTOCOL_MLRS ? "mLRS" : "ELRS");
#if MLRS_OTA_IS_TX
  if (protocol == ELRS_AIR_PROTOCOL_MLRS && g_active) {
    g_pending_protocol = 0xFF;
    g_apply_at_ms = 0;
    return true;
  }
  if (protocol == ELRS_AIR_PROTOCOL_MLRS && !g_active) {
    notify_rx_protocol(protocol);
    g_pending_protocol = protocol;
    g_apply_at_ms = millis() + 400;
    return true;
  }
  if (protocol == ELRS_AIR_PROTOCOL_ELRS && g_active) {
    g_pending_protocol = ELRS_AIR_PROTOCOL_ELRS;
    const uint32_t hold_ms = announce_ms();
    g_apply_at_ms = millis() + hold_ms;
    printf("[mLRS] announce ELRS for %u ms on hop 0\n", (unsigned)hold_ms);
    return true;
  }
#endif
  apply_protocol(protocol);
  return true;
}

extern "C" uint8_t mlrs_ota_get_rate(void) {
  if (g_pending_rate != 0xFF) {
    return g_pending_rate;
  }
  return sanitize_rate(g_rate);
}

extern "C" uint8_t mlrs_ota_get_band(void) {
  if (g_pending_band != 0xFF) {
    return g_pending_band;
  }
  return sanitize_band(g_band);
}

extern "C" const char *mlrs_ota_rate_name(void) {
  return kRates[mlrs_ota_get_band()][mlrs_ota_get_rate()].name;
}

extern "C" const char *mlrs_ota_rate_options(void) {
  return mlrs_ota_get_band() == MLRS_BAND_24 ? MLRS_OTA_RATE_OPTIONS_24
                                             : MLRS_OTA_RATE_OPTIONS_915;
}

extern "C" bool mlrs_ota_set_rate(uint8_t rate) {
  if (mlrs_ota_bind_change_pending() || g_bind_tx_journal_pending) return false;
  printf("[mLRS] lua/air rate arg=%u\n", (unsigned)rate);
  rate = sanitize_rate(rate);
  if (rate == g_rate && g_pending_rate == 0xFF) {
    return true;
  }
  printf("[mLRS] lua/air rate -> %s\n", kRates[sanitize_band(g_band)][rate].name);
#if MLRS_OTA_IS_TX
  if (g_pending_protocol == ELRS_AIR_PROTOCOL_MLRS && !g_active) {
    notify_rx_protocol(ELRS_AIR_PROTOCOL_MLRS);
  }
  if (g_active && rate != g_rate) {
    g_pending_rate = rate;
    const uint32_t hold_ms = announce_ms();
    g_apply_rate_at_ms = millis() + hold_ms;
    save_rate(rate);
    printf("[mLRS] announce rate %s for %u ms on hop 0\n",
           kRates[sanitize_band(g_band)][rate].name, (unsigned)hold_ms);
    return true;
  }
  if (g_active && rate == g_rate) {
    g_pending_rate = 0xFF;
    g_apply_rate_at_ms = 0;
    return true;
  }
#endif
  g_rate = rate;
  g_pending_rate = 0xFF;
  g_apply_rate_at_ms = 0;
  save_rate(rate);
  apply_mlrs_rate();
  return true;
}

extern "C" bool mlrs_ota_set_band(uint8_t band) {
  if (mlrs_ota_bind_change_pending() || g_bind_tx_journal_pending) return false;
  band = sanitize_band(band);
  if (band == g_band && g_pending_band == 0xFF) {
    return true;
  }
  const uint8_t new_rate = remap_rate_for_band(g_band, band, advertised_rate());
  printf("[mLRS] lua/air band -> %s / %s\n",
         band == MLRS_BAND_24 ? "2.4GHz" : "915MHz",
         kRates[band][new_rate].name);
  save_band(band);
  save_rate(new_rate);
#if MLRS_OTA_IS_TX
  if (g_pending_protocol == ELRS_AIR_PROTOCOL_MLRS && !g_active) {
    notify_rx_protocol(ELRS_AIR_PROTOCOL_MLRS);
  }
  if (g_active && band != g_band) {
    g_pending_band = band;
    g_pending_rate = new_rate;
    const uint32_t hold_ms = announce_ms();
    g_apply_band_at_ms = millis() + hold_ms;
    g_apply_rate_at_ms = 0;
    printf("[mLRS] announce band %s / %s for %u ms on hop 0\n",
           band == MLRS_BAND_24 ? "2.4GHz" : "915MHz",
           kRates[band][new_rate].name, (unsigned)hold_ms);
    return true;
  }
  if (g_active && band == g_band) {
    g_pending_band = 0xFF;
    g_apply_band_at_ms = 0;
    return true;
  }
#endif
  g_rate = new_rate;
  g_band = band;
  g_pending_band = 0xFF;
  g_pending_rate = 0xFF;
  g_apply_band_at_ms = 0;
  g_apply_rate_at_ms = 0;
  apply_mlrs_rate();
  return true;
}

static void bind_select_identity(bool candidate) {
  uint8_t uid[6];
  if (candidate) mlrs_bind_uid(g_bind_exchange.phrase, uid);
  else memcpy(uid, g_bind_record.previous_uid, 6);
  memcpy(UID, uid, 6);
  memcpy(firmwareOptions.uid, uid, 6);
  firmwareOptions.hasUID = true;
  g_bind_candidate = candidate;
  OtaUpdateCrcInitFromUid();
  const uint32_t seed = ((uint32_t)UID[2] << 24) | ((uint32_t)UID[3] << 16) |
                        ((uint32_t)UID[4] << 8) | (UID[5] ^ (uint8_t)OTA_VERSION_ID);
  FHSSrandomiseFHSSsequence(seed);
  siw917FhssReapply(seed);
  derive_sync_from_uid();
  mlrs_gcm_derive(UID, g_secret, &g_gcm_up, &g_gcm_dn);
  if (g_active) {
    apply_mlrs_rate();
    g_connected = 0;
    g_valid_window = 0;
    g_dup_have = 0;
    g_last_rx_ms = 0;
#if !MLRS_OTA_IS_TX
    g_last_rf_ms = 0;
    g_fhss_follow = false;
    g_fhss_arm_rx = 0;
    g_fhss_do_hop = 0;
#endif
    setConnectionState(disconnected);
  }
}

extern "C" bool mlrs_ota_bind_change_pending(void) {
  return g_bind_exchange.phase != MLRS_BIND_IDLE;
}

extern "C" bool mlrs_ota_request_bind_change(const char *phrase, uint8_t len) {
#if MLRS_OTA_IS_TX
  if (!g_active || !g_connected || !g_peer_ready || !bind_has_provisioned_key() ||
      g_bind_tx_journal_pending ||
      announcing() || mlrs_ota_bind_change_pending() || !phrase || len > 6) return false;
  char candidate[7];
  mlrs_bind_sanitize(candidate, phrase, len);
  snapshot_bind_credentials();
  if (!strcmp(candidate, g_bind_record.previous_phrase)) return true;
  g_bind_staged = false;
  g_bind_candidate = false;
  return mlrs_bind_begin(&g_bind_exchange, candidate, millis());
#else
  (void)phrase; (void)len;
  return false;
#endif
}

static bool service_bind_change() {
  if (g_bind_tx_peer_confirmed && g_bind_tx_journal_pending) {
#if MLRS_OTA_IS_TX
    if (g_tx_air || (int32_t)(millis() - g_bind_storage_retry_ms) < 0) return false;
    g_bind_storage_retry_ms = millis() + 250U;
    hwTimer::stop();
    Radio.SetTxIdleMode();
    g_bind_tx_journal_pending = elrs_config_mlrs_bind_journal_clear() != 0;
    g_bind_tx_peer_confirmed = false;
    if (mlrs_radio_len(false, false)) Radio.RXnb();
    hwTimer::resume();
    return true;
#endif
  }
  if (!mlrs_ota_bind_change_pending()) return false;
#if MLRS_OTA_IS_TX
  if (g_tx_air) return false;
#else
  if (g_tlm_busy) return false;
  if (g_bind_exchange.phase == MLRS_BIND_DONE && !g_bind_staged) {
    if ((int32_t)(millis() - g_bind_storage_retry_ms) < 0) return false;
    g_bind_storage_retry_ms = millis() + 250U;
    memcpy(g_bind_record.candidate, g_bind_exchange.phrase, 7);
    g_bind_record.committed = 1;
    hwTimer::stop(); Radio.SetTxIdleMode();
    if (!g_bind_journal_written)
      g_bind_journal_written = elrs_config_mlrs_bind_journal_write(&g_bind_record) == 0;
    if (g_bind_journal_written && elrs_config_mlrs_commit_identity(UID, g_bind_exchange.phrase) == 0) {
      g_bind_staged = true;
      g_tlm_ready = 0;
      arq_init();
    } else if (!g_bind_journal_written && (int32_t)(millis() - g_bind_exchange.deadline) >= 0) {
      bind_select_identity(false);
      g_bind_exchange = {};
    }
    if (mlrs_radio_len(false, false)) Radio.RXnb();
    hwTimer::resume();
    return true;
  }
#endif
  uint8_t action = mlrs_bind_action(&g_bind_exchange, MLRS_OTA_IS_TX != 0, millis());
  if (action == MLRS_BIND_WAIT) return false;
  if (action == MLRS_BIND_SWITCH) {
#if MLRS_OTA_IS_TX
    memcpy(g_bind_record.candidate, g_bind_exchange.phrase, 7);
    g_bind_record.committed = 0;
    hwTimer::stop(); Radio.SetTxIdleMode();
    g_bind_journal_written = elrs_config_mlrs_bind_journal_write(&g_bind_record) == 0;
    if (!g_bind_journal_written) {
      g_bind_exchange = {};
      Radio.RXnb(); hwTimer::resume();
      return true;
    }
#endif
    g_bind_exchange.finished = false;
    bind_select_identity(true);
    return true;
  }
#if !MLRS_OTA_IS_TX
  if (g_bind_staged && (action == MLRS_BIND_ABORT || action == MLRS_BIND_ROLLBACK)) {
    bind_select_identity(!g_bind_candidate);
    g_bind_exchange.phase = g_bind_candidate ? MLRS_BIND_DONE : MLRS_BIND_READY;
    g_bind_exchange.deadline = millis() + (g_bind_candidate ? 5000U : 3000U);
    g_bind_exchange.finished = false;
    return true;
  }
#endif
  if (action == MLRS_BIND_STORE) {
    if ((int32_t)(millis() - g_bind_storage_retry_ms) < 0) return false;
    g_bind_storage_retry_ms = millis() + 250U;
    hwTimer::stop(); Radio.SetTxIdleMode();
#if MLRS_OTA_IS_TX
    memcpy(g_bind_record.candidate, g_bind_exchange.phrase, 7);
    g_bind_record.committed = 1;
    g_bind_journal_written = elrs_config_mlrs_bind_journal_write(&g_bind_record) == 0;
    bool stored = g_bind_journal_written && elrs_config_mlrs_commit_identity(UID, g_bind_exchange.phrase) == 0;
#else
    bool stored = g_bind_staged;
#endif
#if MLRS_OTA_IS_TX
    if (stored) {
      g_bind_tx_journal_pending = true;
      g_bind_tx_peer_confirmed = false;
    }
    if (stored) {
#else
    if (stored && elrs_config_mlrs_bind_journal_clear() == 0) {
#endif
      g_bind_exchange = {};
      g_bind_staged = false;
      g_bind_journal_written = false;
      printf("[mLRS] coordinated bind stored\n");
    }
    if (mlrs_radio_len(false, false)) Radio.RXnb();
    hwTimer::resume();
    return true;
  }
  if (action == MLRS_BIND_ROLLBACK) bind_select_identity(false);
#if MLRS_OTA_IS_TX
  if (g_bind_journal_written) {
    g_bind_tx_journal_pending = true;
    g_bind_tx_peer_confirmed = false;
  }
#endif
  g_bind_exchange = {};
  g_bind_staged = false;
  return true;
}

extern "C" void mlrs_ota_on_elrs_ready(void) {
  g_elrs_ready = true;
#if MLRS_OTA_IS_TX
  mlrs_mbridge_init();
#endif
  g_band = config_band();
  g_rate = config_rate();
  g_protocol = ELRS_AIR_PROTOCOL_ELRS;
  if (config_protocol() == ELRS_AIR_PROTOCOL_MLRS) {
    save_protocol(ELRS_AIR_PROTOCOL_ELRS);
  }
  printf("[mLRS] boot air protocol=ELRS band=%s rate=%s (mLRS Lua-selected only)\n",
         g_band == MLRS_BAND_24 ? "2.4GHz" : "915MHz",
         current_rate_cfg()->name);
  if (elrs_config_mlrs_bind_journal_read(&g_bind_record) == 0 &&
      g_bind_record.band < MLRS_BAND_COUNT && g_bind_record.rate < MLRS_RATE_COUNT) {
    g_bind_journal_written = true;
    g_bind_storage_retry_ms = millis();
    load_or_make_secret();
    if (bind_has_provisioned_key()) {
      g_band = g_bind_record.band;
      g_rate = g_bind_record.rate;
      save_band(g_band);
      save_rate(g_rate);
      memcpy(g_bind_exchange.phrase, g_bind_record.candidate, 7);
#if MLRS_OTA_IS_TX
      if (!g_bind_record.committed) {
        bind_select_identity(false);
        g_bind_exchange = {};
        g_bind_tx_journal_pending = true;
        start_mlrs();
        return;
      }
#endif
      bind_select_identity(true);
      const bool stored = elrs_config_mlrs_commit_identity(UID, g_bind_exchange.phrase) == 0;
#if MLRS_OTA_IS_TX
      if (stored) {
        g_bind_tx_journal_pending = true;
        g_bind_exchange = {};
      } else {
        g_bind_exchange.phase = MLRS_BIND_CONFIRM;
        g_bind_exchange.finished = true;
      }
#else
      g_bind_staged = stored;
      g_bind_exchange.phase = MLRS_BIND_DONE;
      g_bind_exchange.deadline = millis() + 5000U;
#endif
      start_mlrs();
    }
  }
}

extern "C" void mlrs_ota_loop(void) {
  if (g_active) {
#if MLRS_OTA_IS_TX
    if (!g_tx_air) mlrs_ctr_service();
#else
    if (!g_tlm_busy) mlrs_ctr_service();
#endif
    if (service_bind_change()) return;
  }
#if MLRS_OTA_IS_TX
  while (g_dyn_miss_pending != 0U) {
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    --g_dyn_miss_pending;
    __set_PRIMASK(primask);
    mlrs_dynpower_on_event(false, g_lq, 0);
  }
#endif
#if MLRS_OTA_IS_TX
  if (!(g_active && g_tx_send_pending)) {
    mlrs_mbridge_poll();
    radio_status_service();
    mlrs_tx_mavcomp_service();
  }
#else
  radio_status_service();
#endif
  if (g_print_connected) {
    g_print_connected = 0;
    printf("[mLRS] connected lq=%u\n", (unsigned)g_lq);
#if MLRS_OTA_IS_TX
    siw917_tx_publish_mlrs_linkstats();
#endif
  }
  if (g_print_disconnected) {
    g_print_disconnected = 0;
    printf("[mLRS] disconnected\n");
#if MLRS_OTA_IS_TX
    siw917_tx_note_mlrs_link_lost();
    siw917_tx_publish_mlrs_linkstats();
#endif
  }
#if MLRS_OTA_IS_TX
  /* last_rx is stamped in RXdone. Send first so GCM-open is not on the
   * tock; decrypt on the next pass while listening. */
  uint8_t sent_this_pass = 0;
  if (g_active && g_tx_send_pending) {
    if (g_tx_air && (uint32_t)(micros() - g_tx_air_started_us) >= current_rate_cfg()->interval_us) {
      Radio.SetTxIdleMode();
      g_tx_air = 0;
      mlrs_radio_len(false, false);
      Radio.RXnb();
    }
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const uint32_t slot = g_tx_slot_no;
    const uint32_t deadline = g_tx_deadline_us;
    g_tx_send_pending = 0;
    __set_PRIMASK(primask);
    const uint32_t missed = slot - g_tx_slot_serviced;
    g_tx_slot_serviced = slot;
    if (missed > 1 && !announcing()) {
      if (g_fhss_need_hop) { fhss_hop(); g_fhss_need_hop = false; }
      for (uint32_t n = 1; n < missed && n < 256U; ++n) fhss_hop();
    }
    if (!g_tx_air && mlrs_slot_timely(micros(), deadline, current_rate_cfg()->interval_us)) {
      mlrs_tx_send_frame();
    } else {
      if (g_fhss_need_hop && !g_tx_air) fhss_hop();
      g_fhss_need_hop = true;
    }
    sent_this_pass = 1;
  }
  if (g_active && sent_this_pass == 0) {
    if (g_downlink_pending) {
      g_downlink_pending = 0;
      mlrs_tx_process_downlink();
    }
    if (!g_ul_prep_valid) {
      mlrs_tx_prepare_uplink();
    }
  }
  if (g_active && sent_this_pass == 0) {
    static uint32_t g_last_handset_tlm_ms = 0;
    if (g_last_handset_tlm_ms == 0 ||
        (int32_t)(millis() - g_last_handset_tlm_ms) >= 200) {
      g_last_handset_tlm_ms = millis();
      const uint32_t ref =
          g_last_rx_ms != 0 ? g_last_rx_ms : g_mlrs_started_ms;
      if (!g_connected &&
          (int32_t)(millis() - ref) >= (int32_t)MLRS_LOST_MS) {
        siw917_tx_note_mlrs_link_lost();
      }
      siw917_tx_publish_mlrs_linkstats();
    }
  }
#else
  if (g_active && g_uplink_pending) {
    g_uplink_pending = 0;
    mlrs_rx_process_uplink();
  }
  if (g_active && g_tlm_busy && g_tlm_busy_ms != 0 &&
      (int32_t)(millis() - g_tlm_busy_ms) >=
          (int32_t)mlrs_ota_tlm_busy_timeout_ms()) {
    printf("[mLRS] tlm TX watchdog, re-arm RX\n");
    Radio.SetTxIdleMode();
    g_tlm_busy = 0;
    g_tlm_busy_ms = 0;
    g_tlm_ready = 0;
    g_fhss_arm_rx = 1;
  }
  if (g_active && g_fhss_arm_rx && !g_tlm_busy) {
    g_fhss_arm_rx = 0;
    g_rx_need_rearm = 0;
    uint8_t hops = g_fhss_pending_hops;
    g_fhss_pending_hops = 0;
    if (hops != 0) {
      while (hops-- != 0) {
        fhss_hop();
      }
    } else if (g_fhss_follow && g_fhss_do_hop) {
      fhss_hop();
    }
    g_fhss_do_hop = 0;
    if (mlrs_radio_len(false, false))
      Radio.SetFrequencyReg(fhss_curr(), SX12XX_Radio_All, true, 0);
    else g_fhss_arm_rx = 1;
  }
  /* Seal the next downlink while this one is on air (g_tlm_busy) or
   * after TXdone. send_slot stays TXnb-only. Not in RXdone. */
  if (g_active && g_fhss_follow && !g_tlm_ready) {
    mlrs_rx_prepare_tlm();
  }
#endif
  if (g_pending_protocol != 0xFF && g_apply_at_ms != 0 &&
      (int32_t)(millis() - g_apply_at_ms) >= 0) {
    apply_protocol(g_pending_protocol);
  }
#if MLRS_OTA_IS_TX
  if (g_apply_band_at_ms != 0 &&
      (int32_t)(millis() - g_apply_band_at_ms) >= 0) {
    if (g_pending_band != 0xFF && g_pending_band != g_band) {
      g_rate = sanitize_rate(g_pending_rate != 0xFF ? g_pending_rate : g_rate);
      g_band = sanitize_band(g_pending_band);
      save_band(g_band);
      save_rate(g_rate);
      apply_mlrs_rate();
    }
    g_pending_band = 0xFF;
    g_pending_rate = 0xFF;
    g_apply_band_at_ms = 0;
    g_apply_rate_at_ms = 0;
  } else if (g_apply_rate_at_ms != 0 &&
             (int32_t)(millis() - g_apply_rate_at_ms) >= 0) {
    if (g_pending_rate != 0xFF && g_pending_rate != g_rate) {
      g_rate = sanitize_rate(g_pending_rate);
      save_rate(g_rate);
      apply_mlrs_rate();
    }
    g_pending_rate = 0xFF;
    g_apply_rate_at_ms = 0;
  }
#else
  bool config_changed = false;
  const uint8_t pending_band = g_pending_band;
  const uint8_t pending_rate = g_pending_rate;
  if (pending_band != 0xFF && pending_band != g_band &&
      pending_band < MLRS_BAND_COUNT) {
    printf("[mLRS] rx follow band %s -> %s\n",
           g_band == MLRS_BAND_24 ? "2.4GHz" : "915MHz",
           pending_band == MLRS_BAND_24 ? "2.4GHz" : "915MHz");
    g_band = pending_band;
    save_band(g_band);
    config_changed = true;
  }
  if (pending_band != 0xFF && g_pending_band == pending_band) {
    g_pending_band = 0xFF;
  }
  if (pending_rate != 0xFF && pending_rate != g_rate &&
      pending_rate < MLRS_RATE_COUNT) {
    printf("[mLRS] rx follow rate %s -> %s spare=%u\n",
           current_rate_cfg()->name,
           kRates[sanitize_band(g_band)][sanitize_rate(pending_rate)].name,
           (unsigned)g_last_rx_spare);
    g_rate = sanitize_rate(pending_rate);
    save_rate(g_rate);
    config_changed = true;
  }
  if (pending_rate != 0xFF && g_pending_rate == pending_rate) {
    g_pending_rate = 0xFF;
  }
  if (config_changed) {
    apply_mlrs_rate();
  }
  if (g_active && !g_connected && !mlrs_ota_bind_change_pending()) {
    const uint32_t heard_ms = g_last_rf_ms != 0 ? g_last_rf_ms : g_last_rx_ms;
    const bool heard_recently =
        (heard_ms != 0) &&
        ((int32_t)(millis() - heard_ms) < (int32_t)MLRS_RX_SCAN_MS);
    if (heard_recently) {
      g_rate_scan_ms = millis();
    } else if (g_had_link) {
      /* Stay on last rate/hop 0 so SWITCH_CMD and RATE_CMD can be heard. */
    } else {
      if (g_rate_scan_ms == 0) {
        g_rate_scan_ms = millis();
      }
      if ((int32_t)(millis() - g_rate_scan_ms) >= (int32_t)MLRS_RX_SCAN_MS) {
        g_rate_scan_ms = millis();
        const uint8_t next = next_scan_rate(g_rate);
        if (next != g_rate) {
          g_rate = next;
          printf("[mLRS] rx scan rate %s\n", current_rate_cfg()->name);
          apply_mlrs_rate();
        }
      }
    }
  } else {
    g_rate_scan_ms = 0;
  }
#endif
#if MLRS_OTA_IS_TX
  /* Window can sit at 250, so a 2 s downlink hole still prints lq=100. */
  if (g_active && g_connected && mlrs_rx_age_lost(g_last_rx_ms)) {
    mlrs_declare_lost();
  }
#else
  /* Valid-CRC silence for 2 s, and no RF at all (including hop-0 junk).
   * A live TX on hop 0 keeps last_rf fresh. A flashed/off TX does not. */
  if (g_active && g_connected && mlrs_rx_age_lost(g_last_rx_ms)) {
    mlrs_declare_lost();
  }
#endif
  if (g_active && (millis() - g_last_hb_ms) > 2000) {
    g_last_hb_ms = millis();
    uint32_t air_drops, host_drops;
    uint16_t air_peak, host_peak;
    mlrs_mavlinkx_queue_stats(&air_drops, &host_drops, &air_peak, &host_peak);
    printf("[mLRS] peer=%u queue peak=%u/%u drops=%lu/%lu\n", (unsigned)g_peer_ready,
           (unsigned)air_peak, (unsigned)host_peak, (unsigned long)air_drops,
           (unsigned long)host_drops);
#if MLRS_OTA_IS_TX
    const int pwr_dbm = POWERMGNT::getPowerIndBm();
#else
    const int pwr_dbm = (int)g_rx_tlm_dbm;
#endif
    printf("[mLRS] waiting lq=%u connected=%u sent=%u rxok=%u rxcrc=%u "
           "junk=%u last=%u rate=%s adv=%s freq=%lu hop=%u rssi=%d rqly=%u "
           "pwr=%d skip=%u/%u arq r=%lu d=%lu\n",
           (unsigned)g_lq, (unsigned)g_connected, (unsigned)g_tx_sent,
           (unsigned)g_rx_ok, (unsigned)g_rx_fail, (unsigned)g_rx_junk,
           (unsigned)g_last_rx_fail,
           current_rate_cfg()->name,
           kRates[advertised_band()][advertised_rate()].name,
           (unsigned long)fhss_curr(), (unsigned)g_fhss_i,
           (int)(int8_t)linkStats.uplink_RSSI_1,
           (unsigned)linkStats.uplink_Link_quality, pwr_dbm,
           (unsigned)hop_bitcount(g_hop_mask), (unsigned)g_fhss_count,
           (unsigned long)g_arq_retry, (unsigned long)g_arq_drop);
    g_arq_retry = 0;
    g_arq_drop = 0;
#if MLRS_OTA_IS_TX
    printf("[mLRS] tock %lu/%lu us\n", (unsigned long)g_tock_us_last,
           (unsigned long)g_tock_us_max);
    g_tock_us_max = 0;
#endif
  }
  flush_mlrs_config();
}

extern "C" void mlrs_ota_on_bind_changed(void) {
  OtaUpdateCrcInitFromUid();
#if MLRS_OTA_IS_TX
  {
    const uint32_t seed =
        ((uint32_t)UID[2] << 24) | ((uint32_t)UID[3] << 16) |
        ((uint32_t)UID[4] << 8) | (UID[5] ^ (uint8_t)OTA_VERSION_ID);
    FHSSrandomiseFHSSsequence(seed);
    siw917FhssReapply(seed);
  }
#else
  FHSSrandomiseFHSSsequence(uidMacSeedGet());
  siw917FhssReapply(uidMacSeedGet());
#endif
  if (!g_active) {
    return;
  }
  load_or_make_secret();
  derive_sync_from_uid();
  derive_crypto_from_uid();
  fhss_generate();
  configure_mlrs_radio();
}

extern "C" void mlrs_ota_push_elrs_bind_phrase(const char *phrase) {
#if MLRS_OTA_IS_TX
  if (g_active || phrase == nullptr) {
    return;
  }
  /* StubbornSender keeps the pointer until the transfer completes. */
  static uint8_t payload[8];
  payload[0] = MSP_ELRS_RXTX_CONFIG;
  payload[1] = MSP_ELRS_RXTX_SUBCMD_BIND_PHRASE;
  memcpy(payload + 2, phrase, 6);
  DataUlSender.SetDataToTransmit(payload, 8);
#else
  (void)phrase;
#endif
}

extern "C" bool mlrs_ota_handle_msp(const uint8_t *data, uint8_t len) {
  if (data == nullptr || len < 2) {
    return false;
  }
  if (data[0] == MSP_ELRS_RXTX_CONFIG && len >= 3 &&
      data[1] == MSP_ELRS_RXTX_SUBCMD_BIND_PHRASE) {
    if (g_active) return true;
    (void)mlrs_bind_apply((const char *)(data + 2),
                          (uint8_t)(len - 2U));
    return true;
  }
  if (data[0] != MSP_ELRS_SET_AIR_PROTOCOL) {
    return false;
  }
  if (data[1] == ELRS_AIR_PROTOCOL_MLRS) {
    if (len >= (4 + MLRS_GCM_SECRET_LEN)) {
      /* Older TX firmware sent the AES key in clear over the ELRS link.
       * Never take a key from RF: provision it over WiFi (/mlrs-key). */
      printf("[mLRS] ignored a key sent over RF; provision keys over WiFi\n");
      return true;
    } else if (len >= 9 && data[4] == MLRS_KEY_ID_TAG) {
      uint8_t mine[4];
      if (!current_key_id(mine) || memcmp(mine, data + 5, sizeof(mine)) != 0) {
        g_key_peer_state = MLRS_KEY_PEER_MISMATCH;
        printf("[mLRS] TX key %02X%02X%02X%02X != ours %02X%02X%02X%02X: "
               "staying on ELRS\n",
               data[5], data[6], data[7], data[8], mine[0], mine[1], mine[2],
               mine[3]);
        return true;
      }
      g_key_peer_state = MLRS_KEY_PEER_MATCH;
    } else return true;
  }
  if (g_active || mlrs_ota_bind_change_pending()) return true;
  if (len >= 4 && data[3] < MLRS_BAND_COUNT) {
    g_band = data[3];
    save_band(g_band);
  }
  if (len >= 3 && data[2] < MLRS_RATE_COUNT) {
    g_rate = data[2];
    save_rate(g_rate);
  }
  (void)mlrs_ota_set_protocol(data[1]);
  return true;
}
