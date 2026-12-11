// Host test for the mLRS downlink frame layout (large FLRC downlink). The
// code under test is extracted verbatim from src/mlrs_ota/mlrs_ota.cpp.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#define PACKED(decl) __pragma(pack(push, 1)) decl __pragma(pack(pop))
#include "frame_extract.h"

static uint8_t g_plen = FRAME_RX_PAYLOAD_LEN;
static uint8_t dl_plen() { return g_plen; }

static int g_fail = 0;
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      std::printf("FAIL line %d: %s\n", __LINE__, #c);                         \
      ++g_fail;                                                                \
    }                                                                          \
  } while (0)

// The downlink frame as it was before the large frame existed.
PACKED(typedef struct {
  uint16_t sync_word;
  tRxFrameStatus status;
  uint32_t pkt_counter;
  uint8_t payload[70];
  uint8_t tag[16];
  uint16_t crc;
})
tOldRxFrame;

int main() {
  CHECK(sizeof(tOldRxFrame) == 99);
  CHECK(sizeof(tRxFrameStatus) == 5); // stand-in; real one asserted in source

  // Standard rates: same bytes on air as the old struct.
  g_plen = FRAME_RX_PAYLOAD_LEN;
  tRxFrame f;
  std::memset(&f, 0, sizeof(f));
  CHECK(rx_frame_len() == 99);
  CHECK((size_t)(rx_tag(&f) - (uint8_t *)&f) == offsetof(tOldRxFrame, tag));
  rx_set_crc(&f, 0xBEEF);
  tOldRxFrame o;
  std::memcpy(&o, &f, sizeof(o));
  CHECK(o.crc == 0xBEEF && rx_get_crc(&f) == 0xBEEF);

  // Large frames.
  g_plen = FRAME_RX_PAYLOAD_MAX;
  CHECK(rx_frame_len() == 240 && FRAME_RX_LEN_MAX == 240);
  CHECK(rx_tag(&f) == f.tag_at_max);
  rx_set_crc(&f, 0x1234);
  CHECK(f.crc_at_max == 0x1234 && rx_get_crc(&f) == 0x1234);
  g_plen = FRAME_RX_PAYLOAD_FLRC_24;
  CHECK(rx_frame_len() == 160);
  CHECK((size_t)(rx_tag(&f) - (uint8_t *)&f) == 11 + 131);
  rx_set_crc(&f, 0xA55A);
  CHECK(rx_get_crc(&f) == 0xA55A);
  CHECK(((uint8_t *)&f)[158] == 0x5A && ((uint8_t *)&f)[159] == 0xA5);

  if (g_fail == 0) {
    std::printf("mlrs_frame: all tests passed\n");
    return 0;
  }
  std::printf("mlrs_frame: %d failure(s)\n", g_fail);
  return 1;
}
