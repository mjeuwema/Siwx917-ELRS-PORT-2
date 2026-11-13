# Gemini RX/TX board: change spec from A3d

Date: 2026-11-11 (revision 2: controller changed to the Ezurio Veda SL917 module)
Baseline: `SIW_ELRS_Gemini_RX_A3d_cleanup.zip` (KiCad 10, 4-layer, 32 x 30 mm, bare SiWG917M111MGTBA + 2x LR2021).

This lists every change needed to take the A3d design to a board that can be
fabricated and that serves as both receiver and transmitter for the ELRS/mLRS
hybrid firmware. Each item is marked:

- **[V]** verified against a datasheet, vendor reference design, or the firmware source.
- **[P]** a proposal of this spec; confirm before committing it to the schematic.

Nothing in A3d has been modified. Section 10 lists what is still unverified.

## 1. Decisions this spec assumes

| Decision | Choice |
|---|---|
| Controller | Ezurio Veda SL917 module, integrated-antenna variant 453-00222, in place of the bare SiWG917 QFN |
| Radios | Two bare LR2021, as in A3d |
| Role | One board, built as RX or TX by firmware |
| 2.4 GHz power | Skyworks RFX2401C FEM on each radio's 2.4 GHz path, target +22 dBm to match sub-GHz |
| Sub-GHz power | LR2021 native, +22 dBm, no FEM |
| Handset link | Two-wire UART, same style as the FC link (EdgeTX is modified to accept it). No inverter, no direction pin |
| Layer count | 4 layers expected to be enough once the 84-pin QFN is gone; confirm during placement |
| Outline | Widened from 32 x 30 mm so the module sits on an edge of at least 35 mm. Starting point 36 x 30 mm, grown further if placement needs it |
| Sourcing | No parts manufactured in covered countries; board fabricated and assembled outside them |

Why the module: a bare SiWG917 on a new board needs its 40 MHz crystal tune and WiFi gain offset calibrated with RF test equipment, needs the 84-pin dual-row QFN fanned out (the reason A3d does not route), and needs the firmware retargeted. **[V]** The Veda datasheet describes the module as containing the crystal oscillator, calibration eFuse, PA, matching network, band-pass filter and flash, and it carries a modular radio approval (FCC ID SQG-SL917). See O2 for what was not confirmed.

## 2. What is removed from A3d

Delete, with all their support parts:

- U1 SiWG917M111MGTBA and its decoupling, internal buck inductor L100, flying cap C120, 0R links R100 to R103, POC and reset parts R16, R17 (C101 to C138 group).
- Y100 40 MHz crystal; Y101 32.768 kHz crystal and C121, C122 (see O3).
- The whole WiFi RF chain: L101 to L103, C140 to C147, U100 switch, FL100 filter, RANT1, CANT1, CANT2, AE100 chip antenna and its keepout.

Earlier review items that no longer apply: the U100 part conflict, the RESET_N/POC_IN mismatch against the dev-kit, the SiWG917 fan-out, the 21 mm WiFi feed, the bottom layer referencing the 3V3 plane for WiFi RF, crystal tune and gain-offset calibration, and the calibration RF test point.

## 3. Controller: Veda SL917 module

### 3.1 Part and placement

- **[V]** 453-00222 is the integrated-antenna variant; 453-00220 is the trace-pad variant with an RF pad (pad 10) for an external antenna. Size 21.1 x 16 x 2.32 mm.
- **[P]** Use 453-00222 so there is no WiFi antenna design on this board.
- **[V]** Placement rules from the datasheet for 453-00222: module aligned to the board edge; the antenna clearance area free of traces, components and copper on every layer; all ground pads straight to a solid ground plane with vias close to the pads; ground vias used extensively under the module for heat; signal routing elsewhere under the module is allowed.
- **[V]** Board-size guidance from the datasheet: best antenna performance is with a 50 mm wide board and the antenna centred on the edge; wider or narrower costs up to 25% of range; below 35 mm or above 100 mm "external fine tuning" may be needed to keep EVM in spec. It also asks for 10 mm clear of metallic objects around the antenna. A3d's outline is 32 x 30 mm, so either the module edge grows to 35 mm or more, or tuning parts are expected (O6).
- **[V]** The modular approval holds only if the datasheet layout recommendations are followed. ANT_TUNE_1 (pad 1) and ANT_TUNE_2 (pad 61) take optional tuning parts for very small boards; adding tuning can require a permissive change.
- **[V]** A KiCad footprint and symbol now exist in `hardware/gemini_rx_tx/` (`Gemini.pretty/Ezurio_Veda_SL917_453-00222.kicad_mod`, `GeminiModule.kicad_sym`), generated from Ezurio's DXF with the pad numbering checked against the DXF labels and the datasheet landing table.
- **[V]** Do not reuse `453-00222R.kicad_mod` from the earlier N04 projects: it is mirrored. The datasheet coordinates are top view with Y up; that footprint used them unchanged in KiCad's Y-down frame.

