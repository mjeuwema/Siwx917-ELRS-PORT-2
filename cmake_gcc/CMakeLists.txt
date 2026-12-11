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

# Board profile (pins and topology in src/siw917_board.h). It also picks the
# SDK project: the dev kit's (SIWG917Y111MGABA on BRD2708A, generated in the
# repo root) or Gemini B0's (SIWG917M111MGTBA on BRD4338A with the external
# 32 kHz oscillator, generated in gemini_b0/ by tools/gen_gemini_slc.py).
set(SIW917_BOARD "devkit" CACHE STRING
    "Target board: devkit (SiW917 kit + radio modules) gemini_b0 (Gemini RX/TX B0, Veda module) gemini_qfn (Gemini RX/TX, bare QFN) or gemini_wio (Wio/Veda prototype)")
set_property(CACHE SIW917_BOARD PROPERTY STRINGS devkit gemini_b0 gemini_qfn gemini_wio)

# Include the definition of the slc target, which contains the content of the
# SLC project for the selected board.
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

# Keep the flight-controller CRSF/MAVLink serial path off the byte-IRQ path.
# The SiW917 USART0 CMSIS driver enables UDMA resources from this definition.
target_compile_definitions(slc PUBLIC
    SL_USART0_DMA_CONFIG_ENABLE=1
)

# Standalone BLE probe support. This is intentionally wired as a branch-local
# experiment and does not alter the WiFi HTTP server flow.
# WiSeConnect 4.1.2 (the package folder name comes from slt; see
# wifi_gspi_merged.cmake for the same path).
set(WISECONNECT3_SDK_DIR "${SDK_PATH}/../../wisec38f6bd2d4243a/p")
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
# Board profile (see src/siw917_board.h; SIW917_BOARD is set at the top)
#=============================================================================
if(ELRS_CPP_DIR MATCHES "elrs_cpp_lr2021/?$")
    # The shared C transport (src/lr1121_driver.c) must use LR20xx opcodes,
    # e.g. SetRx 0x020C instead of LR1121's 0x0209.
    target_compile_definitions(slc PUBLIC SIW917_ELRS_RADIO_LR2021=1)
endif()
if(SIW917_BOARD_IS_GEMINI)
    # PUBLIC on slc reaches both the SDK/C objects and the C++ executable, so
    # the C radio helper and the C++ driver agree on the radio topology.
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
endif()

set(SIW917_BLE_SDK_SOURCES
    "${WISECONNECT3_SDK_DIR}/components/device/silabs/si91x/wireless/ble/src/rsi_ble_gap_apis.c"
    "${WISECONNECT3_SDK_DIR}/components/device/silabs/si91x/wireless/ble/src/rsi_ble_gatt_apis.c"
    "${WISECONNECT3_SDK_DIR}/components/device/silabs/si91x/wireless/ble/src/rsi_bt_ble.c"
    "${WISECONNECT3_SDK_DIR}/components/device/silabs/si91x/wireless/ble/src/rsi_bt_common_apis.c"
    "${WISECONNECT3_SDK_DIR}/components/device/silabs/si91x/wireless/ble/src/rsi_common_apis.c"
    "${WISECONNECT3_SDK_DIR}/components/device/silabs/si91x/wireless/ble/src/rsi_utils.c"
    "${WISECONNECT3_SDK_DIR}/components/device/silabs/si91x/wireless/ble/src/sl_si91x_ble.c"
)
target_sources(slc PRIVATE ${SIW917_BLE_SDK_SOURCES})
target_compile_definitions(slc PUBLIC
    SLI_SI91X_ENABLE_BLE=1
    SL_SI91X_ENABLE_LITTLE_ENDIAN=1
)
set_source_files_properties(${SIW917_BLE_SDK_SOURCES}
    PROPERTIES
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/../src/ble_sdk_compat.h"
)
target_include_directories(slc BEFORE PUBLIC
    "${WISECONNECT3_SDK_DIR}/components/device/silabs/si91x/wireless/ble/inc"
)

#=============================================================================
# ELRS C++ Platform Abstraction Layer for SiW917
#=============================================================================

set(ELRS_CPP_DIR "../src/elrs_cpp" CACHE STRING
    "ELRS C++ source folder, relative to cmake_gcc")
message(STATUS "ELRS C++ source folder: ${ELRS_CPP_DIR}")

# SiW917 platform abstraction files (Arduino compatibility layer)
# Default uses elrs_cpp; alternate presets can select another copied tree.
set(ELRS_PLATFORM_SOURCES
    "${ELRS_CPP_DIR}/hal/Arduino.cpp"
    "${ELRS_CPP_DIR}/hal/SPIEx.cpp"
    "${ELRS_CPP_DIR}/hal/hwTimer.cpp"
    "${ELRS_CPP_DIR}/hal/LR1121_hal.cpp"
    "${ELRS_CPP_DIR}/hal/elrs_task_wakeup.cpp"
    "${ELRS_CPP_DIR}/elrs_main.cpp"
    "${ELRS_CPP_DIR}/common.cpp"
    # CT-based hardware timer (C implementation wrapped by hwTimer.cpp)
    "../src/hw_timer.c"
    # Hardware timer test suite
    "../src/hw_timer_test.c"
)

