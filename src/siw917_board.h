#pragma once

/*
 * Board profiles for the SiW917 ELRS/mLRS firmware.
 *
 * Every profile macro is a default only (#ifndef), so a CMake preset or a
 * -D on the command line still wins. Profiles are selected from CMake with
 * SIW917_BOARD=<name>; with no profile the dev-kit defaults in
 * siw917_elrs_timing.h and hal/hardware.h apply unchanged.
 *
 * C and C++ both include this (through siw917_elrs_timing.h and
 * elrs_config.h), so keep it to plain preprocessor definitions.
 */

/*
 * Gemini QFN (hardware/gemini_rx_tx_qfn): the same board with a bare
 * SiWG917M111MGTBA instead of the Veda module. Every firmware signal is on
 * the same GPIO, so it uses the Gemini B0 profile below. What differs is
 * outside this file: no 32 kHz source (RC clocks; see siw917_wifi_config.h
 * and the gemini_qfn SDK target), and the chip's Wi-Fi/BLE crystal trim and
 * gain offsets are not factory-calibrated as the module's are.
 */
#ifndef SIW917_BOARD_GEMINI_QFN
#define SIW917_BOARD_GEMINI_QFN 0
#endif
#if SIW917_BOARD_GEMINI_QFN && !defined(SIW917_BOARD_GEMINI_B0)
#define SIW917_BOARD_GEMINI_B0 1
#endif

/*
 * Gemini Wio/Veda prototype (hardware/gemini_rx_tx_wio): the Veda module
 * board's MCU side unchanged (every Veda pin on the same net, 32.768 kHz
 * oscillator Y101 fitted), with two Seeed Wio-LR2021 modules in place of the
 * bare radios. It uses the Gemini B0 profile below, except:
 *  - no 2.4 GHz amplifier: the Wio's 2.4G_RF pin goes straight to the
 *    diplexer, DIO7/DIO8 are unconnected, so 2.4 GHz is the LR2021 HF PA's
 *    own +12 dBm;
 *  - each Wio has its own TCXO, powered from its LR2021's VTCXO pin at 3.0 V
 *    (Seeed datasheet). CMake enforces ELRS_LR2021_EXTERNAL_TCXO=ON with
 *    ELRS_LR2021_TCXO_VTUNE=6 for this board.
 * Seeed's modules are "Direct-Tie" (no RF switch to drive); IRQ on DIO11.
 */
#ifndef SIW917_BOARD_GEMINI_WIO
#define SIW917_BOARD_GEMINI_WIO 0
#endif
#if SIW917_BOARD_GEMINI_WIO
#if !defined(SIW917_BOARD_GEMINI_B0)
#define SIW917_BOARD_GEMINI_B0 1
#endif
#ifndef LR2021_HF_FEM_PRESENT
#define LR2021_HF_FEM_PRESENT 0
#endif
/* LR20xx HF PA maximum (datasheet Table 7-23); the driver caps at it too. */
#ifndef ELRS_TX_POWER_2G4_MAX_DBM
#define ELRS_TX_POWER_2G4_MAX_DBM ((int8_t)12)
#endif
#endif

#ifndef SIW917_BOARD_GEMINI_B0
#define SIW917_BOARD_GEMINI_B0 0
#endif

#if SIW917_BOARD_GEMINI_B0
/*
 * Gemini RX/TX B0: Ezurio Veda SL917 (453-00222) + two bare LR2021 on one
 * GSPI bus, one shared Epson TG2016SMN 32 MHz TCXO, a Skyworks RFX2401C FEM
 * on each radio's 2.4 GHz path, one common-anode RGB status LED.
 *
 * Source of truth: hardware/gemini_rx_tx/ (README.md) and
 * docs/gemini_rx_tx_board_change_spec.md, section 3.3 (pin map) and
 * section 5 (FEM). The radio pins are the dev-kit pins, unchanged:
 *   R1 NSS/BUSY/NRST/IRQ = GPIO_28/29/30/46 (LR2021 DIO11)
 *   R2 NSS/BUSY/NRST/IRQ = GPIO_50/51/49/47 (LR2021 DIO11)
 */
#if SIW917_BOARD_GEMINI_QFN
#define SIW917_BOARD_NAME "Gemini RX/TX QFN"
#elif SIW917_BOARD_GEMINI_WIO
#define SIW917_BOARD_NAME "Gemini RX/TX Wio/Veda"
#else
#define SIW917_BOARD_NAME "Gemini RX/TX B0"
#endif

