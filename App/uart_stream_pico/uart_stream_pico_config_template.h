/**
 * @file uart_stream_pico_config_template.h
 *
 * USAGE TEMPLATE for the uart_stream_pico module.
 *
 * DO NOT #include THIS FILE. To adopt the module:
 *   1. Copy this file into the application's include directory (e.g. App/Inc/).
 *   2. Rename the copy to "uart_stream_pico_config.h".
 *   3. Adjust the values below.
 *
 * The module includes "uart_stream_pico_config.h" by name, so that file must be
 * on the application's include path. App/uart_stream_pico/ itself is shared
 * between projects and is not edited.
 */

#ifndef UART_STREAM_PICO_CONFIG_TEMPLATE_H
#define UART_STREAM_PICO_CONFIG_TEMPLATE_H

//------------------------------------------------------------------------------
// Timeouts, milliseconds
//------------------------------------------------------------------------------
// UART_STREAM_FLUSH_DRAIN_TIMEOUT_MS is the MINIMUM used by
// v_uart_stream_tx_flush(). That call works out how long the queued bytes need
// at the actual baud rate, so this does not have to be raised for slow links.
//
// UART_STREAM_TX_BLOCK_TIMEOUT_MS is a suggested deadline for callers of the
// blocking transmit functions. The module does not use it itself.

#define UART_STREAM_FLUSH_DRAIN_TIMEOUT_MS  50U
#define UART_STREAM_TX_BLOCK_TIMEOUT_MS     100U

//------------------------------------------------------------------------------
// DMA version only (ignored by the interrupt version)
//------------------------------------------------------------------------------
// UART_STREAM_PICO_DMA_IRQ_INDEX: DMA interrupt line, 0 or 1. The handler is
// installed as shared. Example code often takes DMA_IRQ_0 exclusively, hence 1.
//
// UART_STREAM_PICO_DMA_RX_COUNT: bytes received before the receive channel is
// restarted. At most 0x0FFFFFFF on the RP2350. A test build can set it low to
// exercise the restart.

#ifndef UART_STREAM_PICO_DMA_IRQ_INDEX
#define UART_STREAM_PICO_DMA_IRQ_INDEX      1
#endif

#ifndef UART_STREAM_PICO_DMA_RX_COUNT
#define UART_STREAM_PICO_DMA_RX_COUNT       0x08000000U
#endif

#endif // UART_STREAM_PICO_CONFIG_TEMPLATE_H
