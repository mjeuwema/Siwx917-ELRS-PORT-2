/* Host test for src/mlrs_key_store.c with in-memory NVM3 and a model PUF:
 * a key code only opens on the chip that made it. */
#include <stdio.h>
#include <string.h>
#include "nvm3_default.h"
#include "sl_si91x_puf.h"
#include "../../src/mlrs_key_store.h"

/* ---- NVM3 stub ---- */
typedef struct { uint32_t key; size_t len; uint8_t data[64]; int used; } obj_t;
static obj_t g_obj[8];
void *nvm3_defaultHandle = (void *)1;
static obj_t *find(uint32_t key) { for (int i = 0; i < 8; ++i) if (g_obj[i].used && g_obj[i].key == key) return &g_obj[i]; return NULL; }
Ecode_t nvm3_getObjectInfo(void *h, uint32_t key, uint32_t *type, size_t *len) { (void)h; obj_t *o = find(key); if (!o) return ECODE_NVM3_ERR; *type = 0; *len = o->len; return ECODE_NVM3_OK; }
Ecode_t nvm3_readData(void *h, uint32_t key, void *buf, size_t len) { (void)h; obj_t *o = find(key); if (!o || o->len != len) return ECODE_NVM3_ERR; memcpy(buf, o->data, len); return ECODE_NVM3_OK; }
Ecode_t nvm3_writeData(void *h, uint32_t key, const void *buf, size_t len) { (void)h; obj_t *o = find(key); if (!o) { for (int i = 0; i < 8; ++i) if (!g_obj[i].used) { o = &g_obj[i]; break; } } o->used = 1; o->key = key; o->len = len; memcpy(o->data, buf, len); return ECODE_NVM3_OK; }
Ecode_t nvm3_deleteObject(void *h, uint32_t key) { (void)h; obj_t *o = find(key); if (o) o->used = 0; return ECODE_NVM3_OK; }

/* ---- PUF model ---- */
static uint8_t g_chip = 0xA5;     /* this chip's fingerprint */
static int g_puf_start_ok = 1;    /* activation code present */
static int g_puf_set_ok = 1;
static int g_started = 0;
sl_status_t sl_si91x_puf_start_req(void) { if (!g_puf_start_ok) return SL_STATUS_FAIL; g_started = 1; return SL_STATUS_OK; }
sl_status_t sl_si91x_puf_set_key_req(uint8_t idx, uint8_t sz, const uint8_t *k, uint8_t *kc) {
  if (!g_started || !g_puf_set_ok || sz != 1 || idx < 1 || idx > 15) return SL_STATUS_FAIL;
  memset(kc, 0, 52); kc[0] = g_chip; kc[1] = idx;
  for (int i = 0; i < 32; ++i) kc[2 + i] = (uint8_t)(k[i] ^ g_chip ^ i);
  return SL_STATUS_OK;
}
sl_status_t sl_si91x_puf_get_key_req(const uint8_t *kc, uint8_t *k) {
  if (!g_started || kc[0] != g_chip) return SL_STATUS_FAIL; /* KC check fails off-chip */
  for (int i = 0; i < 32; ++i) k[i] = (uint8_t)(kc[2 + i] ^ g_chip ^ i);
  return SL_STATUS_OK;
}

static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static void reset_all(void) { memset(g_obj, 0, sizeof(g_obj)); g_chip = 0xA5; g_puf_start_ok = 1; g_puf_set_ok = 1; } /* PUF stays started, as on a powered chip */
/* Model a reboot: PUF must be started again. The store caches success only
 * in RAM, which the test cannot reset, so reboots keep g_started. */

static int plain_present(void) { return find(5) != NULL; }
static int code_present(void) { return find(8) != NULL; }
static int raw_contains_key(const uint8_t *k) {
  for (int i = 0; i < 8; ++i) if (g_obj[i].used)
    for (size_t off = 0; off + 32 <= g_obj[i].len; ++off) if (memcmp(g_obj[i].data + off, k, 32) == 0) return 1;
  return 0;
}

int main(void) {
  uint8_t k[32], out[32], zero[32] = {0};
  for (int i = 0; i < 32; ++i) k[i] = (uint8_t)(0x40 + i);

  /* 1. PUF works: only a key code is stored, the key never appears in flash. */
  reset_all();
  CHECK(mlrs_key_store_set(k) == 0);
  CHECK(code_present() && !plain_present());
  CHECK(!raw_contains_key(k));
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_CHIP_LOCKED);
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);

  /* 2. Flash image moved to another chip: unreadable, no plain fallback. */
  g_chip = 0x3C;
  CHECK(mlrs_key_store_get(out) == -1 && memcmp(out, zero, 32) == 0);
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_LOCKED_UNREADABLE);
  g_chip = 0xA5;
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_CHIP_LOCKED);

  /* 3. Migration of a plain key written by older firmware. */
  reset_all();
  nvm3_writeData(nvm3_defaultHandle, 5, k, 32);
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_PLAIN);
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);
  CHECK(code_present() && !plain_present() && !raw_contains_key(k));
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);

  /* 4. No activation code: plain storage as before, stale code removed. */
  reset_all();
  g_puf_start_ok = 1; mlrs_key_store_set(k);            /* leaves a code */
  CHECK(code_present());
  /* simulate a chip without PUF: set fails -> plain, code dropped */
  g_puf_set_ok = 0;
  uint8_t k2[32]; for (int i = 0; i < 32; ++i) k2[i] = (uint8_t)(0x90 + i);
  CHECK(mlrs_key_store_set(k2) == 0);
  CHECK(plain_present() && !code_present());
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_PLAIN);
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k2, 32) == 0); /* migration fails, plain kept */
  CHECK(plain_present());

  /* 5. Clear and invalid input. */
  CHECK(mlrs_key_store_clear() == 0);
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_EMPTY);
  CHECK(mlrs_key_store_get(out) == -1);
  CHECK(mlrs_key_store_set(zero) == -1);
  CHECK(mlrs_key_store_set(NULL) == -1);

  printf("%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
  return failures ? 1 : 0;
}
