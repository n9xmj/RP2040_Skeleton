/******************************************************************************
 * device_config.h
 *
 * What this application uses, and how big. Pins default to the board header's.
 ******************************************************************************/

#ifndef DEVICE_CONFIG_H
#define DEVICE_CONFIG_H

/* Console UART. */
#define DEV_CONFIG_CONSOLE_UART         uart_default
#define DEV_CONFIG_CONSOLE_TX_PIN       PICO_DEFAULT_UART_TX_PIN
#define DEV_CONFIG_CONSOLE_RX_PIN       PICO_DEFAULT_UART_RX_PIN
#define DEV_CONFIG_CONSOLE_BAUD         921600

/* Console rings, in bytes: powers of two. RX must hold a whole command line
 * (up to 511 characters) that arrives while the main loop is busy. */
#define DEV_CONFIG_CONSOLE_RX_SIZE      1024
#define DEV_CONFIG_CONSOLE_TX_SIZE      1024

#endif // DEVICE_CONFIG_H
