/**
 * @file mlrs_key_web.c
 * @brief WiFi provisioning of the mLRS AES-GCM key (both TX and RX builds).
 *
 * The 32-byte mLRS key is never sent over RF. It is installed on each radio
 * from this page while the radio is in WiFi mode (or, on the TX, whenever
 * mLRS is not running). Over RF the TX only sends a 4-byte key ID, and the RX
 * stays on ELRS when the IDs differ.
 *
 *   GET  /mlrs-key       page: key ID, key source, controls
 *   GET  /mlrs-key.json  {"key_id","source","peer","active"}
 *   POST /mlrs-key       action=generate | action=set&key=<64 hex> |
 *                        action=remove
 *
 * "generate" shows the new key once so it can be entered on the other radio.
 * The page is served on the radio's own WiFi network; provision with nobody
 * else on that network.
 */

#include "mlrs_key_web.h"

#include "mlrs_ota.h"
#include "mlrs_key_store.h"
#include "sl_http_server.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

extern void wifi_http_request_config_save(void);

static char g_page[3072];
static char g_body[512];

static const char *source_name(uint8_t source) {
  switch (source) {
  case MLRS_KEY_SOURCE_PROVISIONED:
    return "provisioned over WiFi";
  case MLRS_KEY_SOURCE_PHRASE:
    return "derived from the bind phrase (only as strong as the phrase)";
  case MLRS_KEY_SOURCE_LEGACY:
    return "legacy (older firmware sent it over RF; replace it)";
  default:
    return "none: UID only (weak)";
  }
}

static const char *source_tag(uint8_t source) {
  switch (source) {
  case MLRS_KEY_SOURCE_PROVISIONED:
    return "provisioned";
  case MLRS_KEY_SOURCE_PHRASE:
    return "phrase";
  case MLRS_KEY_SOURCE_LEGACY:
    return "legacy";
  default:
    return "none";
  }
}

static const char *peer_tag(uint8_t peer) {
  return peer == MLRS_KEY_PEER_MATCH      ? "match"
         : peer == MLRS_KEY_PEER_MISMATCH ? "mismatch"
                                          : "unknown";
}

static const char *storage_name(void) {
  switch (mlrs_key_store_protection()) {
  case MLRS_KEY_STORE_CHIP_LOCKED:
    return mlrs_key_store_lock_kind() == MLRS_KEY_LOCK_KIND_WRAP
               ? "locked to this chip (encrypted under a chip-wrapped key; "
                 "no clear copy in flash)"
               : "locked to this chip (PUF key code; no copy in flash)";
#if defined(MLRS_HAVE_SI91X_PUF)
  case MLRS_KEY_STORE_LOCKED_UNREADABLE:
    return "<b>locked to a chip that is not this one, or the PUF did not "
           "start: install the key again</b>";
  case MLRS_KEY_STORE_PLAIN:
    return mlrs_key_store_puf_available()
               ? "in flash in clear (will move to the PUF on next use)"
               : "in flash in clear: this chip has no PUF activation code "
                 "(Simplicity Commander: manufacturing init)";
#else
  case MLRS_KEY_STORE_LOCKED_UNREADABLE:
    return "<b>locked to a chip that is not this one, or stored as a PUF key "
           "code by earlier firmware (this build has no PUF support): "
           "install the key again</b>";
  case MLRS_KEY_STORE_PLAIN:
    return "in flash in clear: this chip's key wrap is not usable (Silicon "
           "Labs: wrapped keys need security enabled on the module)";
#endif
  default:
    return "no key stored";
  }
}

static const char *storage_tag(void) {
  switch (mlrs_key_store_protection()) {
  case MLRS_KEY_STORE_CHIP_LOCKED:
    return "chip-locked";
  case MLRS_KEY_STORE_LOCKED_UNREADABLE:
    return "unreadable";
  case MLRS_KEY_STORE_PLAIN:
    return "plain";
  default:
    return "empty";
  }
}