# ELRS C++ library sources from our elrs_cpp folder
# These are SiW917-adapted versions of the upstream ELRS code
set(ELRS_CPP_LIB_DIR "${ELRS_CPP_DIR}/lib")

set(ELRS_CPP_SOURCES
    # CRC
    "${ELRS_CPP_LIB_DIR}/CRC/crc.cpp"
    # FHSS
    "${ELRS_CPP_LIB_DIR}/FHSS/FHSS.cpp"
    "${ELRS_CPP_LIB_DIR}/FHSS/random.cpp"
    # OTA
    "${ELRS_CPP_LIB_DIR}/OTA/OTA.cpp"
    # LR1121 Driver (our SiW917 version, NOT the upstream ESP32 version)
    "${ELRS_CPP_LIB_DIR}/LR1121Driver/LR1121.cpp"
    # OPTIONS
    "${ELRS_CPP_LIB_DIR}/OPTIONS/options.cpp"
    # FEC - Forward Error Correction (Hamming codes)
    "${ELRS_CPP_LIB_DIR}/FEC/FEC.cpp"
    "${ELRS_CPP_LIB_DIR}/FEC/hamming.cpp"
    # Device stubs
    "${ELRS_CPP_DIR}/hal/device.cpp"
    # StubbornSender (for telemetry TX)
    "${ELRS_CPP_LIB_DIR}/StubbornSender/stubborn_sender.cpp"
    # StubbornReceiver (for telemetry RX / downlink data)
    "${ELRS_CPP_LIB_DIR}/StubbornReceiver/stubborn_receiver.cpp"
    # CRSF routing and RX Lua parameters
    "${ELRS_CPP_LIB_DIR}/CrsfProtocol/CRSFConnector.cpp"
    "${ELRS_CPP_LIB_DIR}/CrsfProtocol/CRSFRouter.cpp"
    "${ELRS_CPP_LIB_DIR}/CrsfProtocol/CRSFEndpoint.cpp"
    "${ELRS_CPP_LIB_DIR}/rx-crsf/RXOTAConnector.cpp"
    "${ELRS_CPP_LIB_DIR}/rx-crsf/SiW917RXEndpoint.cpp"
)

if(SIW917_BOARD_IS_GEMINI AND NOT ELRS_CPP_DIR MATCHES "elrs_cpp_lr2021/?$")
    message(FATAL_ERROR "${SIW917_BOARD} needs ELRS_CPP_DIR=../src/elrs_cpp_lr2021")
endif()
list(APPEND ELRS_CPP_SOURCES "../src/mlrs_ota/mlrs_ota.cpp")
list(APPEND ELRS_CPP_SOURCES "../src/siw917_fhss_wide.cpp")
list(APPEND ELRS_CPP_SOURCES "../src/mlrs_ota/mlrs_aes_gcm.cpp")
list(APPEND ELRS_CPP_SOURCES "../src/mlrs_ota/mlrs_mavlinkx.cpp")
list(APPEND ELRS_CPP_SOURCES "../src/mlrs_ota/mlrs_bind.cpp")

#=============================================================================
# Main executable
#=============================================================================

