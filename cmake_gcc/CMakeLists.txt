# Define minimal required version of CMake.
cmake_minimum_required(VERSION "3.20")

# Include toolchain before project() call
include(toolchain.cmake)

# Project definition
project(
	wifi_gspi_merged
	VERSION 1.0
	LANGUAGES C CXX ASM
)

option(SIW917_ELRS_TARGET_TX "Build the SiW917 ExpressLRS transmitter role" OFF)
option(SIW917_ELRS_CRSF_BENCH_2WIRE
    "Use separate UART1 RX/TX pins for bench CRSF testing instead of module-bay single-wire"
    ON
)
option(SIW917_ELRS_TX_PC_BENCH
    "Run the TX with safe internal RC channels so RF link testing does not require a radio handset"
    ON
)
option(SIW917_ELRS_USE_UPSTREAM_TX_MAIN
    "Build official ExpressLRS src/src/tx_main.cpp instead of the SiW917 adapter entrypoint"
    OFF
)
option(SIW917_CRSF_RADIO_RETURN_DIAG
    "Sweep device-info reply turnaround timing while diagnosing an EdgeTX return path"
    OFF
)
option(SIW917_ELRS_EVENT_COUNTERS
    "Collect low-overhead RF counters for event-only TX diagnostics"
    OFF
)
option(SIW917_ELRS_RADIO_LR2021
    "Use the LR2021 radio layer (src/lr2021_radio) instead of the LR1121 driver"
    OFF
)
set(SIW917_BOARD "devkit" CACHE STRING
    "Target board: devkit (DK2605A + LR1121 breakout) gemini_b0 (Gemini RX/TX B0, Veda module) gemini_qfn (Gemini RX/TX, bare QFN) or gemini_wio (Wio/Veda prototype)")
set_property(CACHE SIW917_BOARD PROPERTY STRINGS devkit gemini_b0 gemini_qfn gemini_wio)
set(ELRS_LR2021_EXTERNAL_TCXO OFF CACHE BOOL
    "LR2021 only: shared externally powered 32 MHz TCXO instead of crystals")
set(ELRS_LR2021_TCXO_STARTUP_MS "10" CACHE STRING
    "LR2021 external TCXO startup time in milliseconds (1..1000)")
set(ELRS_LR2021_TCXO_VTUNE "0" CACHE STRING
    "LR2021 VTCXO supply (SetTcxoMode tune 0..7 = 1.6..3.3 V): 0 for a separately powered TCXO, 6 (3.0 V) for Wio-LR2021")
set(SIW917_ELRS_UPSTREAM_DIR "" CACHE PATH
    "Path to an official ExpressLRS src directory containing src/tx_main.cpp"
)
set(SIW917_ELRS_MAVLINK_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/mavlink_c_library_v2"
    CACHE PATH "Path to the MAVLink c_library_v2 root used by upstream ELRS"
)

# Include the definition of the slc target for the selected board: the dev
# kit's SDK project (SIWG917Y111MGABA on BRD2708A, generated in the repo root)
# or Gemini B0's (SIWG917M111MGTBA on BRD4338A with the external 32 kHz
# oscillator, generated in gemini_b0/ by tools/gen_gemini_slc.py).
# gemini_qfn: the same chip target with the 32 kHz clocks on RC (gemini_qfn/).
# gemini_wio: the Veda module side is the module board's, so it uses the
# gemini_b0 SDK project (external 32 kHz oscillator, Y101 fitted).
set(SIW917_BOARD_IS_GEMINI OFF)
if(SIW917_BOARD STREQUAL "gemini_b0" OR SIW917_BOARD STREQUAL "gemini_qfn" OR
   SIW917_BOARD STREQUAL "gemini_wio")
    set(SIW917_BOARD_IS_GEMINI ON)
    set(SIW917_SDK_PROJECT ${SIW917_BOARD})
    if(SIW917_BOARD STREQUAL "gemini_wio")
        set(SIW917_SDK_PROJECT gemini_b0)
    endif()
    include(${CMAKE_CURRENT_LIST_DIR}/../${SIW917_SDK_PROJECT}/cmake_gcc/wifi_gspi_merged.cmake)
elseif(SIW917_BOARD STREQUAL "devkit")
    include(wifi_gspi_merged.cmake)
else()
    message(FATAL_ERROR "Unknown SIW917_BOARD '${SIW917_BOARD}' (devkit, gemini_b0, gemini_qfn or gemini_wio)")
endif()

# WiSeConnect 4.1.2 (the package folder name comes from slt; see
# wifi_gspi_merged.cmake for the same path).
if(NOT WISECONNECT3_SDK_DIR)
    set(WISECONNECT3_SDK_DIR "${SDK_PATH}/../../wisec38f6bd2d4243a/p")
endif()
set(SIW917_CRYPTO_DIR
    "${WISECONNECT3_SDK_DIR}/components/device/silabs/si91x/wireless/crypto")
set(SIW917_CRYPTO_SOURCES
    "${SIW917_CRYPTO_DIR}/gcm/src/sl_si91x_gcm.c"
    "${SIW917_CRYPTO_DIR}/hmac/src/sl_si91x_hmac.c"
    "${SIW917_CRYPTO_DIR}/trng/src/sl_si91x_trng.c"
    "${SIW917_CRYPTO_DIR}/wrap/src/sl_si91x_wrap.c"
)
# A missing driver used to drop hardware AES-GCM silently (software fallback);
# fail the configure step instead.
foreach(src IN LISTS SIW917_CRYPTO_SOURCES)
    if(NOT EXISTS "${src}")
        message(FATAL_ERROR "SiWx917 crypto driver not found: ${src}")
    endif()
endforeach()
target_sources(slc PRIVATE ${SIW917_CRYPTO_SOURCES})
target_include_directories(slc PUBLIC
    "${SIW917_CRYPTO_DIR}/gcm/inc"
    "${SIW917_CRYPTO_DIR}/hmac/inc"
    "${SIW917_CRYPTO_DIR}/trng/inc"
    "${SIW917_CRYPTO_DIR}/wrap/inc"
    "${SIW917_CRYPTO_DIR}/wrap/config"
    "${SIW917_CRYPTO_DIR}/inc"
)
target_compile_definitions(slc PUBLIC
    MLRS_HAVE_SI91X_GCM=1
    MLRS_HAVE_SI91X_HMAC=1
    MLRS_HAVE_SI91X_TRNG=1
    MLRS_HAVE_SI91X_WRAP=1
)
# WiSeConnect 4.1.2 ships no PUF driver (no sl_si91x_puf_*, no
# SLI_COMMON_REQ_PUF_* request IDs), so MLRS_HAVE_SI91X_PUF stays undefined:
# mlrs_key_store.c keeps the mLRS key in flash in clear, as on a chip without
# the PUF activation code, and /mlrs-key says so.

#=============================================================================
# ELRS C++ Platform Abstraction Layer for SiW917
#=============================================================================

