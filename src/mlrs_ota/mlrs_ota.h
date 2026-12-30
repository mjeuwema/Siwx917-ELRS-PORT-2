#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ELRS_AIR_PROTOCOL_ELRS 0
#define ELRS_AIR_PROTOCOL_MLRS 1
#ifndef MSP_ELRS_SET_AIR_PROTOCOL
#define MSP_ELRS_SET_AIR_PROTOCOL 0x2E
#endif
#define ELRS_RESERVED_AIR_PROTOCOL_OFFSET 26
#define ELRS_RESERVED_MLRS_RATE_OFFSET 25
#define ELRS_RESERVED_MLRS_BAND_OFFSET 24
#define ELRS_RESERVED_MLRS_GCM_SEND_OFFSET 16
#define ELRS_RESERVED_MLRS_GCM_RECV_OFFSET 20
/* Bits 32..47 of the 48-bit GCM counters (uint16 LE). Zero on configs
 * written before 2026-11, which keeps the stored values unchanged. */
#define ELRS_RESERVED_MLRS_GCM_SEND_HI_OFFSET 12
#define ELRS_RESERVED_MLRS_GCM_RECV_HI_OFFSET 14
#define ELRS_RESERVED_BIND_PHRASE_OFFSET 0

#ifndef MSP_ELRS_RXTX_CONFIG
#define MSP_ELRS_RXTX_CONFIG 0x2D
#endif
#define MSP_ELRS_RXTX_SUBCMD_UID 0x00
#define MSP_ELRS_RXTX_SUBCMD_BIND_PHRASE 0x01

#define MLRS_BAND_915 0
#define MLRS_BAND_24 1
#define MLRS_BAND_COUNT 2

#define MLRS_RATE_31HZ 0
#define MLRS_RATE_19HZ 1
#define MLRS_RATE_FSK50 2
/* Protocol v4 extends the uplink rate field to three bits. On 915 MHz
 * LR2021 builds replace FSK50 (rate 2) with FLRC50, which has the same 50 Hz
 * frame rate and 6 dB more sensitivity, and rate 3 is FLRC111 (650 kbps).
 * On 2.4 GHz rate 3 is FLRC111. */
#if defined(SIW917_ELRS_RADIO_LR2021) && SIW917_ELRS_RADIO_LR2021
#define MLRS_HAVE_FLRC 1
#define MLRS_RATE_FLRC 3
#define MLRS_RATE_1MHZ 4
#define MLRS_RATE_COUNT 5
#define MLRS_OTA_RATE_OPTIONS_915 "31Hz;19Hz;FLRC50;FLRC111;31Hz/1MHz"
#define MLRS_OTA_RATE_OPTIONS_24 "50Hz;31Hz;19Hz;FLRC111;50Hz/1MHz"
#else
#define MLRS_HAVE_FLRC 0
#define MLRS_RATE_COUNT 3
#define MLRS_OTA_RATE_OPTIONS_915 "31Hz;19Hz;FSK50"
#define MLRS_OTA_RATE_OPTIONS_24 "50Hz;31Hz;19Hz"
#endif
#define MLRS_OTA_RATE_OPTIONS MLRS_OTA_RATE_OPTIONS_915
#define MLRS_AIR_MBRIDGE 0xA0
#define MLRS_AIR_RX_STATE 0x20
#define MLRS_AIR_HOPMASK 0x21
#define MLRS_AIR_MAVLINKX 0x22
#ifndef ELRS_SERIAL_PROTOCOL_LUA_SELECTION_MAVLINK
#define ELRS_SERIAL_PROTOCOL_LUA_SELECTION_MAVLINK 3
#endif

bool mlrs_ota_is_active(void);
bool mlrs_ota_is_connected(void);
bool mlrs_ota_rc_is_fresh(void);
bool mlrs_ota_request_bind_change(const char *phrase, uint8_t len);
bool mlrs_ota_bind_change_pending(void);
void mlrs_ota_hop_skip_info(uint8_t *skip_count, uint8_t *hop_count,
                            uint32_t *mask);
void mlrs_ota_link_rate_info(uint8_t *rate, uint8_t *band, uint8_t *ul_plen,
                             uint8_t *dl_plen);
bool mlrs_ota_tlm_busy(void);
bool mlrs_ota_tx_air(void);
uint32_t mlrs_ota_tlm_busy_timeout_ms(void);
void mlrs_ota_rx_send_slot(void);
bool mlrs_ota_take_elrs_first_sync(void);
uint8_t mlrs_ota_get_protocol(void);
bool mlrs_ota_set_protocol(uint8_t protocol);
uint8_t mlrs_ota_get_rate(void);
bool mlrs_ota_set_rate(uint8_t rate);
uint8_t mlrs_ota_get_band(void);
bool mlrs_ota_set_band(uint8_t band);
const char *mlrs_ota_rate_name(void);
const char *mlrs_ota_rate_options(void);
void mlrs_ota_on_elrs_ready(void);
void mlrs_ota_loop(void);
bool mlrs_ota_handle_msp(const uint8_t *data, uint8_t len);
void mlrs_ota_on_bind_changed(void);
void mlrs_ota_reset_replay_window(void);

/* mLRS key provisioning (WiFi only; the key never goes over RF). */
#define MLRS_KEY_LEN 32
#define MLRS_KEY_SOURCE_NONE 0U
#define MLRS_KEY_SOURCE_PHRASE 1U
#define MLRS_KEY_SOURCE_PROVISIONED 2U
#define MLRS_KEY_SOURCE_LEGACY 3U /* stored by older firmware (sent over RF) */
#define MLRS_KEY_PEER_UNKNOWN 0U
#define MLRS_KEY_PEER_MATCH 1U
#define MLRS_KEY_PEER_MISMATCH 2U
void mlrs_ota_get_key_info(uint8_t id[4], uint8_t *source, uint8_t *peer);
/* 0 ok, -1 storage failure, -2 mLRS running (switch to ELRS first). */
int mlrs_ota_install_key(const uint8_t key[MLRS_KEY_LEN]);
int mlrs_ota_generate_key(uint8_t key_out[MLRS_KEY_LEN]);
int mlrs_ota_remove_key(void);
void mlrs_ota_push_elrs_bind_phrase(const char *phrase);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
void mlrs_elrs_rx_accept_uplink(const uint8_t *payload, uint8_t len);
void mlrs_elrs_rx_write_serial(const uint8_t *payload, uint8_t len);
uint8_t mlrs_elrs_rx_take_downlink(uint8_t *payload, uint8_t maxLen);
uint8_t mlrs_elrs_rx_take_serial(uint8_t *payload, uint8_t maxLen);
#endif