static int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/* Copy form field `name` from an x-www-form-urlencoded body (decoded). */
static bool form_field(const char *body, const char *name, char *out,
                       size_t max) {
  const size_t nlen = strlen(name);
  const char *p = body;
  while (p != NULL && *p != 0) {
    if (strncmp(p, name, nlen) == 0 && p[nlen] == '=') {
      p += nlen + 1;
      size_t n = 0;
      while (*p != 0 && *p != '&' && n + 1 < max) {
        if (*p == '+') {
          out[n++] = ' ';
          p++;
        } else if (*p == '%' && hex_val(p[1]) >= 0 && hex_val(p[2]) >= 0) {
          out[n++] = (char)((hex_val(p[1]) << 4) | hex_val(p[2]));
          p += 3;
        } else {
          out[n++] = *p++;
        }
      }
      out[n] = 0;
      return true;
    }
    p = strchr(p, '&');
    if (p != NULL) {
      p++;
    }
  }
  return false;
}

/* 64 hex digits; spaces, colons and dashes are ignored. */
static bool parse_key_hex(const char *in, uint8_t key[MLRS_KEY_LEN]) {
  size_t n = 0;
  int hi = -1;
  for (; *in != 0; ++in) {
    if (*in == ' ' || *in == ':' || *in == '-' || *in == '\r' || *in == '\n') {
      continue;
    }
    const int v = hex_val(*in);
    if (v < 0 || n >= MLRS_KEY_LEN) {
      return false;
    }
    if (hi < 0) {
      hi = v;
    } else {
      key[n++] = (uint8_t)((hi << 4) | v);
      hi = -1;
    }
  }
  return n == MLRS_KEY_LEN && hi < 0;
}

static void key_hex(const uint8_t *key, size_t len, char *out) {
  static const char d[] = "0123456789ABCDEF";
  for (size_t i = 0; i < len; ++i) {
    out[i * 2] = d[key[i] >> 4];
    out[i * 2 + 1] = d[key[i] & 0x0F];
  }
  out[len * 2] = 0;
}

static sl_status_t key_page_send(sl_http_server_t *handle, const char *type,
                        const char *text) {
  sl_http_server_response_t response = {0};
  const size_t len = strlen(text);
  response.response_code = SL_HTTP_RESPONSE_OK;
  response.content_type = (char *)type; /* SDK field is not const */
  response.data = (uint8_t *)text;
  response.current_data_length = (uint32_t)len;
  response.expected_data_length = (uint32_t)len;
  return sl_http_server_send_response(handle, &response);
}

static int render_page(const char *notice) {
  uint8_t id[4] = {0};
  uint8_t source = 0;
  uint8_t peer = 0;
  char id_hex[9];
  mlrs_ota_get_key_info(id, &source, &peer);
  key_hex(id, sizeof(id), id_hex);
  return snprintf(
      g_page, sizeof(g_page),
      "<!doctype html><html><head><meta charset=utf-8>"
      "<meta name=viewport content='width=device-width,initial-scale=1'>"
      "<title>mLRS key</title><style>body{font-family:sans-serif;margin:16px;"
      "max-width:640px}code{font-size:1.1em;word-break:break-all}"
      "textarea{width:100%%}form{margin:12px 0}.n{padding:8px;"
      "background:#eef}</style></head><body><h2>mLRS encryption key</h2>%s"
      "<p>Key ID: <code>%s</code><br>Source: %s<br>Stored: %s<br>"
      "Last TX check: %s%s</p>"
      "<p>The key never goes over the radio link. Give both radios the same "
      "key here; the TX sends only this key ID, and the receiver stays on "
      "ELRS if the IDs differ.</p>"
      "<form method=post><input type=hidden name=action value=generate>"
      "<button>Generate a new random key</button></form>"
      "<form method=post><input type=hidden name=action value=set>"
      "<textarea name=key rows=3 placeholder='64 hex digits'></textarea><br>"
      "<button>Install this key</button></form>"
      "<form method=post><input type=hidden name=action value=remove>"
      "<button>Remove the installed key</button> (falls back to the bind "
      "phrase)</form></body></html>",
      notice != NULL ? notice : "", id_hex, source_name(source),
      storage_name(), peer_tag(peer),
      mlrs_ota_is_active() ? "<br><b>mLRS is running: switch to ELRS to "
                             "change the key.</b>"
                           : "");
}

