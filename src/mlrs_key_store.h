#pragma once

/* Chip-locked (SiWx917 PUF) storage for the mLRS key; see mlrs_key_store.c. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MLRS_KEY_STORE_LEN 32

#define MLRS_KEY_STORE_EMPTY 0
#define MLRS_KEY_STORE_PLAIN 1            /* in flash in clear (no PUF) */
#define MLRS_KEY_STORE_CHIP_LOCKED 2      /* PUF key code only */
#define MLRS_KEY_STORE_LOCKED_UNREADABLE 3 /* key code this chip cannot open */

/* 0 ok, -1 no key / cannot be opened on this chip. */
int mlrs_key_store_get(uint8_t out[MLRS_KEY_STORE_LEN]);
/* Chip-locked when the PUF works, else plain. 0 ok, -1 failure/zero key. */
int mlrs_key_store_set(const uint8_t in[MLRS_KEY_STORE_LEN]);
int mlrs_key_store_clear(void);
int mlrs_key_store_protection(void);
int mlrs_key_store_puf_available(void);

#ifdef __cplusplus
}
#endif
