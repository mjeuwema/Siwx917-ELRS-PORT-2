#include <cassert>
#include <cstdio>
#include <cstring>
#define __attribute__(x)
#define _Static_assert static_assert
#include "../../src/elrs_config.h"
#include "../../src/mlrs_ota/mlrs_ota.h"
#include "../../src/mlrs_ota/mlrs_bind_exchange.h"

static uint32_t now = 1000;
static uint32_t millis() { return now; }
static uint8_t UID[6] = {1}, g_band = 1, g_rate = 4, g_protocol = 0;
static bool g_active = true, g_connected = true, g_peer_ready = true;
static bool g_elrs_ready, g_secret_ok = true;
static bool g_tx_air, g_tlm_busy, g_tlm_ready, g_rx_sent_valid;
static elrs_config_t cfg = {};
static char phrase[ELRS_BIND_PHRASE_MAX + 1] = "old___";
static mlrs_bind_journal_t durable = {};
static bool exists, fail_write, fail_store, fail_clear;
static unsigned writes, stores, clears;
static uint8_t stored_uid[6] = {1};
static uint8_t stored_band = 0, stored_rate = 0;
static uint8_t key_source = MLRS_KEY_SOURCE_PROVISIONED;
static int started;
static void bind_select_identity(bool candidate);
static bool announcing() { return false; }
static void mlrs_mbridge_init() {}
static void arq_init() {}
static void load_or_make_secret() {}
static void mlrs_bind_sanitize(char out[7], const char *in, uint8_t len) {
    memset(out, '_', 6); memcpy(out, in, len); out[6] = 0;
}
struct hwTimer { static void stop() {} static void resume() {} };
struct { void SetTxIdleMode() {} void RXnb() {} } Radio;
static bool mlrs_radio_len(bool, bool) { return true; }
static uint8_t config_protocol() { return 0; }
static uint8_t config_band() { return stored_band; }
static uint8_t config_rate() { return stored_rate; }
static void save_protocol(uint8_t) {}
static void save_band(uint8_t band) { stored_band = band; }
static void save_rate(uint8_t rate) { stored_rate = rate; }
static void start_mlrs() { g_active = true; ++started; }
static struct { const char *name; } rate_cfg = {"test"};
static auto current_rate_cfg() { return &rate_cfg; }
extern "C" int elrs_config_get_mlrs_key_source(uint8_t *out) { *out = key_source; return 0; }
extern "C" int elrs_config_get_bind_phrase(char *out, size_t n) { memcpy(out, phrase, n); return 0; }
extern "C" elrs_config_t *elrs_config_get() { return &cfg; }
extern "C" int elrs_config_mlrs_bind_journal_read(mlrs_bind_journal_t *r) {
    if (!exists) return -1;
    *r = durable; return 0;
}
extern "C" int elrs_config_mlrs_bind_journal_write(const mlrs_bind_journal_t *r) {
    ++writes;
    if (fail_write) return -1;
    durable = *r; exists = true; return 0;
}
extern "C" int elrs_config_mlrs_bind_journal_clear() {
    ++clears;
    if (fail_clear) return -1;
    exists = false; return 0;
}
extern "C" int elrs_config_mlrs_commit_identity(const uint8_t *uid, const char *next) {
    ++stores;
    if (fail_store) return -1;
    memcpy(stored_uid, uid, 6); strcpy(phrase, next); return 0;
}
#include "bind_extract.h"
static void bind_select_identity(bool candidate) {
    g_bind_candidate = candidate;
    if (candidate) memset(UID, 2, 6);
    else memcpy(UID, g_bind_record.previous_uid, 6);
}
static void reboot() {
    g_active = false; g_bind_exchange = {}; g_bind_record = {};
    g_bind_staged = g_bind_journal_written = g_bind_candidate = false;
    g_bind_tx_journal_pending = g_bind_tx_peer_confirmed = false;
    g_bind_storage_retry_ms = 0;
    stored_rate = stored_band = 0;
    memcpy(UID, stored_uid, 6);
    mlrs_ota_on_elrs_ready();
}
int main() {
    snapshot_bind_credentials();
    assert(g_bind_record.band == 1 && g_bind_record.rate == 4);
    strcpy(g_bind_exchange.phrase, "new___");
    g_bind_exchange.phase = MLRS_BIND_PROBE;
    g_bind_exchange.deadline = now + 5000;
#if MLRS_OTA_IS_TX
    g_bind_exchange.phase = MLRS_BIND_COMMIT;
    g_bind_exchange.armed = true;
    g_bind_exchange.deadline = now;
    assert(service_bind_change());
    assert(exists && !durable.committed && g_bind_candidate);
    reboot();
    assert(g_active && started == 1 && UID[0] == 1 && g_bind_tx_journal_pending);
    assert(g_band == 1 && g_rate == 4);
    g_bind_tx_peer_confirmed = true;
    fail_clear = true;
    assert(service_bind_change() && exists);
    g_bind_tx_peer_confirmed = true;
    assert(!service_bind_change());
    now += 250; fail_clear = false;
    assert(service_bind_change() && !exists);
    snapshot_bind_credentials();
    strcpy(g_bind_exchange.phrase, "new___");
    g_bind_exchange.phase = MLRS_BIND_CONFIRM;
    g_bind_exchange.finished = true;
    bind_select_identity(true);
    fail_store = true;
    assert(service_bind_change() && exists && durable.committed);
    reboot();
    assert(g_active && g_bind_exchange.finished && g_bind_candidate);
    fail_store = false;
    assert(service_bind_change() && g_bind_tx_journal_pending);
    assert(stored_uid[0] == 2 && strcmp(phrase, "new___") == 0);
#else
    bind_select_identity(true);
    g_bind_exchange.phase = MLRS_BIND_DONE;
    fail_write = true;
    assert(service_bind_change() && !g_bind_staged && !exists);
    assert(!service_bind_change());
    now += 250; fail_write = false; fail_store = true;
    assert(service_bind_change() && exists && !g_bind_staged);
    reboot();
    assert(g_active && g_bind_candidate && !g_bind_staged && g_band == 1 && g_rate == 4);
    fail_store = false;
    assert(service_bind_change() && g_bind_staged);
    assert(stored_uid[0] == 2 && strcmp(phrase, "new___") == 0);
    now = g_bind_exchange.deadline;
    assert(service_bind_change() && !g_bind_candidate && g_bind_exchange.phase == MLRS_BIND_READY);
    now = g_bind_exchange.deadline;
    assert(service_bind_change() && g_bind_candidate && g_bind_exchange.phase == MLRS_BIND_DONE);
    g_bind_exchange.finished = true;
    fail_clear = true;
    assert(service_bind_change() && exists && g_bind_staged);
    assert(!service_bind_change());
    now += 250; fail_clear = false;
    assert(service_bind_change() && !exists && !g_bind_staged);
#endif
    assert(key_source == MLRS_KEY_SOURCE_PROVISIONED);
    puts(MLRS_OTA_IS_TX ? "PASS TX bind journal reboot and retry" : "PASS RX bind journal reboot and retry");
}
