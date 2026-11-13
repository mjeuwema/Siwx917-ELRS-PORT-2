// Host test for the mLRS 48-bit GCM counter logic. The code under test is
// extracted verbatim from src/mlrs_ota/mlrs_ota.cpp and mlrs_aes_gcm.cpp.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

// ---- stubs for what the extracted code touches ----
#define MLRS_GCM_IV_LEN 12
#define MLRS_GCM_SALT_LEN 4
#define ELRS_RESERVED_MLRS_GCM_SEND_OFFSET 16
#define ELRS_RESERVED_MLRS_GCM_RECV_OFFSET 20
#define ELRS_RESERVED_MLRS_GCM_SEND_HI_OFFSET 12
#define ELRS_RESERVED_MLRS_GCM_RECV_HI_OFFSET 14
struct mlrs_gcm_ctx_t { uint8_t salt[MLRS_GCM_SALT_LEN]; };
struct elrs_config_t { uint8_t reserved[27]; };
static elrs_config_t g_cfg_ram, g_cfg_flash;
static int g_save_result = 0;
static int g_saves = 0;
static elrs_config_t *elrs_config_get() { return &g_cfg_ram; }
static int elrs_config_save() {
  ++g_saves;
  if (g_save_result == 0) g_cfg_flash = g_cfg_ram;
  return g_save_result;
}
static uint32_t g_millis = 100;
static uint32_t millis() { return g_millis; }

static uint8_t g_key_unreadable = 0; /* set in derive_crypto_from_uid() */
#include "ctr_extract.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

// Simulated "power cycle": RAM config comes back from flash, counters reload.
static void reboot() {
  g_cfg_ram = g_cfg_flash;
  load_gcm_counters();
}