sl_status_t mlrs_key_web_handle_json(sl_http_server_t *handle,
                                     sl_http_server_request_t *req) {
  (void)req;
  uint8_t id[4] = {0};
  uint8_t source = 0;
  uint8_t peer = 0;
  char id_hex[9];
  mlrs_ota_get_key_info(id, &source, &peer);
  key_hex(id, sizeof(id), id_hex);
  snprintf(g_page, sizeof(g_page),
           "{\"key_id\":\"%s\",\"source\":\"%s\",\"storage\":\"%s\","
           "\"peer\":\"%s\",\"active\":%s}",
           id_hex, source_tag(source), storage_tag(), peer_tag(peer),
           mlrs_ota_is_active() ? "true" : "false");
  return key_page_send(handle, SL_HTTP_CONTENT_TYPE_APPLICATION_JSON, g_page);
}

sl_status_t mlrs_key_web_handle(sl_http_server_t *handle,
                                sl_http_server_request_t *req) {
  if (req->type != SL_HTTP_REQUEST_POST) {
    render_page(NULL);
    return key_page_send(handle, SL_HTTP_CONTENT_TYPE_TEXT_HTML, g_page);
  }

  sl_http_recv_req_data_t recv = {
      .request = req,
      .buffer = (uint8_t *)g_body,
      .buffer_length = sizeof(g_body) - 1,
  };
  g_body[0] = 0;
  if (sl_http_server_read_request_data(handle, &recv) == SL_STATUS_OK) {
    g_body[recv.received_data_length] = 0;
  }

  char action[16] = {0};
  char hex[160] = {0};
  char notice[320] = "";
  (void)form_field(g_body, "action", action, sizeof(action));
  int rc = -3;
  uint8_t key[MLRS_KEY_LEN];

  if (strcmp(action, "generate") == 0) {
    rc = mlrs_ota_generate_key(key);
    if (rc == 0) {
      char khex[MLRS_KEY_LEN * 2 + 1];
      key_hex(key, sizeof(key), khex);
      snprintf(notice, sizeof(notice),
               "<p class=n>New key installed. Enter it on the other radio, "
               "then close this page (it is shown only now):<br>"
               "<code>%s</code></p>",
               khex);
      memset(khex, 0, sizeof(khex));
    }
  } else if (strcmp(action, "set") == 0) {
    (void)form_field(g_body, "key", hex, sizeof(hex));
    if (!parse_key_hex(hex, key)) {
      snprintf(notice, sizeof(notice),
               "<p class=n>Not a key: enter exactly 64 hex digits.</p>");
      rc = 1;
    } else {
      rc = mlrs_ota_install_key(key);
      if (rc == 0) {
        snprintf(notice, sizeof(notice), "<p class=n>Key installed.</p>");
      }
    }
  } else if (strcmp(action, "remove") == 0) {
    rc = mlrs_ota_remove_key();
    if (rc == 0) {
      snprintf(notice, sizeof(notice), "<p class=n>Installed key removed.</p>");
    }
  }
  memset(key, 0, sizeof(key));
  memset(hex, 0, sizeof(hex));
  memset(g_body, 0, sizeof(g_body));

  if (rc == 0) {
    wifi_http_request_config_save(); /* persists the cleared replay window */
  } else if (rc == -2) {
    snprintf(notice, sizeof(notice),
             "<p class=n>mLRS is running: switch to ELRS first.</p>");
  } else if (rc < 0) {
    snprintf(notice, sizeof(notice), "<p class=n>Failed (%d).</p>", rc);
  }
  render_page(notice);
  memset(notice, 0, sizeof(notice));
  const sl_status_t st = key_page_send(handle, SL_HTTP_CONTENT_TYPE_TEXT_HTML, g_page);
  memset(g_page, 0, sizeof(g_page)); /* the page may have held the key */
  return st;
}