add_executable(wifi_gspi_merged
    # SiW917 platform layer
    ${ELRS_PLATFORM_SOURCES}
    # ELRS C++ libraries (upstream)
    ${ELRS_CPP_SOURCES}
    "../src/ble_gatt_probe.c"
    "../src/ble_remote_id.c"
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

# Upstream ELRS source base path
set(ELRS_UPSTREAM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../ExpressLRS/src")

target_include_directories(wifi_gspi_merged PUBLIC
    # Our SiW917 platform headers (must come FIRST to override upstream)
    "../src"
    "../src/mlrs_ota"
    "${ELRS_CPP_DIR}/hal"
    "${ELRS_CPP_DIR}/include"
    "${ELRS_CPP_DIR}/lib/CRC"
    "${ELRS_CPP_DIR}/lib/FHSS"
    "${ELRS_CPP_DIR}/lib/OTA"
    "${ELRS_CPP_DIR}/lib/LR1121Driver"
    "${ELRS_CPP_DIR}/lib/SX12xxDriverCommon"
    "${ELRS_CPP_DIR}/lib/CrsfProtocol"
    "${ELRS_CPP_DIR}/lib/rx-crsf"
    "${ELRS_CPP_DIR}/lib/TelemetryProtocol"
    "${ELRS_CPP_DIR}/lib/LQCALC"
    "${ELRS_CPP_DIR}/lib/PFD"
    "${ELRS_CPP_DIR}/lib/FIFO"
    "${ELRS_CPP_DIR}/lib/LowPassFilter"
    "${ELRS_CPP_DIR}/lib/OPTIONS"
    "${ELRS_CPP_DIR}/lib/FEC"
    "${ELRS_CPP_DIR}/lib/StubbornSender"
    "${ELRS_CPP_DIR}/lib/StubbornReceiver"
    
    # Upstream ELRS include directories (for missing headers)
    "${ELRS_UPSTREAM_DIR}/include"
    "${ELRS_UPSTREAM_DIR}/lib/DEVICE"
    "${ELRS_UPSTREAM_DIR}/lib/FEC"
    "${ELRS_UPSTREAM_DIR}/lib/CrsfProtocol"
    "${ELRS_UPSTREAM_DIR}/lib/TelemetryProtocol"
    "${ELRS_UPSTREAM_DIR}/lib/LQCALC"
    "${ELRS_UPSTREAM_DIR}/lib/PFD"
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
)

#=============================================================================
# Compile definitions
#=============================================================================

set(ELRS_ENABLE_DISCONNECTED_SCAN_DIAG OFF CACHE BOOL
    "Enable ELRS disconnected scan IRQ/link diagnostic logging")
set(ELRS_ENABLE_RADIO_INIT_VERBOSE OFF CACHE BOOL
    "Enable verbose radio/DIO initialization logging")

set(ELRS_LR2021_EXTERNAL_TCXO OFF CACHE BOOL
    "Use the externally powered shared 32 MHz TCXO on the custom LR2021 board")
set(ELRS_LR2021_TCXO_STARTUP_MS "10" CACHE STRING
    "LR2021 external TCXO startup time in milliseconds (1..1000)")
set(ELRS_LR2021_TCXO_VTUNE "0" CACHE STRING
    "LR2021 VTCXO supply (SetTcxoMode tune 0..7 = 1.6..3.3 V): 0 for a separately powered TCXO, 6 (3.0 V) for Wio-LR2021")
set(ELRS_LR2021_DUAL_TCXO_COMPILE_CHECK OFF CACHE BOOL
    "Compile the dual LR2021 TCXO path; NOT a complete custom-board firmware port")
if(ELRS_LR2021_EXTERNAL_TCXO)
    if(NOT ELRS_CPP_DIR MATCHES "elrs_cpp_lr2021/?$")
        message(FATAL_ERROR "External LR2021 TCXO requires the LR2021 source tree")
    endif()
    if(NOT ELRS_LR2021_TCXO_STARTUP_MS MATCHES "^[1-9][0-9]*$" OR
       ELRS_LR2021_TCXO_STARTUP_MS GREATER 1000)
        message(FATAL_ERROR "TCXO startup time must be an integer from 1 to 1000 ms")
    endif()
    if(NOT ELRS_LR2021_TCXO_VTUNE MATCHES "^[0-7]$")
        message(FATAL_ERROR "ELRS_LR2021_TCXO_VTUNE must be 0..7")
    endif()
    target_compile_definitions(wifi_gspi_merged PRIVATE
        ELRS_LR2021_EXTERNAL_TCXO=1
        ELRS_LR2021_TCXO_STARTUP_MS=${ELRS_LR2021_TCXO_STARTUP_MS}
        ELRS_LR2021_TCXO_VTUNE=${ELRS_LR2021_TCXO_VTUNE})
endif()
if(ELRS_LR2021_DUAL_TCXO_COMPILE_CHECK)
    if(NOT ELRS_LR2021_EXTERNAL_TCXO)
        message(FATAL_ERROR "Dual TCXO compile check requires external TCXO mode")
    endif()
    # PUBLIC propagates the same radio topology into both the SDK's C objects
    # and the executable's C++ driver. Leave the normal module presets alone.
    target_compile_definitions(slc PUBLIC
        SIW917_ELRS_SINGLE_LR1121_RX=0
        SIW917_ELRS_UPSTREAM_DUAL_RADIO=1
        SIW917_ELRS_DUAL_RADIO_PROBE=0
        SIW917_ELRS_ENABLE_CROSSBAND_RATES=0
        SIW917_ELRS_DISABLE_DOWNLINK_TLM=1
        LR2021_IRQ_DIO_NUM=8)
    message(WARNING "Dual TCXO compile check only: SDK board/FEM/power port remains unfinished; do not flash this image")
endif()

set(ELRS_DIAG_COMPILE_DEFINITIONS)
if(ELRS_ENABLE_DISCONNECTED_SCAN_DIAG)
    list(APPEND ELRS_DIAG_COMPILE_DEFINITIONS
        SIW917_ELRS_DISCONNECTED_SCAN_DIAG=1
        SIW917_ELRS_RF_RATE_DIAG=1
        SIW917_ELRS_PACKET_STATS_DIAG=1
        SIW917_ELRS_ISR_STATS_DIAG=1
    )
endif()
if(ELRS_ENABLE_RADIO_INIT_VERBOSE)
    list(APPEND ELRS_DIAG_COMPILE_DEFINITIONS
        SIW917_ELRS_RADIO_INIT_VERBOSE=1
    )
endif()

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

    ${ELRS_DIAG_COMPILE_DEFINITIONS}
)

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