### 3.2 Power and support pads

**[V]** pad numbers from the Ezurio datasheet pin table; connections follow `docs/siwx917_lr1121_custom_rx_schematic_veda.md` and must be checked against the datasheet reference schematic (O4).

| Net | Pad | Connection |
|---|---|---|
| VBATT | 34 | 3V3, bulk + high-frequency decoupling at the pad |
| IO_VDD | 50 | 3V3 |
| SDIO_IO_VDD | 52 | 3V3 (supplies the GPIO_25 to 30 radio SPI bank) |
| ULP_IO_VDD | 26 | 3V3 |
| FLASH_IO_VDD | 54 | Per datasheet |
| 1V8_LDO | 36 | Per datasheet; do not load unless allowed |
| GND | 2, 3, 9, 11, 57, 60, 62 to 71 | Ground plane |
| POC_IN / POC_OUT / RESET_N | 31 / 32 / 33 | Reset circuit per datasheet; reset button and debugger reset |
| ANT_TUNE_1 / ANT_TUNE_2 | 1 / 61 | Unfitted tuning footprints to ground |
| RF | 10 | Not used on 453-00222 |
| 32.768 kHz | see O3 | **[V]** Ezurio's reference BOM fits a SiTime SiT1532 32.768 kHz oscillator. **[P]** Include it as the reference schematic shows unless Ezurio confirms it is optional |

### 3.3 Firmware pin map on the module

**[V]** GPIO numbers from the firmware (`hardware.h`, `siw917_elrs_timing.h`, TX branch `RTE_Device_917.h`); pad numbers from the Ezurio datasheet pin table. Every pin the firmware uses is present on the module.

| Function | GPIO | Module pad | Goes to |
|---|---|---|---|
| Radio SCK | GPIO_25 | 49 | Both LR2021 pin 23, via series R |
| Radio MISO | GPIO_26 | 53 | Both LR2021 pin 21, via series R |
| Radio MOSI | GPIO_27 | 46 | Both LR2021 pin 22, via series R |
| Radio 1 NSS | GPIO_28 | 48 | U2 pin 24 |
| Radio 1 BUSY | GPIO_29 | 47 | U2 pin 25 |
| Radio 1 NRST | GPIO_30 | 45 | U2 pin 20 |
| Radio 1 IRQ | GPIO_46 | 44 | U2 pin 7 (DIO11) |
| Radio 2 NSS | GPIO_50 | 42 | U3 pin 24 |
| Radio 2 BUSY | GPIO_51 | 43 | U3 pin 25 |
| Radio 2 NRST | GPIO_49 | 41 | U3 pin 20 |
| Radio 2 IRQ | GPIO_47 | 40 | U3 pin 7 (DIO11) |
| FC serial RX | ULP_GPIO_6 | 23 | J3 pin 4 via 100R |
| FC serial TX | ULP_GPIO_7 | 7 | J3 pin 3 via 100R |
| Handset UART1 RX | GPIO_6 | 24 | J3 pin 4 via 100R |
| Handset UART1 TX | GPIO_7 | 38 | J3 pin 3 via 100R |
| LED green | GPIO_10 | 55 | RGB LED cathode via resistor; active low (common-anode LED) |
| LED red **[P]** | GPIO_12 | 56 | RGB LED cathode via resistor; active low (common-anode LED) |
| LED blue **[P]** | GPIO_15 | 59 | RGB LED cathode via resistor; active low (common-anode LED) |
| Bind button | GPIO_11 | 58 | Button to ground, 1 M pull-up |
| Console RX | ULP_GPIO_9 | 27 | Pad or debug connector |
| Console TX | ULP_GPIO_11 | 5 | Pad or debug connector |
| ISP UART RX | GPIO_8 | 20 | Test pad only |
| ISP UART TX | GPIO_9 | 22 | Test pad only |
| SWDIO / SWCLK | | 13 / 15 | Debug connector |
| TDO / SWO / ISP enable | | 14 | Debug connector; pad to ground via 100R for ISP entry |

