/**
 * @file uart_stream_pico_config.h
 *
 * This project's settings for the uart_stream_pico module. Each value is
 * described in App/uart_stream_pico/uart_stream_pico_config_template.h.
 */

#ifndef UART_STREAM_PICO_CONFIG_H
#define UART_STREAM_PICO_CONFIG_H

#define UART_STREAM_FLUSH_DRAIN_TIMEOUT_MS  50U
#define UART_STREAM_TX_BLOCK_TIMEOUT_MS     100U

#ifndef UART_STREAM_PICO_DMA_IRQ_INDEX
#define UART_STREAM_PICO_DMA_IRQ_INDEX      1
#endif

#ifndef UART_STREAM_PICO_DMA_RX_COUNT
#define UART_STREAM_PICO_DMA_RX_COUNT       0x08000000U
#endif

#endif // UART_STREAM_PICO_CONFIG_H
