/* Host test for the mLRS key page's input parsing. form_field(),
 * parse_key_hex() and hex_val() are extracted verbatim from
 * src/mlrs_key_web.c by extract.py. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MLRS_KEY_LEN 32
#include "key_web_extract.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main(void) {
  char out[160];
  uint8_t key[MLRS_KEY_LEN];

  CHECK(form_field("action=set&key=AB%20cd", "action", out, sizeof(out)) && strcmp(out, "set") == 0);
  CHECK(form_field("action=set&key=AB%20cd", "key", out, sizeof(out)) && strcmp(out, "AB cd") == 0);
  CHECK(form_field("xaction=1&action=generate", "action", out, sizeof(out)) && strcmp(out, "generate") == 0);
  CHECK(!form_field("action=set", "key", out, sizeof(out)));
  CHECK(form_field("key=a+b", "key", out, sizeof(out)) && strcmp(out, "a b") == 0);
  /* bounded copy */
  char tiny[4];
  CHECK(form_field("key=123456789", "key", tiny, sizeof(tiny)) && strcmp(tiny, "123") == 0);

  const char *hex = "000102030405060708090a0b0c0d0e0f101112131415161718191A1B1C1D1E1F";
  CHECK(parse_key_hex(hex, key));
  for (int i = 0; i < MLRS_KEY_LEN; ++i) CHECK(key[i] == i);
  CHECK(parse_key_hex("00 01:02-03 04050607 08090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\r\n", key));
  CHECK(!parse_key_hex("0001", key));                         /* too short */
  CHECK(!parse_key_hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f00", key)); /* too long */
  CHECK(!parse_key_hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1", key));   /* odd */
  CHECK(!parse_key_hex("zz0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", key)); /* not hex */

  printf("%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
  return failures ? 1 : 0;
}