Correction to earlier notes: `siwx917_lr1121_custom_rx_schematic_veda.md` and `siwx917_wio_lr2021_custom_rx_schematic.md` both put `ULP_GPIO_11` on pad 4. The datasheet pin table lists pad 4 as `UULP_VBAT_GPIO_0` and pad 5 as `ULP_GPIO_11`.

Still free on the module: GPIO_48 (39), GPIO_52 to 57 (25, 18, 19, 12, 17, 21), ULP_GPIO_0, 1, 2, 4, 5, 8 (35, 28, 51, 8, 6, 37), UULP_VBAT_GPIO_0, 2, 3 (4, 30, 29). Reserve one for a fan enable if the TX build needs one.

### 3.4 Connector sharing for FC and handset

**[V]** The TX branch (`mlrs/tx-overlay-working-2026-08-13`) uses a plain two-wire UART1, normal polarity, RX on GPIO_6 and TX on GPIO_7. The RX builds use USART0 on ULP_GPIO_6/7 for the FC.

**[P]** Bring both UART pairs to the existing 4-pin connector J3 so one board is an RX or a TX by firmware alone:

```text
J3 pin 4 (data in)  ---- 100R ---- ULP_GPIO_6  (USART0 RX, RX build)
                    \--- 100R ---- GPIO_6      (UART1 RX,  TX build)
J3 pin 3 (data out) ---- 100R ---- ULP_GPIO_7  (USART0 TX, RX build)
                    \--- 100R ---- GPIO_7      (UART1 TX,  TX build)
```

Each build leaves the other pair as inputs. The 100R parts limit current if both are ever driven and can be left unfitted to hard-select one role. J3 pin 1 already feeds the fuse, diode and buck, which is where handset bay supply must go. The firmware's optional `TX_OE_N` output defaults to GPIO_9, which is the ISP UART; leave that option off.

### 3.5 Status LED and button

- **[V]** A3d has a WS2812B on GPIO_10; no branch drives a WS2812. RX builds drive a plain LED on GPIO_10; the TX branch drives three discrete channels.
- **[P]** Replace D1 with a discrete RGB LED or three LEDs, one resistor per channel, on GPIO_10 / GPIO_12 / GPIO_15. This also removes a covered-country part.
- **[V]** The TX branch uses GPIO_49 for its button and GPIO_50/51 for LEDs. On this board those are radio 2 pins, so the TX build must be remapped (section 8).

### 3.6 Programming and debug access

| Need | Change |
|---|---|
| Flashing and debug | **[P]** Replace A3d's custom 5-pad pogo pattern with a standard footprint a Silicon Labs or J-Link cable fits (Mini Simplicity 10-pin 1.27 mm, or Tag-Connect), carrying SWDIO, SWCLK, reset, SWO and, if it fits, the console UART. Confirm the pinout against the connector's documentation |
| Console | ULP_GPIO_11 (TX) and ULP_GPIO_9 (RX) |
| Recovery | **[V]** Pads on GPIO_8 (ISP UART RX) and GPIO_9 (ISP UART TX), named as such in the Ezurio pin table, and a way to ground pad 14 at reset |

Flashing is Simplicity Commander over SWD: `commander rps load <file>.rps -d <part number>`. Whether the module ships with connectivity (NWP) firmware loaded, and which part number Commander expects for it, are open (O2). After the first wired flash the application's HTTP OTA path can carry updates.

## 4. LR2021 section: fixes to A3d

