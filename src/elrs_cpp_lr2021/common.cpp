/**
 * @file common.cpp
 * @brief ELRS common functionality - rate tables and global state
 *
 * This file contains the LR1121 rate tables and global accessor functions.
 * Adapted from upstream ExpressLRS/src/src/common.cpp
 */

#include "common.h"
#include "OTA.h"
#include "LR1121Driver.h"
#include "LR1121_Regs.h"
#include "LR20xx_Regs.h"
#include "crsf_protocol.h"
#include "options.h"
#include "siw917_elrs_timing.h"

// Global Radio instance
LR1121Driver Radio;

// Global link statistics
elrsLinkStatistics_t linkStats = {};

// LR1121 Air Rate Configuration Table
// Format: {index, radio_type, enum_rate, BW, SF, CR, PreambleLen, BW_2, SF_2, CR_2, PreambleLen_2, TLMinterval, FHSShopInterval, interval, PayloadLength, numOfSends}
expresslrs_mod_settings_s ExpressLRS_AirRateConfig[RATE_MAX] = {
    // 900MHz modes (primary for FCC915 domain)
    {0,  RADIO_TYPE_LR1121_GFSK_900,  RATE_FSK_900_1000HZ_8CH,  LR11XX_RADIO_GFSK_BITRATE_300k, LR11XX_RADIO_GFSK_BW_467000, LR11XX_RADIO_GFSK_FDEV_100k, 16, LR11XX_RADIO_GFSK_BITRATE_300k, LR11XX_RADIO_GFSK_BW_467000, LR11XX_RADIO_GFSK_FDEV_100k, 16, TLM_RATIO_1_128, 2,  1000, OTA8_PACKET_SIZE, 1},
    {1,  RADIO_TYPE_LR1121_LORA_900,  RATE_LORA_900_250HZ,      LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF5,       LR11XX_RADIO_LORA_CR_4_8,     8, LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF5,       LR11XX_RADIO_LORA_CR_4_8,     8, TLM_RATIO_1_64,  4,  4000, OTA4_PACKET_SIZE, 1},
    {2,  RADIO_TYPE_LR1121_LORA_900,  RATE_LORA_900_200HZ_8CH,  LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF5,       LR11XX_RADIO_LORA_CR_4_7,     8, LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF5,       LR11XX_RADIO_LORA_CR_4_7,     8, TLM_RATIO_1_64,  4,  5000, OTA8_PACKET_SIZE, 1},
    {3,  RADIO_TYPE_LR1121_LORA_900,  RATE_LORA_900_200HZ,      LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF6,       LR11XX_RADIO_LORA_CR_4_7,     8, LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF6,       LR11XX_RADIO_LORA_CR_4_7,     8, TLM_RATIO_1_64,  4,  5000, OTA4_PACKET_SIZE, 1},
    {4,  RADIO_TYPE_LR1121_LORA_900,  RATE_LORA_900_100HZ_8CH,  LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF6,       LR11XX_RADIO_LORA_CR_4_8,     8, LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF6,       LR11XX_RADIO_LORA_CR_4_8,     8, TLM_RATIO_1_32,  4, 10000, OTA8_PACKET_SIZE, 1},
    {5,  RADIO_TYPE_LR1121_LORA_900,  RATE_LORA_900_100HZ,      LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF7,       LR11XX_RADIO_LORA_CR_4_7,     8, LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF7,       LR11XX_RADIO_LORA_CR_4_7,     8, TLM_RATIO_1_32,  4, 10000, OTA4_PACKET_SIZE, 1},
    {6,  RADIO_TYPE_LR1121_LORA_900,  RATE_LORA_900_50HZ,       LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF8,       LR11XX_RADIO_LORA_CR_4_7,    10, LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF8,       LR11XX_RADIO_LORA_CR_4_7,    10, TLM_RATIO_1_16,  4, 20000, OTA4_PACKET_SIZE, 1},
    {7,  RADIO_TYPE_LR1121_LORA_900,  RATE_LORA_900_25HZ,       LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF9,       LR11XX_RADIO_LORA_CR_4_7,    10, LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF9,       LR11XX_RADIO_LORA_CR_4_7,    10, TLM_RATIO_1_8,   2, 40000, OTA4_PACKET_SIZE, 1},
    {8,  RADIO_TYPE_LR1121_LORA_900,  RATE_LORA_900_50HZ_DVDA,  LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF6,       LR11XX_RADIO_LORA_CR_4_7,     8, LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF6,       LR11XX_RADIO_LORA_CR_4_7,     8, TLM_RATIO_1_64,  2,  5000, OTA4_PACKET_SIZE, 4},
    // 2.4GHz modes
    {9,  RADIO_TYPE_LR1121_GFSK_2G4,  RATE_FSK_2G4_1000HZ,      LR11XX_RADIO_GFSK_BITRATE_300k, LR11XX_RADIO_GFSK_BW_467000, LR11XX_RADIO_GFSK_FDEV_100k, 16, LR11XX_RADIO_GFSK_BITRATE_300k, LR11XX_RADIO_GFSK_BW_467000, LR11XX_RADIO_GFSK_FDEV_100k, 16, TLM_RATIO_1_128, 2,  1000, OTA4_PACKET_SIZE, 1},
    {10, RADIO_TYPE_LR1121_GFSK_2G4,  RATE_FSK_2G4_500HZ_DVDA,  LR11XX_RADIO_GFSK_BITRATE_300k, LR11XX_RADIO_GFSK_BW_467000, LR11XX_RADIO_GFSK_FDEV_100k, 16, LR11XX_RADIO_GFSK_BITRATE_300k, LR11XX_RADIO_GFSK_BW_467000, LR11XX_RADIO_GFSK_FDEV_100k, 16, TLM_RATIO_1_128, 2,  1000, OTA4_PACKET_SIZE, 2},
    {11, RADIO_TYPE_LR1121_GFSK_2G4,  RATE_FSK_2G4_250HZ_DVDA,  LR11XX_RADIO_GFSK_BITRATE_300k, LR11XX_RADIO_GFSK_BW_467000, LR11XX_RADIO_GFSK_FDEV_100k, 16, LR11XX_RADIO_GFSK_BITRATE_300k, LR11XX_RADIO_GFSK_BW_467000, LR11XX_RADIO_GFSK_FDEV_100k, 16, TLM_RATIO_1_128, 2,  1000, OTA4_PACKET_SIZE, 4},
    {12, RADIO_TYPE_LR1121_LORA_2G4,  RATE_LORA_2G4_500HZ,      LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF5,       LR11XX_RADIO_LORA_CR_LI_4_6, 12, LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF5,       LR11XX_RADIO_LORA_CR_LI_4_6, 12, TLM_RATIO_1_128, 4,  2000, OTA4_PACKET_SIZE, 1},
    {13, RADIO_TYPE_LR1121_LORA_2G4,  RATE_LORA_2G4_333HZ_8CH,  LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF5,       LR11XX_RADIO_LORA_CR_LI_4_8, 12, LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF5,       LR11XX_RADIO_LORA_CR_LI_4_8, 12, TLM_RATIO_1_128, 4,  3003, OTA8_PACKET_SIZE, 1},
    {14, RADIO_TYPE_LR1121_LORA_2G4,  RATE_LORA_2G4_250HZ,      LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF6,       LR11XX_RADIO_LORA_CR_LI_4_8, 14, LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF6,       LR11XX_RADIO_LORA_CR_LI_4_8, 14, TLM_RATIO_1_64,  4,  4000, OTA4_PACKET_SIZE, 1},
    {15, RADIO_TYPE_LR1121_LORA_2G4,  RATE_LORA_2G4_150HZ,      LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF7,       LR11XX_RADIO_LORA_CR_LI_4_8, 12, LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF7,       LR11XX_RADIO_LORA_CR_LI_4_8, 12, TLM_RATIO_1_32,  4,  6666, OTA4_PACKET_SIZE, 1},
    {16, RADIO_TYPE_LR1121_LORA_2G4,  RATE_LORA_2G4_100HZ_8CH,  LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF7,       LR11XX_RADIO_LORA_CR_LI_4_8, 12, LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF7,       LR11XX_RADIO_LORA_CR_LI_4_8, 12, TLM_RATIO_1_32,  4, 10000, OTA8_PACKET_SIZE, 1},
    {17, RADIO_TYPE_LR1121_LORA_2G4,  RATE_LORA_2G4_50HZ,       LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF8,       LR11XX_RADIO_LORA_CR_LI_4_8, 12, LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF8,       LR11XX_RADIO_LORA_CR_LI_4_8, 12, TLM_RATIO_1_16,  2, 20000, OTA4_PACKET_SIZE, 1},
    // Dual band modes (requires dual LR1121 hardware)
    {18, RADIO_TYPE_LR1121_LORA_DUAL, RATE_LORA_DUAL_150HZ,     LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF6,       LR11XX_RADIO_LORA_CR_4_8,    12, LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF7,       LR11XX_RADIO_LORA_CR_LI_4_6, 12, TLM_RATIO_1_32,  4,  6666, OTA4_PACKET_SIZE, 1},
    {19, RADIO_TYPE_LR1121_LORA_DUAL, RATE_LORA_DUAL_100HZ_8CH, LR11XX_RADIO_LORA_BW_500,       LR11XX_RADIO_LORA_SF6,       LR11XX_RADIO_LORA_CR_4_8,    18, LR11XX_RADIO_LORA_BW_800,       LR11XX_RADIO_LORA_SF7,       LR11XX_RADIO_LORA_CR_LI_4_8, 14, TLM_RATIO_1_32,  4, 10000, OTA8_PACKET_SIZE, 1},
    // LR2021 FLRC, 2.4 GHz: upstream ExpressLRS 4.2's LR2021 rows (PR #3697),
    // field for field: 650 kbps, BT 1.0, CR 1/2, 32-bit preamble, OTA4.
    {20, RADIO_TYPE_LR2021_FLRC_2G4,  RATE_FLRC_2G4_1000HZ,     LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_1_0, LR20XX_FLRC_CR_1_2, 32, LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_1_0, LR20XX_FLRC_CR_1_2, 32, TLM_RATIO_1_128, 2, 1000, OTA4_PACKET_SIZE, 1},
    {21, RADIO_TYPE_LR2021_FLRC_2G4,  RATE_FLRC_2G4_500HZ,      LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_1_0, LR20XX_FLRC_CR_1_2, 32, LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_1_0, LR20XX_FLRC_CR_1_2, 32, TLM_RATIO_1_128, 2, 2000, OTA4_PACKET_SIZE, 1},
    {22, RADIO_TYPE_LR2021_FLRC_2G4,  RATE_FLRC_2G4_500HZ_DVDA, LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_1_0, LR20XX_FLRC_CR_1_2, 32, LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_1_0, LR20XX_FLRC_CR_1_2, 32, TLM_RATIO_1_128, 2, 1000, OTA4_PACKET_SIZE, 2},
    {23, RADIO_TYPE_LR2021_FLRC_2G4,  RATE_FLRC_2G4_250HZ_DVDA, LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_1_0, LR20XX_FLRC_CR_1_2, 32, LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_1_0, LR20XX_FLRC_CR_1_2, 32, TLM_RATIO_1_128, 2, 1000, OTA4_PACKET_SIZE, 4},
    // LR2021 FLRC, sub-GHz, this firmware only: 260 kbps (307 kHz, inside the
    // 500 kHz FCC hopping limit), BT 0.5, CR 3/4: -111 dBm (LR20xx DS
    // Table 3-12), about 0.8 ms (OTA4) / 1.0 ms (OTA8) on air.
    {24, RADIO_TYPE_LR2021_FLRC_900,  RATE_FLRC_900_500HZ,      LR20XX_FLRC_BR_260_BW_307, LR20XX_FLRC_PULSE_BT_0_5, LR20XX_FLRC_CR_3_4, 32, LR20XX_FLRC_BR_260_BW_307, LR20XX_FLRC_PULSE_BT_0_5, LR20XX_FLRC_CR_3_4, 32, TLM_RATIO_1_128, 2, 2000, OTA4_PACKET_SIZE, 1},
    {25, RADIO_TYPE_LR2021_FLRC_900,  RATE_FLRC_900_333HZ_8CH,  LR20XX_FLRC_BR_260_BW_307, LR20XX_FLRC_PULSE_BT_0_5, LR20XX_FLRC_CR_3_4, 32, LR20XX_FLRC_BR_260_BW_307, LR20XX_FLRC_PULSE_BT_0_5, LR20XX_FLRC_CR_3_4, 32, TLM_RATIO_1_128, 2, 3003, OTA8_PACKET_SIZE, 1},
    // 650 kbps (740 kHz), CR 3/4: -107 dBm (DS Table 3-12), about 0.33 ms on
    // air. Wider than the 500 kHz hopping-rule limit: see docs, "wide sub-GHz FLRC".
    {26, RADIO_TYPE_LR2021_FLRC_900,  RATE_FLRC_900_1000HZ,     LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_0_5, LR20XX_FLRC_CR_3_4, 32, LR20XX_FLRC_BR_650_BW_740, LR20XX_FLRC_PULSE_BT_0_5, LR20XX_FLRC_CR_3_4, 32, TLM_RATIO_1_128, 2, 1000, OTA4_PACKET_SIZE, 1},
    {27, RADIO_TYPE_LR1121_LORA_900, RATE_LORA_900_250HZ_1MHZ, LR20XX_LORA_BW_1000, 5, 4, 8, LR20XX_LORA_BW_1000, 5, 4, 8, TLM_RATIO_1_64, 4, 4000, OTA4_PACKET_SIZE, 1},
    {28, RADIO_TYPE_LR1121_LORA_2G4, RATE_LORA_2G4_500HZ_1MHZ, LR20XX_LORA_BW_1000, 5, 6, 12, LR20XX_LORA_BW_1000, 5, 6, 12, TLM_RATIO_1_128, 4, 2000, OTA4_PACKET_SIZE, 1},
};

