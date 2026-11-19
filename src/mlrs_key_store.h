#pragma once

/* Chip-locked storage for the mLRS key (SiWx917 PUF or key wrap); see
 * mlrs_key_store.c. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MLRS_KEY_STORE_LEN 32

#define MLRS_KEY_STORE_EMPTY 0
#define MLRS_KEY_STORE_PLAIN 1            /* in flash in clear (no lock) */
#define MLRS_KEY_STORE_CHIP_LOCKED 2      /* locked record only */
#define MLRS_KEY_STORE_LOCKED_UNREADABLE 3 /* record this chip/build cannot open */

#define MLRS_KEY_LOCK_KIND_NONE 0
#define MLRS_KEY_LOCK_KIND_PUF 1  /* PUF key code (WiSeConnect 3.x) */
#define MLRS_KEY_LOCK_KIND_WRAP 2 /* GCM under a chip-wrapped key (4.x) */

/* 0 ok, -1 no key / cannot be opened on this chip. */
int mlrs_key_store_get(uint8_t out[MLRS_KEY_STORE_LEN]);
/* Chip-locked when the lock works, else plain. 0 ok, -1 failure/zero key. */
int mlrs_key_store_set(const uint8_t in[MLRS_KEY_STORE_LEN]);
int mlrs_key_store_clear(void);
int mlrs_key_store_protection(void);
/* Which lock this build uses (MLRS_KEY_LOCK_KIND_*). */
int mlrs_key_store_lock_kind(void);
/* PUF: started. Wrap: a seal or open has worked since reset. */
int mlrs_key_store_lock_available(void);
int mlrs_key_store_puf_available(void); /* old name of lock_available */

#ifdef __cplusplus
}
#endif