| # | Where | A3d now | Change | Basis |
|---|---|---|---|---|
| F1 | TCXO to XTA, both radios | Y601 OUT -> 220R (R178/R278) -> XTA | Add 10 pF C0G in series with each 220R, at the radio end | **[V]** LR20xx datasheet Fig 1-16 and Table 3-25 |
| F2 | 60 RF match parts | Value "UNVERIFIED" | Fill from section 4.1 | **[V]** Semtech e788v01a BOM |
| F3 | L1F1, L2F1 (sub-GHz PA feed) | 0201 capacitor footprint | 0402 footprint for LQW15AN12NJ00D | **[V]** Semtech BOM lists L1 as 0402 wirewound |
| F4 | SPI series resistors R170 to R173, R270 to R273 | 470R on SCK, MOSI, MISO and NSS | 33R on SCK, MOSI, MISO; 100R on NSS; keep 470R on NRST and BUSY | **[P]** Firmware clocks the bus at 16 MHz. LR20xx Table 3-27: minimum SCK period 61.5 ns, MISO valid up to 18 ns after the falling edge, leaving about 13 ns. The proven setup had direct wires |
| F5 | LR2021 reference clock | Shared TCXO only | Add a 32 MHz crystal footprint on XTA/XTB of each radio as a fit-either option | **[P]** Every tested configuration had one reference per radio and the LR2021 tree defaults to crystal mode; the shared-TCXO path is compile-checked only. Semtech's e788 BOM lists Rakon FTR5238-A0 (1612) and NDK EXS00A-CS06465 (2016) |
| F6 | Supply caps C190 to C196, C290 to C296 | MPN "Select exact MPN" | Semtech's parts: GRM155D80J225KE95D (2.2 uF), GRM155R70J105KA12J (1 uF), GRM155R60J106ME05J (10 uF) | **[V]** Semtech BOM |

### 4.1 RF match values

Reference designators map one-to-one onto Semtech's e788v01a BOM: `C1Fnn`/`C2Fnn` = Semtech `Cnn`, `L1Fnn`/`L2Fnn` = Semtech `Lnn`. **[V]** values; **[P]** that A3d's topology is a faithful copy (O1).

| Semtech ref | Value | Murata MPN | Size |
|---|---|---|---|
| C1, C18 | 47 pF | GRM0335C1E470JA01D | 0201 |
| C2 | 22 pF | GRM0335C1E220JA01D | 0201 |
| C3 | 7.5 pF | GRM0335C1H7R5CA01D | 0201 |
| C4, C10 | 1.8 pF | GRM0335C1H1R8BA01D | 0201 |
| C7 | 2.2 pF | GRM0335C1H2R2BA01D | 0201 |
| C8, C12 | 18 pF | GRM0335C1E180GA01D | 0201 |
| C9 | 3.9 pF | GRM0335C1H3R9BA01D | 0201 |
| C13 | 6.8 pF | GRM0335C1H6R8CA01D | 0201 |
| C14 | 2.7 pF | GRM0335C1H2R7BA01D | 0201 |
| C15 | 1.1 pF | GRM0335C1H1R1BA01D | 0201 |
| C19 | 1.2 pF | GRM0335C1H1R2BA01D | 0201 |
| C20 | 2.0 pF | GRM0335C1H2R0BA01D | 0201 |
| C11 | not fitted | | 0201 |
| L1 | 12 nH | LQW15AN12NJ00D | 0402 |
| L2 | 4.7 nH | LQP03HQ4N7H02D | 0201 |
| L3 | 3.9 nH | LQP03HQ3N9B02D | 0201 |
| L4 | 24 nH | LQP03HQ24NH02D | 0201 |
| L5 | 7.5 nH | LQP03HQ7N5H02D | 0201 |
| L6 | 2.4 nH | LQP03HQ2N4B02D | 0201 |
| L7 | 18 nH | LQP03TN18NJ02D | 0201 |
| L8 | 1.5 nH | LQP03HQ1N5B02D | 0201 |
| L9 | 1.6 nH | LQP03HQ1N6B02D | 0201 |
| L10 | 1.1 nH | LQP03HQ1N1B02D | 0201 |
| L14 | 22 nH | LQP03HQ22NH02D | 0201 |
| L15 | not fitted | | 0201 |

`C1F35`/`C2F35` and `C1F36`/`C2F36` (shunt caps at the diplexer ports) are not in Semtech's design. Keep the footprints unfitted for tuning.

## 5. 2.4 GHz FEM stage (new, one per radio)

Insert between the 2.4 GHz match output and the diplexer 2.4 GHz port. Radio 1 shown; radio 2 is identical with `R2_` nets, U3 and DP2.

