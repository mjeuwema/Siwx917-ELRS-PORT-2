# Gemini RX/TX B0 firmware

Board: `hardware/gemini_rx_tx/` in the main `wifi_gspi_merged` folder (Veda
SL917 + 2x LR2021 + 2x RFX2401C). Spec: `docs/gemini_rx_tx_board_change_spec.md`.

Both images are built on the **GitHub mLRS branches**, with the LR2021 driver
and Gemini (dual-radio) support added. The mLRS air protocol is the August one
on those branches, unchanged. Everything compiles and links; **nothing has run
on the board** (no boards yet). All branches are local; nothing is pushed.

| Role | Local branch | Folder | Base | Build (from `cmake_gcc`) | Image |
|---|---|---|---|---|---|
| RX | `gemini-b0/rx` | `C:\Users\mjeuw\SimplicityStudio\TEST\gemini_b0_rx` | `mlrs/rx-overlay-working-2026-08-13` (655fa50b) | `cmake --workflow --preset gemini_b0_rx` | `build_gemini_b0_rx/base/wifi_gspi_merged.rps` |
| TX | `gemini-b0/tx` | `C:\Users\mjeuw\SimplicityStudio\TEST\gemini_b0_tx` | `mlrs/tx-overlay-working-2026-08-13` (08f1a383) | `cmake --workflow --preset tx-gemini-b0` | `build-tx-gemini-b0/base/wifi_gspi_merged.rps` |

Untracked inputs each folder needs (directory junctions, local only):
RX `ExpressLRS` -> `wifi_gspi_merged\ExpressLRS`; TX `upstream_expresslrs_master`
and `third_party\mavlink_c_library_v2` -> the same folders in `wifi_gspi_tx_clean`
(the TX build compiles that patched ExpressLRS checkout, cfa88c0 + its 4-file patch).

## RX (`gemini-b0/rx`)

1. Merge of the LR2021 line (`codex/lr2021-driver-v237` + the board spec commit,
   which carries the Gemini crossband code) into the mLRS RX branch.
