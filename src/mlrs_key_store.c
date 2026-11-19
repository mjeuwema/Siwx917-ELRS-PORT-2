/**
 * @file mlrs_key_store.c
 * @brief Chip-locked storage for the 32-byte mLRS key.
 *
 * The key is kept in flash only in a form this chip alone can open, so a
 * flash dump does not give the key away and a copied flash image does not
 * work on another chip. It is rebuilt in RAM when needed and never written
 * to flash in clear. Which lock is used depends on the SDK:
 *
 * PUF (WiSeConnect 3.x, MLRS_HAVE_SI91X_PUF): the key is stored as a PUF key
 * code (sl_si91x_puf_set_key_req / get_key_req). The PUF needs an activation
 * code in flash, written once per chip with
 *   commander manufacturing init --mbr ta_mbr_<OPN>.bin
 *
 * Key wrap (WiSeConnect 4.x, which ships no PUF driver): the chip's wrap
 * service is one-way (a wrapped key can be used by the crypto engine but not
 * read back), so the mLRS key itself cannot be stored wrapped: the firmware
 * needs its value for key derivation. Instead a random 256-bit key-encryption
 * key (KEK) is made with the TRNG and wrapped; the mLRS key is encrypted with
 * AES-256-GCM by the chip using the wrapped KEK. Flash holds the wrapped KEK
 * and the ciphertext; the KEK exists in clear only in RAM while sealing.
 * Silicon Labs: "To use the wrapped keys, security should be enabled in the
 * module". Sealing is refused unless the chip shows the wrap is real (see
 * lock_seal()).
 *
 * When the lock is not available the key is stored in clear as before (NVM3
 * object 5) and mlrs_key_store_protection() reports that. A plain key found
 * while the lock works is moved to it on first read and the plain object
 * deleted.
 *
 * NVM3 objects: 5 = plain key (32 bytes), 8 = PUF record (56 bytes: "PUF1" +
 * 52-byte key code), 9 = wrap record (112 bytes: "WRP1" + wrap IV + wrapped
 * KEK + GCM nonce + ciphertext + tag). A record of the other kind (written by
 * firmware built on the other SDK) cannot be opened and reads as unreadable.
 */

#include "mlrs_key_store.h"

#include "nvm3_default.h"

#include <string.h>

#if defined(MLRS_HAVE_SI91X_PUF)
#include "sl_si91x_puf.h"
#define MLRS_KEY_LOCK_PUF 1
#elif defined(MLRS_HAVE_SI91X_WRAP) && defined(MLRS_HAVE_SI91X_GCM) &&         \
    defined(MLRS_HAVE_SI91X_TRNG)
#include "sl_si91x_gcm.h"
#include "sl_si91x_trng.h"
#include "sl_si91x_wrap.h"
#define MLRS_KEY_LOCK_WRAP 1
#endif

#define MLRS_KEY_NVM_PLAIN 0x00005U
#define MLRS_KEY_NVM_PUF 0x00008U
#define MLRS_KEY_NVM_WRAP 0x00009U
#define MLRS_PUF_KEY_INDEX 1U /* 1..15: retrievable with get_key */
#define MLRS_PUF_CODE_LEN 52U

typedef struct {
  uint8_t magic[4];
  uint8_t key_code[MLRS_PUF_CODE_LEN];
} mlrs_puf_record_t;

typedef struct {
  uint8_t magic[4];
  uint8_t wrap_iv[16];
  uint8_t wrapped_kek[32];
  uint8_t nonce[12];
  uint8_t ct[MLRS_KEY_STORE_LEN];
  uint8_t tag[16];
} mlrs_wrap_record_t;

