#pragma once
/* Host stub of the WiSeConnect key-wrap driver: only what mlrs_key_store.c
 * uses. The chip model is in key_store_wrap_test.c. */
#include <stdint.h>

#include "sl_si91x_gcm.h"
#include "sl_status.h"

#define SL_SI91X_WRAP_KEY_BUFFER_SIZE 1400

typedef struct {
  uint32_t key_type;
  uint16_t padding;
  uint16_t hmac_sha_mode;
  uint32_t key_size;
  sl_si91x_crypto_wrap_mode_t wrap_iv_mode;
  uint8_t wrap_iv[SL_SI91X_IV_SIZE];
  uint8_t key_buffer[SL_SI91X_WRAP_KEY_BUFFER_SIZE];
} sl_si91x_wrap_config_t;

sl_status_t sl_si91x_wrap(sl_si91x_wrap_config_t *config, uint8_t *output);