```text
R1_HF_50 (existing match output)
  -> pi attenuator (3 x 0201)            net R1_HF_PAD
  -> RFX2401C pin 4 TXRX
     RFX2401C pin 10 ANT
  -> 0.3 pF shunt at the ANT pin         net R1_HF_FEM
  -> low-pass filter                     net R1_HF_FILT
  -> DP1 pin 1 (2.4 GHz port)
```

RFX2401C connections **[V]** (Skyworks 204359C, Table 1 and Figure 3):

| Pin | Name | Connect to |
|---|---|---|
| 4 | TXRX | Attenuator output. Port is DC-shorted to ground inside the part |
| 10 | ANT | 0.3 pF shunt, then the low-pass filter. Port is DC-shorted to ground |
| 5 | TXEN | LR2021 DIO7 (pin 11) through 1 k; 10 k pull-down at the FEM |
| 6 | RXEN | LR2021 DIO8 (pin 10) through 1 k; 10 k pull-down at the FEM |
| 16 | VDD | 3V3 through a bead, 1 uF + 220 pF at the pin |
| 14 | VDD (alt) | Tied to pin 16 internally; same node or open |
| 13 | DNC | Leave unconnected |
| 1, 7, 12, 15 | N/C | Open or ground |
| 2, 3, 8, 9, 11, 17 (pad) | GND | Ground, with a via array under the pad |

Design constraints **[V]** from the same datasheet:

- **Input limit:** absolute maximum RF input is +5 dBm; the LR2021 can deliver +12 dBm. The attenuator is a protection part. **[P]** Start with about 6 to 7 dB and cap the HF power in firmware as well.
- **Gain and power:** 25 dB typical gain, +22 dBm saturated.
- **Control levels:** high above 1.2 V, low below 0.3 V, 3.6 V maximum "through 1 k". TXEN = 1 is TX; TXEN = 0, RXEN = 1 is RX; both 0 is shutdown.
- **Supply:** 2.0 to 3.6 V; 90 mA typical at +20 dBm, 8 mA in RX, 350 mA absolute maximum.
- **Harmonics:** second harmonic is -10 dBm/MHz at +20 dBm before filtering, so the output filter is mandatory: a discrete pi (2.4 nH, 2.4 nH, 4 x 1.5 pF) or a ceramic low-pass such as Johanson 2450LP14A100T. **[P]** Use the Johanson part.
- **Receive:** 12 dB LNA gain, 2.5 dB noise figure.

Why DIO7/DIO8 **[V]**: LR20xx datasheet section 6.8.1 says DIO5 and DIO6 have a pull-up by default at cold start, which would key the FEM before firmware runs. DIO7 to DIO10 have no default pull, so the pull-downs hold the FEM in shutdown through reset. DIO11 stays the IRQ.

RF-switch programming **[V]** (`SetDioFunction` 0x0112 with function 0x2, then `SetDioRfSwitchConfig` 0x0113):

| DIO | tx_hf | rx_hf | tx_lf | rx_lf | standby |
|---|---|---|---|---|---|
| DIO7 (TXEN) | 1 | 0 | 0 | 0 | 0 |
| DIO8 (RXEN) | 0 | 1 | 0 | 0 | 0 |

### Review corrections to this section (applied in the schematic)

- **[V]** Output filter per Skyworks 204359C Figure 3, option 1: (0.3 pF + 1.5 pF) at the ANT pin, 2.4 nH, (1.5 pF + 1.5 pF), 2.4 nH, 1.5 pF. All parts fitted. `C*F45` is the added 1.5 pF at the ANT pin; `C*F44` is an unfitted tuning position.
- **[V]** Attenuator is 8 dB (115R / 52.3R / 115R), not 6 dB: +12 dBm from the LR2021 through 6 dB is +6 dBm, above the FEM's +5 dBm absolute maximum.
- **[V]** N/C pins 1, 7, 12, 15 grounded (RFaxis rev 2.6 requires it; Skyworks 204359C allows it).
- **[P]** Expect about +20 dBm at the antenna connector on 2.4 GHz after the filter and diplexer.
- **[V]** LR2021: 100 nF on VTCXO (REG_TCXO needs 70 to 130 nF); 470R in series with DIO11; 47k pull-ups on both NSS lines.
- **[V]** Open item O1 is closed: the match networks agree with Semtech's e788v01a node by node and value by value.

## 6. Power section changes

