#pragma once

#include <stdint.h>

/*
 * 1 MHz channel plan for the wide sub-GHz FLRC rate (650 kbps, 740 kHz).
 *
 * The FCC915 domain's channels are 600 kHz apart, narrower than that signal.
 * For RATE_FLRC_900_1000HZ on FCC915 both ends switch the primary band to
 * 24 channels, 903.0 .. 926.0 MHz in 1 MHz steps (sync channel 915.0 MHz),
 * with a hop sequence built from the same UID seed by upstream's own
 * sequence builder. Every other rate, and every other domain, keeps the
 * domain's channels. Gemini's second radio stays half the list away (12 MHz).
 *
 * This swaps the FHSS globals (FHSSconfig, freq_spread, sync_channel,
 * primaryBandCount, FHSSsequence) rather than changing FHSS.h, so the RX's
 * FHSS copy and the TX's upstream FHSS are both left as they are. The RX and
 * the TX must make the same choice: both call siw917FhssSelectWide915() from
 * SetRFLinkRate before the first frequency is read, and siw917FhssReapply()
 * after FHSSrandomiseFHSSsequence() (which goes back to the domain plan).
 */

/* Select the plan for the rate being configured. Returns true if the plan
 * changed (the hop sequence was rebuilt). */
bool siw917FhssSelectWide915(bool wide, uint32_t seed);
/* Re-apply the selected plan after FHSSrandomiseFHSSsequence(). */
void siw917FhssReapply(uint32_t seed);
bool siw917FhssWide915Active(void);
