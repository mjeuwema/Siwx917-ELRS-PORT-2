#pragma once
/* Host stub of the WiSeConnect GCM driver: only what mlrs_aes_gcm.cpp uses.
 * The behaviour is set by gcm_hw_test.cpp (g_stub_mode). */
#include <stdint.h>

#include "sl_status.h"

#define SL_SI91X_MAX_DATA_SIZE_IN_BYTES 1400
#define SL_SI91X_IV_SIZE 16
#define SL_SI91X_KEY_BUFFER_SIZE 32

typedef enum { SL_SI91X_GCM_ENCRYPT = 0, SL_SI91X_GCM_DECRYPT } sl_si91x_gcm_type_t;
typedef enum { SL_SI91X_GCM_MODE = 0, SL_SI91X_CMAC_MODE } sl_si91x_gcm_mode_t;
typedef enum { SL_SI91X_GCM_DMA_DISABLE = 0, SL_SI91X_GCM_DMA_ENABLE } sl_si91x_gcm_dma_use_t;
typedef enum {
  SL_SI91X_GCM_KEY_SIZE_128 = 16,
  SL_SI91X_GCM_KEY_SIZE_192 = 24,
  SL_SI91X_GCM_KEY_SIZE_256 = 32
} sl_si91x_gcm_key_size_t;
typedef enum { SL_SI91X_TRANSPARENT_KEY = 0, SL_SI91X_WRAPPED_KEY } sl_si91x_crypto_key_type_t;
typedef enum { SL_SI91X_KEY_SLOT_1 = 0 } sl_si91x_crypto_key_slot_t;
typedef enum { SL_SI91X_WRAP_IV_ECB_MODE = 0, SL_SI91X_WRAP_IV_CBC_MODE } sl_si91x_crypto_wrap_mode_t;

typedef struct {
  sl_si91x_crypto_key_type_t key_type;
  sl_si91x_gcm_key_size_t key_size;
  sl_si91x_crypto_key_slot_t key_slot;
  sl_si91x_crypto_wrap_mode_t wrap_iv_mode;
  uint8_t wrap_iv[SL_SI91X_IV_SIZE];
  uint8_t key_buffer[SL_SI91X_KEY_BUFFER_SIZE];
  uint32_t reserved;
} sl_si91x_gcm_key_config_b0_t;

typedef union {
  sl_si91x_gcm_key_config_b0_t b0;
} sl_si91x_gcm_key_config_t;

typedef struct {
  sl_si91x_gcm_type_t encrypt_decrypt;
  sl_si91x_gcm_mode_t gcm_mode;
  sl_si91x_gcm_dma_use_t dma_use;
  const uint8_t *msg;
  uint16_t msg_length;
  const uint8_t *nonce;
  const uint8_t *ad;
  uint16_t nonce_length;
  uint16_t ad_length;
  sl_si91x_gcm_key_config_t key_config;
} sl_si91x_gcm_config_t;

sl_status_t sl_si91x_gcm(const sl_si91x_gcm_config_t *config, uint8_t *output);
