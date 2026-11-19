/* Host stub: in-memory NVM3 (a few objects). */
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef uint32_t Ecode_t;
#define ECODE_NVM3_OK 0U
#define ECODE_NVM3_ERR 1U
extern void *nvm3_defaultHandle;
Ecode_t nvm3_getObjectInfo(void *h, uint32_t key, uint32_t *type, size_t *len);
Ecode_t nvm3_readData(void *h, uint32_t key, void *buf, size_t len);
Ecode_t nvm3_writeData(void *h, uint32_t key, const void *buf, size_t len);
Ecode_t nvm3_deleteObject(void *h, uint32_t key);
