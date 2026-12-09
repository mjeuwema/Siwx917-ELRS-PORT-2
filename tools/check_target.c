#include "siw917_wifi_config.h"
#include "siw917_board.h"

_Static_assert((SIW917_FRONT_END_SWITCH_BITS) == (EXPECT_FE), "front-end switch bits");
_Static_assert((SIW917_SLEEP_CLOCK_BITS) == (EXPECT_SC), "NWP sleep clock bits");

#ifdef EXPECT_QFN
/* Bare-chip board: no 32 kHz source, both clocks on RC, Gemini pin profile. */
#ifdef SI91X_32kHz_EXTERNAL_OSCILLATOR
#error "external 32 kHz oscillator selected on the QFN board"
#endif
#include "sl_si91x_lf_fsm_clock_sel.h"
#if !defined(LF_FSM_CLOCK_UC) || !defined(_32KHZ_RC_CLOCK) || (_32KHZ_RC_CLOCK != 1) || defined(_32KHZ_XTAL_CLOCK)
#error "M4 LF-FSM clock is not the RC oscillator"
#endif
#if !SIW917_BOARD_GEMINI_QFN || !SIW917_BOARD_GEMINI_B0 || !LR2021_HF_FEM_PRESENT || !SIW917_BOARD_RGB_LED
#error "QFN build does not have the Gemini board profile"
#endif
#else
/* Module board and dev kit: 32 kHz oscillator on UULP_GPIO_3. */
#ifndef SI91X_32kHz_EXTERNAL_OSCILLATOR
#error "external 32 kHz oscillator not selected"
#endif
#include "sl_si91x_external_oscillator.h"
#if OSC_UULP_GPIO != 3
#error "external oscillator not on UULP_GPIO_3"
#endif
#ifdef LF_FSM_CLOCK_UC
#error "LF-FSM clock-selection component still present"
#endif
#if defined(SIW917_BOARD_GEMINI_QFN) && SIW917_BOARD_GEMINI_QFN
#error "QFN define leaked into another build"
#endif
#endif

/* Wio/Veda prototype: Gemini B0 SDK target, no 2.4 GHz amplifier. */
#ifdef EXPECT_WIO
#if !SIW917_BOARD_GEMINI_WIO || !SIW917_BOARD_GEMINI_B0 || LR2021_HF_FEM_PRESENT ||     !SIW917_BOARD_RGB_LED
#error "Wio build does not have the Wio profile (Gemini pins, no FEM)"
#endif
_Static_assert(ELRS_TX_POWER_2G4_MAX_DBM == 12, "Wio 2.4 GHz cap is not 12 dBm");
#else
#if defined(SIW917_BOARD_GEMINI_WIO) && SIW917_BOARD_GEMINI_WIO
#error "Wio define leaked into another build"
#endif
#endif

#if defined(EXPECT_GEMINI) || defined(EXPECT_QFN)
#if !defined(SIWG917M111MGTBA) || !defined(SLI_SI91X_MCU_COMMON_FLASH_MODE)
#error "not the SiWG917M common-flash target"
#endif
#if defined(SLI_SI91X_DEVICE_WITH_INT_RF_SWITCH) || defined(SIWG917Y111MGABA)
#error "dev-kit module defines leaked into the Gemini build"
#endif
#else
#if !defined(SIWG917Y111MGABA)
#error "dev-kit target changed"
#endif
#endif
