#pragma once
/* Host stub of the WiSeConnect TRNG driver. */
#include <stdint.h>

#include "sl_status.h"

sl_status_t sl_si91x_trng_get_random_num(uint32_t *random_number, uint16_t length);