| # | Where | A3d now | Change | Basis |
|---|---|---|---|---|
| P1 | F1 input PTC | 0ZCJ0075AF2E on an 0603 cap footprint | 1206 footprint; hold current about 1.1 A | **[P]** 0ZCJ is Bel's 1206 series; confirm in the Bel datasheet |
| P1a | F1 removed | | **Owner's decision 2026-11-13:** no input fuse. J3 pin 1 goes straight to D2. Protect the lead externally when fed from a battery | |
| P2 | R501 buck feedback | 31.3 k (not a standard value) | 31.6 k with R502 = 10 k, giving 3.33 V | **[P]** Vref 0.8 V per the U5 field note |
| P3 | Load budget | | Both radios on both bands: 105 mA per LR2021 at +22 dBm (datasheet) plus about 90 mA per FEM, plus the module with WiFi active (take the figure from the Ezurio datasheet). Check inductor, output caps and fuse against the total | **[P]** |
| P4 | FEM supplies | | Own bead and 1 uF + 220 pF per FEM | **[P]** |
| P5 | Input range | U5 EN tied straight to the buck input | EN on a 100k / 56k divider (R503, R504) so the input can be 5 V or a 2S pack (8.4 V). EN is 0.36 x VIN | **[V]** TPS62933 datasheet SLUSEA4D: EN absolute maximum 6 V, and under 5.5 V at maximum input when a divider is used |
| P6 | Output capacitance | 2 x 22 uF | Third 22 uF (COUT3) | **[V]** Same datasheet, Table 10-2: 30 uF effective typical, 10 uF minimum, at 1.2 MHz with 2.2 uH |
| P7 | Regulator version | TPS62933DRLR (skips pulses at light load) | TPS62933FDRLR: same footprint, constant 1.2 MHz at any load | **[P]** Cleaner 3V3 while receiving; not measured on this board |
| P8 | Input range | | About 4.5 V to 15 V at J3 (5 V, 2S, 3S). Low end: 3.8 V worst-case regulator start plus diode and fuse drops. High end: EN divider at 5.5 V | **[V]** TPS62933 datasheet SLUSEA4D, 8.5 and 9.3.6 |
| P9 | USB VBUS bleed | | 1k from USB_VBUS to GND (R149) | **[P]** D3 leaks when hot; CP2105 VBUS/REGIN absolute maximum 5.8 V |

## 7. Sourcing changes

Company headquarters is not the test; where each part is manufactured is. Get country of origin from distributor paperwork for every line.

| Ref | A3d part | Issue | Change |
|---|---|---|---|
| Module | Veda SL917 | Country of manufacture not checked | Ask Ezurio (O2) |
| Y601 | YXC OW7EL89CENUYO3YLC-32M | Chinese manufacturer | **[V]** Semtech's LR1121 BOM uses NDK NT2016SF 32 MHz END4263D, alternate Rakon RST2016N (T6393). Those two are rated 1.8 to 3.0 V and this board feeds the TCXO from 3.3 V as OpenRX Gemini does, so the board now names an Epson TG2016SMN 32.0000M-MCGNNM (the 2.8 to 3.63 V version per Epson's data sheet; ECGNNM is the 1.8 V one; origin still to confirm). See O5, or fit the F5 crystals |
| D1 | Worldsemi WS2812B-2020 | Chinese manufacturer | Discrete LED, section 3.5 |
| D2, D3 | SS14FL, no maker named | Unknown origin | **Done 2026-11-13:** onsemi MBR140SFT1G (SS14FL is obsolete; onsemi names this replacement). Country of origin still to check |
| FEM | RFX2401C | AT2401C is a common pin-compatible Chinese clone | Forbid substitution in the assembly notes |
| LCSC fields | C501, CIN2, CSS, J3, U5 | Distributor is in China (parts are Murata, JST, TI) | Buy through a distributor that supplies origin paperwork |
| PCB | | Fabrication and assembly location | Outside covered countries |

## 8. Firmware work this board needs

