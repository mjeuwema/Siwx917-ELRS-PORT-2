/**
 * @file mlrs_key_store.c
 * @brief Chip-locked storage for the 32-byte mLRS key (SiWx917 PUF).
 *
 * With the PUF available, the key is stored only as a PUF key code
 * (sl_si91x_puf_set_key_req). The code is useless without this chip's PUF
 * fingerprint, so a flash dump does not give the key away, and a copied
 * flash image does not work on another chip. The key is rebuilt in RAM when
 * needed (sl_si91x_puf_get_key_req) and never written to flash in clear.
 *
 * The PUF needs an activation code in flash, written once per chip with
 *   commander manufacturing init --mbr ta_mbr_<OPN>.bin
 * Without it, the key is stored in clear as before (NVM3 object 5) and
 * mlrs_key_store_protection() reports that. A plain key found while the PUF
 * works is moved to a key code on first read and the plain object deleted.
 *
 * NVM3 objects: 5 = plain key (32 bytes), 8 = PUF record (56 bytes:
 * "PUF1" + 52-byte key code).
 */

#include "mlrs_key_store.h"

#include "nvm3_default.h"

#include <string.h>

#if defined(MLRS_HAVE_SI91X_PUF)
#include "sl_si91x_puf.h"
#endif

#define MLRS_KEY_NVM_PLAIN 0x00005U
#define MLRS_KEY_NVM_PUF 0x00008U
#define MLRS_PUF_KEY_INDEX 1U /* 1..15: retrievable with get_key */
#define MLRS_PUF_CODE_LEN 52U

typedef struct {
  uint8_t magic[4];
  uint8_t key_code[MLRS_PUF_CODE_LEN];
} mlrs_puf_record_t;

#if defined(MLRS_HAVE_SI91X_PUF)
static const uint8_t k_magic[4] = {'P', 'U', 'F', '1'};
static int g_puf_state = 0; /* 1 started; 0 not yet (retried each call) */
#endif
static int g_last_unlock_failed = 0;

static int nonzero(const uint8_t *p, size_t n) {
  uint8_t acc = 0;
  for (size_t i = 0; i < n; ++i) {
    acc |= p[i];
  }
  return acc != 0;
}

static int object_len(uint32_t key, size_t *len) {
  uint32_t type = 0;
  return nvm3_getObjectInfo(nvm3_defaultHandle, key, &type, len) == ECODE_NVM3_OK;
}

/* PUF start must run after every reset and needs the NWP up, so only success
 * is cached; a failure is retried on the next call. */
static int puf_ready(void) {
#if defined(MLRS_HAVE_SI91X_PUF)
  if (g_puf_state == 1) {
    return 1;
  }
  if (sl_si91x_puf_start_req() == SL_STATUS_OK) {
    g_puf_state = 1;
    return 1;
  }
#endif
  return 0;
}

static int puf_seal(const uint8_t key[MLRS_KEY_STORE_LEN], mlrs_puf_record_t *rec) {
#if defined(MLRS_HAVE_SI91X_PUF)
  memcpy(rec->magic, k_magic, sizeof(k_magic));
  return sl_si91x_puf_set_key_req(MLRS_PUF_KEY_INDEX, SL_SI91X_PUF_KEY_SIZE_256,
                                  key, rec->key_code) == SL_STATUS_OK;
#else
  (void)key;
  (void)rec;
  return 0;
#endif
}

static int puf_open(const mlrs_puf_record_t *rec, uint8_t key[MLRS_KEY_STORE_LEN]) {
#if defined(MLRS_HAVE_SI91X_PUF)
  return memcmp(rec->magic, k_magic, sizeof(k_magic)) == 0 &&
         sl_si91x_puf_get_key_req(rec->key_code, key) == SL_STATUS_OK &&
         nonzero(key, MLRS_KEY_STORE_LEN);
#else
  (void)rec;
  (void)key;
  return 0;
#endif
}