// LR1121 RF Performance Parameters Table
expresslrs_rf_pref_params_s ExpressLRS_AirRateRFperf[RATE_MAX] = {
    {0,  -101,   658, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {1,  -111,  3216, 3500, 2500, 600,  5000, SNR_SCALE( 1), SNR_SCALE(3.0)},
    {2,  -111,  4240, 3500, 2500, 600,  5000, SNR_SCALE( 1), SNR_SCALE(3.0)},
    {3,  -112,  4380, 3000, 2500, 600,  5000, SNR_SCALE( 1), SNR_SCALE(3.0)},
    {4,  -112,  6690, 3500, 2500, 600,  5000, SNR_SCALE( 1), SNR_SCALE(3.0)},
    {5,  -117,  8770, 3500, 2500, 600,  5000, SNR_SCALE( 1), SNR_SCALE(2.5)},
    {6,  -120, 18560, 4000, 2500, 600,  5000, SNR_SCALE(-1), SNR_SCALE(1.5)},
    {7,  -123, 29950, 6000, 4000, 600,  5000, SNR_SCALE(-3), SNR_SCALE(0.5)},
    {8,  -112,  4380, 3000, 2500, 600,  5000, SNR_SCALE( 1), SNR_SCALE(3.0)},
    {9,  -103,   690, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {10, -103,   690, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {11, -103,   690, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {12, -105,  1507, 2500, 2500,   3,  5000, SNR_SCALE( 5), SNR_SCALE(9.5)},
    {13, -105,  2374, 2500, 2500,   4,  5000, SNR_SCALE( 5), SNR_SCALE(9.5)},
    {14, -108,  3300, 3000, 2500,   6,  5000, SNR_SCALE( 3), SNR_SCALE(9.5)},
    {15, -112,  5871, 3500, 2500,  10,  5000, SNR_SCALE( 0), SNR_SCALE(8.5)},
    {16, -112,  7605, 3500, 2500,  11,  5000, SNR_SCALE( 0), SNR_SCALE(8.5)},
    {17, -115, 10798, 4000, 2500,   0,  5000, SNR_SCALE(-1), SNR_SCALE(6.5)},
    {18, -112,  5871, 3500, 2500,  10,  5000, SNR_SCALE( 0), SNR_SCALE(8.5)},
    {19, -112,  7456, 3500, 2500,  11,  5000, SNR_SCALE( 0), SNR_SCALE(8.5)},
    // FLRC 2.4 GHz, upstream ExpressLRS 4.2 LR2021 values.
    {20, -104,   389, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {21, -104,   389, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {22, -104,   389, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {23, -104,   389, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    // FLRC sub-GHz (this firmware): sensitivity from DS Table 3-12, TOA from DS 18.3.
    {24, -111,   812, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {25, -111,  1015, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {26, -107,   325, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {27, -107, 1608, 3500, 2500, 600, 5000, SNR_SCALE(1), SNR_SCALE(3.0)},
    {28, -104, 1225, 2500, 2500, 3, 5000, SNR_SCALE(5), SNR_SCALE(9.5)}
};

expresslrs_mod_settings_s *get_elrs_airRateConfig(uint8_t index)
{
    if (RATE_MAX <= index)
    {
        index = RATE_MAX - 1;
    }
    return &ExpressLRS_AirRateConfig[index];
}

expresslrs_rf_pref_params_s *get_elrs_RFperfParams(uint8_t index)
{
    if (RATE_MAX <= index)
    {
        index = RATE_MAX - 1;
    }
    return &ExpressLRS_AirRateRFperf[index];
}

uint8_t get_elrs_HandsetRate_max(uint8_t rateIndex, uint32_t minInterval)
{
    if (rateIndex >= RATE_MAX) rateIndex = 0;
    const auto radioType = ExpressLRS_AirRateConfig[rateIndex].radio_type;
    const auto band = [](uint8_t type) {
        if (type == RADIO_TYPE_LR1121_LORA_DUAL) return 2;
        return (type == RADIO_TYPE_LR1121_LORA_900 || type == RADIO_TYPE_LR1121_GFSK_900 ||
                type == RADIO_TYPE_LR2021_FLRC_900) ? 0 : 1;
    };
    uint8_t fallback = rateIndex;
    uint32_t slowest = 0;
    for (uint8_t n = 0; n < RATE_MAX; ++n) {
        const uint8_t i = (rateIndex + n) % RATE_MAX;
        const auto &mode = ExpressLRS_AirRateConfig[i];
        if (band(mode.radio_type) != band(radioType) || !isSupportedRFRate(i)) continue;
        const uint32_t interval = mode.interval * mode.numOfSends;
        if (interval >= minInterval) return i;
        if (interval > slowest) { slowest = interval; fallback = i; }
    }
    return fallback;
}

bool ICACHE_RAM_ATTR enumRatetoIndex(expresslrs_RFrates_e const eRate, uint8_t &idx)
{
    for (uint8_t i = 0; i < RATE_MAX; i++)
    {
        expresslrs_mod_settings_s const *const ModParams = get_elrs_airRateConfig(i);
        if (ModParams->enum_rate == eRate)
        {
            idx = i;
            return true;
        }
    }

    return false;
}

uint8_t ICACHE_RAM_ATTR enumRatetoIndexSafe(expresslrs_RFrates_e const eRate)
{
    uint8_t idx;
    if (enumRatetoIndex(eRate, idx))
    {
        return idx;
    }

    // Match upstream fallback behavior: if a slow 25 Hz enum is unavailable,
    // prefer the slowest supported table entry; otherwise fall back to fastest.
    return (eRate == RATE_LORA_900_25HZ) ? 7 : 0;
}

uint8_t ICACHE_RAM_ATTR enumRatetoIndex(expresslrs_RFrates_e const eRate)
{
    return enumRatetoIndexSafe(eRate);
}

uint8_t ICACHE_RAM_ATTR TLMratioEnumToValue(expresslrs_tlm_ratio_e const enumval)
{
    // TLM_RATIO_STD/TLM_RATIO_DISARMED should be converted by the caller
    if (enumval == TLM_RATIO_NO_TLM)
        return 1;

    // 1 << (8 - (enumval - TLM_RATIO_NO_TLM))
    // 1_128 = 128, 1_64 = 64, 1_32 = 32, etc
    return 1 << (8 + TLM_RATIO_NO_TLM - enumval);
}

uint8_t TLMBurstMaxForRateRatio(uint16_t const rateHz, uint8_t const ratioDiv)
{
    constexpr uint32_t TELEM_MIN_LINK_INTERVAL_MS = 512U;
    unsigned retVal = TELEM_MIN_LINK_INTERVAL_MS * rateHz / ratioDiv / 1000U;
    if (retVal > 1)
        --retVal;
    else
        retVal = 1;
    return retVal;
}

bool isSupportedRFRate(uint8_t index)
{
    expresslrs_mod_settings_s *const ModParams = get_elrs_airRateConfig(index);
    if (ModParams->enum_rate == RATE_LORA_900_250HZ_1MHZ && firmwareOptions.domain != 1)
        return false;

    // Crossband LR1121 rates need explicit FHSS/band routing. Same-band
    // Gemini still presents as dual radio, but should not scan rate 18/19 yet.
    if (ModParams->radio_type == RADIO_TYPE_LR1121_LORA_DUAL)
    {
#if SIW917_ELRS_ENABLE_CROSSBAND_RATES
        if (isDualRadio())
        {
            return true;
        }
#endif
        return false;
    }

    // For 900MHz domain (FCC915, AU915, EU868, etc.), skip 2.4GHz-only rates
    // For 2.4GHz domain, skip 900MHz-only rates
    // This ensures RX scans the correct band for the configured domain
    if (firmwareOptions.domain <= 7) // 900MHz domains (AU915, FCC915, EU868, IN866, AU433, EU433, US433, US433W)
    {
#if SIW917_ELRS_SKIP_FAST_SF5_900_SCAN
        if (ModParams->enum_rate == RATE_LORA_900_250HZ)
        {
            return false;
        }
#endif

#if SIW917_ELRS_SKIP_900_200HZ_FULL_SCAN
        if (ModParams->enum_rate == RATE_LORA_900_200HZ_8CH)
        {
            return false;
        }
#endif

        // Skip 2.4GHz-only rates (9-17, FLRC 20-23)
        if (ModParams->radio_type == RADIO_TYPE_LR1121_GFSK_2G4 ||
            ModParams->radio_type == RADIO_TYPE_LR1121_LORA_2G4 ||
            ModParams->radio_type == RADIO_TYPE_LR2021_FLRC_2G4)
        {
            return false;
        }
    }
    else
    {
        // In 2.4GHz mode, skip the 900MHz-only rates so scanning stays on-band.
        if (ModParams->radio_type == RADIO_TYPE_LR1121_GFSK_900 ||
            ModParams->radio_type == RADIO_TYPE_LR1121_LORA_900 ||
            ModParams->radio_type == RADIO_TYPE_LR2021_FLRC_900)
        {
            return false;
        }
    }

    return true;
}
