// Host test for the hardware GCM path in src/mlrs_ota/mlrs_aes_gcm.cpp.
//
// The real file is compiled with MLRS_HAVE_SI91X_GCM against a fake
// sl_si91x_gcm() that behaves like different SDK / NWP versions:
//   LEGACY    encrypt and decrypt return message + tag (WiSeConnect 3.5.2)
//   NO_TAG    decrypt returns the message only
//   OVERRUN   decrypt returns message + tag + 16 extra bytes
//   DEC_ERR   decrypt reports an error
//   ALL_ERR   every call reports an error
//   BAD_ENC   encrypt returns a wrong ciphertext
// Every mode must give a working, tamper-proof seal/open, and must never
// write past the caller's buffer (/RTCs reports that, see run.cmd).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _MSC_VER
#include <rtcapi.h>
#endif

enum StubMode { LEGACY, NO_TAG, OVERRUN, DEC_ERR, ALL_ERR, BAD_ENC };
static StubMode g_stub_mode = LEGACY;
static int g_hw_enc_calls = 0;
static int g_hw_dec_calls = 0;

#ifndef GCM_SRC
#define GCM_SRC "../../src/mlrs_ota/mlrs_aes_gcm.cpp"
#endif
#include GCM_SRC

extern "C" sl_status_t sl_si91x_gcm(const sl_si91x_gcm_config_t *config,
                                    uint8_t *output) {
  const bool enc = config->encrypt_decrypt == SL_SI91X_GCM_ENCRYPT;
  if (enc) {
    ++g_hw_enc_calls;
  } else {
    ++g_hw_dec_calls;
  }
  if (g_stub_mode == ALL_ERR || (!enc && g_stub_mode == DEC_ERR)) {
    return SL_STATUS_FAIL;
  }
  if (config->key_config.b0.key_type != SL_SI91X_TRANSPARENT_KEY ||
      config->nonce_length != 12) {
    return SL_STATUS_FAIL;
  }
  mlrs_gcm_ctx_t c;
  const uint8_t salt[4] = {};
  ctx_init_with_key(&c, config->key_config.b0.key_buffer, salt);
  uint8_t buf[256];
  uint8_t tag[16];
  const size_t n = config->msg_length;
  memcpy(buf, config->msg, n);
  gcm_crypt(&c, config->nonce, config->ad, config->ad_length, buf, n, tag, enc);
  if (enc && g_stub_mode == BAD_ENC && n > 0) {
    buf[0] ^= 0x01;
  }
  memcpy(output, buf, n);
  if (enc || g_stub_mode != NO_TAG) {
    memcpy(output + n, tag, 16);
  }
  if (!enc && g_stub_mode == OVERRUN) {
    /* Not 0xCC: that is the /RTCs guard pattern and would go unnoticed. */
    memset(output + n + 16, 0xA5, 16);
  }
  return SL_STATUS_OK;
}

static int g_fail = 0;
#define CHECK(c)                                                              \
  do {                                                                        \
    if (!(c)) {                                                               \
      printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                   \
      ++g_fail;                                                               \
    }                                                                         \
  } while (0)

#ifdef _MSC_VER
static int __cdecl rtc_error(int, const wchar_t *, int, const wchar_t *,
                             const wchar_t *format, ...) {
  printf("  FAIL run-time check: stack buffer overrun (%ls)\n", format);
  exit(3);
}
#endif

static bool all_zero(const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; ++i) {
    if (p[i] != 0) {
      return false;
    }
  }
  return true;
}

