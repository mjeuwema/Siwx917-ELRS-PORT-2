#pragma once

/* WiFi provisioning page for the mLRS AES-GCM key (see mlrs_key_web.c). */

#include "sl_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

sl_status_t mlrs_key_web_handle(sl_http_server_t *handle,
                                sl_http_server_request_t *req);
sl_status_t mlrs_key_web_handle_json(sl_http_server_t *handle,
                                     sl_http_server_request_t *req);

#ifdef __cplusplus
}
#endif