if(NOT SIW917_ELRS_UPSTREAM_DIR)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../ExpressLRS/src/src/tx_main.cpp")
        set(SIW917_ELRS_UPSTREAM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../ExpressLRS/src")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../upstream_elrs/src/src/tx_main.cpp")
        set(SIW917_ELRS_UPSTREAM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../upstream_elrs/src")
    endif()
endif()
if(SIW917_ELRS_UPSTREAM_DIR)
    set(ELRS_UPSTREAM_DIR "${SIW917_ELRS_UPSTREAM_DIR}")
else()
    set(ELRS_UPSTREAM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../ExpressLRS/src")
endif()

if(SIW917_ELRS_TARGET_TX AND SIW917_ELRS_USE_UPSTREAM_TX_MAIN AND
   NOT EXISTS "${SIW917_ELRS_MAVLINK_DIR}/common/mavlink.h")
    message(FATAL_ERROR
        "Missing upstream MAVLink headers at ${SIW917_ELRS_MAVLINK_DIR}. "
        "Use c_library_v2 commit e54a8d2e8cf7985e689ad1c8c8f37dc0800ea87b."
    )
endif()

set(ELRS_UPSTREAM_INCLUDE_DIRS
    "${ELRS_UPSTREAM_DIR}/src"
    "${ELRS_UPSTREAM_DIR}/include"
    "${ELRS_UPSTREAM_DIR}/lib/DEVICE"
    "${ELRS_UPSTREAM_DIR}/lib/FEC"
    "${ELRS_UPSTREAM_DIR}/lib/CrsfProtocol"
    "${ELRS_UPSTREAM_DIR}/lib/TelemetryProtocol"
    "${ELRS_UPSTREAM_DIR}/lib/LQCALC"
    "${ELRS_UPSTREAM_DIR}/lib/LBT"
    "${ELRS_UPSTREAM_DIR}/lib/PFD"
    "${ELRS_UPSTREAM_DIR}/lib/POWERMGNT"
    "${ELRS_UPSTREAM_DIR}/lib/FIFO"
    "${ELRS_UPSTREAM_DIR}/lib/LR1121Driver"
    "${ELRS_UPSTREAM_DIR}/lib/SX12xxDriverCommon"
    "${ELRS_UPSTREAM_DIR}/lib/OPTIONS"
    "${ELRS_UPSTREAM_DIR}/lib/OTA"
    "${ELRS_UPSTREAM_DIR}/lib/CRC"
    "${ELRS_UPSTREAM_DIR}/lib/FHSS"
    "${ELRS_UPSTREAM_DIR}/lib/logging"
    "${ELRS_UPSTREAM_DIR}/lib/MeanAccumulator"
    "${ELRS_UPSTREAM_DIR}/lib/rx-crsf"
    "${ELRS_UPSTREAM_DIR}/lib/CONFIG"
    "${ELRS_UPSTREAM_DIR}/lib/elrs_eeprom"
    "${ELRS_UPSTREAM_DIR}/lib/SPIEx"
    "${ELRS_UPSTREAM_DIR}/lib/HWTIMER"
    "${ELRS_UPSTREAM_DIR}/lib/MSP"
    "${ELRS_UPSTREAM_DIR}/lib/CRSF2MSP"
    "${ELRS_UPSTREAM_DIR}/lib/StubbornReceiver"
    "${ELRS_UPSTREAM_DIR}/lib/StubbornSender"
    "${ELRS_UPSTREAM_DIR}/lib/Handset"
    "${ELRS_UPSTREAM_DIR}/lib/ADC"
    "${ELRS_UPSTREAM_DIR}/lib/BUTTON"
    "${ELRS_UPSTREAM_DIR}/lib/LED"
    "${ELRS_UPSTREAM_DIR}/lib/VTX"
    "${ELRS_UPSTREAM_DIR}/lib/WIFI"
    "${ELRS_UPSTREAM_DIR}/lib/MAVLink"
    "${SIW917_ELRS_MAVLINK_DIR}"
    "${ELRS_UPSTREAM_DIR}/lib/tx-crsf"
)

set(ELRS_UPSTREAM_SOURCE_INCLUDE_DIRS ${ELRS_UPSTREAM_INCLUDE_DIRS})

# Keep target-specific transport handling out of the vendored ELRS source.
# The custom EdgeTX firmware exposes independent module-bay RX/TX wires, but
# CRSF replies still need upstream's half-duplex period budgeting. Generate a
# build-only source that keeps electrical full-duplex for startup/autobaud,
# applies the period budget independently, and never flushes the live RX wire
# after a response.
function(siw917_generate_two_wire_handset_source input_file output_var)
    set(old_duplex_block
"#if defined(PLATFORM_SIW917)
    // The SiW917 pins are still split before the external inverter/combiner,
    // but the RadioMaster module bay side is a single half-duplex CRSF bus.
    // Use upstream's half-duplex pacing so Lua/device replies fit the handset
    // receive windows instead of colliding with the radio's RC stream.
    halfDuplex = true;
    DBGLN(\"[CRSFHandset] SiW917 radio adapter: forcing half-duplex handset pacing\");
#endif")
    set(new_duplex_block
"#if defined(PLATFORM_SIW917) && !defined(SIW917_ELRS_CRSF_BENCH_2WIRE)
    // Adapter builds expose a shared half-duplex module-bay bus.
    halfDuplex = true;
    DBGLN(\"[CRSFHandset] SiW917 radio adapter: forcing half-duplex handset pacing\");
#endif")

    set(old_pacing_block
"        uint8_t periodBytesRemaining = HANDSET_TELEMETRY_FIFO_SIZE;
        if (halfDuplex)
        {")
    set(new_pacing_block
"        uint8_t periodBytesRemaining = HANDSET_TELEMETRY_FIFO_SIZE;
#if defined(PLATFORM_SIW917) && defined(SIW917_ELRS_CRSF_BENCH_2WIRE)
        const bool paceHandsetReplies = true;
#else
        const bool paceHandsetReplies = halfDuplex;
#endif
        if (paceHandsetReplies)
        {")

    set(old_block
"    if (transmitting)
    {
        // if currently transmitting in half-duplex mode then check if the TX buffers are empty.
        // If there is still data in the transmit buffers then exit, and we'll check next go round.
#if defined(PLATFORM_ESP32)
        if (!uart_ll_is_tx_idle(UART_LL_GET_HW(0)))
        {
            return;
        }
#elif defined(PLATFORM_ESP8266)
        if (((USS(0) >> USTXC) & 0xff) > 0)
        {
            return;
        }
#endif
        // All done transmitting; go back to receive mode
        transmitting = false;
        duplex_set_RX();
        flush_port_input();
    }")
    set(new_block
"    if (transmitting)
    {
#if defined(PLATFORM_SIW917) && defined(SIW917_ELRS_CRSF_BENCH_2WIRE)
        // EdgeTX uses independent RX/TX wires on this target. Keep logical
        // half-duplex reply pacing, but never block or discard live RX bytes.
        transmitting = false;
#else
        // if currently transmitting in half-duplex mode then check if the TX buffers are empty.
        // If there is still data in the transmit buffers then exit, and we'll check next go round.
#if defined(PLATFORM_ESP32)
        if (!uart_ll_is_tx_idle(UART_LL_GET_HW(0)))
        {
            return;
        }
#elif defined(PLATFORM_ESP8266)
        if (((USS(0) >> USTXC) & 0xff) > 0)
        {
            return;
        }
#endif
        // All done transmitting; go back to receive mode
        transmitting = false;
        duplex_set_RX();
        flush_port_input();
#endif
    }")

    file(READ "${input_file}" source_text)
    string(FIND "${source_text}" "${old_duplex_block}" duplex_offset)
    if(duplex_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 handset duplex patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_duplex_block}" "${new_duplex_block}" source_text "${source_text}")

    string(FIND "${source_text}" "${old_pacing_block}" pacing_offset)
    if(pacing_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 handset pacing patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_pacing_block}" "${new_pacing_block}" source_text "${source_text}")

    string(FIND "${source_text}" "${old_block}" block_offset)
    if(block_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 handset transport patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_block}" "${new_block}" source_text "${source_text}")

    set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/siw917_upstream_transport")
    set(output_file "${output_dir}/CRSFHandset.cpp")
    file(MAKE_DIRECTORY "${output_dir}")
    file(WRITE "${output_file}" "${source_text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input_file}")
    set(${output_var} "${output_file}" PARENT_SCOPE)
endfunction()

# Upstream keeps the backpack hooks as local no-op functions on non-ESP
# targets. Generate a build-only copy that declares SiW917's internal WiFi
# backpack hooks instead, leaving the vendored upstream source unchanged.
function(siw917_generate_mavlink_backpack_source input_file output_var)
    set(old_block
"#if defined(PLATFORM_ESP32)
#include \"devBLE.h\"
#include \"devBackpack.h\"
#if !defined(PLATFORM_ESP32_C3)
#include \"devScreen.h\"
#include \"devGsensor.h\"
#include \"devThermal.h\"
#include \"devPDET.h\"
#endif
#else
// Fake functions for 8285
void checkBackpackUpdate() {}
void feedUSB(const uint8_t *, const uint16_t) {}
void sendCRSFTelemetryToBackpack(uint8_t *) {}
void sendMAVLinkTelemetryToBackpack(uint8_t *) {}
#endif")
    set(new_block
"#if defined(PLATFORM_ESP32)
#include \"devBLE.h\"
#include \"devBackpack.h\"
#if !defined(PLATFORM_ESP32_C3)
#include \"devScreen.h\"
#include \"devGsensor.h\"
#include \"devThermal.h\"
#include \"devPDET.h\"
#endif
#elif defined(PLATFORM_SIW917)
void checkBackpackUpdate();
void feedUSB(const uint8_t *, const uint16_t) {}
void sendCRSFTelemetryToBackpack(uint8_t *);
void sendMAVLinkTelemetryToBackpack(uint8_t *);
#else
// Fake functions for 8285
void checkBackpackUpdate() {}
void feedUSB(const uint8_t *, const uint16_t) {}
void sendCRSFTelemetryToBackpack(uint8_t *) {}
void sendMAVLinkTelemetryToBackpack(uint8_t *) {}
#endif")

    set(old_mlrs_include
"#include \"stubborn_sender.h\"")
    set(new_mlrs_include
"#include \"stubborn_sender.h\"
#include \"mlrs_ota.h\"")
    set(old_link_diag_marker
"static void UpdateConnectDisconnectStatus()
{")
    set(new_link_diag_marker
"extern \"C\" void siw917_tx_get_link_diag(uint32_t *last_tlm_ms,
                                              uint32_t *last_link_stats_ms,
                                              uint8_t *telemetry_phase,
                                              bool *radio_busy)
{
  if (last_tlm_ms)
  {
    *last_tlm_ms = LastTLMpacketRecv_Ms;
  }
  if (last_link_stats_ms)
  {
    *last_link_stats_ms = LinkStatsLastReported_Ms;
  }
  if (telemetry_phase)
  {
    *telemetry_phase = (uint8_t)TelemetryRcvPhase;
  }
  if (radio_busy)
  {
    *radio_busy = busyTransmitting;
  }
}

extern \"C\" void siw917_tx_note_mlrs_downlink(uint8_t lq, int8_t rssi, int8_t snr)
{
  LastTLMpacketRecv_Ms = millis();
  RxDisconnected_Ms = 0;
  // Floor handset RQly at 50 while a real downlink is arriving so the
  // overlay acquire ramp does not trip EdgeTX Telemetry Critical. Real
  // loss is reported by siw917_tx_note_mlrs_link_lost().
  uint8_t reported = lq;
  if (reported > 0 && reported < 50)
  {
    reported = 50;
  }
  linkStats.uplink_Link_quality = reported;
  linkStats.downlink_Link_quality = reported;
  if (rssi < 0)
  {
    linkStats.uplink_RSSI_1 = rssi;
    linkStats.downlink_RSSI_1 = rssi;
  }
  linkStats.uplink_SNR = snr;
  linkStats.downlink_SNR = snr;
  if (connectionState != connected && connectionState < MODE_STATES)
  {
    setConnectionState(connected);
  }
}

extern \"C\" void siw917_tx_note_mlrs_link_lost(void)
{
  LastTLMpacketRecv_Ms = 0;
  linkStats.uplink_Link_quality = 0;
  linkStats.downlink_Link_quality = 0;
  RxDisconnected_Ms = millis();
  if (connectionState == connected)
  {
    setConnectionState(disconnected);
  }
}

static void UpdateConnectDisconnectStatus()
{
  if (mlrs_ota_is_active())
  {
    return;
  }")

    file(READ "${input_file}" source_text)
    string(FIND "${source_text}" "${old_block}" block_offset)
    if(block_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 MAVLink backpack hook patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_block}" "${new_block}" source_text "${source_text}")

    string(FIND "${source_text}" "${old_mlrs_include}" mlrs_include_offset)
    if(mlrs_include_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 TX mLRS include patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_mlrs_include}" "${new_mlrs_include}"
        source_text "${source_text}")

    string(FIND "${source_text}" "${old_link_diag_marker}" link_diag_offset)
    if(link_diag_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 TX link diagnostic patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_link_diag_marker}" "${new_link_diag_marker}"
        source_text "${source_text}")

    set(old_pump_sender
"  else if (!DataUlSender.IsActive())
  {
    otaConnector.pumpSender();
  }")
    set(new_pump_sender
"  else if (!mlrs_ota_is_active() && !DataUlSender.IsActive())
  {
    otaConnector.pumpSender();
  }")
    string(FIND "${source_text}" "${old_pump_sender}" pump_offset)
    if(pump_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 TX mLRS pumpSender patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_pump_sender}" "${new_pump_sender}"
        source_text "${source_text}")

    set(old_dynpower_update
"  DynamicPower_Update(now);")
    set(new_dynpower_update
"  if (!mlrs_ota_is_active()) {
    DynamicPower_Update(now);
  }")
    string(FIND "${source_text}" "${old_dynpower_update}" dynpower_offset)
    if(dynpower_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 TX mLRS DynamicPower_Update patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_dynpower_update}" "${new_dynpower_update}"
        source_text "${source_text}")

    set(old_config_change
"static void CheckConfigChangePending()
{
  if (config.IsModified() || ModelUpdatePending)
")
    set(new_config_change
"static void CheckConfigChangePending()
{
  if (mlrs_ota_is_active())
  {
    return;
  }
  if (config.IsModified() || ModelUpdatePending)
")
    string(FIND "${source_text}" "${old_config_change}" config_change_offset)
    if(config_change_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 TX mLRS CheckConfigChangePending patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_config_change}" "${new_config_change}"
        source_text "${source_text}")

    set(old_linkstats_send
"static void checkSendLinkStatsToHandset(uint32_t now)
{
  if ((now - LinkStatsLastReported_Ms) > firmwareOptions.tlm_report_interval)
  {
    // If we have gone to disconnected state, keep sending the ghost linkstats for some time
    if (RxDisconnected_Ms)
    {
      constexpr uint32_t LOST_NOTIFICATION_MAX_DELAY_MS = 3000U;
      // Delay a variable amount based on the LQ. Lower LQ, lower time before we tell the handset what's up
      uint32_t TelemetryLostCalloutDelay_Ms = map(constrain(linkStats.uplink_Link_quality, 50, 100), 50, 100, 0, LOST_NOTIFICATION_MAX_DELAY_MS);
      if (now - RxDisconnected_Ms > TelemetryLostCalloutDelay_Ms)
      {
        RxDisconnected_Ms = 0;
        linkStats.uplink_Link_quality = 0;
      }
    }

    CRSF_MK_FRAME_T(crsfLinkStatistics_t) linkStatisticsFrame;
    crsfRouter.makeLinkStatisticsPacket(&linkStatisticsFrame.h);
    // the linkStats originates from the OTA connector so we don't send it back there.
    crsfRouter.deliverMessage(&otaConnector, &linkStatisticsFrame.h);
    sendCRSFTelemetryToBackpack((uint8_t *)&linkStatisticsFrame);
    LinkStatsLastReported_Ms = now;
  }
}")
    set(new_linkstats_send
"static void sendLinkStatsToHandsetNow()
{
  CRSF_MK_FRAME_T(crsfLinkStatistics_t) linkStatisticsFrame;
  crsfRouter.makeLinkStatisticsPacket(&linkStatisticsFrame.h);
  // the linkStats originates from the OTA connector so we don't send it back there.
  crsfRouter.deliverMessage(&otaConnector, &linkStatisticsFrame.h);
  sendCRSFTelemetryToBackpack((uint8_t *)&linkStatisticsFrame);
  LinkStatsLastReported_Ms = millis();
}

static void checkSendLinkStatsToHandset(uint32_t now)
{
  if ((now - LinkStatsLastReported_Ms) > firmwareOptions.tlm_report_interval)
  {
    // If we have gone to disconnected state, keep sending the ghost linkstats for some time
    if (!mlrs_ota_is_active() && RxDisconnected_Ms)
    {
      constexpr uint32_t LOST_NOTIFICATION_MAX_DELAY_MS = 3000U;
      // Delay a variable amount based on the LQ. Lower LQ, lower time before we tell the handset what's up
      uint32_t TelemetryLostCalloutDelay_Ms = map(constrain(linkStats.uplink_Link_quality, 50, 100), 50, 100, 0, LOST_NOTIFICATION_MAX_DELAY_MS);
      if (now - RxDisconnected_Ms > TelemetryLostCalloutDelay_Ms)
      {
        RxDisconnected_Ms = 0;
        linkStats.uplink_Link_quality = 0;
      }
    }

    sendLinkStatsToHandsetNow();
  }
}

extern \"C\" void siw917_tx_publish_mlrs_linkstats(void)
{
  sendLinkStatsToHandsetNow();
}")
    string(FIND "${source_text}" "${old_linkstats_send}" linkstats_offset)
    if(linkstats_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 TX mLRS handset linkstats patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_linkstats_send}" "${new_linkstats_send}"
        source_text "${source_text}")

    # 1 MHz channel plan for the wide sub-GHz FLRC rate (src/siw917_fhss_wide.h):
    # select it in SetRFLinkRate before the first frequency is read, and
    # re-apply it after the hop sequence is re-randomised. The rate is
    # recognised by modulation (FLRC, not 2.4 GHz, 650 kbps = 0x04) so this
    # also compiles where the rate does not exist (LR1121 builds).
    set(old_fhss_band "  FHSSusePrimaryFreqBand = !RadioBandMod::isB2G4(ModParams->radio_type);")
    set(new_fhss_band "  siw917FhssSelectWide915(!RadioBandMod::isB2G4(ModParams->radio_type) &&
                          ((RadioBandMod::isFLRC(ModParams->radio_type) && ModParams->bw == 0x04) ||
                           (RadioBandMod::isLoRa(ModParams->radio_type) && ModParams->bw == 0x07)),
                          OtaGetUidSeed());
${old_fhss_band}")
    set(old_fhss_rand "FHSSrandomiseFHSSsequence(OtaGetUidSeed());")
    set(new_fhss_rand "FHSSrandomiseFHSSsequence(OtaGetUidSeed());
    siw917FhssReapply(OtaGetUidSeed());")
    set(old_fhss_inc "#include \"rxtx_common.h\"")
    foreach(patch_name IN ITEMS fhss_band fhss_rand fhss_inc)
        string(FIND "${source_text}" "${old_${patch_name}}" patch_offset)
        if(patch_offset EQUAL -1)
            message(FATAL_ERROR
                "SiW917 TX wide FHSS plan (${patch_name}) patch no longer matches ${input_file}")
        endif()
    endforeach()
    string(REPLACE "${old_fhss_band}" "${new_fhss_band}" source_text "${source_text}")
    string(REPLACE "${old_fhss_rand}" "${new_fhss_rand}" source_text "${source_text}")
    string(REPLACE "${old_fhss_inc}" "${old_fhss_inc}\n#include \"siw917_fhss_wide.h\""
        source_text "${source_text}")

    set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/siw917_upstream_transport")
    set(output_file "${output_dir}/tx_main.cpp")
    file(MAKE_DIRECTORY "${output_dir}")
    file(WRITE "${output_file}" "${source_text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input_file}")
    set(${output_var} "${output_file}" PARENT_SCOPE)
endfunction()

# Upstream gates the Backpack controls together with every feature of an
# external ESP backpack. Generate a build-only parameter source that exposes a
# dedicated runtime Off/On control for SiW917's internal WiFi transport.
function(siw917_generate_internal_backpack_parameters_source input_file output_var)
    set(old_parameter
"static commandParameter luaTxBackpackUpdate = {
    {\"Enable Backpack WiFi\", CRSF_COMMAND},
    lcsIdle, // step
    STR_EMPTYSPACE
};")
    set(new_parameter
"${old_parameter}

static selectionParameter luaSiW917MavlinkWifi = {
    {\"MAVLink WiFi\", CRSF_TEXT_SELECTION},
    0, // value
    luastrOffOn,
    STR_EMPTYSPACE};")
    set(old_declarations
"extern bool BackpackTelemReadyToSend;")
    set(new_declarations
"extern \"C\" void siw917_mavlink_backpack_set_lua_enabled(bool enabled);
extern \"C\" bool siw917_mavlink_backpack_get_lua_enabled(void);

extern bool BackpackTelemReadyToSend;")
    set(old_registration
"    if (OPT_USE_TX_BACKPACK) {
      registerParameter(&luaTxBackpackUpdate, sendCallback, luaWiFiFolder.common.id);")
    set(new_registration
"    if (OPT_USE_SIW917_INTERNAL_BACKPACK) {
      registerParameter(
          &luaSiW917MavlinkWifi, [](propertiesCommon *item, uint8_t arg) {
              const bool enabled = arg != 0;
              siw917_mavlink_backpack_set_lua_enabled(enabled);
              setTextSelectionValue((selectionParameter *)item, enabled ? 1 : 0);
          }, luaWiFiFolder.common.id);
    }

    if (OPT_USE_TX_BACKPACK) {
      registerParameter(&luaTxBackpackUpdate, sendCallback, luaWiFiFolder.common.id);")
    set(old_state_update
"  if (OPT_USE_TX_BACKPACK)
  {")
    set(new_state_update
"  if (OPT_USE_SIW917_INTERNAL_BACKPACK)
  {
    setTextSelectionValue(&luaSiW917MavlinkWifi,
                          siw917_mavlink_backpack_get_lua_enabled() ? 1 : 0);
  }
  if (OPT_USE_TX_BACKPACK)
  {")

    set(old_mlrs_include
"#include \"msptypes.h\"")
    set(new_mlrs_include
"#include \"msptypes.h\"
#include \"mlrs_ota.h\"")
    set(old_mlrs_parameter
"static selectionParameter luaAirRate = {
    {\"Packet Rate\", CRSF_TEXT_SELECTION},
    0, // value
    luastrPacketRates,
    STR_EMPTYSPACE
};")
    set(new_mlrs_parameter
"${old_mlrs_parameter}

static constexpr char luastrAirProtocol[] = \"ELRS;mLRS\";
static constexpr char luastrMlrsBand[] = \"915MHz;2.4GHz\";
static selectionParameter luaAirProtocol = {
    {\"Air Protocol\", CRSF_TEXT_SELECTION},
    0, // value
    luastrAirProtocol,
    STR_EMPTYSPACE
};
static selectionParameter luaMlrsRate = {
    {\"mLRS Rate\", CRSF_TEXT_SELECTION},
    0, // value
    MLRS_OTA_RATE_OPTIONS_915,
    STR_EMPTYSPACE
};
static selectionParameter luaMlrsBand = {
    {\"mLRS Band\", CRSF_TEXT_SELECTION},
    0, // value
    luastrMlrsBand,
    STR_EMPTYSPACE
};")
    set(old_mlrs_registration
"    registerParameter(&luaAirRate, [this](propertiesCommon *item, uint8_t arg) {
      uint8_t selectedRate = RATE_MAX - 1 - arg;
      SetPacketRateIdx(selectedRate, true);
    });")
    set(new_mlrs_registration
"    registerParameter(&luaAirRate, [this](propertiesCommon *item, uint8_t arg) {
      if (mlrs_ota_is_active()) {
        return;
      }
      uint8_t selectedRate = RATE_MAX - 1 - arg;
      SetPacketRateIdx(selectedRate, true);
    });
    registerParameter(&luaAirProtocol, [this](propertiesCommon *item, uint8_t arg) {
      (void)item;
      mlrs_ota_set_protocol(arg);
      updateParameters();
    });
    registerParameter(&luaMlrsRate, [this](propertiesCommon *item, uint8_t arg) {
      (void)item;
      mlrs_ota_set_rate(arg);
      luaMlrsRate.options = mlrs_ota_rate_options();
      setTextSelectionValue(&luaMlrsRate, mlrs_ota_get_rate());
    });
    registerParameter(&luaMlrsBand, [this](propertiesCommon *item, uint8_t arg) {
      (void)item;
      mlrs_ota_set_band(arg);
      updateParameters();
    });")
    set(old_mlrs_state
"  setTextSelectionValue(&luaAirRate, RATE_MAX - 1 - currentRate);")
    set(new_mlrs_state
"  setTextSelectionValue(&luaAirRate, RATE_MAX - 1 - currentRate);
  luaMlrsRate.options = mlrs_ota_rate_options();
  setTextSelectionValue(&luaAirProtocol, mlrs_ota_get_protocol());
  setTextSelectionValue(&luaMlrsRate, mlrs_ota_get_rate());
  setTextSelectionValue(&luaMlrsBand, mlrs_ota_get_band());")

    file(READ "${input_file}" source_text)
    foreach(patch_name IN ITEMS parameter declarations registration state_update mlrs_include mlrs_parameter mlrs_registration mlrs_state)
        set(old_text "${old_${patch_name}}")
        string(FIND "${source_text}" "${old_text}" patch_offset)
        if(patch_offset EQUAL -1)
            message(FATAL_ERROR
                "SiW917 internal backpack ${patch_name} patch no longer matches ${input_file}"
            )
        endif()
        string(REPLACE "${old_text}" "${new_${patch_name}}" source_text "${source_text}")
    endforeach()

    set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/siw917_upstream_transport")
    set(output_file "${output_dir}/TXModuleParameters.cpp")
    file(MAKE_DIRECTORY "${output_dir}")
    file(WRITE "${output_file}" "${source_text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input_file}")
    set(${output_var} "${output_file}" PARENT_SCOPE)
endfunction()

function(siw917_generate_lr1121_config_source input_file output_var)
    set(old_stdby
"    SetMode(LR1121_MODE_STDBY_RC, radioNumber);

    this->modulation = _modulation;

    // 8.1.1 SetPacketType")
    set(new_stdby
"    SetMode(LR1121_MODE_STDBY_XOSC, radioNumber);
    delay(5);

    this->modulation = _modulation;

    // 8.1.1 SetPacketType")
    file(READ "${input_file}" source_text)
    string(FIND "${source_text}" "${old_stdby}" patch_offset)
    if(patch_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 LR1121 Config standby patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_stdby}" "${new_stdby}" source_text "${source_text}")
    # mLRS configures 99-byte frames; upstream encodes into a 32-byte stack
    # buffer (overflow on every mLRS TX). Header overrides in
    # src/elrs_cpp/hal/upstream_lr1121_mlrs size rx_buf/RXdataBuffer to match.
    set(old_txbuf "WORD_ALIGNED_ATTR uint8_t outBuffer[32] = {0};")
    set(new_txbuf "WORD_ALIGNED_ATTR uint8_t outBuffer[128] = {0}; // SiW917: mLRS 99-byte frames")
    string(FIND "${source_text}" "${old_txbuf}" txbuf_offset)
    if(txbuf_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 LR1121 TX buffer patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_txbuf}" "${new_txbuf}" source_text "${source_text}")
    set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/siw917_upstream_transport")
    set(output_file "${output_dir}/LR1121.cpp")
    file(MAKE_DIRECTORY "${output_dir}")
    file(WRITE "${output_file}" "${source_text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input_file}")
    set(${output_var} "${output_file}" PARENT_SCOPE)
endfunction()

function(siw917_generate_bindphrase_config_source input_file output_var)
    set(old_bind
"void BindphraseConfigurable::SetBindPhrase(uint8_t *phrase, size_t phraseLen)
{
    constexpr uint8_t BIND_KEY[] = \"-DMY_BINDING_PHRASE=\\\"\";")
    set(new_bind
"#include \"mlrs_bind.h\"
void BindphraseConfigurable::SetBindPhrase(uint8_t *phrase, size_t phraseLen)
{
    (void)mlrs_bind_apply(reinterpret_cast<const char *>(phrase),
                          (uint8_t)((phraseLen > 255) ? 255 : phraseLen));
    return;
    constexpr uint8_t BIND_KEY[] = \"-DMY_BINDING_PHRASE=\\\"\";")
    file(READ "${input_file}" source_text)
    string(FIND "${source_text}" "${old_bind}" patch_offset)
    if(patch_offset EQUAL -1)
        message(FATAL_ERROR
            "SiW917 bind-phrase patch no longer matches ${input_file}"
        )
    endif()
    string(REPLACE "${old_bind}" "${new_bind}" source_text "${source_text}")
    set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/siw917_upstream_transport")
    set(output_file "${output_dir}/config.cpp")
    file(MAKE_DIRECTORY "${output_dir}")
    file(WRITE "${output_file}" "${source_text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input_file}")
    set(${output_var} "${output_file}" PARENT_SCOPE)
endfunction()

# SiW917 platform abstraction files (Arduino compatibility layer)
# Prefer the SiW917 adapter until the upstream tx_main canary compiles cleanly.
if(SIW917_ELRS_TARGET_TX AND SIW917_ELRS_USE_UPSTREAM_TX_MAIN)
    if(NOT EXISTS "${ELRS_UPSTREAM_DIR}/src/tx_main.cpp")
        message(FATAL_ERROR
            "SIW917_ELRS_USE_UPSTREAM_TX_MAIN=ON requires an official "
            "ExpressLRS src directory. Set SIW917_ELRS_UPSTREAM_DIR to a "
            "path containing src/tx_main.cpp."
        )
    endif()
    set(ELRS_MAIN_SOURCE "${ELRS_UPSTREAM_DIR}/src/tx_main.cpp")
    siw917_generate_mavlink_backpack_source(
        "${ELRS_MAIN_SOURCE}"
        ELRS_MAIN_SOURCE
    )
    set(ELRS_COMMON_SOURCE "${ELRS_UPSTREAM_DIR}/src/common.cpp")
    set(ELRS_RXTX_COMMON_SOURCE "${ELRS_UPSTREAM_DIR}/src/rxtx_common.cpp")
    set(ELRS_LR1121_SOURCE "${ELRS_UPSTREAM_DIR}/lib/LR1121Driver/LR1121.cpp")
    siw917_generate_lr1121_config_source(
        "${ELRS_LR1121_SOURCE}"
        ELRS_LR1121_SOURCE
    )
    set(ELRS_HANDSET_SOURCE "${ELRS_UPSTREAM_DIR}/lib/Handset/CRSFHandset.cpp")
    set(ELRS_TX_MODULE_PARAMETERS_SOURCE
        "${ELRS_UPSTREAM_DIR}/lib/tx-crsf/TXModuleParameters.cpp")
    siw917_generate_internal_backpack_parameters_source(
        "${ELRS_TX_MODULE_PARAMETERS_SOURCE}"
        ELRS_TX_MODULE_PARAMETERS_SOURCE
    )
    if(SIW917_ELRS_CRSF_BENCH_2WIRE)
        siw917_generate_two_wire_handset_source(
            "${ELRS_HANDSET_SOURCE}"
            ELRS_HANDSET_SOURCE
        )
    endif()
    set(ELRS_DEVICE_SOURCE "${ELRS_UPSTREAM_DIR}/lib/DEVICE/device.cpp")
    set(ELRS_TX_UPSTREAM_EXTRA_SOURCES
        "${ELRS_UPSTREAM_DIR}/src/dynpower.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/ADC/devADC.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/BUTTON/devButton.cpp"
        ${ELRS_HANDSET_SOURCE}
        "${ELRS_UPSTREAM_DIR}/lib/LED/devLED.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/MAVLink/MAVLink.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/MAVLink/ardupilot_custom_telemetry.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/MSP/msp.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/POWERMGNT/POWERMGNT.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/tx-crsf/devTXLUA.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/tx-crsf/TXModuleEndpoint.cpp"
        ${ELRS_TX_MODULE_PARAMETERS_SOURCE}
        # SiW917 copy: upstream behaviour plus the queuePayload/takeQueuedPayload
        # methods the mLRS overlay consumes (upstream lacks them -> link error).
        "../src/elrs_cpp/lib/tx-crsf/TXOTAConnector.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/tx-crsf/TXUSBConnector.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/VTX/devVTX.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/elrs_eeprom/elrs_eeprom.cpp"
        "../src/elrs_cpp/hal/siw917_upstream_devices.cpp"
        "../src/elrs_cpp/hal/siw917_mavlink_backpack.cpp"
        "../src/elrs_cpp/hal/siw917_upstream_tx_wrapper.cpp"
    )
    if(SIW917_ELRS_TX_PC_BENCH)
        list(APPEND ELRS_TX_UPSTREAM_EXTRA_SOURCES
            "../src/elrs_cpp/hal/siw917_upstream_bench_handset.cpp"
        )
    else()
        list(APPEND ELRS_TX_UPSTREAM_EXTRA_SOURCES
            "${ELRS_UPSTREAM_DIR}/lib/Handset/devHandset.cpp"
        )
    endif()
elseif(SIW917_ELRS_TARGET_TX)
    set(ELRS_MAIN_SOURCE "../src/elrs_cpp/elrs_tx_main.cpp")
    set(ELRS_COMMON_SOURCE "../src/elrs_cpp/common.cpp")
    set(ELRS_LR1121_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../src/elrs_cpp/lib/LR1121Driver/LR1121.cpp")
    set(ELRS_DEVICE_SOURCE "../src/elrs_cpp/hal/device.cpp")
else()
    set(ELRS_MAIN_SOURCE "../src/elrs_cpp/elrs_main.cpp")
    set(ELRS_COMMON_SOURCE "../src/elrs_cpp/common.cpp")
    set(ELRS_LR1121_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../src/elrs_cpp/lib/LR1121Driver/LR1121.cpp")
    set(ELRS_DEVICE_SOURCE "../src/elrs_cpp/hal/device.cpp")
endif()

set(ELRS_PLATFORM_SOURCES
    "../src/elrs_cpp/hal/Arduino.cpp"
    "../src/elrs_cpp/hal/SPIEx.cpp"
    "../src/elrs_cpp/hal/hwTimer.cpp"
    "../src/elrs_cpp/hal/LR1121_hal.cpp"
    "../src/elrs_cpp/hal/elrs_task_wakeup.cpp"
    "../src/siw917_mavlink_wifi.c"
    "../src/mlrs_ota/mlrs_ota.cpp"
    "../src/siw917_fhss_wide.cpp"
    "../src/mlrs_ota/mlrs_aes_gcm.cpp"
    "../src/mlrs_ota/mlrs_mavlinkx.cpp"
    ${ELRS_MAIN_SOURCE}
    ${ELRS_RXTX_COMMON_SOURCE}
    ${ELRS_COMMON_SOURCE}
    ${ELRS_TX_UPSTREAM_EXTRA_SOURCES}
    # CT-based hardware timer (C implementation wrapped by hwTimer.cpp)
    "../src/hw_timer.c"
    # Hardware timer test suite
    "../src/hw_timer_test.c"
)

if(SIW917_ELRS_TARGET_TX)
    list(APPEND ELRS_PLATFORM_SOURCES "../src/mlrs_ota/mlrs_mbridge.cpp")
    list(APPEND ELRS_PLATFORM_SOURCES "../src/mlrs_ota/mlrs_tx_mav_component.cpp")
    list(APPEND ELRS_PLATFORM_SOURCES "../src/mlrs_ota/mlrs_bind.cpp")
endif()

# ELRS C++ library sources from our elrs_cpp folder.
# The upstream TX canary replaces TX scheduler/device sources with official
# ExpressLRS sources and keeps only the SiW917 HAL/shims local.
set(ELRS_CPP_LIB_DIR "../src/elrs_cpp/lib")
if(SIW917_ELRS_TARGET_TX AND SIW917_ELRS_USE_UPSTREAM_TX_MAIN)
    set(ELRS_PROTOCOL_LIB_DIR "${ELRS_UPSTREAM_DIR}/lib")
    set(ELRS_CONFIG_SOURCE "${ELRS_UPSTREAM_DIR}/lib/CONFIG/config.cpp")
    siw917_generate_bindphrase_config_source(
        "${ELRS_CONFIG_SOURCE}"
        ELRS_CONFIG_SOURCE
    )
    set(ELRS_OPTIONS_SOURCE "${ELRS_CPP_LIB_DIR}/OPTIONS/options.cpp")
    set(ELRS_CRSF_RXTX_ENDPOINT_SOURCE "${ELRS_UPSTREAM_DIR}/lib/CrsfProtocol/RxTxEndpoint.cpp")
else()
    set(ELRS_PROTOCOL_LIB_DIR "${ELRS_CPP_LIB_DIR}")
    set(ELRS_CONFIG_SOURCE "")
    set(ELRS_OPTIONS_SOURCE "${ELRS_CPP_LIB_DIR}/OPTIONS/options.cpp")
    set(ELRS_CRSF_RXTX_ENDPOINT_SOURCE "")
endif()

set(ELRS_CPP_SOURCES
    # CRC
    "${ELRS_PROTOCOL_LIB_DIR}/CRC/crc.cpp"
    # FHSS
    "${ELRS_PROTOCOL_LIB_DIR}/FHSS/FHSS.cpp"
    "${ELRS_PROTOCOL_LIB_DIR}/FHSS/random.cpp"
    # OTA
    "${ELRS_PROTOCOL_LIB_DIR}/OTA/OTA.cpp"
    # LR1121 driver core. The upstream TX canary uses official LR1121.cpp
    # with the SiW917 LR1121_hal.cpp underneath.
    ${ELRS_LR1121_SOURCE}
    # OPTIONS
    ${ELRS_OPTIONS_SOURCE}
    ${ELRS_CONFIG_SOURCE}
    # FEC - Forward Error Correction (Hamming codes)
    "${ELRS_PROTOCOL_LIB_DIR}/FEC/FEC.cpp"
    "${ELRS_PROTOCOL_LIB_DIR}/FEC/hamming.cpp"
    # Device framework/stubs
    ${ELRS_DEVICE_SOURCE}
    # StubbornSender (for telemetry TX)
    "${ELRS_PROTOCOL_LIB_DIR}/StubbornSender/stubborn_sender.cpp"
    # StubbornReceiver (for telemetry RX / downlink data)
    "${ELRS_PROTOCOL_LIB_DIR}/StubbornReceiver/stubborn_receiver.cpp"
    # CRSF routing and RX Lua parameters
    "${ELRS_PROTOCOL_LIB_DIR}/CrsfProtocol/CRSFConnector.cpp"
    "${ELRS_PROTOCOL_LIB_DIR}/CrsfProtocol/CRSFRouter.cpp"
    "${ELRS_PROTOCOL_LIB_DIR}/CrsfProtocol/CRSFEndpoint.cpp"
    "${ELRS_PROTOCOL_LIB_DIR}/CrsfProtocol/CRSFParser.cpp"
    ${ELRS_CRSF_RXTX_ENDPOINT_SOURCE}
)

if(SIW917_ELRS_TARGET_TX AND NOT SIW917_ELRS_USE_UPSTREAM_TX_MAIN)
    list(APPEND ELRS_CPP_SOURCES
    "${ELRS_CPP_LIB_DIR}/Handset/CRSFHandset.cpp"
    "${ELRS_CPP_LIB_DIR}/tx-crsf/TXOTAConnector.cpp"
    "${ELRS_CPP_LIB_DIR}/tx-crsf/TXModuleEndpoint.cpp"
    "${ELRS_CPP_LIB_DIR}/tx-crsf/TXModuleParameters.cpp"
    )
elseif(NOT SIW917_ELRS_TARGET_TX)
    list(APPEND ELRS_CPP_SOURCES
    "${ELRS_CPP_LIB_DIR}/rx-crsf/RXOTAConnector.cpp"
    "${ELRS_CPP_LIB_DIR}/rx-crsf/SiW917RXEndpoint.cpp"
    )
endif()

#=============================================================================
# LR2021 radio layer and board profile (swaps only the radio stack)
#=============================================================================
set(SIW917_LR2021_RADIO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src/lr2021_radio")
if(SIW917_BOARD_IS_GEMINI)
    if(NOT SIW917_ELRS_RADIO_LR2021)
        message(FATAL_ERROR "SIW917_BOARD=${SIW917_BOARD} needs SIW917_ELRS_RADIO_LR2021=ON")
    endif()
    target_compile_definitions(slc PUBLIC SIW917_BOARD_GEMINI_B0=1)
    if(SIW917_BOARD STREQUAL "gemini_qfn")
        target_compile_definitions(slc PUBLIC SIW917_BOARD_GEMINI_QFN=1)
    endif()
    if(SIW917_BOARD STREQUAL "gemini_wio")
        # Each Wio-LR2021 powers its own TCXO from VTCXO at 3.0 V (tune 6);
        # without it the radios have no clock.
        if(NOT ELRS_LR2021_EXTERNAL_TCXO OR NOT ELRS_LR2021_TCXO_VTUNE STREQUAL "6")
            message(FATAL_ERROR "gemini_wio needs ELRS_LR2021_EXTERNAL_TCXO=ON and ELRS_LR2021_TCXO_VTUNE=6")
        endif()
        target_compile_definitions(slc PUBLIC SIW917_BOARD_GEMINI_WIO=1)
    endif()
    message(STATUS "Board profile: Gemini RX/TX (${SIW917_BOARD}; pins and topology in src/siw917_board.h)")
elseif(NOT SIW917_BOARD STREQUAL "devkit")
    message(FATAL_ERROR "Unknown SIW917_BOARD '${SIW917_BOARD}' (devkit, gemini_b0, gemini_qfn or gemini_wio)")
endif()
if(SIW917_ELRS_RADIO_LR2021)
    if(NOT (SIW917_ELRS_TARGET_TX AND SIW917_ELRS_USE_UPSTREAM_TX_MAIN))
        message(FATAL_ERROR "SIW917_ELRS_RADIO_LR2021 is wired for the upstream tx_main TX build only")
    endif()
    # C++ driver and HAL from the LR2021 RX line, plus the dual-radio C
    # transport; the LR1121 copies stay untouched for the LR1121 build.
    set(ELRS_LR1121_SOURCE "${SIW917_LR2021_RADIO_DIR}/LR1121.cpp")
    list(TRANSFORM ELRS_PLATFORM_SOURCES REPLACE
        "^\\.\\./src/elrs_cpp/hal/LR1121_hal\\.cpp$"
        "${SIW917_LR2021_RADIO_DIR}/LR1121_hal.cpp")
    list(TRANSFORM ELRS_CPP_SOURCES REPLACE
        "^.*/(siw917_upstream_transport|LR1121Driver)/LR1121\\.cpp$"
        "${ELRS_LR1121_SOURCE}")
    list(FIND ELRS_PLATFORM_SOURCES "${SIW917_LR2021_RADIO_DIR}/LR1121_hal.cpp" _lr2021_hal_idx)
    list(FIND ELRS_CPP_SOURCES "${ELRS_LR1121_SOURCE}" _lr2021_drv_idx)
    if(_lr2021_hal_idx EQUAL -1 OR _lr2021_drv_idx EQUAL -1)
        message(FATAL_ERROR "LR2021 radio layer: could not swap the LR1121 driver/HAL sources")
    endif()
    get_target_property(_slc_sources slc SOURCES)
    list(FILTER _slc_sources EXCLUDE REGEX "/src/lr1121_driver\\.c$")
    list(APPEND _slc_sources "${SIW917_LR2021_RADIO_DIR}/lr1121_driver.c")
    set_property(TARGET slc PROPERTY SOURCES ${_slc_sources})
    target_compile_definitions(slc PUBLIC SIW917_ELRS_RADIO_LR2021=1)
    # Upstream sources resolve quoted includes through -iquote; put the LR2021
    # driver headers (LR1121.h, LR1121Driver.h, SX12xxDriverCommon.h with the
    # 128-byte RX buffer mLRS needs) ahead of upstream's LR1121 driver.
    list(PREPEND ELRS_UPSTREAM_SOURCE_INCLUDE_DIRS "${SIW917_LR2021_RADIO_DIR}")

    # ExpressLRS FLRC rates for the LR2021, appended to this June upstream's
    # LR1121 rate table so saved rate indices keep their meaning:
    #   20..23  2.4 GHz, upstream ExpressLRS 4.2's LR2021 rows (PR #3697)
    #   24..26  sub-GHz, this firmware's own (rate enums 200..202; must match
    #           the RX's src/elrs_cpp_lr2021/include/common.h)
    # Build-only copies; the vendored upstream tree is not edited:
    #   include/        copied whole (so every "common.h" resolves to one
    #                   file), common.h: RATE_MAX 20 -> 27 for RADIO_LR1121,
    #                   and the three sub-GHz FLRC rate enums
    #   common.cpp      seven FLRC rows in each LR1121 table
    #   TXModuleParameters.cpp  the seven FLRC names in the packet-rate menu
    set(_flrc_out "${CMAKE_CURRENT_BINARY_DIR}/siw917_lr2021_flrc")
    file(REMOVE_RECURSE "${_flrc_out}/include")
    file(MAKE_DIRECTORY "${_flrc_out}")
    file(COPY "${ELRS_UPSTREAM_DIR}/include" DESTINATION "${_flrc_out}")
    file(GLOB _flrc_inc_files "${ELRS_UPSTREAM_DIR}/include/*")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_flrc_inc_files})
    file(READ "${_flrc_out}/include/common.h" _flrc_text)
    string(REGEX MATCHALL "#define RATE_MAX 20" _flrc_hits "${_flrc_text}")
    list(LENGTH _flrc_hits _flrc_n)
    if(NOT _flrc_n EQUAL 1)
        message(FATAL_ERROR "LR2021 FLRC: RATE_MAX patch no longer matches ${ELRS_UPSTREAM_DIR}/include/common.h")
    endif()
    string(REPLACE "#define RATE_MAX 20" "#define RATE_MAX 29 // LR2021 FLRC and 1 MHz LoRa" _flrc_text "${_flrc_text}")
    string(REGEX MATCHALL "RATE_LORA_DUAL_150HZ," _flrc_hits "${_flrc_text}")
    list(LENGTH _flrc_hits _flrc_n)
    string(REGEX MATCH "RATE_LORA_DUAL_150HZ,[\r\n]+} expresslrs_RFrates_e" _flrc_whole "${_flrc_text}")
    if(NOT _flrc_n EQUAL 1 OR _flrc_whole STREQUAL "")
        message(FATAL_ERROR "LR2021 FLRC: rate enum patch no longer matches ${ELRS_UPSTREAM_DIR}/include/common.h")
    endif()
    string(REGEX REPLACE "RATE_LORA_DUAL_150HZ,[\r\n]+} expresslrs_RFrates_e"
        "RATE_LORA_DUAL_150HZ,\n\n    // SiW917 custom LR2021 modes\n    RATE_FLRC_900_500HZ = 200,\n    RATE_FLRC_900_333HZ_8CH,\n    RATE_FLRC_900_1000HZ,\n    RATE_LORA_900_250HZ_1MHZ = 203,\n    RATE_LORA_2G4_500HZ_1MHZ = 204,\n} expresslrs_RFrates_e"
        _flrc_text "${_flrc_text}")
    file(WRITE "${_flrc_out}/include/common.h" "${_flrc_text}")
    list(TRANSFORM ELRS_UPSTREAM_INCLUDE_DIRS REPLACE "^${ELRS_UPSTREAM_DIR}/include$" "${_flrc_out}/include")
    list(TRANSFORM ELRS_UPSTREAM_SOURCE_INCLUDE_DIRS REPLACE "^${ELRS_UPSTREAM_DIR}/include$" "${_flrc_out}/include")
    list(FIND ELRS_UPSTREAM_SOURCE_INCLUDE_DIRS "${_flrc_out}/include" _flrc_idx)
    if(_flrc_idx EQUAL -1)
        message(FATAL_ERROR "LR2021 FLRC: upstream include directory not found in the include list")
    endif()

    set(_flrc_rows "{20, RadioBandMod::Combined::FLRC_2G4, RATE_FLRC_2G4_1000HZ,     0x04, 0x07, 0x00, 32, 0x04, 0x07, 0x00, 32, TLM_RATIO_1_128, 2, 1000, OTA4_PACKET_SIZE, 1},
    {21, RadioBandMod::Combined::FLRC_2G4, RATE_FLRC_2G4_500HZ,      0x04, 0x07, 0x00, 32, 0x04, 0x07, 0x00, 32, TLM_RATIO_1_128, 2, 2000, OTA4_PACKET_SIZE, 1},
    {22, RadioBandMod::Combined::FLRC_2G4, RATE_FLRC_2G4_500HZ_DVDA, 0x04, 0x07, 0x00, 32, 0x04, 0x07, 0x00, 32, TLM_RATIO_1_128, 2, 1000, OTA4_PACKET_SIZE, 2},
    {23, RadioBandMod::Combined::FLRC_2G4, RATE_FLRC_2G4_250HZ_DVDA, 0x04, 0x07, 0x00, 32, 0x04, 0x07, 0x00, 32, TLM_RATIO_1_128, 2, 1000, OTA4_PACKET_SIZE, 4},
    // LR2021 FLRC sub-GHz (this firmware only): 260 kbps (0x07), BT 0.5 (0x05), CR 3/4 (0x01)
    {24, RadioBandMod::Combined::FLRC_900, RATE_FLRC_900_500HZ,      0x07, 0x05, 0x01, 32, 0x07, 0x05, 0x01, 32, TLM_RATIO_1_128, 2, 2000, OTA4_PACKET_SIZE, 1},
    {25, RadioBandMod::Combined::FLRC_900, RATE_FLRC_900_333HZ_8CH,  0x07, 0x05, 0x01, 32, 0x07, 0x05, 0x01, 32, TLM_RATIO_1_128, 2, 3003, OTA8_PACKET_SIZE, 1},
    // 650 kbps (0x04), BT 0.5, CR 3/4
    {26, RadioBandMod::Combined::FLRC_900, RATE_FLRC_900_1000HZ,     0x04, 0x05, 0x01, 32, 0x04, 0x05, 0x01, 32, TLM_RATIO_1_128, 2, 1000, OTA4_PACKET_SIZE, 1},
    {27, RadioBandMod::Combined::LORA_900, RATE_LORA_900_250HZ_1MHZ, 0x07, 5, 4, 8, 0x07, 5, 4, 8, TLM_RATIO_1_64, 4, 4000, OTA4_PACKET_SIZE, 1},
    {28, RadioBandMod::Combined::LORA_2G4, RATE_LORA_2G4_500HZ_1MHZ, 0x07, 5, 6, 12, 0x07, 5, 6, 12, TLM_RATIO_1_128, 4, 2000, OTA4_PACKET_SIZE, 1}")
    set(_flrc_perf "{20, -104,   389, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {21, -104,   389, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {22, -104,   389, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {23, -104,   389, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {24, -111,   812, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {25, -111,  1015, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {26, -107,   325, 2500, 2500,   3,  5000, DYNPOWER_SNR_THRESH_NONE, DYNPOWER_SNR_THRESH_NONE},
    {27, -107, 1608, 3500, 2500, 600, 5000, SNR_SCALE(1), SNR_SCALE(3.0)},
    {28, -104, 1225, 2500, 2500, 3, 5000, SNR_SCALE(5), SNR_SCALE(9.5)}")
    file(READ "${ELRS_COMMON_SOURCE}" _flrc_text)
    set(_flrc_re_cfg "(\\{19, RadioBandMod::Combined::LORA_DUAL, RATE_LORA_DUAL_100HZ_8CH,[^\n]*\\})\\};")
    set(_flrc_re_perf "(\\{19, -112,  7456,[^\n]*\\})\\};")
    # Each row must occur once. (Count a prefix without ';', which CMake
    # would treat as a list separator, then check the whole pattern.)
    foreach(_flrc_pair IN ITEMS
            "_flrc_re_cfg|{19, RadioBandMod::Combined::LORA_DUAL, RATE_LORA_DUAL_100HZ_8CH,"
            "_flrc_re_perf|{19, -112,  7456,")
        string(REPLACE "|" ";" _flrc_pair "${_flrc_pair}")
        list(GET _flrc_pair 0 _re)
        list(GET _flrc_pair 1 _flrc_prefix)
        string(REGEX MATCHALL "${_flrc_prefix}" _flrc_hits "${_flrc_text}")
        list(LENGTH _flrc_hits _flrc_n)
        string(REGEX MATCH "${${_re}}" _flrc_whole "${_flrc_text}")
        if(NOT _flrc_n EQUAL 1 OR _flrc_whole STREQUAL "")
            message(FATAL_ERROR "LR2021 FLRC: rate table patch (${_re}) no longer matches ${ELRS_COMMON_SOURCE}")
        endif()
    endforeach()
    string(REGEX REPLACE "${_flrc_re_cfg}"
        "\\1,\n    // LR2021 FLRC 2.4 GHz (upstream ExpressLRS 4.2): 650 kbps (0x04), BT 1.0 (0x07), CR 1/2 (0x00)\n    ${_flrc_rows}};"
        _flrc_text "${_flrc_text}")
    string(REGEX REPLACE "${_flrc_re_perf}" "\\1,\n    ${_flrc_perf}};" _flrc_text "${_flrc_text}")
    string(REPLACE "#include \"OTA.h\"" "#include \"OTA.h\"\n#include \"options.h\"" _flrc_text "${_flrc_text}")
    string(REPLACE "return (eRate == RATE_LORA_900_25HZ) ? RATE_MAX - 1 : 0;" "return (eRate == RATE_LORA_900_25HZ) ? 7 : 0;" _flrc_text "${_flrc_text}")
    string(REPLACE "    // Dual Band modes not supported for hardware with only a single LR1121"
        "    if (ModParams->enum_rate == RATE_LORA_900_250HZ_1MHZ && firmwareOptions.domain != 1) return false;\n    // Dual Band modes not supported for hardware with only a single LR1121"
        _flrc_text "${_flrc_text}")
    string(REGEX REPLACE "uint8_t get_elrs_HandsetRate_max\\([^\n]*\\)\n\\{[^}]*\\}[^}]*\\}"
        "uint8_t get_elrs_HandsetRate_max(uint8_t rateIndex, uint32_t minInterval)\n{\n    if (rateIndex >= RATE_MAX) rateIndex = 0;\n    const auto band = ExpressLRS_AirRateConfig[rateIndex].radio_type;\n    uint8_t fallback = rateIndex;\n    uint32_t slowest = 0;\n    for (uint8_t n = 0; n < RATE_MAX; ++n) {\n        uint8_t i = (rateIndex + n) % RATE_MAX;\n        const auto &m = ExpressLRS_AirRateConfig[i];\n        if (!RadioBandMod::isSameBand(band, m.radio_type) || !isSupportedRFRate(i)) continue;\n        uint32_t interval = m.interval * m.numOfSends;\n        if (interval >= minInterval) return i;\n        if (interval > slowest) { slowest = interval; fallback = i; }\n    }\n    return fallback;\n}"
        _flrc_text "${_flrc_text}")
    file(WRITE "${_flrc_out}/common.cpp" "${_flrc_text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ELRS_COMMON_SOURCE}")

    file(READ "${ELRS_TX_MODULE_PARAMETERS_SOURCE}" _flrc_text)
    set(_flrc_old "\"100Hz Full(-112dBm);150Hz(-112dBm);\"")
    string(FIND "${_flrc_text}" "${_flrc_old}" _flrc_pos)
    if(_flrc_pos EQUAL -1)
        message(FATAL_ERROR "LR2021 FLRC: packet-rate menu patch no longer matches ${ELRS_TX_MODULE_PARAMETERS_SOURCE}")
    endif()
    # Menu entries run from the highest rate index down, so index 26 first.
    string(REPLACE "${_flrc_old}"
        "\"500/1MHz(-104dBm);250/1MHz(-107dBm);900 F1000(-107dBm);900 F333 Full(-111dBm);900 F500(-111dBm);D250(-104dBm);D500(-104dBm);F500(-104dBm);F1000(-104dBm);100Hz Full(-112dBm);150Hz(-112dBm);\""
        _flrc_text "${_flrc_text}")
    file(WRITE "${_flrc_out}/TXModuleParameters.cpp" "${_flrc_text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ELRS_TX_MODULE_PARAMETERS_SOURCE}")

    foreach(_lst IN ITEMS ELRS_PLATFORM_SOURCES ELRS_CPP_SOURCES ELRS_TX_UPSTREAM_EXTRA_SOURCES)
        list(TRANSFORM ${_lst} REPLACE "^${ELRS_COMMON_SOURCE}$" "${_flrc_out}/common.cpp")
        list(TRANSFORM ${_lst} REPLACE "^${ELRS_TX_MODULE_PARAMETERS_SOURCE}$" "${_flrc_out}/TXModuleParameters.cpp")
    endforeach()
    set(ELRS_COMMON_SOURCE "${_flrc_out}/common.cpp")
    set(ELRS_TX_MODULE_PARAMETERS_SOURCE "${_flrc_out}/TXModuleParameters.cpp")
    list(FIND ELRS_PLATFORM_SOURCES "${ELRS_COMMON_SOURCE}" _flrc_idx)
    list(FIND ELRS_PLATFORM_SOURCES "${ELRS_TX_MODULE_PARAMETERS_SOURCE}" _flrc_idx2)
    if(_flrc_idx EQUAL -1 OR _flrc_idx2 EQUAL -1)
        message(FATAL_ERROR "LR2021 FLRC: could not swap in the patched common.cpp / TXModuleParameters.cpp")
    endif()
    message(STATUS "LR2021: ExpressLRS FLRC rates added (2.4 GHz 20..23, sub-GHz 24..26)")
    if(ELRS_LR2021_EXTERNAL_TCXO)
        if(NOT ELRS_LR2021_TCXO_STARTUP_MS MATCHES "^[1-9][0-9]*$" OR
           ELRS_LR2021_TCXO_STARTUP_MS GREATER 1000)
            message(FATAL_ERROR "TCXO startup time must be an integer from 1 to 1000 ms")
        endif()
        if(NOT ELRS_LR2021_TCXO_VTUNE MATCHES "^[0-7]$")
            message(FATAL_ERROR "ELRS_LR2021_TCXO_VTUNE must be 0..7")
        endif()
        set(_lr2021_tcxo_defs ELRS_LR2021_EXTERNAL_TCXO=1
            ELRS_LR2021_TCXO_STARTUP_MS=${ELRS_LR2021_TCXO_STARTUP_MS}
            ELRS_LR2021_TCXO_VTUNE=${ELRS_LR2021_TCXO_VTUNE})
    endif()
    message(STATUS "Radio layer: LR2021 (${SIW917_LR2021_RADIO_DIR})")
elseif(SIW917_ELRS_TARGET_TX AND SIW917_ELRS_USE_UPSTREAM_TX_MAIN)
    # Upstream LR1121 driver headers with 128-byte RX buffers (mLRS frames are
    # 99 bytes; upstream's 32/16 overflowed on every mLRS packet). The local
    # src/elrs_cpp/lib/SX12xxDriverCommon.h matches, so every object agrees
    # on the driver layout.
    list(PREPEND ELRS_UPSTREAM_SOURCE_INCLUDE_DIRS
        "${CMAKE_CURRENT_SOURCE_DIR}/../src/elrs_cpp/hal/upstream_lr1121_mlrs")
endif()

#=============================================================================
# Main executable
#=============================================================================

add_executable(wifi_gspi_merged
    # SiW917 platform layer
    ${ELRS_PLATFORM_SOURCES}
    # ELRS C++ libraries (upstream)
    ${ELRS_CPP_SOURCES}
)

#=============================================================================
# Include directories for ELRS
#=============================================================================

# mLRS key provisioning page (served by wifi_http_test.c's server)
target_sources(wifi_gspi_merged PRIVATE "../src/mlrs_key_web.c")
# Chip-locked key storage, called from elrs_config.c (slc target)
target_sources(slc PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src/mlrs_key_store.c")
# Board RF switch and NWP sleep clock for Wi-Fi/BLE (slc target, like the callers)
target_sources(slc PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src/siw917_wifi_config.c")
# Project sources the slcp does not list. They used to be hand-added to the
# generated wifi_gspi_merged.cmake, which slc rewrites on every generation.
target_sources(slc PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../src/crsf_serial.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/../src/dio1_hp_gpio_test.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/../src/lr1121_rx_test.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/../src/lr1121_tcxo_test.c"
)

# Get the include directories from slc and apply them to our executable
# This is needed because C++ source files need SDK headers during compilation
get_target_property(SLC_INCLUDE_DIRS slc INTERFACE_INCLUDE_DIRECTORIES)
if(SLC_INCLUDE_DIRS)
    target_include_directories(wifi_gspi_merged PUBLIC ${SLC_INCLUDE_DIRS})
endif()

# gspi_example.c and other generated C sources are built via the managed `slc`
# target, so they need the same role define as the ELRS executable.
if(SIW917_ELRS_TARGET_TX)
    target_compile_definitions(slc PUBLIC
        SIW917_ELRS_TARGET_TX=1
    )
    if(SIW917_ELRS_CRSF_BENCH_2WIRE)
        target_compile_definitions(slc PUBLIC
            SIW917_ELRS_CRSF_BENCH_2WIRE=1
        )
    endif()
    if(SIW917_ELRS_TX_PC_BENCH)
        target_compile_definitions(slc PUBLIC
            SIW917_ELRS_TX_PC_BENCH=1
            SLI_SI91X_MCU_INTR_BASED_RX_ON_UART=1
        )
    endif()
    if(SIW917_CRSF_RADIO_RETURN_DIAG)
        target_compile_definitions(slc PUBLIC
            SIW917_CRSF_RADIO_RETURN_DIAG=1
        )
    endif()
    if(SIW917_ELRS_EVENT_COUNTERS)
        target_compile_definitions(slc PUBLIC
            SIW917_ELRS_EVENT_COUNTERS=1
            SIW917_ELRS_ISR_STATS_DIAG=1
            SIW917_ELRS_RAW_GSPI_STATS_DIAG=1
        )
    endif()
endif()

if(SIW917_ELRS_RADIO_LR2021)
    target_include_directories(wifi_gspi_merged BEFORE PUBLIC "${SIW917_LR2021_RADIO_DIR}")
    target_compile_definitions(wifi_gspi_merged PRIVATE ${_lr2021_tcxo_defs})
endif()

target_include_directories(wifi_gspi_merged PUBLIC
    # Our SiW917 platform headers (must come FIRST to override upstream)
    "../src"
    "../src/mlrs_ota"
    "../src/elrs_cpp/hal"
    "../src/elrs_cpp/include"
    "../src/elrs_cpp/lib/CRC"
    "../src/elrs_cpp/lib/FHSS"
    "../src/elrs_cpp/lib/OTA"
    "../src/elrs_cpp/lib/LR1121Driver"
    "../src/elrs_cpp/lib/SX12xxDriverCommon"
    "../src/elrs_cpp/lib/CrsfProtocol"
    "../src/elrs_cpp/lib/Handset"
    "../src/elrs_cpp/lib/tx-crsf"
    "../src/elrs_cpp/lib/rx-crsf"
    "../src/elrs_cpp/lib/TelemetryProtocol"
    "../src/elrs_cpp/lib/LQCALC"
    "../src/elrs_cpp/lib/PFD"
    "../src/elrs_cpp/lib/FIFO"
    "../src/elrs_cpp/lib/LowPassFilter"
    "../src/elrs_cpp/lib/OPTIONS"
    "../src/elrs_cpp/lib/FEC"
    "../src/elrs_cpp/lib/StubbornSender"
    "../src/elrs_cpp/lib/StubbornReceiver"
    
    # Upstream ELRS include directories (for missing headers)
    ${ELRS_UPSTREAM_INCLUDE_DIRS}
)

if(SIW917_ELRS_TARGET_TX AND SIW917_ELRS_USE_UPSTREAM_TX_MAIN)
    target_include_directories(wifi_gspi_merged BEFORE PUBLIC
        "${ELRS_UPSTREAM_DIR}/lib/Handset"
    )
    set(ELRS_UPSTREAM_SOURCE_INCLUDE_OPTIONS "")
    # The overlay and upstream scheduler must agree on CRSF object layouts,
    # while the actual timer and queued connector remain SiW917-owned.
    set(_siw917_queue_headers "${CMAKE_CURRENT_BINARY_DIR}/siw917_queue_headers")
    file(MAKE_DIRECTORY "${_siw917_queue_headers}")
    configure_file("../src/elrs_cpp/lib/tx-crsf/TXOTAConnector.h"
        "${_siw917_queue_headers}/TXOTAConnector.h" COPYONLY)
    list(APPEND ELRS_UPSTREAM_SOURCE_INCLUDE_OPTIONS -iquote "${_siw917_queue_headers}")
    foreach(dir IN LISTS ELRS_UPSTREAM_SOURCE_INCLUDE_DIRS)
        list(APPEND ELRS_UPSTREAM_SOURCE_INCLUDE_OPTIONS -iquote "${dir}")
    endforeach()
    list(APPEND ELRS_UPSTREAM_SOURCE_INCLUDE_OPTIONS
        -include "${CMAKE_CURRENT_SOURCE_DIR}/../src/elrs_cpp/hal/siw917_upstream_target.h"
        -Wno-error=extra
        -Wno-error=implicit-fallthrough
        -Wno-error=missing-field-initializers
        -Wno-error=sign-compare
        -Wno-error=type-limits
    )
    set_property(SOURCE
        "${ELRS_MAIN_SOURCE}"
        "${ELRS_COMMON_SOURCE}"
        "${ELRS_RXTX_COMMON_SOURCE}"
        "${ELRS_LR1121_SOURCE}"
        "${ELRS_DEVICE_SOURCE}"
        ${ELRS_TX_UPSTREAM_EXTRA_SOURCES}
        ${ELRS_CPP_SOURCES}
        "../src/mlrs_ota/mlrs_mbridge.cpp"
        "../src/siw917_fhss_wide.cpp"
        APPEND PROPERTY COMPILE_OPTIONS ${ELRS_UPSTREAM_SOURCE_INCLUDE_OPTIONS}
    )
    set_property(SOURCE "../src/mlrs_ota/mlrs_ota.cpp" "../src/mlrs_ota/mlrs_bind.cpp"
        APPEND PROPERTY COMPILE_OPTIONS
        -iquote "${CMAKE_CURRENT_SOURCE_DIR}/../src/elrs_cpp/hal"
        ${ELRS_UPSTREAM_SOURCE_INCLUDE_OPTIONS}
    )
    set_property(SOURCE
        "${ELRS_UPSTREAM_DIR}/lib/MAVLink/MAVLink.cpp"
        "${ELRS_UPSTREAM_DIR}/lib/MAVLink/ardupilot_custom_telemetry.cpp"
        APPEND PROPERTY COMPILE_OPTIONS
            -include ctime
            -Wno-error=address-of-packed-member
    )
endif()

#=============================================================================
# Compile definitions
#=============================================================================

target_compile_definitions(wifi_gspi_merged PUBLIC
    # Platform identification - don't redefine if already set
    # PLATFORM_SIW917=1  # Set in targets.h with guards
    # TARGET_RX=1        # Set in targets.h with guards
    
    # Radio type - LR1121 dual-band
    # RADIO_LR1121=1     # Set in hardware.h with guards
    
    # Regulatory domain (can be overridden)
    # Regulatory_Domain_FCC_915=1  # Set in hardware.h with guards
    
    # Debug logging
    # DEBUG_LOG=1        # Set in hardware.h with guards
)

if(SIW917_ELRS_TARGET_TX)
    target_compile_definitions(wifi_gspi_merged PUBLIC
        SIW917_ELRS_TARGET_TX=1
    )
    if(SIW917_ELRS_USE_UPSTREAM_TX_MAIN)
        target_compile_definitions(wifi_gspi_merged PUBLIC
            SIW917_ELRS_USE_UPSTREAM_TX_MAIN=1
            TARGET_TX=1
            PLATFORM_SIW917=1
            RADIO_LR1121=1
            Regulatory_Domain_FCC_915=1
            IRAM_ATTR=
        )
    endif()
    if(SIW917_ELRS_CRSF_BENCH_2WIRE)
        target_compile_definitions(wifi_gspi_merged PUBLIC
            SIW917_ELRS_CRSF_BENCH_2WIRE=1
        )
    endif()
    if(SIW917_ELRS_TX_PC_BENCH)
        target_compile_definitions(wifi_gspi_merged PUBLIC
            SIW917_ELRS_TX_PC_BENCH=1
            SLI_SI91X_MCU_INTR_BASED_RX_ON_UART=1
        )
    endif()
    if(SIW917_CRSF_RADIO_RETURN_DIAG)
        target_compile_definitions(wifi_gspi_merged PUBLIC
            SIW917_CRSF_RADIO_RETURN_DIAG=1
        )
    endif()
    if(SIW917_ELRS_EVENT_COUNTERS)
        target_compile_definitions(wifi_gspi_merged PUBLIC
            SIW917_ELRS_EVENT_COUNTERS=1
            SIW917_ELRS_TX_RF_STATS_DIAG=1
            SIW917_ELRS_DIO_STATS_DIAG=1
            SIW917_ELRS_ISR_STATS_DIAG=1
            SIW917_ELRS_RAW_GSPI_STATS_DIAG=1
        )
    endif()
endif()

#=============================================================================
# Compile options
#=============================================================================

target_compile_options(wifi_gspi_merged PUBLIC
    # C++ specific flags (already defined in slc but ensure they apply)
    $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
    # Suppress some warnings from upstream ELRS code
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-unused-variable>
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-unused-parameter>
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-ignored-qualifiers>
    # Don't treat warnings as errors for ELRS code
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-error>
)

target_link_options(wifi_gspi_merged PUBLIC
    # No additional link options needed
)

# Link with the content defined in the SLC project
# Using PUBLIC so our C++ files get the include directories from slc
target_link_libraries(wifi_gspi_merged PUBLIC
    slc
)

if(SIW917_ELRS_TARGET_TX AND SIW917_ELRS_USE_UPSTREAM_TX_MAIN)
    target_link_libraries(wifi_gspi_merged PUBLIC
        stdc++
    )
endif()

# Include managed project content if available
include(wifi_gspi_merged_project.cmake OPTIONAL RESULT_VARIABLE managed_project)
if(managed_project)
    message(STATUS "Using managed project content from ${managed_project}")
endif()

# Force the gcc linker command
set_target_properties(wifi_gspi_merged PROPERTIES LINKER_LANGUAGE C)

# Create .bin, .hex and .s37 artifacts after building the project
add_custom_command(TARGET wifi_gspi_merged
    POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} ${OBJCOPY_SREC_CMD} "$<TARGET_FILE:wifi_gspi_merged>" "$<TARGET_FILE_DIR:wifi_gspi_merged>/$<TARGET_FILE_BASE_NAME:wifi_gspi_merged>.s37"
    COMMAND ${CMAKE_OBJCOPY} ${OBJCOPY_IHEX_CMD} "$<TARGET_FILE:wifi_gspi_merged>" "$<TARGET_FILE_DIR:wifi_gspi_merged>/$<TARGET_FILE_BASE_NAME:wifi_gspi_merged>.hex"
    COMMAND ${CMAKE_OBJCOPY} ${OBJCOPY_BIN_CMD}  "$<TARGET_FILE:wifi_gspi_merged>" "$<TARGET_FILE_DIR:wifi_gspi_merged>/$<TARGET_FILE_BASE_NAME:wifi_gspi_merged>.bin" 
)

# Run post-build pipeline to perform additional post-processing
if(post_build_command)
add_custom_command(TARGET wifi_gspi_merged
    POST_BUILD
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/..
    COMMAND ${post_build_command}
)
endif()