/* The record this build can open, and the one it cannot. */
#if defined(MLRS_KEY_LOCK_WRAP)
typedef mlrs_wrap_record_t mlrs_lock_record_t;
#define MLRS_KEY_NVM_LOCK MLRS_KEY_NVM_WRAP
#define MLRS_KEY_NVM_FOREIGN MLRS_KEY_NVM_PUF
#else
typedef mlrs_puf_record_t mlrs_lock_record_t;
#define MLRS_KEY_NVM_LOCK MLRS_KEY_NVM_PUF
#define MLRS_KEY_NVM_FOREIGN MLRS_KEY_NVM_WRAP
#endif

static int g_last_unlock_failed = 0;

static int nonzero(const uint8_t *p, size_t n) {
  uint8_t acc = 0;
  for (size_t i = 0; i < n; ++i) {
    acc |= p[i];
  }
  return acc != 0;
}

/* Constant-time: 1 when equal. */
static int equal_ct(const uint8_t *a, const uint8_t *b, size_t n) {
  uint8_t acc = 0;
  for (size_t i = 0; i < n; ++i) {
    acc |= (uint8_t)(a[i] ^ b[i]);
  }
  return acc == 0;
}

static int object_len(uint32_t key, size_t *len) {
  uint32_t type = 0;
  return nvm3_getObjectInfo(nvm3_defaultHandle, key, &type, len) == ECODE_NVM3_OK;
}

#if defined(MLRS_KEY_LOCK_PUF)

static const uint8_t k_magic[4] = {'P', 'U', 'F', '1'};
static int g_puf_state = 0; /* 1 started; 0 not yet (retried each call) */

/* PUF start must run after every reset and needs the NWP up, so only success
 * is cached; a failure is retried on the next call. */
static int lock_ready(void) {
  if (g_puf_state == 1) {
    return 1;
  }
  if (sl_si91x_puf_start_req() == SL_STATUS_OK) {
    g_puf_state = 1;
    return 1;
  }
  return 0;
}

static int lock_seal(const uint8_t key[MLRS_KEY_STORE_LEN], mlrs_lock_record_t *rec) {
  memcpy(rec->magic, k_magic, sizeof(k_magic));
  return sl_si91x_puf_set_key_req(MLRS_PUF_KEY_INDEX, SL_SI91X_PUF_KEY_SIZE_256,
                                  key, rec->key_code) == SL_STATUS_OK;
}

static int lock_open(const mlrs_lock_record_t *rec, uint8_t key[MLRS_KEY_STORE_LEN]) {
  return memcmp(rec->magic, k_magic, sizeof(k_magic)) == 0 &&
         sl_si91x_puf_get_key_req(rec->key_code, key) == SL_STATUS_OK &&
         nonzero(key, MLRS_KEY_STORE_LEN);
}

#elif defined(MLRS_KEY_LOCK_WRAP)

static const uint8_t k_magic[4] = {'W', 'R', 'P', '1'};
static const uint8_t k_aad[] = {'m', 'L', 'R', 'S', '-', 'k', 'e', 'y',
                                's', 't', 'o', 'r', 'e', '1'};
/* The SDK copies the whole NWP response into the output buffer; keep an
 * over-long response inside ours (as MLRS_HW_GCM_SLACK in mlrs_aes_gcm.cpp). */
#define MLRS_WRAP_OUT_SLACK 16U
#define MLRS_WRAP_GCM_OUT (MLRS_KEY_STORE_LEN + 16U + MLRS_WRAP_OUT_SLACK)

/* AES-256-GCM by the chip over one 32-byte block. Output is data then the
 * 16-byte tag, for both directions. `transparent_key` (probe only) passes
 * `key32` as a plain key instead of a wrapped one. */
