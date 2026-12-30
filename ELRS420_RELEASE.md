# SiW917 ELRS 4.2.0-RC1 / encrypted mLRS unified port

Experimental firmware based on the previous unified SiW917 project.
The original ELRS project and the previous unified release are unchanged.

## Source provenance

- TX: official ExpressLRS 4.2.0-RC1, commit
  593b24aac31513faa7eaf452835dd6877de16800, with SiW917-specific adapters.
- RX: existing SiW917 hardware-aware receiver, with selected 4.2 protocol,
  channel acquisition, FHSS and LR1121 fixes ported into its two radio variants.
  This is not a wholesale replacement of rx_main.cpp by upstream.
- The December SiW917 platform/SDK source bases are RX 2f0ce37a and TX 7e2fd91a.
- Silicon Labs Simplicity SDK 2026.6.2 / WiSeConnect 4.1.2.
  Retain the December board-specific NWP firmware and hardware setup.

## What's included

- TX upstream 4.2 packet scheduling, dynamic power, Lua/CRSF and MAVLink code.
- Full-resolution 12-channel sync signaling and RX channel acquisition gates,
  plus 8/16-channel handling and detection of older 12-channel transmitters.
- Matching updated FHSS implementation on TX and RX, including the custom
  1 MHz wide 915 MHz plan. Preserve stored SiW917 domain IDs.
- ELRS LR1121 FSK TX entry workaround and IRQ initialization ordering.
- Preserve the existing SiW917 TCXO, GSPI, hardware timer, PA/FIFO and
  LR2021 drivers, board profiles and saved RF rate indices.
- Preserve all 29 custom LR2021 ELRS rates (including 1 MHz and FLRC),
  and the encrypted mLRS v4 modes, key storage, 48-bit counters and bind journal.
- Validate RF telemetry lengths and prevent downlink CRSF RC injection.

Not all upstream 4.2 features are implemented on this platform: the RX retains
the SiW917 WiFi service (not upstream simultaneous WiFi + RF), serial hardware
and settings UI. The Thailand/Brazil channel tables exist in the FHSS code
but are not exposed as new persistent domain selections. The ESP-specific
PWM, Serial3, GPS and additional peripheral features are not claimed.
The upstream LR2021 driver is not substituted for our existing SiW917 driver.

## Firmware selection

| Board | RX preset | TX preset |
| --- | --- | --- |
| Gemini Wio/Veda LR2021 | gemini_wio_rx | tx-gemini-wio |
| Gemini B0 LR2021 | gemini_b0_rx | tx-gemini-b0 |
| Gemini QFN LR2021 | gemini_qfn_rx | tx-gemini-qfn |
| Dev kit LR2021 | project_lr2021 | tx-devkit-lr2021 |
| Dev kit LR1121 | project | tx-clean-port |

Use matching TX/RX builds. The custom encrypted mLRS protocol is not stock
mLRS OTA-compatible. Its v4 peers require the same provisioned key;
live phrase changes require the separate shared provisioned key.
4.2.0-RC1 is a pre-release, not a stable release.

## Verification

All ten firmware builds passed. RX channel acquisition and FHSS host tests,
both sets of mLRS frame, counter, crypto, key wrapping, key web, PA, TCXO,
timing, bind journal and protocol regression tests passed. The TX/RX
FHSS sequence implementation was compared and matches.
No RF hardware was flashed, and airtime, actual sensitivity, link stability,
failsafe behavior and physical power-loss recovery are not yet bench verified.

## Rebuild

Working checkouts:

- C:\tmp\mlrs-elrs420-rx
- C:\tmp\mlrs-elrs420-tx

The GitHub mLRS RX and TX branches contain the cumulative December and
4.2 changes. For RX, the optional reference dependency `ExpressLRS`
is the official upstream commit `a23b920f681d3618c32f73ff69e8734ef021cdda`.
For TX, initialize the MAVLink submodule with
`git submodule update --init third_party/mavlink_c_library_v2` and run
`powershell -ExecutionPolicy Bypass -File scripts/prepare_elrs420.ps1`.
The script checks out the official 4.2.0-RC1 tag in `upstream_elrs420`
and applies the checked-in SiW917 adapter patch. It does not change the
older upstream checkout. Use the December SDK paths or regenerate the
managed SDK files as described in docs/gemini_b0_firmware.md.
From each project's cmake_gcc directory run cmake --workflow --preset <preset>.

The local firmware package includes build logs, host test logs and SHA256
hashes. Generated firmware, logs and build outputs are not part of this
source commit.
