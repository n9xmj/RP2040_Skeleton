/******************************************************************************
 * device_config.h
 *
 * What this application is, what it uses, and how big. Pins default to the
 * board header's (PICO_BOARD in CMakeLists.txt).
 *
 * DEBUG is defined by CMakeLists.txt in Debug builds only.
 ******************************************************************************/

#ifndef DEVICE_CONFIG_H
#define DEVICE_CONFIG_H

#include "logging_config.h"
#include "platform.h"

#define PRODUCT_NAME                    "RP2040_Skeleton"
#define FIRMWARE_VERSION                "0.1.0.0.0"
#define PLATFORM_NAME                   PICO_BOARD

#if defined(DEBUG)
#define BUILD_CONFIG                    "DEBUG"
#else
#define BUILD_CONFIG                    "RELEASE"
#endif

/* Onboard LED, on a plain GPIO. */
#define DEV_CONFIG_LED_PIN              PICO_DEFAULT_LED_PIN

/* Console UART. */
#define DEV_CONFIG_CONSOLE_UART         uart_default
#define DEV_CONFIG_CONSOLE_TX_PIN       PICO_DEFAULT_UART_TX_PIN
#define DEV_CONFIG_CONSOLE_RX_PIN       PICO_DEFAULT_UART_RX_PIN
#define DEV_CONFIG_CONSOLE_BAUD         921600

/* Console rings, in bytes: powers of two. RX must hold a whole command line
 * (ACON_LINE_MAX, 512) that arrives while the main loop is busy. */
#define DEV_CONFIG_CONSOLE_RX_SIZE      1024
#define DEV_CONFIG_CONSOLE_TX_SIZE      1024

/* Changed settings are saved this long after the last change. How much flash they
 * use, DEV_CONFIG_NVM_FLASH_SIZE, is set in CMakeLists.txt. */
#define DEV_CONFIG_NVM_COMMIT_DELAY_MS  5000

#endif // DEVICE_CONFIG_H