static int wrap_gcm(int decrypt, int transparent_key, const uint8_t key32[32],
                    const uint8_t wrap_iv[16], const uint8_t nonce[12],
                    const uint8_t in[MLRS_KEY_STORE_LEN],
                    uint8_t out[MLRS_WRAP_GCM_OUT]) {
  sl_si91x_gcm_config_t cfg;
  int ok;
  memset(&cfg, 0, sizeof(cfg));
  cfg.encrypt_decrypt = decrypt ? SL_SI91X_GCM_DECRYPT : SL_SI91X_GCM_ENCRYPT;
  cfg.gcm_mode = SL_SI91X_GCM_MODE;
  cfg.dma_use = SL_SI91X_GCM_DMA_ENABLE;
  cfg.msg = in;
  cfg.msg_length = MLRS_KEY_STORE_LEN;
  cfg.nonce = nonce;
  cfg.nonce_length = 12;
  cfg.ad = k_aad;
  cfg.ad_length = (uint16_t)sizeof(k_aad);
  cfg.key_config.b0.key_size = SL_SI91X_GCM_KEY_SIZE_256;
  cfg.key_config.b0.key_slot = (sl_si91x_crypto_key_slot_t)0;
  if (transparent_key) {
    cfg.key_config.b0.key_type = SL_SI91X_TRANSPARENT_KEY;
  } else {
    cfg.key_config.b0.key_type = SL_SI91X_WRAPPED_KEY;
    cfg.key_config.b0.wrap_iv_mode = SL_SI91X_WRAP_IV_CBC_MODE;
    memcpy(cfg.key_config.b0.wrap_iv, wrap_iv, 16);
  }
  memcpy(cfg.key_config.b0.key_buffer, key32, 32);
  memset(out, 0, MLRS_WRAP_GCM_OUT);
  ok = sl_si91x_gcm(&cfg, out) == SL_STATUS_OK;
  memset(&cfg, 0, sizeof(cfg));
  return ok;
}

static int wrap_kek(const uint8_t kek[32], const uint8_t wrap_iv[16],
                    uint8_t wrapped[32]) {
  /* Static: the config carries a 1400-byte buffer. Callers are not
   * re-entrant (config task only). */
  static sl_si91x_wrap_config_t cfg;
  uint8_t out[32 + 32]; /* slack for a padded response */
  int ok;
  memset(&cfg, 0, sizeof(cfg));
  memset(out, 0, sizeof(out));
  cfg.key_type = SL_SI91X_TRANSPARENT_KEY;
  cfg.key_size = 32;
  cfg.wrap_iv_mode = SL_SI91X_WRAP_IV_CBC_MODE;
  memcpy(cfg.wrap_iv, wrap_iv, 16);
  memcpy(cfg.key_buffer, kek, 32);
  ok = sl_si91x_wrap(&cfg, out) == SL_STATUS_OK;
  memcpy(wrapped, out, 32);
  memset(&cfg, 0, sizeof(cfg));
  memset(out, 0, sizeof(out));
  return ok;
}

/* Nothing to start: whether the wrap works shows when sealing is tried.
 * Reported as available once a seal or open has worked since reset. */
static int g_wrap_seen_ok = 0;
static int lock_ready(void) { return 1; }

static int lock_open(const mlrs_lock_record_t *rec, uint8_t key[MLRS_KEY_STORE_LEN]) {
  uint8_t out[MLRS_WRAP_GCM_OUT];
  int ok = memcmp(rec->magic, k_magic, sizeof(k_magic)) == 0 &&
           wrap_gcm(1, 0, rec->wrapped_kek, rec->wrap_iv, rec->nonce, rec->ct,
                    out) &&
           equal_ct(out + MLRS_KEY_STORE_LEN, rec->tag, sizeof(rec->tag)) &&
           nonzero(out, MLRS_KEY_STORE_LEN);
  if (ok) {
    memcpy(key, out, MLRS_KEY_STORE_LEN);
    g_wrap_seen_ok = 1;
  }
  memset(out, 0, sizeof(out));
  return ok;
}

