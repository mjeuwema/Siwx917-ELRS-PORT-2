/* Host test for src/mlrs_key_store.c built for the key-wrap lock (WiSeConnect
 * 4.x: no PUF). In-memory NVM3 and a model chip: wrap ties a key to a
 * per-chip secret, and the GCM engine unwraps before use. The cipher is a toy
 * (the test is about the storage logic, not AES). */
#include <stdio.h>
#include <string.h>
#include "nvm3_default.h"
#include "sl_si91x_gcm.h"
#include "sl_si91x_trng.h"
#include "sl_si91x_wrap.h"
#include "../../src/mlrs_key_store.h"

/* ---- NVM3 stub ---- */
typedef struct { uint32_t key; size_t len; uint8_t data[128]; int used; } obj_t;
static obj_t g_obj[8];
void *nvm3_defaultHandle = (void *)1;
static obj_t *find(uint32_t key) { for (int i = 0; i < 8; ++i) if (g_obj[i].used && g_obj[i].key == key) return &g_obj[i]; return NULL; }
Ecode_t nvm3_getObjectInfo(void *h, uint32_t key, uint32_t *type, size_t *len) { (void)h; obj_t *o = find(key); if (!o) return ECODE_NVM3_ERR; *type = 0; *len = o->len; return ECODE_NVM3_OK; }
Ecode_t nvm3_readData(void *h, uint32_t key, void *buf, size_t len) { (void)h; obj_t *o = find(key); if (!o || o->len != len) return ECODE_NVM3_ERR; memcpy(buf, o->data, len); return ECODE_NVM3_OK; }
Ecode_t nvm3_writeData(void *h, uint32_t key, const void *buf, size_t len) { (void)h; obj_t *o = find(key); if (!o) { for (int i = 0; i < 8; ++i) if (!g_obj[i].used) { o = &g_obj[i]; break; } } o->used = 1; o->key = key; o->len = len; memcpy(o->data, buf, len); return ECODE_NVM3_OK; }
Ecode_t nvm3_deleteObject(void *h, uint32_t key) { (void)h; obj_t *o = find(key); if (o) o->used = 0; return ECODE_NVM3_OK; }

/* ---- chip model ---- */
static uint8_t g_chip = 0xA5;         /* device-unique wrapping secret */
static int g_wrap_ok = 1;             /* 0: wrap call fails (security not enabled) */
static int g_wrap_identity = 0;       /* 1: wrap returns the key unchanged */
static int g_engine_ignores_wrap = 0; /* 1: engine uses wrapped bytes as a plain key */
static int g_trng_ok = 1;
static int g_trng_zero = 0;
static int g_gcm_ok = 1;
static int g_gcm_overlong = 0;        /* 1: response is 16 bytes longer than expected */
static uint32_t g_rng = 0x1234567u;
static uint8_t g_last_kek[32];        /* what the firmware asked to wrap */

static uint8_t mask(const uint8_t iv[16], int i) { return (uint8_t)(g_chip ^ iv[i % 16] ^ (uint8_t)(i * 29 + 7)); }

sl_status_t sl_si91x_trng_get_random_num(uint32_t *out, uint16_t length) {
  uint8_t *p = (uint8_t *)out;
  if (!g_trng_ok) return SL_STATUS_FAIL;
  for (uint16_t i = 0; i < length; ++i) { g_rng = g_rng * 1664525u + 1013904223u; p[i] = g_trng_zero ? 0 : (uint8_t)(g_rng >> 24); }
  return SL_STATUS_OK;
}

sl_status_t sl_si91x_wrap(sl_si91x_wrap_config_t *c, uint8_t *output) {
  if (!g_wrap_ok || c->key_size != 32 || c->wrap_iv_mode != SL_SI91X_WRAP_IV_CBC_MODE) return SL_STATUS_FAIL;
  memcpy(g_last_kek, c->key_buffer, 32);
  for (int i = 0; i < 32; ++i) output[i] = g_wrap_identity ? c->key_buffer[i] : (uint8_t)(c->key_buffer[i] ^ mask(c->wrap_iv, i));
  return SL_STATUS_OK;
}