static void run_mode(StubMode mode, const char *name, bool want_hw_seal,
                     bool want_hw_open) {
  printf("mode %s\n", name);
  g_stub_mode = mode;
  CHECK(mlrs_gcm_selftest());
  CHECK(g_hw_ready == want_hw_seal);
  CHECK(g_hw_open_ready == want_hw_open);
  printf("  backend: %s\n", mlrs_gcm_backend_name());

  const uint8_t uid[6] = {1, 2, 3, 4, 5, 6};
  uint8_t secret[MLRS_GCM_SECRET_LEN];
  for (size_t i = 0; i < sizeof(secret); ++i) {
    secret[i] = (uint8_t)(0x55 ^ i);
  }
  mlrs_gcm_ctx_t up;
  mlrs_gcm_ctx_t dn;
  mlrs_gcm_derive(uid, secret, &up, &dn);

  const size_t lens[] = {1, 16, 52, 70, 80, 81};
  const uint8_t aad[3] = {0x42, 0x07, 0x99};
  for (size_t li = 0; li < sizeof(lens) / sizeof(lens[0]); ++li) {
    const size_t n = lens[li];
    uint8_t iv[MLRS_GCM_IV_LEN];
    mlrs_gcm_make_iv48(&up, MLRS_GCM_DIR_UPLINK, 1000 + li, iv);
    uint8_t pt[96];
    for (size_t i = 0; i < n; ++i) {
      pt[i] = (uint8_t)(i * 13 + li);
    }

    // Reference: software GCM on the same key.
    uint8_t ref[96];
    uint8_t ref_tag[16];
    memcpy(ref, pt, n);
    gcm_crypt(&up, iv, aad, sizeof(aad), ref, n, ref_tag, true);

    uint8_t ct[96];
    uint8_t tag[16];
    memcpy(ct, pt, n);
    const int enc_before = g_hw_enc_calls;
    mlrs_gcm_seal(&up, iv, aad, sizeof(aad), ct, n, tag, 16);
    CHECK(memcmp(ct, ref, n) == 0);
    CHECK(memcmp(tag, ref_tag, 16) == 0);
    const bool hw_size_ok = n + 16 <= MLRS_HW_GCM_MAX;
    CHECK((g_hw_enc_calls > enc_before) == (want_hw_seal && hw_size_ok));

    uint8_t buf[96];
    memcpy(buf, ct, n);
    const int dec_before = g_hw_dec_calls;
    CHECK(mlrs_gcm_open(&up, iv, aad, sizeof(aad), buf, n, tag, 16));
    CHECK(memcmp(buf, pt, n) == 0);
    CHECK((g_hw_dec_calls > dec_before) == (want_hw_open && hw_size_ok));

    // Tampered ciphertext, tag, AAD and IV are all rejected and wiped.
    memcpy(buf, ct, n);
    buf[n - 1] ^= 0x80;
    CHECK(!mlrs_gcm_open(&up, iv, aad, sizeof(aad), buf, n, tag, 16));
    CHECK(all_zero(buf, n));

    uint8_t bad_tag[16];
    memcpy(bad_tag, tag, 16);
    bad_tag[15] ^= 0x01;
    memcpy(buf, ct, n);
    CHECK(!mlrs_gcm_open(&up, iv, aad, sizeof(aad), buf, n, bad_tag, 16));
    CHECK(all_zero(buf, n));

    uint8_t bad_aad[3];
    memcpy(bad_aad, aad, 3);
    bad_aad[1] ^= 0x10;
    memcpy(buf, ct, n);
    CHECK(!mlrs_gcm_open(&up, iv, bad_aad, sizeof(bad_aad), buf, n, tag, 16));

    uint8_t bad_iv[MLRS_GCM_IV_LEN];
    mlrs_gcm_make_iv48(&up, MLRS_GCM_DIR_UPLINK, 2000 + li, bad_iv);
    memcpy(buf, ct, n);
    CHECK(!mlrs_gcm_open(&up, bad_iv, aad, sizeof(aad), buf, n, tag, 16));

    // Truncated tags (the OTA frames carry fewer than 16 bytes) still work.
    memcpy(buf, ct, n);
    CHECK(mlrs_gcm_open(&up, iv, aad, sizeof(aad), buf, n, tag, 8));
    CHECK(memcmp(buf, pt, n) == 0);
  }
}

int main() {
#ifdef _MSC_VER
  _RTC_SetErrorFuncW(rtc_error);
#endif
  run_mode(LEGACY, "LEGACY (3.5.2: message + tag)", true, true);
  run_mode(NO_TAG, "NO_TAG (decrypt without tag)", true, false);
  run_mode(OVERRUN, "OVERRUN (decrypt 16 bytes long)", true, true);
  run_mode(DEC_ERR, "DEC_ERR (decrypt error)", true, false);
  run_mode(ALL_ERR, "ALL_ERR (no hardware)", false, false);
  run_mode(BAD_ENC, "BAD_ENC (wrong ciphertext)", false, false);
  if (g_fail != 0) {
    printf("%d check(s) failed\n", g_fail);
    return 1;
  }
  printf("all GCM hardware-path checks passed\n");
  return 0;
}
