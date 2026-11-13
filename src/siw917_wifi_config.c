/* See siw917_wifi_config.h. */

#include "siw917_wifi_config.h"

#if defined(SIW917_BOARD_GEMINI_B0) && SIW917_BOARD_GEMINI_B0

#define SIW917_FRONT_END_SELECT_MASK (BIT(29) | BIT(30))
#define SIW917_SLEEP_CLOCK_MASK (BIT(22) | BIT(23))

const sl_wifi_device_configuration_t *siw917_wifi_ap_config(void) {
  /* Static: the network manager may keep the pointer after sl_net_init(). */
  static sl_wifi_device_configuration_t cfg;
  cfg = sl_wifi_default_ap_configuration;
  cfg.boot_config.ext_custom_feature_bit_map =
      (cfg.boot_config.ext_custom_feature_bit_map &
       ~(uint32_t)(SIW917_FRONT_END_SELECT_MASK | SIW917_SLEEP_CLOCK_MASK)) |
      SIW917_FRONT_END_SWITCH_BITS | SIW917_SLEEP_CLOCK_BITS;
  return &cfg;
}

#endif