static int write_plain(const uint8_t key[MLRS_KEY_STORE_LEN]) {
  return nvm3_writeData(nvm3_defaultHandle, MLRS_KEY_NVM_PLAIN, key,
                        MLRS_KEY_STORE_LEN) == ECODE_NVM3_OK;
}

/* Store as a key code; on success the plain object is deleted. */
static int store_locked(const uint8_t key[MLRS_KEY_STORE_LEN]) {
  mlrs_puf_record_t rec;
  int ok = 0;
  if (puf_ready() && puf_seal(key, &rec)) {
    /* Check the code reproduces the key before trusting it. */
    uint8_t check[MLRS_KEY_STORE_LEN];
    ok = puf_open(&rec, check) && memcmp(check, key, sizeof(check)) == 0 &&
         nvm3_writeData(nvm3_defaultHandle, MLRS_KEY_NVM_PUF, &rec,
                        sizeof(rec)) == ECODE_NVM3_OK;
    memset(check, 0, sizeof(check));
  }
  memset(&rec, 0, sizeof(rec));
  if (ok) {
    (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_PLAIN);
  }
  return ok;
}

int mlrs_key_store_get(uint8_t out[MLRS_KEY_STORE_LEN]) {
  size_t len = 0;
  if (out == NULL) {
    return -1;
  }
  memset(out, 0, MLRS_KEY_STORE_LEN);
  if (object_len(MLRS_KEY_NVM_PUF, &len) && len == sizeof(mlrs_puf_record_t)) {
    mlrs_puf_record_t rec;
    int ok = 0;
    if (nvm3_readData(nvm3_defaultHandle, MLRS_KEY_NVM_PUF, &rec, sizeof(rec)) ==
            ECODE_NVM3_OK &&
        puf_ready()) {
      ok = puf_open(&rec, out);
    }
    memset(&rec, 0, sizeof(rec));
    g_last_unlock_failed = !ok;
    if (!ok) {
      /* A key code exists but this chip cannot open it (another chip's
       * flash image, or the PUF not started): there is no plain copy. */
      memset(out, 0, MLRS_KEY_STORE_LEN);
      return -1;
    }
    return 0;
  }
  g_last_unlock_failed = 0;
  if (!(object_len(MLRS_KEY_NVM_PLAIN, &len) && len == MLRS_KEY_STORE_LEN) ||
      nvm3_readData(nvm3_defaultHandle, MLRS_KEY_NVM_PLAIN, out,
                    MLRS_KEY_STORE_LEN) != ECODE_NVM3_OK ||
      !nonzero(out, MLRS_KEY_STORE_LEN)) {
    memset(out, 0, MLRS_KEY_STORE_LEN);
    return -1;
  }
  (void)store_locked(out); /* migrate a plain key when the PUF works */
  return 0;
}

int mlrs_key_store_set(const uint8_t in[MLRS_KEY_STORE_LEN]) {
  if (in == NULL || !nonzero(in, MLRS_KEY_STORE_LEN)) {
    return -1;
  }
  g_last_unlock_failed = 0;
  if (store_locked(in)) {
    return 0;
  }
  /* PUF not available: plain, as before; drop any stale key code. */
  if (!write_plain(in)) {
    return -1;
  }
  (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_PUF);
  return 0;
}

int mlrs_key_store_clear(void) {
  (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_PLAIN);
  (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_PUF);
  g_last_unlock_failed = 0;
  return 0;
}

int mlrs_key_store_protection(void) {
  size_t len = 0;
  if (object_len(MLRS_KEY_NVM_PUF, &len) && len == sizeof(mlrs_puf_record_t)) {
    return g_last_unlock_failed ? MLRS_KEY_STORE_LOCKED_UNREADABLE
                                : MLRS_KEY_STORE_CHIP_LOCKED;
  }
  if (object_len(MLRS_KEY_NVM_PLAIN, &len) && len == MLRS_KEY_STORE_LEN) {
    return MLRS_KEY_STORE_PLAIN;
  }
  return MLRS_KEY_STORE_EMPTY;
}

int mlrs_key_store_puf_available(void) { return puf_ready(); }