/* Both radios fitted: true diversity, Gemini and crossband rates. */
#ifndef SIW917_ELRS_SINGLE_LR1121_RX
#define SIW917_ELRS_SINGLE_LR1121_RX 0
#endif

/* Both LR2021 interrupt lines are DIO11 (DIO7/DIO8 drive the FEM). */
#ifndef LR2021_IRQ_DIO_NUM
#define LR2021_IRQ_DIO_NUM 11
#endif

/*
 * 2.4 GHz FEM (RFX2401C) control from each LR2021 in RF-switch mode.
 * TXEN is high only in TX on the HF path, RXEN only in RX on the HF path;
 * both are low (FEM shut down) in standby, FS and on the sub-GHz path.
 * Board pull-downs hold both low through reset.
 */
#ifndef LR2021_HF_FEM_PRESENT
#define LR2021_HF_FEM_PRESENT 1
#endif
#ifndef LR2021_HF_FEM_TXEN_DIO
#define LR2021_HF_FEM_TXEN_DIO 7
#endif
#ifndef LR2021_HF_FEM_RXEN_DIO
#define LR2021_HF_FEM_RXEN_DIO 8
#endif

/*
 * 2.4 GHz transmit power through the board chain, NOT bench-calibrated:
 *   LR2021 HF PA -> 8 dB pi pad -> RFX2401C (+25 dB small-signal,
 *   +22 dBm saturated) -> filter + diplexer (about 1.8 dB) -> U.FL
 * so antenna dBm is about chip dBm + 15 until the FEM compresses. The
 * README expects about +20 dBm at the connector at saturation.
 * Requests are in antenna dBm; the driver subtracts the gain and caps both
 * the antenna figure and the chip setting. Measure and adjust these three
 * numbers on the first board.
 */
#ifndef LR2021_HF_FEM_TX_GAIN_DB
#define LR2021_HF_FEM_TX_GAIN_DB 15
#endif
#ifndef LR2021_HF_FEM_MAX_ANT_DBM
#define LR2021_HF_FEM_MAX_ANT_DBM 20
#endif
/* Keeps the FEM input (chip dBm - 8 dB pad) well under its +5 dBm limit. */
#ifndef LR2021_HF_FEM_MAX_CHIP_DBM
#define LR2021_HF_FEM_MAX_CHIP_DBM 6
#endif

/* RX telemetry and TX power menus may offer 100 mW on 2.4 GHz. */
#ifndef ELRS_TX_POWER_2G4_MAX_DBM
#define ELRS_TX_POWER_2G4_MAX_DBM ((int8_t)LR2021_HF_FEM_MAX_ANT_DBM)
#endif

/*
 * Status LED: Lite-On LTST-C19HE1WT, common anode, so each colour is
 * ACTIVE LOW. Red GPIO_12 (module pad 56), green GPIO_10 (55),
 * blue GPIO_15 (59).
 */
#ifndef SIW917_BOARD_RGB_LED
#define SIW917_BOARD_RGB_LED 1
#endif
#define SIW917_BOARD_LED_RED_GPIO 12
#define SIW917_BOARD_LED_GREEN_GPIO 10
#define SIW917_BOARD_LED_BLUE_GPIO 15
#define SIW917_BOARD_LED_ACTIVE_LOW 1

/* Bind button GPIO_11 to ground (47k pull-up on the board): dev-kit pin. */

/*
 * J3 carries both UART pairs through 100R each (spec section 3.4):
 *   RX build: USART0 on ULP_GPIO_6/7 (FC link), GPIO_6/7 must stay inputs.
 *   TX build: UART1 on GPIO_6/7 (handset), ULP_GPIO_6/7 must stay inputs.
 * Neither build may drive the other pair; nothing in this tree touches
 * GPIO_6/7 in the RX build. TX_OE_N must stay disabled (it defaults to
 * GPIO_9, which is the ISP UART here).
 */
#endif /* SIW917_BOARD_GEMINI_B0 */

#ifndef SIW917_BOARD_RGB_LED
#define SIW917_BOARD_RGB_LED 0
#endif
#ifndef LR2021_HF_FEM_PRESENT
#define LR2021_HF_FEM_PRESENT 0
#endif
#ifndef SIW917_BOARD_NAME
#define SIW917_BOARD_NAME "SiW917 dev kit"
#endif
