/* Host stub of the SiWx917 PUF API, modelling a per-chip fingerprint. */
#pragma once
#include <stdint.h>
typedef uint32_t sl_status_t;
#define SL_STATUS_OK 0U
#define SL_STATUS_FAIL 1U
typedef enum { SL_SI91X_PUF_KEY_SIZE_128 = 0, SL_SI91X_PUF_KEY_SIZE_256 = 1 } sl_si91x_puf_key_size_t;
sl_status_t sl_si91x_puf_start_req(void);
sl_status_t sl_si91x_puf_set_key_req(uint8_t key_index, uint8_t key_size, const uint8_t *key_ptr, uint8_t *key_code_ptr);
sl_status_t sl_si91x_puf_get_key_req(const uint8_t *key_code_ptr, uint8_t *key_ptr);
