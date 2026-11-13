#pragma once

/* Wi-Fi/BLE device configuration bits the board needs, in
 * ext_custom_feature_bit_map (SiWx917 B0):
 *
 * Bits 30:29, 2.4 GHz front-end switch:
 *   01  external switch driven by ULP_GPIO 4/5/0
 *   10  the chip's integrated T/R switch
 * Bits 23:22, NWP sleep clock (32 kHz):
 *   00  internal RC
 *   01  32 kHz crystal on the chip's XTAL_32KHZ pins
 *   10  bypass clock on UULP_GPIO_3
 *
 * Gemini B0 (Ezurio Veda SL917): integrated T/R switch (Ezurio datasheet;
 * ULP_GPIO_0/4/5 are unconnected), and no 32 kHz source: the module has no
 * 32 kHz crystal and the optional oscillator Y101 on UULP_GPIO_3 is not
 * fitted. Ezurio allows the RC clock when Wi-Fi/BLE power save is not used,
 * which this firmware does not use. The SIWG917M111MGTBA target alone would
 * select the external switch (BIT 29) and the 32 kHz crystal (BIT 22).
 * The dev kit keeps the SDK defaults, unchanged.
 *
 * The integrated switch does not support BLE's 8 dBm LP mode; the BLE probe
 * uses power index 30 (0 dBm mode). */

#include "sl_wifi_device.h"

#ifdef __cplusplus
extern "C" {
#endif

#if defined(SIW917_BOARD_GEMINI_B0) && SIW917_BOARD_GEMINI_B0
#define SIW917_FRONT_END_SWITCH_BITS SL_SI91X_EXT_FEAT_FRONT_END_INTERNAL_SWITCH
#define SIW917_SLEEP_CLOCK_BITS 0U /* RC */
/* sl_wifi_default_ap_configuration with the bits above. */
const sl_wifi_device_configuration_t *siw917_wifi_ap_config(void);
#define SIW917_WIFI_AP_CONFIG ((const void *)siw917_wifi_ap_config())
#else
#define SIW917_FRONT_END_SWITCH_BITS                                           \
  SL_SI91X_EXT_FEAT_FRONT_END_SWITCH_PINS_ULP_GPIO_4_5_0
#define SIW917_SLEEP_CLOCK_BITS SL_SI91X_EXT_FEAT_XTAL_CLK
/* NULL: sl_net_init() uses sl_wifi_default_ap_configuration as before. */
#define SIW917_WIFI_AP_CONFIG NULL
#endif

#ifdef __cplusplus
}
#endif