int main() {
  mlrs_gcm_ctx_t ctx = {{1, 2, 3, 4}};
  uint8_t a[12], b[12];

  // 1. IV identical to the original while bits 32..47 are zero.
  for (uint64_t c : {0ULL, 1ULL, 0x12345678ULL, 0xFFFFFFFFULL}) {
    mlrs_gcm_make_iv(&ctx, 1, (uint32_t)c, a);
    mlrs_gcm_make_iv48(&ctx, 1, c, b);
    CHECK(memcmp(a, b, 12) == 0);
  }
  mlrs_gcm_make_iv48(&ctx, 2, 0x0000010000000005ULL, b); // bit 40 set
  mlrs_gcm_make_iv48(&ctx, 2, 0x0000000000000005ULL, a);
  CHECK(memcmp(a, b, 12) != 0); // high bits change the IV
  CHECK(b[5] == 0x00 && b[6] == 0x01 && b[7] == 0);

  // 2. Legacy config (hi bytes zero) keeps its 32-bit values.
  memset(&g_cfg_ram, 0, sizeof(g_cfg_ram));
  put_u32_le(&g_cfg_ram.reserved[16], 3000000);
  put_u32_le(&g_cfg_ram.reserved[20], 777);
  g_cfg_flash = g_cfg_ram;
  reboot();
  CHECK(g_send_counter == 3000000 + MLRS_GCM_CTR_BOOT_GAP);
  CHECK(g_recv_highest == 777);
  CHECK(!mlrs_send_counter_reserved()); // nothing reserved until a save

  // 3. Start: reservation saved, transmission allowed.
  CHECK(persist_gcm_counters());
  CHECK(mlrs_send_counter_reserved());
  CHECK(g_send_limit == g_send_counter + MLRS_GCM_CTR_RESERVE);

  // 4. Every counter handed out is unique and inside a durable reservation,
  //    across renewals and power cuts at arbitrary points.
  {
    uint64_t last = 0;
    bool ok = true;
    for (int session = 0; session < 6; ++session) {
      reboot();
      g_millis += 10000;
      if (!persist_gcm_counters()) ok = false;
      const uint64_t frames = (session % 2) ? (MLRS_GCM_CTR_RESERVE * 3 / 2) : 1000;
      for (uint64_t f = 0; f < frames; ++f) {
        if ((f & 0xFFFF) == 0) { g_millis += 6000; mlrs_ctr_service(); }
        if (!mlrs_send_counter_reserved()) { ok = false; break; }
        const uint64_t c = next_send_counter();
        // durable: the flash copy's mark is above c
        uint64_t flash_mark = (uint64_t)u32_le(&g_cfg_flash.reserved[16]) |
                              ((uint64_t)u16_le(&g_cfg_flash.reserved[12]) << 32);
        if (!(c > last && c < flash_mark)) { ok = false; break; }
        last = c;
      }
      // power cut here: no stop/persist
    }
    CHECK(ok);
  }

  // 5. Failed save: transmission held, retried no faster than every 5 s.
  reboot();
  g_save_result = -2;
  CHECK(!persist_gcm_counters());
  CHECK(!mlrs_send_counter_reserved());
  int saves0 = g_saves;
  g_millis += 1000; mlrs_ctr_service();
  g_millis += 1000; mlrs_ctr_service();
  CHECK(g_saves - saves0 <= 1);
  g_save_result = 0;
  g_millis += 6000; mlrs_ctr_service();
  CHECK(mlrs_send_counter_reserved());

  // 6. Receiver: rollover estimate and replay.
  g_recv_highest = 0xFFFFFF00ULL;
  CHECK(estimate_recv_counter(0xFFFFFF10UL) == 0xFFFFFF10ULL);
  CHECK(estimate_recv_counter(0x00000010UL) == 0x100000010ULL); // crossed 2^32
  CHECK(estimate_recv_counter(0xFFFFFE00UL) == 0xFFFFFE00ULL);  // older, same hi
  CHECK(replay_ok(estimate_recv_counter(0x00000010UL), false));
  CHECK(g_recv_highest == 0x100000010ULL);
  CHECK(!replay_ok(estimate_recv_counter(0x00000010UL), false)); // replay
  // A frame recorded before the rollover (0:FFFFFF20) now estimates to
  // 1:FFFFFF20: a different IV, so GCM authentication rejects the replay.
  CHECK(estimate_recv_counter(0xFFFFFF20UL) == 0x1FFFFFF20ULL);
  mlrs_gcm_make_iv48(&ctx, 1, 0xFFFFFF20ULL, a);
  mlrs_gcm_make_iv48(&ctx, 1, estimate_recv_counter(0xFFFFFF20UL), b);
  CHECK(memcmp(a, b, 12) != 0);
  // Receiver that missed more than 2^31 frames: estimate is one rollover
  // short and open_*_gcm() retries at +2^32.
  g_recv_highest = 0x7FFFFFFFULL;
  CHECK(estimate_recv_counter(0x80000005UL) == 0x80000005ULL);
  CHECK(estimate_recv_counter(0x80000005UL) + (1ULL << 32) == 0x180000005ULL);
  g_recv_highest = 0x100000010ULL;
  CHECK(replay_ok(0x100000011ULL, true));
  CHECK(replay_ok(0x100000011ULL, true));   // allow_last: same counter ok
  CHECK(!replay_ok(0x100000010ULL, true));  // older rejected

  // 7. A new key clears the replay window (RAM and config bytes).
  g_recv_highest = 0x2000000000ULL;
  mlrs_ota_reset_replay_window();
  CHECK(g_recv_highest == 0);
  CHECK(get_ctr48(&g_cfg_ram, 20, 14) == 0);

  // 8. Exhaustion holds transmission instead of reusing.
  g_send_counter = MLRS_GCM_CTR_MAX - 1;
  g_send_limit = MLRS_GCM_CTR_MAX;
  g_ctr_exhausted = 0;
  CHECK(next_send_counter() == MLRS_GCM_CTR_MAX - 1);
  CHECK(next_send_counter() == MLRS_GCM_CTR_MAX);
  CHECK(!mlrs_send_counter_reserved());

  printf("%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
  return failures ? 1 : 0;
}