static void toy(const uint8_t key[32], const uint8_t *nonce, const uint8_t *ad, uint16_t ad_len,
                const uint8_t *in, uint16_t n, int decrypt, uint8_t *out_data, uint8_t tag[16]) {
  uint8_t acc = 0x5A;
  for (uint16_t i = 0; i < n; ++i) out_data[i] = (uint8_t)(in[i] ^ key[i % 32] ^ nonce[i % 12] ^ (uint8_t)(i * 13 + 1));
  const uint8_t *ct = decrypt ? in : out_data;
  for (int i = 0; i < 32; ++i) acc = (uint8_t)(acc * 31 + key[i]);
  for (int i = 0; i < 12; ++i) acc = (uint8_t)(acc * 31 + nonce[i]);
  for (uint16_t i = 0; i < ad_len; ++i) acc = (uint8_t)(acc * 31 + ad[i]);
  for (uint16_t i = 0; i < n; ++i) acc = (uint8_t)(acc * 31 + ct[i]);
  for (int i = 0; i < 16; ++i) tag[i] = (uint8_t)(acc + i * 17 + key[i]);
}

sl_status_t sl_si91x_gcm(const sl_si91x_gcm_config_t *c, uint8_t *output) {
  uint8_t key[32];
  if (!g_gcm_ok || c->key_config.b0.key_size != SL_SI91X_GCM_KEY_SIZE_256 || c->nonce_length != 12) return SL_STATUS_FAIL;
  memcpy(key, c->key_config.b0.key_buffer, 32);
  if (c->key_config.b0.key_type == SL_SI91X_WRAPPED_KEY && !g_engine_ignores_wrap)
    for (int i = 0; i < 32; ++i) key[i] ^= mask(c->key_config.b0.wrap_iv, i); /* unwrap on this chip */
  toy(key, c->nonce, c->ad, c->ad_length, c->msg, c->msg_length, c->encrypt_decrypt == SL_SI91X_GCM_DECRYPT, output, output + c->msg_length);
  if (g_gcm_overlong) memset(output + c->msg_length + 16, 0xEE, 16);
  return SL_STATUS_OK;
}

static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static void reset_all(void) {
  memset(g_obj, 0, sizeof(g_obj)); g_chip = 0xA5; g_wrap_ok = 1; g_wrap_identity = 0;
  g_engine_ignores_wrap = 0; g_trng_ok = 1; g_trng_zero = 0; g_gcm_ok = 1; g_gcm_overlong = 0;
}
static int plain_present(void) { return find(5) != NULL; }
static int puf_present(void) { return find(8) != NULL; }
static int wrap_present(void) { return find(9) != NULL; }
static int raw_contains(const uint8_t *k) {
  for (int i = 0; i < 8; ++i) if (g_obj[i].used)
    for (size_t off = 0; off + 32 <= g_obj[i].len; ++off) if (memcmp(g_obj[i].data + off, k, 32) == 0) return 1;
  return 0;
}

