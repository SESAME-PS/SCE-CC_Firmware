/*
 * ds_app_config.h
 *
 * Application configuration for datastream library
 *
 * This file demonstrates how to configure the datastream library for your project
 * using the external configuration system. The library automatically includes
 * this file if named 'ds_app_config.h' and placed in your project's include path.
 * 
 * Usage:
 * 1. Copy this file to your project as 'ds_app_config.h'
 * 2. Customize the settings for your application
 * 3. Create your custom register/parameter definition files if needed
 * 4. Include datastream.h in your application - configuration is automatic!
 * 
 * See USER_INTEGRATION_GUIDE.md for detailed configuration instructions.
 */

#ifndef DS_APP_CONFIG_H_
#define DS_APP_CONFIG_H_

/****** Datastream Library Configuration ******/

// Platform selection - choose one: STM32, ESP32, RP2040, RP2350, GENERIC_PLATFORM
// Platform constants are automatically defined in ds_platforms.h
#define DS_PLATFORM STM32

// Basic datastream settings
#define DS_STATS_ENABLE    1        // Enable packet statistics
#define CRC8_ENABLE        0        // Disable CRC for TCP, enable for UDP

// Task configuration
#define DS_TCP_TASK_PRIORITY    6
#define DS_UDP_TASK_PRIORITY    6
// Task stack sizes in words: 121 (TCP) and 137 (UDP) used at the worst case,
// a register write; rule TS1 (spec task_stack_sizing)
#define DS_TCP_TASK_STACK_SIZE  192
// Test switch, 0 in a normal build. 1: the [DS] UDP stack is 128 words again, so one
// register write over UDP overflows it (test T4 of spec task_stack_sizing).
#define STACK_OVERFLOW_TEST     0
#if (STACK_OVERFLOW_TEST == 1)
#define DS_UDP_TASK_STACK_SIZE  128
#else
#define DS_UDP_TASK_STACK_SIZE  192
#endif
// Ports: the same values as the defaults of the library (include/ds_default_config.h).
// The table and the rule for all ports are in application_config.h.
#define DS_TCP_PORT             22009
#define DS_UDP_PORT             22011

// Data stream over UDP (dsStream.h). Source 1 = the ADC store (adc_stream.c).
// Spec: Documents_Tools/specs/Done/udp_streaming/udp_streaming.md
#define DS_STREAM_ENABLE        1
#define DS_STREAM_PORT          22012
#define DS_STREAM_TASK_PRIORITY 1               // below the ANA board task (2): finding F-S2, user decision 2026-12-22 (D6 was 5)
#define DS_STREAM_OPTIMIZE_O2   1               // dsStream.c with -O2 (the project builds with -O0), decision D13
#define DS_STREAM_TASK_STACK_SIZE 320            // words; 256 had 55 free (21 %) at 16 ch, full rate (S4, 2026-12-22)

// Board identification for auto-detection
#define DS_BOARD_TYPE           101             // Your custom board type
#define DS_BOARD_NAME           "SCE2-CC"       // Your board name
#include "fw_version.h"
#define DS_FIRMWARE_VERSION     FW_VERSION_CODE // Change the version in fw_version.h only
#define DS_BOARD_ID             99              // Unique board ID

/****** Custom Register/Parameter Definitions (Optional) ******/

// Define custom register and parameter files if you need application-specific definitions
// If not defined, the library uses minimal default definitions
#define DS_USER_REGISTER_DEFINITIONS    "ds_sce2_cc_registers.h"
#define DS_USER_PARAMETER_DEFINITIONS   "ds_sce2_cc_parameters.h"

// Optional: Suppress warnings about using default definitions
// #define DS_SUPPRESS_DEFAULT_WARNINGS

/****** Note: Configuration Complete ******/
// The library automatically includes ds_default_config.h which will process these settings
// No need to manually include anything else - just include "datastream.h" in your application

#endif /* DS_APP_CONFIG_H_ */