| Item | Detail |
|---|---|
| SDK target | **[V]** Every branch's `.slcp` targets `brd2708a`, Silicon Labs' own SiWG917Y module kit. The Veda is a different module on the same chip family; confirm which part number and board configuration the SDK needs for it (O2) |
| Merge | The hybrid branches run one LR1121 and contain no LR2021 code; `codex/lr2021-driver-v237` is not in their history. This board needs LR2021 + dual radio + TX + mLRS overlay in one tree |
| Dual LR2021 | Proven Gemini operation was two Core1121 modules. Two LR2021s on one bus is compile-checked only |
| LR2021 clock | Crystal mode (proven) if the F5 crystals are fitted; otherwise `ELRS_LR2021_EXTERNAL_TCXO`. Keep `LR2021_IRQ_DIO_NUM` at 11 (the `project_lr2021_tcxo_compilecheck` preset sets 8) |
| LR2021 regulator | `hardware.h` says `OPT_USE_HARDWARE_DCDC false`; the board fits the DC-DC inductor as Semtech does. Decide which mode the driver sets |
| FEM control | New: `SetDioFunction` + `SetDioRfSwitchConfig` for DIO7/DIO8 per section 5; opcode 0x0113 is defined in `LR20xx_Regs.h` and unused |
| Power table | Calibrated 2.4 GHz table through the pad and FEM, with a hard cap keeping FEM input under +5 dBm |
| Pin remaps (TX) | IRQ GPIO_12 -> GPIO_46; button GPIO_49 -> GPIO_11; LEDs GPIO_50/51/15 -> GPIO_12/10/15 |
| Handset | UART1 on GPIO_6/7 two-wire as today; `TX_OE_N` option off |

## 9. PCB requirements

### 9.1 Stackup and placement