int main(void) {
  uint8_t k[32], k2[32], out[32], zero[32] = {0};
  for (int i = 0; i < 32; ++i) { k[i] = (uint8_t)(0x40 + i); k2[i] = (uint8_t)(0x90 + i); }
  CHECK(mlrs_key_store_lock_kind() == MLRS_KEY_LOCK_KIND_WRAP);

  /* 1. Wrap works: only the wrap record is stored; neither the key nor the
   *    KEK appears in flash. */
  reset_all();
  CHECK(mlrs_key_store_set(k) == 0);
  CHECK(wrap_present() && !plain_present());
  CHECK(find(9) != NULL && find(9)->len == 112);
  CHECK(!raw_contains(k) && !raw_contains(g_last_kek));
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_CHIP_LOCKED);
  CHECK(mlrs_key_store_lock_available() == 1);
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);

  /* 2. Each seal uses fresh randomness (new KEK, wrap IV and nonce). */
  {
    uint8_t first[112];
    memcpy(first, find(9)->data, 112);
    CHECK(mlrs_key_store_set(k) == 0);
    CHECK(memcmp(first + 4, find(9)->data + 4, 16) != 0);   /* wrap IV */
    CHECK(memcmp(first + 20, find(9)->data + 20, 32) != 0); /* wrapped KEK */
    CHECK(memcmp(first + 64, find(9)->data + 64, 32) != 0); /* ciphertext */
    CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);
  }

  /* 3. Flash image moved to another chip: unreadable, no plain fallback. */
  g_chip = 0x3C;
  CHECK(mlrs_key_store_get(out) == -1 && memcmp(out, zero, 32) == 0);
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_LOCKED_UNREADABLE);
  g_chip = 0xA5;
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_CHIP_LOCKED);

  /* 4. Tampered record (nonce, ciphertext, tag): rejected. */
  for (int off = 52; off < 112; off += 20) {
    find(9)->data[off] ^= 0x01;
    CHECK(mlrs_key_store_get(out) == -1 && memcmp(out, zero, 32) == 0);
    find(9)->data[off] ^= 0x01;
  }
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);

  /* 5. Migration of a plain key written by older firmware. */
  reset_all();
  nvm3_writeData(nvm3_defaultHandle, 5, k, 32);
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_PLAIN);
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);
  CHECK(wrap_present() && !plain_present() && !raw_contains(k));
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);

  /* 6. Chips where the lock must be refused: the key stays plain and
   *    readable, and no wrap record is left behind. */
  for (int mode = 0; mode < 6; ++mode) {
    reset_all();
    switch (mode) {
    case 0: g_wrap_ok = 0; break;             /* wrap call fails */
    case 1: g_wrap_identity = 1; break;       /* wrap returns the key itself */
    case 2: g_engine_ignores_wrap = 1; break; /* stored bytes are the real key */
    case 3: g_trng_ok = 0; break;             /* no randomness */
    case 4: g_trng_zero = 1; break;           /* TRNG returns zeros */
    case 5: g_gcm_ok = 0; break;              /* engine fails */
    }
    CHECK(mlrs_key_store_set(k2) == 0);
    CHECK(plain_present() && !wrap_present());
    CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_PLAIN);
    CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k2, 32) == 0);
    CHECK(plain_present() && !wrap_present());
  }

  /* 7. A stale wrap record is dropped when a new key has to go in plain. */
  reset_all();
  CHECK(mlrs_key_store_set(k) == 0 && wrap_present());
  g_wrap_ok = 0;
  CHECK(mlrs_key_store_set(k2) == 0);
  CHECK(plain_present() && !wrap_present());
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k2, 32) == 0);

  /* 8. A PUF record from WiSeConnect 3.x firmware: unreadable here, and
   *    replaced when a key is installed again. */
  reset_all();
  {
    uint8_t puf[56] = {'P', 'U', 'F', '1', 1, 2, 3};
    nvm3_writeData(nvm3_defaultHandle, 8, puf, sizeof(puf));
  }
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_LOCKED_UNREADABLE);
  CHECK(mlrs_key_store_get(out) == -1 && memcmp(out, zero, 32) == 0);
  CHECK(mlrs_key_store_set(k) == 0);
  CHECK(wrap_present() && !puf_present() && !plain_present());
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);

  /* 9. An over-long engine response stays inside the store's buffers
   *    (/RTCs in run.cmd reports a write past them). */
  reset_all();
  g_gcm_overlong = 1;
  CHECK(mlrs_key_store_set(k) == 0 && wrap_present());
  CHECK(mlrs_key_store_get(out) == 0 && memcmp(out, k, 32) == 0);

  /* 10. Clear and invalid input. */
  CHECK(mlrs_key_store_clear() == 0);
  CHECK(mlrs_key_store_protection() == MLRS_KEY_STORE_EMPTY);
  CHECK(mlrs_key_store_get(out) == -1);
  CHECK(mlrs_key_store_set(zero) == -1);
  CHECK(mlrs_key_store_set(NULL) == -1);

  printf("wrap lock: %s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
  return failures ? 1 : 0;
}