static int lock_seal(const uint8_t key[MLRS_KEY_STORE_LEN], mlrs_lock_record_t *rec) {
  uint32_t rnd_words[15]; /* KEK 32 + wrap IV 16 + nonce 12 */
  uint8_t *const rnd = (uint8_t *)rnd_words;
  uint8_t out[MLRS_WRAP_GCM_OUT];
  uint8_t probe[MLRS_WRAP_GCM_OUT];
  int ok = 0;
  memset(rnd_words, 0, sizeof(rnd_words));
  memset(out, 0, sizeof(out));
  memset(probe, 0, sizeof(probe));
  /* No TRNG, no seal: a guessable KEK would be worse than saying "plain". */
  if (sl_si91x_trng_get_random_num(rnd_words, (uint16_t)sizeof(rnd_words)) !=
          SL_STATUS_OK ||
      !nonzero(rnd, 32) || !nonzero(rnd + 32, 16) || !nonzero(rnd + 48, 12)) {
    memset(rnd_words, 0, sizeof(rnd_words));
    return 0;
  }
  memcpy(rec->magic, k_magic, sizeof(k_magic));
  memcpy(rec->wrap_iv, rnd + 32, 16);
  memcpy(rec->nonce, rnd + 48, 12);
  if (wrap_kek(rnd, rec->wrap_iv, rec->wrapped_kek) &&
      /* A wrap that hands the key back unchanged protects nothing. */
      !equal_ct(rec->wrapped_kek, rnd, 32) &&
      wrap_gcm(0, 0, rec->wrapped_kek, rec->wrap_iv, rec->nonce, key, out)) {
    memcpy(rec->ct, out, MLRS_KEY_STORE_LEN);
    memcpy(rec->tag, out + MLRS_KEY_STORE_LEN, sizeof(rec->tag));
    /* If the engine gives the same result with the stored bytes used as a
     * plain key, it is not unwrapping: the flash copy would be the real key.
     * A failed probe call is fine (nothing matched). */
    ok = !(wrap_gcm(0, 1, rec->wrapped_kek, rec->wrap_iv, rec->nonce, key,
                    probe) &&
           equal_ct(probe, out, MLRS_KEY_STORE_LEN + 16U)) &&
         !equal_ct(rec->ct, key, MLRS_KEY_STORE_LEN);
  }
  memset(rnd_words, 0, sizeof(rnd_words));
  memset(out, 0, sizeof(out));
  memset(probe, 0, sizeof(probe));
  return ok;
}

#else /* no lock in this build */

static int lock_ready(void) { return 0; }
static int lock_seal(const uint8_t key[MLRS_KEY_STORE_LEN], mlrs_lock_record_t *rec) {
  (void)key;
  (void)rec;
  return 0;
}
static int lock_open(const mlrs_lock_record_t *rec, uint8_t key[MLRS_KEY_STORE_LEN]) {
  (void)rec;
  (void)key;
  return 0;
}

#endif

static int write_plain(const uint8_t key[MLRS_KEY_STORE_LEN]) {
  return nvm3_writeData(nvm3_defaultHandle, MLRS_KEY_NVM_PLAIN, key,
                        MLRS_KEY_STORE_LEN) == ECODE_NVM3_OK;
}

/* Store chip-locked; on success the plain object (and a record of the other
 * kind) is deleted. */
static int store_locked(const uint8_t key[MLRS_KEY_STORE_LEN]) {
  mlrs_lock_record_t rec;
  int ok = 0;
  memset(&rec, 0, sizeof(rec));
  if (lock_ready() && lock_seal(key, &rec)) {
    /* Check the record reproduces the key before trusting it. */
    uint8_t check[MLRS_KEY_STORE_LEN];
    memset(check, 0, sizeof(check));
    ok = lock_open(&rec, check) && equal_ct(check, key, sizeof(check)) &&
         nvm3_writeData(nvm3_defaultHandle, MLRS_KEY_NVM_LOCK, &rec,
                        sizeof(rec)) == ECODE_NVM3_OK;
    memset(check, 0, sizeof(check));
  }
  memset(&rec, 0, sizeof(rec));
  if (ok) {
    (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_PLAIN);
    (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_FOREIGN);
  }
  return ok;
}