- **[V] Six layers since 2026-11-13** (JLCPCB JLC06121H-3313, 1.2 mm): L1 radios and RF, L2 ground, L3 signals, L4 3V3, L5 ground, L6 module and signals. Four layers proved too few once every part was placed. The original plan was: 4 layers: L1 radios and RF, L2 solid ground, L3 power and signals, L4 module and signals with ground pour. Move to 6 only if placement shows the two inner layers cannot carry it.
- Recalculate the 50 ohm width for the fabricator's L1-L2 dielectric. A3d's 0.18 mm assumed 0.0994 mm prepreg at er 4.1.
- **[V]** Fabricator is JLCPCB (owner's choice, 2026-11-12), stackup JLC04101H-3313: 0.0994 mm prepreg, 0.7 mm core, 0.0152 mm inner copper. Its impedance calculator gives 5.94 mil (0.151 mm) for 50 ohm on L1 over L2; RF tracks are 0.15 mm. Vias are 0.45 mm pad, 0.2 mm hole.
- **[P]** Outline 36 x 30 mm to start. The module goes on a 36 mm edge, antenna at the edge and as near the centre of that edge as placement allows (section 3.1).
- **[V]** Ezurio asks for 10 mm between the module antenna and any metallic object other than the host ground plane. Put the two LR2021 antenna connectors on the opposite edge, and keep their coax, the FEMs and the buck inductor out of that 10 mm.
- A3d's top side is already full with the two radio chains, and each now gains a FEM stage. If 36 x 30 mm does not hold the module (21.1 x 16 mm), two radio chains with FEMs and the buck, grow the 30 mm dimension, not the density (O6).

### 9.2 RF

- FEM stage in a straight line: attenuator, FEM, 0.3 pF at the ANT pin, filter, diplexer.
- No digital routing beside RF pads. A3d's four clearance errors are `RADIO_MISO` and `RADIO2_NSS` 0.11 to 0.14 mm from antenna and diplexer pads.
- Via arrays under exposed pads: at least 9 under each LR2021 (A3d has 4 and 6), an array under each FEM, and extensive ground vias under the module. **As built:** 9 under radio A and 7 under radio B, whose pad lies over the module's right-hand pad column; 4 under each FEM.

### 9.3 Clock

- 32 MHz TCXO net: A3d is 21 mm over both outer layers. Harmonics fall in both bands (29 x 32 = 928 MHz, 75 x 32 = 2400 MHz). Keep it short, on L3 under ground where possible, with the 220R + 10 pF at each radio.

### 9.4 Power routing

Widen everything A3d routes at 0.1 mm that carries supply or switching current: LR2021 LXA/LXB, `BUCK_SW`, the module VBATT feed and the FEM supplies. Target 0.25 mm or more, or a direct via to the plane beside the decoupling cap.

### 9.5 Release criteria

- DRC: 0 errors, 0 unconnected, at the project rules.
- ERC: 0 errors.
- Footprint library path configured so the library warnings clear.

## 10. Open items

| # | Item | Why it is open |
|---|---|---|
| O1 | Confirm A3d's RF match topology node by node against Semtech's e788v01a schematic | The PDF could not be rendered here; only the BOM and pin list were compared |
| O2 | Module questions for Ezurio: is each unit shipped RF-calibrated; is NWP firmware preloaded; which SDK part number and board configuration; country of manufacture | The datasheet lists a calibration eFuse and modular approval but no explicit per-unit calibration statement was found; the rest was not looked up |
| O3 | Whether the external 32.768 kHz oscillator is required, and which pad it feeds | The reference BOM has a SiT1532; the text saying whether it is optional was not found. The partial KiCad symbol labels UULP_VBAT_GPIO_3 "32k" |
| O4 | Module power, reset and decoupling against the Ezurio reference schematic | Section 3.2 follows the earlier repo note, not a fresh read of the reference schematic |
| O5 | TCXO replacement: supply range and output level into two 220R + 10 pF branches | The NDK and Rakon parts are specified by Semtech for supply from the radio's VTCXO pin |
| O6 | Final outline | Decided: widen to at least 35 mm on the module edge. Still open: the exact antenna clearance area (it is in a datasheet figure that was not extracted), and whether 36 x 30 mm holds everything. 36 mm is inside Ezurio's 35 to 100 mm range but below its 50 mm optimum, so expect somewhat reduced WiFi range |
| O7 | Attenuator value and FEM output match | Set on the bench |
| O8 | Which debugger will flash the board | Answered 2026-11-12: none. The owner has only the BRD2605A and BRD2708A kits, which are not documented as debuggers for an external board. Flashing is over USB through the CP2105 and the ROM bootloader (ISP); the SWD pads stay for later |
| O9 | SPI series resistor values (F4) | Reasoned from the timing table, not measured |
| O10 | Regulatory | The module's approval covers its own WiFi and Bluetooth only. The LR2021 transmitters, including +22 dBm at 2.4 GHz through the FEM, need their own assessment; not done here |

## 11. Suggested order of work

1. Close O2, O4 and O6; they decide whether the module route holds.
2. Draw the module symbol and footprint; apply sections 3 to 7 to the schematic; run ERC.
3. Choose fabricator and stackup; set design rules to what they can build.
4. Place module, radios, FEMs and buck; route RF, clock and power by hand; lock.
5. Route the remainder; DRC to the release criteria.
6. Firmware merge can run in parallel from step 2.

## 12. Sources

Local (in `C:\Users\mjeuw\Downloads` unless noted):

- `ezurio-datasheet-veda-sl917-soc-module.pdf` (pin table, dimensions, placement rules, FCC ID)
- `PCB Footprint and SCH Symbol - Veda SL917 - 453-00222R\` (Altium and DXF)
- `63280814.LR2021_e788v01a_868-915_eval_module_production_folder\` BOM
- `61079821.LR1121MB2THDAS_868_915_HP_e742v01a_production_folder\` BOM (TCXO part)
- `63293790.LR20xxDatasheet_V2_2.pdf`
- `0900DP15A2450_cNCmKc4.pdf`
- Repo: `docs/siwx917_lr1121_custom_rx_schematic_veda.md`, `docs/siwx917_wio_lr2021_custom_rx_schematic.md`, `docs/b37_shared_tcxo_firmware.txt`, `src/elrs_cpp_lr2021/hal/hardware.h`, `src/siw917_elrs_timing.h`, `config/RTE_Device_917.h`, and branches `mlrs/tx-overlay-working-2026-08-13`, `mlrs/rx-overlay-working-2026-08-13` on the `Siwx917-ELRS-PORT-2` remote

Web:

- RFX2401C datasheet, Skyworks 204359C: https://www.skyworksinc.com/-/media/SkyWorks/Documents/Products/2301-2400/RFX2401C_204359C.pdf
- Silicon Labs, SiWG917 Commander CLI guide: https://docs.silabs.com/wiseconnect/4.0.0/siwg917-commander-cli/
- Silicon Labs, special GPIO use cases (ISP pins): https://docs.silabs.com/wiseconnect/3.5.3/wifi-siwg917-gpio-debugging/special-gpio-use-cases
- Silicon Labs AN1439, SiWx917 hardware debugging guidelines: https://www.silabs.com/documents/public/application-notes/an1439-siwx917-hardware-debugging-guidelines.pdf