2. mLRS hooks replayed onto `src/elrs_cpp_lr2021`, plus three fixes mLRS needs
   on LR2021: 128-byte packet buffers (frames are 99 bytes); LR11xx GFSK 312 kHz
   code mapped to LR20xx 333.3 kHz (unmapped it means 384.6 kHz); the LR1121
   CalibImage helper skipped (LR2021's `Config()` runs CalibFE).
3. Your shared-TCXO start-up (B37 work), unchanged.
4. Board profile `src/siw917_board.h` and preset `gemini_b0_rx`.

## TX (`gemini-b0/tx`)

1. Link fix for the GitHub TX branch as it was: `mlrs_ota.cpp` calls
   `TXOTAConnector::takeQueuedPayload`, which only the local copy defines; the
   build now compiles the local copy (upstream behaviour plus the two queue methods).
2. LR2021 radio layer in `src/lr2021_radio/`, selected by
   `SIW917_ELRS_RADIO_LR2021=ON`. Upstream `tx_main.cpp` and the rest of the TX
   stay as they were; only the radio stack under them changes:
   - driver, HAL, PRAM and TCXO code from the RX branch's LR2021 tree;
   - the dual-radio C transport from the RX line (the TX branch's transport
     predates dual-radio support), swapped in place of `src/lr1121_driver.c`;
   - TX behaviour kept in the HAL: TX_DONE is serviced in every link state, and
     the deferred-ISR entry used by the TX wrapper;
   - `SX12xxDriverCommon.h` is upstream's with `RXBuffSize` 128, and every object
     that sees the driver uses these headers (checked from the build's dependency
     records). This also fixes a latent overflow: on the GitHub TX branch the
     upstream LR1121 driver has 32-byte TX/RX buffers and a 16-byte RX buffer,
     while mLRS frames are 99 bytes.
   - `lr2021_port_config.h`: the LR2021 tuning switches the RX tree defines.
3. Board in `siw917_upstream_target.h` (dev-kit values kept under `#else`): radio 2
   on GPIO_50/51/47/49 (so upstream runs Gemini), IRQ GPIO_46, button GPIO_11,
   RGB LED R12/G10/B15 active low, `TX_OE_N` unused, 2.4 GHz power table
   10/14/17/20 dBm (was capped at 13 for the bare LR1121).
4. Timing header: the dual-radio and init-verbosity blocks from the RX header
   added; the TX's own values unchanged. mLRS skips CalibImage on LR2021.

## Board profile (both roles)

| Item | Setting |
|---|---|
| Radios | Dual LR2021 on one GSPI bus, IRQ DIO11 on both |
| Clock | Shared external TCXO (`ELRS_LR2021_EXTERNAL_TCXO=ON`, 10 ms). For a crystal-option board configure with it OFF |
| FEM | Each LR2021 drives its RFX2401C in RF-switch mode: DIO7 TXEN high only in `tx_hf`, DIO8 RXEN only in `rx_hf` |
| 2.4 GHz power | Requests are antenna dBm; chip = request - 15 dB, request capped at 20 dBm, chip at +6 dBm. Estimates: measure and set `LR2021_HF_FEM_*` in `siw917_board.h` |
| Sub-GHz power | LR2021 LF PA, up to +22 dBm |
| LED | Green = link, blue = bind/WiFi, red = error (RX); TX uses upstream's LED patterns on the same pins |
| J3 UARTs | RX uses only USART0 on ULP_GPIO_6/7; TX uses only UART1 on GPIO_6/7. Neither initialises the other's pins |

## First-board checks, in order

1. Boot log on each board: PRAM magic for both radios, `external TCXO OK` for both, `HF FEM switch: TXEN=DIO7 RXEN=DIO8`.
2. Clock level at both XTA pins (one TCXO into two radios is outside Semtech's documents).
3. Sub-GHz ELRS TX -> RX, then 2.4 GHz (a 2.4 GHz range shortfall of tens of dB points at RXEN/DIO8).
4. 2.4 GHz output at the U.FL per power step; adjust the FEM numbers.
5. Gemini crossband, then mLRS on 915 MHz LoRa (the proven mLRS mode).

## Known gaps

- ELRS on the TX runs upstream `master` (cfa88c0) against the RX's older ELRS copy, the same pairing as the GitHub branches; only the radio chip changes.
- mLRS was proven single-radio; on this board both radios receive (diversity) and both transmit telemetry at once (as this port's ELRS RX already does).
- LR2021 driver fast paths were tuned on the receiver. The TX-side turnaround on LR2021 is unmeasured.
- 2.4 GHz FSK for mLRS goes through ELRS's FEC rule (14-byte payload); use mLRS LoRa modes on 2.4 GHz.
- Gemini builds target `SIWG917M111MGTBA` on `brd4338a` (see "Gemini B0 SDK target"); dev-kit builds still target `SIWG917Y111MGABA` / `brd2708a`. Ezurio does not name the exact SiWG917M OPN inside the Veda.
- Flashing over USB (CP2105 -> ISP UART) is untried.

## Review fixes (2026-11-12)

Found by a three-part code review (mLRS overlay, LR2021 dual-radio driver, TX
integration) and each checked against the code before changing it. All five
builds pass: `gemini_b0_rx`, `project_lr2021`, `project`, `tx-gemini-b0`,
`tx-clean-port`. None of it has been run on hardware.

Fixed, both roles unless noted:

| Area | Problem | Fix |
|---|---|---|
| TX (LR2021) | Upstream passes a `RadioBandMod` modulation to `Config()`; the driver took a bool, so LORA_2G4/LORA_DUAL became GFSK: every 2.4 GHz LoRa and crossband rate was wrong | `Config()` overload that maps the modulation |
| TX (LR2021) | Power changes (Lua, dynamic power, button) never reached the PA after the first Config | Commit pending power before each TX |
| TX (LR2021) | RSSI/SNR never read (packet status skipped in the driver), so telemetry RSSI/SNR were 0 | Skip only at the ELRS RX call site |
| mLRS on LR2021 | RX FIFO reads over 32 bytes returned zeros: no 99-byte mLRS frame could be received | Long reads go straight into the caller's buffer |
| mLRS | ARQ retry re-sealed ciphertext; the TX accepted it and delivered garbage | Keep and re-seal the plaintext |
| mLRS | A retry discarded the already-prepared next downlink (up to 70 bytes) | Keep it and re-seal it |
| mLRS | Two radios each delivered the same frame; the second copy broke ARQ or overwrote a good frame with a bad one | Accept the first good copy, ignore the other radio's copy |
| mLRS | RSSI/SNR frozen at the last ELRS value (linkstats, RADIO_STATUS, dynamic power) | Read packet stats on each accepted frame, from the radio that received it |
| mLRS | Sent on both radios at once on one channel | Send from the radio that last received |
| mLRS | 7-bit `payload_len` from the air not clamped to the frame | Clamped to 70/52 |
| mLRS | Rebind or new partner kept the old replay high-water mark: a new partner was locked out | Cleared when the key changes, in the same config save |
| mLRS (TX) | Bind phrase set over MBridge switched the TX before the phrase was sent | Send on the old identity, switch 500 ms later |
| mLRS (TX) | MAV component: COMMAND_INT targets read from frame/current; MAVLink 2 zero-truncated messages dropped; 2-byte array read as 7 | Targets at 30/31; payload zero-padded; array sized 7 |
| mLRS (RX) | Several CRSF items in one uplink: only the last was handled | Handle the pending one before reusing the buffer |
| Dual radio | Fast IRQ get/clear ignored the radio argument (wrong chip cleared, radio 2 IRQs stale) | Select the radio; visit both for Radio_All |
| Dual radio | Stage ISR changed the selected radio under a preempted TOCK command | ISR restores the previous selection |
| Dual radio | TX_DONE "fresh edge" check compared radio 2 against radio 1's counter | One counter per radio |
| Dual radio | `GetErrors(Radio_All)` read radio 1 only, so a radio-2 CalibFE failure was not retried | Read both |
| ELRS RX | Diversity telemetry sent from both radios on one channel (upstream sends from one) | One radio in non-Gemini mode |
| LR2021 | SetRx BUSY budget keyed on LR1121's opcode (0x0209 is StopTimeoutOnPreamble on LR20xx) | 0x020C on LR2021 builds |
| LR2021 | Rate change while linked (TX, mLRS) got the 500 us BUSY limit during CalibFE | Long wait while `Config()` runs |
| LR2021 | SetFs/SetTxParams from the timer ISR used the interrupt-driven SDK transfer | Polled path |
| LR2021 (no FEM) | HF power could be programmed to 13 dBm (LR20xx max 12) | Capped at 12 |
| Dev-kit TX (LR1121) | mLRS 99-byte frames overflowed upstream's 32-byte TX/RX and 16-byte RX buffers on every packet | Header overrides + generated-source patch to 128 bytes |

The first SYNC being processed twice (once per radio) was fixed on 2026-11-19;
see "Dual-radio timing fixes" at the end.

## mLRS GCM counters (2026-11-12)

The AES-GCM IV counter was 32 bits, reserved in flash 2^20 at a time at each
mLRS start, with no renewal during a session. That allowed IV reuse after a
session longer than 2^20 frames (5.8 h at 50 Hz) ended by a power cut, and
the counter saturated after about 4000 starts.

Now:

- Each direction keeps a 48-bit logical counter. The low 32 bits are the
  existing `pkt_counter` on the wire; bits 32..47 go in IV bytes 5..6, which
  were always zero. While a counter is below 2^32 the IV and wire format are
  exactly the August ones, so the change is compatible with existing peers.
- The receiver estimates bits 32..47 from its highest accepted counter
  (SRTP-style rollover); if authentication fails it retries once a rollover
  ahead, from an untouched copy of the ciphertext.
- A frame is transmitted only if its counter is inside the reservation that
  has been written to flash. Each save reserves 2^24 (~93 h at 50 Hz). The
  task loop renews 2^16 before the limit, at most every 5 s if a save fails;
  until a save succeeds, transmission is held and hopping continues.
- Bits 32..47 of both counters are stored in config reserved bytes 12..15
  (zero on older configs, so stored values carry over).
- A rebind (new key) clears the receive high-water mark.

Host test: `tests/mlrs_gcm_counter/run.cmd` (MSVC). It extracts the code from
`src/mlrs_ota` and checks IV compatibility, uniqueness and durability across
power cuts with renewals, held TX on failed saves, rollover estimation,
replay rejection and exhaustion. Passes on both branches.

## mLRS key over WiFi only, and the last review items (2026-11-12)

**Key provisioning.** The mLRS AES key used to be sent in clear over the ELRS
link each time the TX switched the receiver to mLRS. It never goes over RF now.

- Each radio serves `http://<radio>/mlrs-key` in WiFi mode (on the TX, any
  time mLRS is not running). It shows the key ID, where the key came from, and
  the result of the last check against the TX, and offers three actions:
  generate a random key (hardware RNG; shown once, to enter on the other
  radio), install a 64-hex key, or remove the installed key (falls back to the
  bind phrase). `/mlrs-key.json` returns the same status.
- Over RF the TX sends only a 4-byte key ID (HKDF of UID and key, label
  `mLRS-R2/keyid`). The receiver stays on ELRS when the IDs differ and ignores
  a key that older TX firmware sends.
- Key sources: provisioned, bind phrase, legacy (stored by older firmware),
  none (UID only, weak). A bind-phrase change keeps a provisioned key. The TX
  no longer generates a key on its own.
- Provision with nobody else on the radio's WiFi network: the page and the
  generated key travel over that network.

To set up a pair: put both radios in WiFi mode, open `/mlrs-key` on the TX,
press "Generate", copy the key, open `/mlrs-key` on the receiver, paste it,
press "Install". Both pages should then show the same key ID.

**Also fixed:**

- RX reports uplink RSSI/SNR again: packet status is read at most every
  `SIW917_ELRS_LR2021_PACKET_STATUS_MIN_US` (20 ms) instead of never; the TX's
  dynamic power and linkstats had been getting 0 dBm / 0 dB.
- mLRS RX parses each uplink from a snapshot, so a config save inside the
  parse (MBridge parameter, bind) can no longer let the next uplink overwrite
  it.
- LR2021 TX: a failed TX start completes the slot at once, and a TX_DONE that
  never arrives is finished at the next slot (upstream spins on
  `busyTransmitting` and only TX_DONE clears it).
- mLRS TX dynamic power runs from the task loop, once per miss, not from the
  radio IRQ.
- TX MAV component acts only on frames with a valid MAVLink CRC.
- WiFi radio-firmware endpoints (`/lr1121.json`, `/lr1121`, `/lr1121b64`)
  answer 501 on LR2021 builds instead of resetting the radio.
- MAVLinkX writes all three bytes of 24-bit message IDs.

Host tests: `tests/mlrs_gcm_counter/run.cmd` and `tests/mlrs_key_web/run.cmd`
(MSVC), both pass on both branches.

The three dual-radio timing items that were open here (SYNC processed twice,
first TX_DONE re-arming both radios, fast TX_DONE on any DIO edge) were fixed
on 2026-11-19; see "Dual-radio timing fixes" at the end. The BLE companion app
could carry the same key provisioning later; not done.

## Quick fixes (2026-11-12)

- mLRS: frames whose counter is not newer than the last authenticated one are
  dropped in the radio IRQ, so a replayed genuine frame (valid CRC) can no
  longer move the receiver's hop index or the ARQ state before GCM rejects it.
- mLRS TX: the bind-phrase push handed StubbornSender a stack buffer it keeps
  using after return; it is static now.
- LR2021 sub-GHz CalibFE: `Config()` calibrated every sub-GHz band at FCC915's
  902-928 MHz. FCC915 is unchanged; other domains use the FHSS range seeded at
  `Begin()`, or a 26 MHz window around the frequency.
- LR2021 `SetPaConfig`: unused LF PA fields 0x76 -> 0x67 (duty 6, slices 7, as
  the datasheet specifies; no effect while the LF PA is unused).
- TX `src/elrs_cpp/hal/hardware.h` follows the board: on Gemini B0 it gives
  IRQ GPIO_46, radio 2 on 50/51/47/49, `isDualRadio()` true, LEDs, button and
  UART1 6/7, matching `siw917_upstream_target.h`.

## Chip-locked mLRS key (2026-11-13)

The mLRS key used to sit in flash in clear (NVM3 object 5), so a flash dump
gave it away. When the SiWx917 PUF is available it is now stored only as a
PUF key code (`sl_si91x_puf_set_key_req`, NVM3 object 8): the code opens only
on this chip, and the key is rebuilt in RAM when needed
(`sl_si91x_puf_get_key_req`). `src/mlrs_key_store.c` does this behind the
existing `elrs_config_*_mlrs_secret()` calls, so nothing else changed.

- **Needs the PUF activation code**, written once per chip:
  `commander manufacturing init --mbr ta_mbr_<OPN>.bin` (WiseConnect PUF
  docs). Without it the key stays in clear as before, and `/mlrs-key` says so.
  Whether Ezurio ships Veda modules with it is not known; check one board.
- **Migration:** a key in clear is moved to a key code the first time it is
  read and the plain object is deleted. NVM3 marks it deleted; the bytes stay
  in flash until NVM3 reuses that page, so a key that was ever stored in clear
  should be replaced (`/mlrs-key` -> Generate) to be sure no copy remains.
- **Moved flash image:** a key code from another chip does not open; the page
  shows "locked to a chip that is not this one" and the radio has no key
  until one is installed again. Nothing falls back to a plain copy.
- **No silent weak key:** in that state mLRS refuses to start and the transmit
  gate holds, instead of falling back to the UID-only key (frames sealed with
  it could be read by anyone who knows the UID). The same happens if the PUF
  has not started yet; the next mLRS start tries again.
- `/mlrs-key` shows the storage state; `/mlrs-key.json` has `"storage"`:
  `chip-locked`, `plain`, `unreadable` or `empty`.

- Build: the SDK PUF driver is compiled in and `SLI_PUF_ENABLE` is defined
  for every SDK source, as the SDK's `sl_si91x_puf` component does. It also
  enlarges the SDK's common command buffer from 100 to 1600 bytes.

Host test: `tests/mlrs_key_store/run.cmd` (model PUF and NVM3). The real PUF
calls (start, set/get key, behaviour of a key code on another chip) are
checked only on hardware.

## Hardware GCM decrypt hardening (2026-11-13)

`sl_si91x_gcm()` copies the whole NWP response into the caller's buffer
(`memcpy(output, packet->data, packet->length)`). On WiSeConnect 3.5.2 a
decrypt returns plaintext followed by the computed tag, and `mlrs_gcm_open()`
compared the frame's tag against those trailing 16 bytes. WiSeConnect 4.1.2
lists a fix for "AES-GCM decrypt output overrun by 16 bytes", so that layout
can change with the SDK or NWP firmware. Before, a decrypt without the tag
would have failed every frame (no software fallback), and a 16-byte longer
response would have run past the 96-byte stack buffer.

- The hardware buffers have 16 bytes of slack (`MLRS_HW_GCM_SLACK`); the
  message limit is unchanged (`MLRS_HW_GCM_MAX` 96 = message + tag).
- At start the self-test checks the hardware against the software GCM with
  the key form used on air (wrapped when the wrap works), AAD and an 80-byte
  message, for seal and open separately. Each direction uses the hardware
  only if it matched, otherwise software. The boot line shows it, e.g.
  `AES-GCM backend=siw917-hw-aes256 seal, software open`.
- Decrypted plaintext is wiped from the hardware buffer after use.

Host test: `tests/mlrs_gcm_hw/run.cmd` builds the real file against a fake
driver that behaves like 3.5.2, decrypt without tag, decrypt 16 bytes long,
decrypt error, no hardware, and wrong ciphertext; MSVC `/RTCs` reports stack
overruns. The previous code fails it (frames rejected; overrun detected).

## WiSeConnect 4.1.2 upgrade (2026-11-13, branches `gemini-b0/rx-wsdk-4.1.2`, `gemini-b0/tx-wsdk-4.1.2`)

These branches build with WiSeConnect 4.1.2, Simplicity SDK 2026.6.2 and
GCC 14.2.rel1 (installed with `slt`; the project was upgraded and regenerated
with `slc` 6.0.25). The 3.5.2 branches `gemini-b0/rx` and `gemini-b0/tx` are
unchanged. All five presets build; nothing here has run on hardware yet.

**Flash the matching NWP firmware first:**
`connectivity_firmware/standard/SiWG917-B.2.16.5.2.0.10.rps` from the 4.1.2
package (3.5.2 used 2.14.5.2.0.7). SDK and NWP firmware must come from the
same package, and 4 MB parts need the NWP image before the M4 image.

What changed, and why:

- **PUF removed by the SDK.** 4.1.2 ships no PUF driver (no `sl_si91x_puf_*`
  functions, no `SLI_COMMON_REQ_PUF_*` request IDs). Neither the 3.5.2->4.0.0
  nor the 4.1.1->4.1.2 migration guide mentions it. These builds therefore
  keep the mLRS key in flash in clear, and `/mlrs-key` says so. A key stored
  as a PUF key code by the 3.5.2 firmware shows as unreadable, and mLRS stays
  off (no silent weak key) until the key is installed again at `/mlrs-key`.
  (Since 2026-11-19 these branches lock the key with the chip's key wrap instead where that works; see "mLRS key under key wrap" at the end.)
- **RAM hot path.** The 4.1.2 linker script has no `.ramfunc` input section
  (3.5.2 put it in `.data`). `SIW917_ELRS_RAMFUNC_ATTR` now uses
  `text_application_ram`, which `startup_si91x.c` copies to RAM
  (`SLI_CODE_CLASSIFICATION_GCC_USE_USED` is set). Checked with `nm`: every
  function that ran from RAM on 3.5.2 still does. RAM use is about 21 KB
  higher because 4.1.2 also runs its own time-critical driver code from RAM.
- **config/ values.** The upgrade reset project values to the new templates.
  They were put back by a three-way merge (old template, old file, new file):
  AP SSID, password and IP; USART0 DMA and port IDs (CRSF); UART1 DMA (TX);
  SCT clock; config-timer and GSPI `*_UC` flags. New template changes kept:
  SSI CS1-3 off, QEI pins, the FreeRTOS config (heap stays 51200 unless
  `SL_SI91X_FREERTOS_HEAP_4_REDIRECT`). The template dropped
  `RTE_*_CLK_SRC`/`RTE_USART_MODE`; nothing in 4.1.2 or `src/` uses them.
- **`config/pin_config.h`** is rebuilt from the `.pintool` on every
  `slc generate`, which drops the hand-added USART0/GSPI/SCT routes. It is
  restored from 3.5.2; after any future generation run
  `git checkout -- config/pin_config.h`.
- **CMake.** New WiSeConnect path; a missing crypto driver now stops the
  configure step instead of silently falling back to software AES.
  `crsf_serial.c`, `dio1_hp_gpio_test.c`, `lr1121_rx_test.c` and
  `lr1121_tcxo_test.c` are added in `CMakeLists.txt`: they had been
  hand-added to the generated `wifi_gspi_merged.cmake`, which slc rewrites.
  `toolchain.cmake` points at GCC 14.2.
- **Source fixes.** `wifi_http_test.c` includes `si91x_device.h` instead of
  `core_cm4.h` (the SDK headers no longer pull the device header in first).
  The AP client callbacks use `sl_wifi_set_callback_v2` (the v1 call is
  deprecated) and ignore failure events, which used to be counted as clients.
  `mlrs_key_store.c` compiles without PUF.
- **PSRAM.** The `brd2708a` board component now selects `external_psram_8mb`
  (the dev kit has 8 MB PSRAM). It only adds template values; no section is
  placed in PSRAM (checked with `objdump`).
- `slc` now also writes `AGENTS.md`, `autogen/AGENTS-SLAB.md` and
  `cmake_gcc/autogen_toolchain.cmake`; they are ignored. `cmake_iar/` was not
  regenerated.

To check on the first board with this firmware: boot and the NWP version,
WiFi AP and the web UI, BLE, the `AES-GCM backend=` boot line (seal and open
should both say hardware), radio timing (new compiler and linker layout), and
CRSF on USART0/UART1.

### Build settings 4.1.2 changes, checked for this board

- **Wi-Fi/BLE RF switch.** `SL_SI91X_EXT_FEAT_FRONT_END_SWITCH_PINS_ULP_GPIO_4_5_0`
  (set in `ble_gatt_probe.c` and the SDK's default Wi-Fi config) now means
  BIT(30), the chip's internal T/R switch, because the `SIWG917Y111MGABA`
  component defines `SLI_SI91X_DEVICE_WITH_INT_RF_SWITCH`. On 3.5.2 it was
  BIT(29): an external switch driven by ULP_GPIO 4/5/0. The Veda datasheet
  lists an integrated T/R switch, and Ezurio's reference design uses
  ULP_GPIO_0/4/5 as ordinary GPIO, so 4.1.2's setting fits the module. On
  Gemini B0 those three pads are unconnected, so neither setting drives
  anything on the board. The 3.5.2 branches select the integrated switch for
  Gemini B0 explicitly since 2026-11-13 (src/siw917_wifi_config.c).
- **`SL_SI91X_GSPI_DMA`** is now set by the `sl_gspi` component, so GSPI DMA
  would go through the SL DMA driver. The radio SPI runs with DMA off (FIFO
  interrupt mode), so radio transfers are unchanged. The SDK's
  `GSPI_WriteDummyByte()` now replaces the no-op stub in `lr1121_driver.c`:
  one dummy byte at GSPI configuration, with CS0 held high on GPIO.
- `SL_SI91X_ACX_MODULE` (Y module) only picks default pins in the generic
  RTE template, as in 3.5.2.

### First board on 4.1.2: flashing

Images:

| Image | File |
|---|---|
| NWP, once per board | `connectivity_firmware/standard/SiWG917-B.2.16.5.2.0.10.rps` in the 4.1.2 package (`%USERPROFILE%\.silabs\slt\installs\conan\p\wisec38f6bd2d4243a\p`) |
| RX (preset `gemini_b0_rx`) | `cmake_gcc/build_gemini_b0_rx/base/wifi_gspi_merged.rps` |
| TX (preset `tx-gemini-b0`) | `cmake_gcc/build-tx-gemini-b0/base/wifi_gspi_merged.rps` |

Over SWD with a J-Link, NWP first, then the RX or TX image:

    commander rps load <NWP .rps> -d SiWG917M111MGTBA
    commander rps load <RX or TX .rps> -d SiWG917M111MGTBA

`-d` names the chip inside the Veda module. Each build also writes
`wifi_gspi_merged_isp.bin` for the UART bootloader (CP2105, GPIO_8/9); that
path is untried.

## Gemini B0 SDK target (2026-11-13)

Gemini builds (`SIW917_BOARD=gemini_b0`: presets `gemini_b0_rx`, `tx-gemini-b0`)
now use their own SDK project in `gemini_b0/`; dev-kit presets still use the
root project, unchanged. `tools/gen_gemini_slc.py` writes
`gemini_b0/wifi_gspi_merged.slcp` from the root slcp (one source list), runs
`slc`, and makes the generated CMake paths relative to its own file.
`cmake_gcc/CMakeLists.txt` includes it when `SIW917_BOARD=gemini_b0`.

| | Dev kit (root) | Gemini B0 (`gemini_b0/`) |
|---|---|---|
| Chip / board component | SIWG917Y111MGABA / BRD2708A | SIWG917M111MGTBA / BRD4338A (same chip, common in-package flash, no PSRAM) |
| Flash / RAM map | 0x8202000 + 0x1FE000 / 0x4FBF4 | the same |
| 32 kHz source | SiT1533 oscillator on UULP_GPIO_3 | Y101, SiT1533 on UULP_VBAT_GPIO_3 (pad 29), fitted |
| M4 32 kHz input | external oscillator on UULP_GPIO_3 (from the OPN component) | the same (`si91x_32kHz_external_oscillator` component) |
| NWP sleep clock, bits 23:22 | bypass on UULP_GPIO_3 | the same (`siw917_wifi_config.c`) |
| Wi-Fi/BLE RF switch, bits 30:29 | integrated (Y module) | integrated, set explicitly (`siw917_wifi_config.c`) |

Why: the Veda SL917 has a SiWG917M chip with common in-package flash and no
PSRAM; BRD4338A is Silicon Labs' board with that combination and the same
memory map. The Veda module holds only the 40 MHz clock; its 32 kHz clock
comes from the carrier board on UULP_VBAT_GPIO_3, and Gemini B0 fits Y101
there (as the dev kit does), so both boards use the external oscillator. The
M-chip target does not add it by itself (the dev kit's Y-module OPN does), so
`gen_gemini_slc.py` adds `si91x_32kHz_external_oscillator`, and
`siw917_wifi_config.h` refuses to build a Gemini image without it.

An earlier version of this target (commit "own SDK target ... 32 kHz on RC")
used the RC clock, on the mistaken belief that Y101 was unfitted. RC would
also run, but the external clock is what Ezurio specifies for Wi-Fi/BLE power
save and accurate timing.

`gemini_b0/config/` carries the project's values from `config/` (AP name and
password, USART0/UART1 DMA and routes, SCT clock, timer and GSPI `*_UC`),
merged against the SDK templates; `pin_config.h` is copied from `config/` on
every generation. BRD4338A's board init drives the same pins as BRD2708A's
(ULP_GPIO_2, unconnected here, and GPIO_10, the green LED).

Regenerate after changing the root slcp: `python tools/gen_gemini_slc.py`.

Checked: all presets build; a compile-time check with each build's own flags
confirms the Gemini builds get the SiWG917M common-flash target, the external
32 kHz oscillator on UULP_GPIO_3 (NWP sleep clock BIT 23) and the integrated
switch, and the dev-kit builds are unchanged; the radio hot path is still in RAM. Not run on hardware.

## Dual-radio timing fixes (2026-11-19)

Three faults in the two-radio (Gemini/diversity) path of the LR2021 build, on
the 4.1.2 branches. The logic is in `src/siw917_radio_timing.h`, used by the
LR2021 driver (RX: `src/elrs_cpp_lr2021/lib/LR1121Driver/LR1121.cpp`, TX:
`src/lr2021_radio/LR1121.cpp`) and the receiver (`src/elrs_cpp_lr2021/elrs_main.cpp`).

| Fault | Effect | Fix |
|---|---|---|
| With both radios transmitting, the first TX_DONE completed the slot | The TX-done handler ran (SetRx on both radios on the RX; hop/receive on the TX) while the second radio, started later, was still on air, cutting its packet short | The driver records which radios each `TXnb()` started (`txPendingRadios`) and completes the slot at the last TX_DONE |
| The fast TX_DONE path took any new DIO edge as TX_DONE, without reading the IRQ status | An edge from the radio that was not transmitting ended the slot early | The fast path is taken only for a radio this TX started; any other edge goes through the IRQ status read |
| The first SYNC, heard by both radios, was processed once per radio | The timer could tick between the two copies, so the second read as a nonce mismatch: nonce set back one slot and the tentative connection restarted | A SYNC with the nonce and FHSS index just handled, within 8 packet intervals, is dropped (dual-radio boards only; the nonce repeats only every 256 packets) |

If the second TX_DONE never arrives, the existing recovery still ends the
slot: the RX's TX_DONE watchdog, and on the TX the check at the next `TXnb()`.
Completion now waits for the later radio, so receive is re-armed later by the
start skew between the two radios (the second radio's FIFO write and SetTx).

Not changed: the dev-kit LR1121 build (`src/elrs_cpp`; it has no fast
TX_DONE path, but the other two faults were not looked at there), and the
`SIW917_ELRS_RX_FIRST_TXDONE` option (off). One narrow
case remains in the fast path: an RX_DONE landing on a radio in the few
microseconds between the edge-count sample and its SetTx would still read as
TX_DONE (one short telemetry packet).

Host test: `tests/radio_timing/run.cmd` (MSVC) covers the gate in both
completion orders, single-radio TX, untracked edges, and SYNC duplicates
including the microsecond-counter wrap. All presets build. Not run on hardware.

## mLRS key under key wrap (2026-11-19)

WiSeConnect 4.1.2 has no PUF driver, so these branches kept the mLRS key in
flash in clear. `src/mlrs_key_store.c` now locks it with the chip's key-wrap
service when that works.

The wrap is one-way: a wrapped key can be used by the chip's crypto engine but
not read back, and the firmware needs the key's value (session keys are derived
from it). So the key is not stored wrapped itself:

1. A random 256-bit key-encryption key (KEK) is made with the TRNG.
2. The KEK is wrapped (`sl_si91x_wrap`, CBC, random IV).
3. The chip encrypts the mLRS key with AES-256-GCM using the wrapped KEK.
4. Flash gets NVM3 object 9: wrap IV, wrapped KEK, GCM nonce, ciphertext, tag
   (112 bytes). The KEK in clear exists only in RAM during step 2 to 3.

Reading the key back is one GCM decrypt by the chip with the wrapped KEK; the
tag is checked. A flash dump holds nothing usable off the chip, and a copied
image reads as "unreadable" on another chip, as with the PUF.

**It depends on the chip.** Silicon Labs' header says of wrapped keys: "To use
the wrapped keys, security should be enabled in the module". Whether the Veda
SL917 as shipped allows it is not known until a board runs. The store refuses
to lock, and keeps the key in clear as before, when any of these holds:

- the TRNG fails or returns zeros (no guessable KEK),
- the wrap call fails, or returns the key unchanged,
- the engine gives the same result with the stored bytes used as a plain key
  (it is not unwrapping, so the flash copy would be the real key),
- the record does not decrypt back to the key.

`/mlrs-key` shows which case applies: "locked to this chip (encrypted under a
chip-wrapped key...)" or "in flash in clear: this chip's key wrap is not
usable". What the firmware cannot tell is whether the chip's wrapping key is
unique to the chip; that is Silicon Labs' design, not checked here.

Other behaviour:

- A key in clear is moved under the lock the first time it is read (same as
  the PUF migration; the old bytes stay in flash until NVM3 reuses the page).
- A PUF key code written by 3.5.2 firmware (object 8) still reads as
  unreadable; installing the key again replaces it.
- The 3.5.2 branches are unchanged and still use the PUF. A wrap record is
  unreadable to them, so going back from 4.1.2 to 3.5.2 needs the key
  installed again.

Also fixed: the hardware GCM path built the wrap IV differently when using a
wrapped session key than when wrapping it (`mlrs_aes_gcm.cpp`). On a chip where
the wrap works, the start-up cross-check would have failed and every frame
would have used software AES. Both places now use one function.

Host tests: `tests/mlrs_key_store/run_wrap.cmd` (model chip: locked storage,
fresh randomness per seal, other chip, tampering, migration, the refusal
cases above, PUF record from 3.5.2, over-long engine response) and the
existing `run.cmd` for the PUF build. Not run on hardware.

## Gemini QFN board target (2026-12-01)

The QFN board (`hardware/gemini_rx_tx_qfn/`, review package of 2026-12-01)
carries a bare SiWG917M111MGTBA instead of the Veda module. Its netlist was
compared with the module board's and with `src/siw917_board.h`: every firmware
signal is on the same GPIO (radio SPI and control pins, DIO11 interrupts,
DIO7/DIO8 to the RFX2401C, shared TCXO, J3 UART pairs, LED, bind button, debug
and ISP UARTs). The Wi-Fi/BLE path uses the chip's internal switch with
ULP_GPIO_0/4/5 unconnected, as the Gemini builds already select.

One thing differs: the board has **no 32 kHz source** (crystal `Y101`
unfitted, UULP_VBAT_GPIO_3 unconnected). The Gemini B0 target points both
processors at an oscillator on that pin, so the QFN board has its own target:

| | Gemini B0 (`gemini_b0/`) | Gemini QFN (`gemini_qfn/`) |
|---|---|---|
| Chip / board component | SIWG917M111MGTBA / BRD4338A | the same |
| `SIW917_BOARD` | `gemini_b0` | `gemini_qfn` (defines `SIW917_BOARD_GEMINI_QFN` and the B0 pin profile) |
| M4 32 kHz | external oscillator on UULP_GPIO_3 | RC (`sl_si91x_lf_fsm_clock_selection`, RC in `gemini_qfn/config/sl_si91x_lf_fsm_clock_sel.h`) |
| NWP sleep clock, bits 23:22 | bypass on UULP_GPIO_3 (BIT 23) | RC (both clear) |
| Wi-Fi/BLE RF switch | integrated (BIT 30) | the same |

Build (from `cmake_gcc`): `cmake --workflow --preset tx-gemini-qfn`; image
`build-tx-gemini-qfn/base/wifi_gspi_merged.rps`. `tools/gen_gemini_slc.py` now
generates both projects (`--board gemini_b0|gemini_qfn|all`), and
`siw917_wifi_config.h` refuses a QFN build with the oscillator target and a B0
build without it.

Not something firmware settles:

- **Wi-Fi/BLE calibration.** The bare chip's 40 MHz crystal trim and gain
  offsets are not factory-set as the module's are, the crystal is a Murata
  part and not the one on Silicon Labs' reference boards, and the board has
  no conducted test port. Until it is calibrated (the SDK ships
  `examples/snippets/wlan/calibration_app`), Wi-Fi and BLE may be off
  frequency or weak. The ELRS/mLRS link does not depend on it: the LR2021s
  run from their own TCXO.
- **RC sleep clock with Wi-Fi AP and BLE** is untested. Silicon Labs asks for
  the crystal for power save, which this firmware does not use.

Checked: both QFN presets build; a compile-time check with each build's own
flags (`tools/check_target.py`, usage in its header) confirms the QFN builds have the SiWG917M common-flash target, no
external oscillator, LF-FSM on RC, sleep-clock bits 0, the internal switch and
the Gemini pin profile, and that the B0 and dev-kit builds are unchanged. Not
run on hardware.

## Gemini Wio/Veda prototype target (2026-12-09)

The Wio/Veda prototype (`hardware/gemini_rx_tx_wio/`, order package of
2026-12-09) keeps the Veda module board's MCU side and replaces each bare
LR2021 with a Seeed Wio-LR2021 module. Checked against the schematic netlist:

- Every Veda pin is on the same net as on the module board (compared net by
  net), so the Gemini B0 pin profile applies: radio SPI and control pins,
  DIO11 interrupts, J3 UART pairs, LED, bind button, debug and ISP UARTs.
- The 32.768 kHz oscillator `Y101` is fitted on UULP_GPIO_3, so the
  `gemini_b0` SDK project (external oscillator) is the right one.
- Each Wio has its own 32 MHz TCXO powered from its LR2021's VTCXO pin, at
  3.0 V (Seeed's datasheet: "VTCXO (Internal) 3.0"; frequency drift under
  1.5 ppm). The shared TCXO of the other Gemini boards is gone.
- No 2.4 GHz amplifier: the Wio's 2.4G_RF pin goes straight to the diplexer,
  DIO7/DIO8 are unconnected. Seeed's modules are "Direct-Tie" (no RF switch).

Board target `SIW917_BOARD=gemini_wio` (presets `gemini_wio_rx`,
`tx-gemini-wio`):

| | Gemini B0 | Gemini Wio/Veda |
|---|---|---|
| SDK project | `gemini_b0/` | the same |
| Pin profile | Gemini B0 | the same (`SIW917_BOARD_GEMINI_WIO` sets `SIW917_BOARD_GEMINI_B0`) |
| 2.4 GHz amplifier | RFX2401C from DIO7/DIO8, `LR2021_HF_FEM_PRESENT=1` | none, `LR2021_HF_FEM_PRESENT=0` |
| 2.4 GHz maximum | +20 dBm at the antenna (FEM) | +12 dBm (LR2021 HF PA) |
| Radio clock | one shared TCXO, VTCXO unused (tune 0, 1.6 V) | one TCXO per Wio, VTCXO 3.0 V (`ELRS_LR2021_TCXO_VTUNE=6`) |

The LR2021 TCXO start-up (`lr20xx_tcxo_startup.h`) now takes the VTCXO tune
value (LR20xx Table 6-65, 0..7 = 1.6..3.3 V) instead of always sending 0, from
the new CMake option `ELRS_LR2021_TCXO_VTUNE` (default 0, so the other boards
are unchanged). CMake refuses a `gemini_wio` build without the external-TCXO
mode and tune 6: without them the Wio's TCXO stays unpowered and the radios
have no clock.

Build (from `cmake_gcc`): `cmake --workflow --preset tx-gemini-wio`; image
`build-tx-gemini-wio/base/wifi_gspi_merged.rps`.

Not settled by firmware:

- Seeed gives no TCXO start-up time; the firmware allows 10 ms (the LR2021
  reports a start error if the clock is not there by then, and the radio
  init fails with a log line).
- Seeed rates the RF pins at +10 dBm absolute maximum input (+6 dBm for
  normal operation): do not run two of these boards antenna to antenna at
  close range.
- VTCXO needs the module supply 200 mV above it: 3.3 V through the ferrite
  bead leaves about 0.3 V.

Checked: both Wio presets build, as do all other presets; a compile-time
check (`tools/check_target.py`) confirms the Wio builds have the Gemini pin
profile, no FEM, the 12 dBm cap and the `gemini_b0` SDK target, and the
compile flags of the radio driver carry `ELRS_LR2021_TCXO_VTUNE=6`. Host test
`tests/lr20xx_tcxo/run.cmd` (new on this branch)
covers the 3.0 V start-up on both radios and rejects tune values above 7.
Not run on hardware.

## LR2021 driver: Semtech PA table, RX FIFO clear (2026-12-11)

From a comparison with upstream ExpressLRS's own LR2021 driver
(`src/lib/LR2021Driver`, merged in PR #3697 for 4.2; read-only copy of master
`75055ed` in `TEST/upstream_elrs_lr2021_ref`). Our driver already matched it
on the PRAM patch (identical), power units (0.5 dB steps), RX path, SF6
register, sync word, FS fallback and reset wait, and is ahead on the Gemini
TX_DONE gate and the checked TCXO start-up. Two of upstream's practices were
missing and are now in `src/lr2021_radio/LR1121.cpp`:

- **PA settings per power level.** The sub-GHz PA used one duty cycle / slices
  setting (6/6) at every power, a pair that is not in Semtech's table, so +22
  dBm was probably a little short; the 2.4 GHz PA always used HF duty 16. The
  power is now set from Semtech's reference-design tables (LR20xx DS Rev. 2.2,
  Table 7-19 LF 915 MHz, +10..+22 dBm; Table 7-21 HF 2445 MHz, 0..+12 dBm):
  each whole-dB request gets the table's SetTxParams value and PA duty /
  slices, written together (`lr20xx_pa_table.h`). Above the table the top row
  is used; below it the bottom row's PA settings are kept and the power lowered
  (an estimate; Semtech lists no values there). The tables are for Semtech's
  matching, which the module and QFN boards copy; the Wio modules' matching is
  Seeed's and may differ.
- **RX FIFO cleared after every packet read** (both radios). The LR20xx keeps
  every received packet in the RX FIFO, bad CRC included, until it is read or
  cleared (DS 5.3.1); before, it was cleared only on a rate change, so one
  packet that was never read would leave every later read one packet behind.
  Upstream clears it after each read.

Not taken over (noted for later): upstream starts both Gemini radios with one
SPI transfer (both chip selects low; both radios drive MISO during it), its
four 2.4 GHz FLRC rates, and a per-board choice of DC-DC or LDO regulator
(ours always uses DC-DC; worth an option if the Wio modules fail calibration).

Host test: `tests/lr20xx_pa/run.cmd` checks every whole-dB row against the
datasheet tables, the clamps, and that the HF duty stays in 16..31. All
presets build. Not run on hardware.

## mLRS FLRC rates on both bands (2026-12-11)

The LR2021 has an FLRC modem (GMSK with convolutional FEC, SX1280-compatible)
on **both** bands; the LR1121 has none. Stock mLRS has FLRC only on SX1280
(2.4 GHz, mode `FLRC_111HZ`), and upstream ExpressLRS's LR2021 driver uses it
only for 2.4 GHz rates, because both inherited FLRC from the 2.4 GHz-only
SX1280. Semtech characterises it on sub-GHz too (DS Rev. 2.2, Table 3-12).

**Driver** (`src/lr2021_radio/LR1121.cpp`): `ConfigFlrc()` sets packet type FLRC,
modulation (bit rate/bandwidth, coding rate, Gaussian BT), packet parameters
(32-bit AGC preamble, 32-bit sync word 1, fixed length, chip CRC off) and the
sync word, then follows `Config()`'s sequence (RX path, CalibFE from FS,
frequency, PA and power, packet setup again). RX boost 7 on both paths, as in
Semtech's FLRC sensitivity tables. Packet status (RSSI) uses
GetFlrcPacketStatus. `Config()` returns the radio to LoRa/GFSK, so switching
back to ELRS is unchanged; the ELRS rate tables have no FLRC rows.

**mLRS** (`src/mlrs_ota/`): a fourth rate on each band, LR2021 builds only
(dev-kit LR1121 builds keep three):

| Rate | Band | FLRC setting | On air (99 bytes) | Slot | Sensitivity |
|---|---|---|---|---|---|
| `FLRC50` | 915 MHz | 260 kbps, 307 kHz, CR 3/4, BT 0.5 | 4.4 ms | 20 ms, tlm every other slot | -111 dBm (DS Table 3-12) |
| `FLRC111` | 2.4 GHz | 650 kbps, 740 kHz, CR 1/2, BT 0.5 | 2.6 ms | 9 ms, tlm every other slot | -104 dBm (stock mLRS's figure) |

For comparison, the 915 MHz `31Hz` rate (LoRa SF5, 500 kHz) is listed at
-112 dBm with 32 ms slots: `FLRC50` aims at about the same range at 50 Hz.
On-air times from DS section 18.3 (85 uncoded bits + coded payload and
tail). The sync word is the bind-derived 16-bit word and its complement (16
ones, 16 zeros). Chip CRC is off as in stock mLRS: frames carry their own CRC
and the GCM tag. Each rate's sensitivity is now a table field (used by TX
dynamic power) instead of index checks. The rate is sent in a 2-bit frame
field, so four rates per band is the limit; the RX rate scan now cycles four.

**Sub-GHz regulatory:** superseded by "Wide sub-GHz FLRC" at the end (the
500 kHz figure applies to one of two US rule sets, not to all sub-GHz use).

Not interoperable with stock mLRS (our frames and encryption differ anyway).
Builds: all presets; host tests unchanged and passing. Not run on hardware;
the 9 ms `FLRC111` slot in particular needs checking on a board.

## ExpressLRS FLRC rates, 2.4 GHz (2026-12-11)

Upstream ExpressLRS 4.2's LR2021 rate table (PR #3697) is this firmware's
table plus four 2.4 GHz FLRC rates; everything else already matched (checked
row by row; the GFSK bandwidth constant differs only in name). Those four
rows are now added, field for field, on both the RX and the TX:

| Rate | Menu name | Interval | Sends |
|---|---|---|---|
| `RATE_FLRC_2G4_1000HZ` | F1000 | 1 ms | 1 |
| `RATE_FLRC_2G4_500HZ` | F500 | 2 ms | 1 |
| `RATE_FLRC_2G4_500HZ_DVDA` | D500 | 1 ms | 2 |
| `RATE_FLRC_2G4_250HZ_DVDA` | D250 | 1 ms | 4 |

All: 650 kbps, BT 1.0, CR 1/2, 32-bit preamble, OTA4 packets, telemetry
1:128, -104 dBm. As upstream (LR2021 and SX1280): 32-bit sync word from
`OtaGetUidSeed()`, 24-bit radio CRC (polynomial 0x5D6DCB, init 0xFF:
`OtaCrcInitializer`) on top of the usual OTA CRC, and the SX1280 sync-word
byte swap. These are the values stock ExpressLRS LR2021 hardware uses, so the
FLRC rates should link with it as well as with each other.

They are appended as rate indices 20..23 (upstream puts them at 9..12), so a
saved rate index keeps its meaning; the air carries the rate enum, not the
index, so the position does not matter on air. Where: build-only copies made by `cmake_gcc/CMakeLists.txt` ("LR2021 FLRC"): the upstream `include/` folder with `RATE_MAX` 24, `common.cpp` with the four rows, and `TXModuleParameters.cpp` with the four menu names; the vendored upstream tree is not edited. `src/elrs_cpp/include/common.h` uses the same `RATE_MAX` for our own files, and `src/lr2021_radio` routes FLRC rows to `ConfigFlrc()`.
Driver: `ConfigFlrc()` takes an optional CRC seed (24-bit CRC) and now does
the sync-word swap itself (mLRS's FLRC rates are unchanged on air apart from
that swap, which applies only to two sync-word values).

On a 900 MHz regulatory domain the RX skips these rates when scanning, as it
does the other 2.4 GHz rates.

### Sub-GHz FLRC rates for ExpressLRS (this firmware only)

Upstream has none (it reserves an `FLRC_900` modulation type but no rates),
so these two are this firmware's own, as rate indices 24 and 25 and rate
enums 200 and 201 (well clear of upstream's ranges). Stock ExpressLRS
hardware does not know them; our TX and RX must be built from these sources.

| Rate | Menu name | Interval | Packet | On air | Sensitivity |
|---|---|---|---|---|---|
| `RATE_FLRC_900_500HZ` | 900 F500 | 2 ms | OTA4 | 0.8 ms | -111 dBm |
| `RATE_FLRC_900_333HZ_8CH` | 900 F333 Full | 3 ms | OTA8 (8 channels, full res) | 1.0 ms | -111 dBm |

Both: 260 kbps (307 kHz), BT 0.5, CR 3/4 (LR20xx DS Table 3-12: -111 dBm at
915 MHz), telemetry 1:128, hop every 2 packets, same sync word and 24-bit
radio CRC as the 2.4 GHz FLRC rates. For comparison, the LoRa 250 Hz rate is
also -111 dBm, so `900 F500` aims at the same range at twice the rate.

Regulatory: see "Wide sub-GHz FLRC" at the end; occupied bandwidth has not
been measured. Whether this port keeps up with 2 ms and
3 ms slots is untested, as for the other fast rates.

Builds: all presets. Not run on hardware.

## Wide sub-GHz FLRC (2026-12-11)

Correction: earlier sections said faster FLRC "would not fit" the US 902-928
MHz band. The 500 kHz cap is the frequency-hopping rule (FCC 15.247(a)(1):
20 dB bandwidth at most 500 kHz, at least 25 channels when 250 kHz or wider).
The digital-modulation rule (15.247(a)(2), and the hybrid rule for systems
that also hop) instead requires a 6 dB bandwidth of at least 500 kHz, with no
upper limit, and at most 8 dBm in any 3 kHz; +22 dBm over about 700 kHz is
roughly -2 dBm per 3 kHz. So wide FLRC is possible under that rule. This is a
reading of the rules, not a compliance finding: nothing here is measured,
and 650 kbps FLRC's 6 dB bandwidth (needs 500 kHz) is not known.

Added, 650 kbps (740 kHz), BT 0.5, CR 3/4, -107 dBm (DS Table 3-12):

| Protocol | Rate | Slot | On air |
|---|---|---|---|
| ExpressLRS | `RATE_FLRC_900_1000HZ` (index 26, enum 202), menu "900 F1000" | 1 ms | 0.33 ms (OTA4) |
| mLRS, 915 MHz | `FLRC111` (rate 3) | 9 ms, tlm every other slot | 1.8 ms (99 bytes) |

ExpressLRS's existing 900 MHz 1000 Hz rate (300 kbps GFSK) is listed at
-101 dBm, so "900 F1000" is about 6 dB better at the same packet rate.

mLRS has four rate slots per band (2-bit field), so on LR2021 builds the
915 MHz list is now `31Hz;19Hz;FLRC50;FLRC111`: FLRC50 takes FSK50's slot
(rate 2; same 50 Hz, -111 against -105 dBm). LR1121 dev-kit builds keep
`31Hz;19Hz;FSK50`. A saved mLRS 915 rate of 2 therefore means FLRC50 on
these builds; both ends must run this firmware anyway.

**1 MHz channel plan for these two rates** (added the same day): 903.0 to
926.0 MHz in 1 MHz steps, 24 channels, so the 740 kHz signal no longer
overlaps its neighbours. All other rates keep their channels.

- ExpressLRS (`src/siw917_fhss_wide.cpp`): for `RATE_FLRC_900_1000HZ` on the
  FCC915 domain, both ends switch the primary band to that plan (sync channel
  915.0 MHz) and rebuild the hop sequence with upstream's own builder from the
  same UID seed (builder, RNG and seed formula are identical on RX and TX).
  Other domains keep their own channels. The RX calls it from SetRFLinkRate;
  the TX's build copy of upstream `tx_main.cpp` gets the same two calls. The
  plan is re-applied after the hop sequence is re-randomised (bind change).
- mLRS: `FLRC111` on 915 MHz picks 18 hop channels from the same 24-channel
  grid (915.0 MHz kept out as the bind channel) instead of 25 from the
  600 kHz list.

Both ends must run this firmware for these rates; a TX and RX that disagreed
on the plan would not link. EU 868 rules are much tighter for wide signals;
these rates are meant for the US 915 setting.

**Gemini with FLRC:** works by construction, untested. `ConfigFlrc()` sets
up both radios; in Gemini mode the second radio runs half the channel list
away (about 12 MHz on FCC915, on the 1 MHz plan too, and 40 MHz on 2.4 GHz), far more than any FLRC
bandwidth; the TX_DONE gate already waits for both radios; diversity receive
and the per-radio FIFO clear are modulation-independent. FLRC has no
crossband (dual-band) rate. mLRS transmits from one radio in all modes.

## mLRS large downlink frame on the FLRC rates (2026-12-11)

The FLRC rates left most of each slot empty (a 99-byte frame is under 2 ms on
air at 650 kbps). The receiver's reply is now a larger frame on those rates;
the 99-byte uplink (sticks, commands) is unchanged, and so is every non-FLRC
rate (the standard downlink frame is byte for byte what it was).

| Rate | Downlink frame / payload | Reply on air | Downlink, reply every other slot |
|---|---|---|---|
| 915 `FLRC111` (650 kbps, CR 3/4) | 240 / 211 bytes | 4.1 ms | about 94 kbps (was 31) |
| 915 `FLRC50` (260 kbps, CR 3/4) | 240 / 211 bytes | 10.2 ms | about 42 kbps (was 14) |
| 2.4 GHz `FLRC111` (650 kbps, CR 1/2) | 160 / 131 bytes | 4.1 ms | about 58 kbps (was 31) |

Figures are payload bytes times replies per second; nothing is measured.
Uplink plus reply fit the slot with 2 to 3 ms to spare for turn-around and
processing (5 ms on FLRC50); whether the port meets that is untested.

How:

- Frame (`src/mlrs_ota/mlrs_ota.cpp`): header 11 + payload + GCM tag 16 + CRC
  2, with the payload size from `dl_plen()` per rate. The tag and CRC follow
  the payload, located by `rx_tag()` / `rx_get_crc()` / `rx_set_crc()`. The
  payload length needs 8 bits: 7 in `payload_len` plus the two spare status
  bits (zero in standard frames; inside the authenticated header).
- Radio: FLRC packets are fixed length and the two directions now differ, so
  the packet length is set per direction (`SetFlrcPayloadLength()`, one short
  command, from FS): before each transmit and before each receive. No-op on
  other modems and when the length is already right.
- Driver: packet buffers 128 -> 256/264 bytes, fast SPI path 128 -> 256.
- Encryption: the hardware AES-GCM path took at most 96 bytes per call (our
  buffer, not the chip's limit); now 240, and the start-up cross-check runs at
  that size. If the hardware path fails the check, software AES is used as
  before; its speed on 211 bytes is not measured.

Limits and open points:

- The reply is still sent every other slot on these rates (as before). Every
  slot would double the figures; it needs the seal/open time measured first.
- No Gemini split (different data on each radio) in mLRS; replies go from one
  radio as before.
- The air link is no longer the bottleneck at these rates: a MAVLink serial
  port at 57,600 or 115,200 baud supplies only 46 to 92 kbps. Use 230,400 or
  more on the flight controller to fill it.
- A lost reply now loses up to 211 bytes instead of 70 (resent by the
  existing retry).
- Both ends must run this firmware (as for all mLRS modes here).

Tests: `tests/mlrs_frame/run.cmd` (byte layout: standard frame identical to
the old struct, large frame offsets); the length field is checked by a
`static_assert` evaluated by the ARM compiler (`rx_plen_selfcheck`), because
bitfield layout differs on the host compiler; `tests/mlrs_gcm_hw` passes at
the new size. All presets build. Not run on hardware.