int mlrs_key_store_get(uint8_t out[MLRS_KEY_STORE_LEN]) {
  size_t len = 0;
  if (out == NULL) {
    return -1;
  }
  memset(out, 0, MLRS_KEY_STORE_LEN);
  if (object_len(MLRS_KEY_NVM_LOCK, &len) && len == sizeof(mlrs_lock_record_t)) {
    mlrs_lock_record_t rec;
    int ok = 0;
    if (nvm3_readData(nvm3_defaultHandle, MLRS_KEY_NVM_LOCK, &rec, sizeof(rec)) ==
            ECODE_NVM3_OK &&
        lock_ready()) {
      ok = lock_open(&rec, out);
    }
    memset(&rec, 0, sizeof(rec));
    g_last_unlock_failed = !ok;
    if (!ok) {
      /* A locked record exists but this chip cannot open it (another chip's
       * flash image, or the lock not usable yet): there is no plain copy. */
      memset(out, 0, MLRS_KEY_STORE_LEN);
      return -1;
    }
    return 0;
  }
  if (object_len(MLRS_KEY_NVM_FOREIGN, &len)) {
    /* Locked by firmware built on the other SDK: not openable here. */
    g_last_unlock_failed = 1;
    return -1;
  }
  g_last_unlock_failed = 0;
  if (!(object_len(MLRS_KEY_NVM_PLAIN, &len) && len == MLRS_KEY_STORE_LEN) ||
      nvm3_readData(nvm3_defaultHandle, MLRS_KEY_NVM_PLAIN, out,
                    MLRS_KEY_STORE_LEN) != ECODE_NVM3_OK ||
      !nonzero(out, MLRS_KEY_STORE_LEN)) {
    memset(out, 0, MLRS_KEY_STORE_LEN);
    return -1;
  }
  (void)store_locked(out); /* migrate a plain key when the lock works */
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
  /* Lock not available: plain, as before; drop any stale locked record. */
  if (!write_plain(in)) {
    return -1;
  }
  (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_PUF);
  (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_WRAP);
  return 0;
}

int mlrs_key_store_clear(void) {
  (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_PLAIN);
  (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_PUF);
  (void)nvm3_deleteObject(nvm3_defaultHandle, MLRS_KEY_NVM_WRAP);
  g_last_unlock_failed = 0;
  return 0;
}

int mlrs_key_store_protection(void) {
  size_t len = 0;
  if (object_len(MLRS_KEY_NVM_LOCK, &len) && len == sizeof(mlrs_lock_record_t)) {
    return g_last_unlock_failed ? MLRS_KEY_STORE_LOCKED_UNREADABLE
                                : MLRS_KEY_STORE_CHIP_LOCKED;
  }
  if (object_len(MLRS_KEY_NVM_FOREIGN, &len)) {
    return MLRS_KEY_STORE_LOCKED_UNREADABLE;
  }
  if (object_len(MLRS_KEY_NVM_PLAIN, &len) && len == MLRS_KEY_STORE_LEN) {
    return MLRS_KEY_STORE_PLAIN;
  }
  return MLRS_KEY_STORE_EMPTY;
}

int mlrs_key_store_lock_available(void) {
#if defined(MLRS_KEY_LOCK_WRAP)
  return g_wrap_seen_ok;
#else
  return lock_ready();
#endif
}

int mlrs_key_store_lock_kind(void) {
#if defined(MLRS_KEY_LOCK_PUF)
  return MLRS_KEY_LOCK_KIND_PUF;
#elif defined(MLRS_KEY_LOCK_WRAP)
  return MLRS_KEY_LOCK_KIND_WRAP;
#else
  return MLRS_KEY_LOCK_KIND_NONE;
#endif
}

int mlrs_key_store_puf_available(void) { return mlrs_key_store_lock_available(); }
