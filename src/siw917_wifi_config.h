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
 * ULP_GPIO_0/4/5 are unconnected). The module has only the 40 MHz clock
 * inside; the board's 32.768 kHz oscillator Y101 (SiT1533) drives
 * UULP_VBAT_GPIO_3, the pin Ezurio specifies, as on the dev kit. So the
 * sleep clock is the same bypass clock as the dev kit (BIT 23, with
 * SI91X_32kHz_EXTERNAL_OSCILLATOR from the gemini_b0 target). The
 * SIWG917M111MGTBA target alone would select the external switch (BIT 29).
 * The dev kit keeps the SDK defaults, unchanged.
 *
 * Gemini QFN (bare SiWG917M111MGTBA, hardware/gemini_rx_tx_qfn): same
 * integrated switch (AN1423 "direct tie"; ULP_GPIO_0/4/5 unconnected), but no
 * 32 kHz source at all: crystal Y101 is unfitted and UULP_VBAT_GPIO_3 is
 * unconnected. The sleep clock is the internal RC (both bits clear) and the
 * M4 LF-FSM runs from RC too (gemini_qfn target). Silicon Labs asks for a
 * 32 kHz crystal only for power save, which this firmware does not use.
 *
 * The integrated switch does not support BLE's 8 dBm LP mode; the BLE probe
 * uses power index 30 (0 dBm mode). */

#include "sl_wifi_device.h"

#ifdef __cplusplus
extern "C" {
#endif

#if defined(SIW917_BOARD_GEMINI_B0) && SIW917_BOARD_GEMINI_B0
#define SIW917_FRONT_END_SWITCH_BITS SL_SI91X_EXT_FEAT_FRONT_END_INTERNAL_SWITCH
#if defined(SIW917_BOARD_GEMINI_QFN) && SIW917_BOARD_GEMINI_QFN
#ifdef SI91X_32kHz_EXTERNAL_OSCILLATOR
#error "Gemini QFN has no 32 kHz oscillator: build with the gemini_qfn target"
#endif
#define SIW917_SLEEP_CLOCK_BITS 0U /* internal RC */
#else
#ifndef SI91X_32kHz_EXTERNAL_OSCILLATOR
#error "Gemini B0 needs the external 32 kHz oscillator target (gemini_b0/)"
#endif
#define SIW917_SLEEP_CLOCK_BITS SL_SI91X_EXT_FEAT_XTAL_CLK /* Y101, UULP_GPIO_3 */
#endif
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
