// See siw917_fhss_wide.h.
#include "siw917_fhss_wide.h"

#include "FHSS.h"

#include <string.h>

// 903.0 .. 926.0 MHz in 1 MHz steps: 24 channels, sync channel 12 = 915.0
// MHz. A 740 kHz signal stays inside 902-928 MHz at both ends.
static const fhss_config_t kWide915 = {"FCC915W", FREQ_HZ_TO_REG_VAL(903000000),
                                       FREQ_HZ_TO_REG_VAL(926000000), 24,
                                       915000000};
static const fhss_config_t *g_narrow = nullptr; // domain config while wide
static bool g_want_wide = false;

static void rebuild(uint32_t seed) {
  sync_channel = FHSSconfig->freq_count / 2;
  freq_spread = (FHSSconfig->freq_stop - FHSSconfig->freq_start) *
                FREQ_SPREAD_SCALE / (FHSSconfig->freq_count - 1);
  primaryBandCount =
      (FHSS_SEQUENCE_LEN / FHSSconfig->freq_count) * FHSSconfig->freq_count;
  // As FHSSrandomiseFHSSsequence(): the primary sequence is built with the
  // primary band selected. The build resets FHSSptr; keep the position.
  const bool wasPrimary = FHSSusePrimaryFreqBand;
  const uint8_t ptr = FHSSptr;
  FHSSusePrimaryFreqBand = true;
  FHSSrandomiseFHSSsequenceBuild(seed, FHSSconfig->freq_count, sync_channel,
                                 FHSSsequence);
  FHSSusePrimaryFreqBand = wasPrimary;
  FHSSptr = (uint8_t)(ptr % FHSSgetSequenceCount());
}

static bool apply(uint32_t seed) {
  const bool isWide = FHSSconfig == &kWide915;
  if (g_want_wide && !isWide) {
    // Only the US 915 domain has a wide plan; elsewhere the rate keeps the
    // domain's own channels.
    if (FHSSconfig == nullptr || strcmp(FHSSconfig->domain, "FCC915") != 0) {
      return false;
    }
    g_narrow = FHSSconfig;
    FHSSconfig = &kWide915;
    rebuild(seed);
    return true;
  }
  if (!g_want_wide && isWide && g_narrow != nullptr) {
    FHSSconfig = g_narrow;
    rebuild(seed);
    return true;
  }
  return false;
}

bool siw917FhssSelectWide915(bool wide, uint32_t seed) {
  g_want_wide = wide;
  return apply(seed);
}

void siw917FhssReapply(uint32_t seed) { (void)apply(seed); }

bool siw917FhssWide915Active(void) { return FHSSconfig == &kWide915; }
