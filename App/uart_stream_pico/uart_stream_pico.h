#ifndef UART_STREAM_PICO_H_
#define UART_STREAM_PICO_H_

/**
 * @file    uart_stream_pico.h
 * @brief   Ring-buffered streaming UART driver for the RP2040 and RP2350.
 *
 * @details
 * Pico SDK counterpart of the STM32 @c uart_stream module, with the same
 * function names and behaviour. It serves UART0, UART1 or both.
 *
 * Two versions share this header. An application links exactly one:
 * - @c uart_stream_pico_irq - bytes are moved by the UART interrupt.
 * - @c uart_stream_pico_dma - bytes are moved by DMA.
 *
 * Application code is the same for both. Where they differ inside the rules
 * below, the function description says so.
 *
 * @section uart_stream_pico_use Use
 *
 * @code
 * DECLARE_UART_STREAM_STATIC_BUFFER(au8_rx, 1024);
 * DECLARE_UART_STREAM_STATIC_BUFFER(au8_tx, 1024);
 *
 * uart_init(uart0, 921600);
 * gpio_set_function(0, GPIO_FUNC_UART);
 * gpio_set_function(1, GPIO_FUNC_UART);
 * h_stream = x_uart_stream_init(uart0, sizeof(au8_rx), au8_rx, sizeof(au8_tx), au8_tx);
 * @endcode
 *
 * @warning While a UART is bound, do not use the SDK's data calls on it
 *          (@c uart_putc, @c uart_getc, @c uart_read_blocking and so on), its
 *          interrupt enables, or the SDK's own UART stdio.
 *
 * @note Use a stream only from the core that bound it, with one context
 *       transmitting and one receiving. Do not call it from an interrupt
 *       handler that can interrupt another call on the same stream.
 */

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

#include "hardware/uart.h"

#include "uart_stream_pico_config.h"    /* application's copy of the template */

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
 * Configuration fallbacks - set these in uart_stream_pico_config.h
 *============================================================================*/

/** @brief Shortest timeout (ms) used by @ref v_uart_stream_tx_flush. */
#ifndef UART_STREAM_FLUSH_DRAIN_TIMEOUT_MS
#define UART_STREAM_FLUSH_DRAIN_TIMEOUT_MS  50U
#endif

/** @brief Suggested deadline (ms) for callers of the blocking TX calls. */
#ifndef UART_STREAM_TX_BLOCK_TIMEOUT_MS
#define UART_STREAM_TX_BLOCK_TIMEOUT_MS     100U
#endif

/*==============================================================================
 * Types and buffers
 *============================================================================*/

/** @brief Number of UARTs that can be bound at once: all of them. */
#define UART_STREAM_MAX_INSTANCES           NUM_UARTS

/** @brief Smallest and largest ring size, in bytes. */
#define UART_STREAM_MIN_BUFFER_SIZE         16
#define UART_STREAM_MAX_BUFFER_SIZE         32768

/** @brief Returned by @ref x_uart_stream_init when a UART cannot be bound. */
#define UART_STREAM_HANDLE_INVALID          ((uart_stream_h_t) 0xFFU)

/** @brief Opaque handle identifying a bound UART. */
typedef uint8_t uart_stream_h_t;

/** @brief Per-UART state. Private to the module. */
typedef struct uart_stream_instance uart_stream_instance_t;

/**
 * @brief Define a static ring buffer with the size and alignment a stream needs.
 *
 * The size must be a power of two and the buffer must start on a multiple of
 * its size, because the DMA hardware wraps addresses that way. A size that does
 * not qualify stops the build.
 *
 * @param bufname Name of the array to define. It is @c static.
 * @param size    Size in bytes: a power of two, 16 to 32768.
 *
 * @note The linker may leave a gap of up to @p size - 1 bytes in front of the
 *       buffer to align it.
 */
#define DECLARE_UART_STREAM_STATIC_BUFFER(bufname, size)                      \
    static_assert(((size) >= UART_STREAM_MIN_BUFFER_SIZE)                     \
                  && ((size) <= UART_STREAM_MAX_BUFFER_SIZE)                  \
                  && (((size) & ((size) - 1)) == 0),                          \
                  #bufname ": size must be a power of two, 16 to 32768");     \
    static uint8_t bufname[(size)] __attribute__((aligned(size)))

/*==============================================================================
 * Bind / unbind
 *============================================================================*/

/**
 * @brief Bind an initialised UART for buffered streaming.
 *
 * Call @c uart_init() and set the pins first. This installs the interrupt
 * handlers it needs; nothing else has to be hooked up. Bytes received before
 * this call are discarded.
 *
 * @param p_x_uart        @c uart0 or @c uart1.
 * @param u16_rx_buf_size RX ring size in bytes: a power of two, 16 to 32768.
 * @param p_u8_rx_buf     RX storage aligned to its size (see
 *                        @ref DECLARE_UART_STREAM_STATIC_BUFFER), or @c NULL to
 *                        allocate.
 * @param u16_tx_buf_size TX ring size in bytes, same rule.
 * @param p_u8_tx_buf     TX storage, same rule, or @c NULL to allocate.
 *
 * @return A valid handle, or @ref UART_STREAM_HANDLE_INVALID if an argument is
 *         bad, the UART is not enabled or already bound, or an interrupt or DMA
 *         channel it needs is not available.
 *
 * @note Allocating takes about twice the ring size, because @c malloc() does
 *       not align. By default the SDK's @c malloc() panics when it fails
 *       (@c PICO_MALLOC_PANIC) instead of letting this return an invalid handle.
 */
uart_stream_h_t x_uart_stream_init(uart_inst_t *p_x_uart,
                                   uint16_t u16_rx_buf_size, uint8_t *p_u8_rx_buf,
                                   uint16_t u16_tx_buf_size, uint8_t *p_u8_tx_buf);

/**
 * @brief Unbind a UART and release everything the stream claimed.
 *
 * The UART stays enabled at its current baud rate. Bytes still in the rings are
 * lost; call @ref v_uart_stream_tx_flush first if they matter.
 *
 * @param h_stream Handle from @ref x_uart_stream_init.
 */
void v_uart_stream_deinit(uart_stream_h_t h_stream);

/*==============================================================================
 * Transmit
 *============================================================================*/

/**
 * @brief Queue one byte. Never blocks.
 * @param h_stream Bound handle.
 * @param u8_data  Byte to send.
 * @retval true   Queued.
 * @retval false  Ring full, or bad handle; byte dropped.
 */
bool b_uart_stream_tx_byte(uart_stream_h_t h_stream, uint8_t u8_data);

/**
 * @brief Queue one byte, waiting for space up to a deadline.
 * @param h_stream       Bound handle.
 * @param u8_data        Byte to send.
 * @param u32_timeout_ms Maximum wait.
 * @retval true   Queued.
 * @retval false  Timed out or bad handle.
 */
bool b_uart_stream_tx_byte_blocking(uart_stream_h_t h_stream,
                                    uint8_t u8_data,
                                    uint32_t u32_timeout_ms);

/**
 * @brief Queue as much of a block as fits. Never blocks.
 * @param h_stream Bound handle.
 * @param p_u8_src Source bytes.
 * @param u16_len  Bytes offered.
 * @return Bytes queued; may be fewer than @p u16_len, and may be 0.
 */
uint16_t u16_uart_stream_tx_multi(uart_stream_h_t h_stream,
                                  const uint8_t *p_u8_src, uint16_t u16_len);

/**
 * @brief Queue a whole block, waiting for space up to a deadline.
 *
 * The block may be larger than the ring. Works with interrupts masked.
 *
 * @param h_stream       Bound handle.
 * @param p_u8_src       Source bytes.
 * @param u16_len        Bytes to send.
 * @param u32_timeout_ms Maximum wait for the whole block.
 * @return Bytes queued; equals @p u16_len unless the deadline expired.
 */
uint16_t u16_uart_stream_tx_multi_blocking(uart_stream_h_t h_stream,
                                           const uint8_t *p_u8_src,
                                           uint16_t u16_len,
                                           uint32_t u32_timeout_ms);

/**
 * @brief Wait until everything queued has left the chip.
 *
 * Returns when the TX ring, the hardware FIFO and the shift register are all
 * empty, or when the timeout expires. Works with interrupts masked.
 *
 * @param h_stream             Bound handle.
 * @param u32_drain_timeout_ms Limit on the whole wait.
 *
 * @note Expiry is silent. @ref b_uart_stream_is_tx_busy tells afterwards
 *       whether everything was sent.
 */
void v_uart_stream_tx_flush_timeout(uart_stream_h_t h_stream,
                                    uint32_t u32_drain_timeout_ms);

/**
 * @brief Wait until everything queued has left the chip, however long it needs.
 *
 * As @ref v_uart_stream_tx_flush_timeout, with a limit worked out from the
 * bytes waiting and the actual baud rate. Use this before a reset or anything
 * else that must not cut a message short.
 *
 * @param h_stream Bound handle.
 */
void v_uart_stream_tx_flush(uart_stream_h_t h_stream);

/*==============================================================================
 * Receive
 *============================================================================*/

/**
 * @brief Take one received byte. Never blocks.
 * @param h_stream Bound handle.
 * @return Byte value 0..255, or -1 when nothing is buffered.
 */
int16_t i16_uart_stream_rx_byte(uart_stream_h_t h_stream);

/**
 * @brief Take up to @p u16_max_len received bytes. Never blocks.
 * @param h_stream    Bound handle.
 * @param p_u8_dest   Destination buffer.
 * @param u16_max_len Capacity of @p p_u8_dest.
 * @return Bytes copied; may be 0.
 */
uint16_t u16_uart_stream_rx_multi(uart_stream_h_t h_stream,
                                  uint8_t *p_u8_dest, uint16_t u16_max_len);

/*==============================================================================
 * Status
 *============================================================================*/

/** @brief Bytes in the TX ring. @param h_stream Bound handle. @return Byte count. */
uint16_t u16_uart_stream_tx_queue_used(uart_stream_h_t h_stream);

/** @brief Free space in the TX ring. @param h_stream Bound handle. @return Byte count. */
uint16_t u16_uart_stream_tx_queue_free(uart_stream_h_t h_stream);

/** @brief Bytes waiting to be read. @param h_stream Bound handle. @return Byte count. */
uint16_t u16_uart_stream_rx_queue_used(uart_stream_h_t h_stream);

/** @brief Free space in the RX ring. @param h_stream Bound handle. @return Byte count. */
uint16_t u16_uart_stream_rx_queue_free(uart_stream_h_t h_stream);

/**
 * @brief Line errors and receive overflows since binding.
 *
 * Any increase means something went wrong; the exact number depends on the
 * version linked. A byte received with a line error is still delivered.
 *
 * When the RX ring overflows, the interrupt version loses the newest bytes and
 * the DMA version the oldest. Reception continues by itself in both.
 *
 * @param h_stream Bound handle.
 * @return Error count.
 */
uint32_t u32_uart_stream_get_error_count(uart_stream_h_t h_stream);

/**
 * @brief Reset the error count to zero.
 *
 * An error counted in the same instant may be cleared with it.
 *
 * @param h_stream Bound handle.
 */
void v_uart_stream_clear_error_count(uart_stream_h_t h_stream);

/**
 * @brief Times this stream was serviced from an interrupt.
 *
 * A diagnostic that wraps at 2^32. The DMA version counts far fewer.
 *
 * @param h_stream Bound handle.
 * @return Service count since binding.
 */
uint32_t u32_uart_stream_get_isr_service_count(uart_stream_h_t h_stream);

/** @brief Reset the interrupt service count to zero. @param h_stream Bound handle. */
void v_uart_stream_clear_isr_service_count(uart_stream_h_t h_stream);

/**
 * @brief Test whether transmission is still in progress.
 * @param h_stream Bound handle.
 * @retval true  Bytes are in the ring, the hardware FIFO or the shift register.
 * @retval false Everything has been sent, or bad handle.
 */
bool b_uart_stream_is_tx_busy(uart_stream_h_t h_stream);

/**
 * @brief Look up an instance, for debugging only.
 * @param h_stream Handle to resolve.
 * @return Instance pointer, or @c NULL if @p h_stream is out of range.
 */
uart_stream_instance_t *p_x_uart_stream_get_instance(uart_stream_h_t h_stream);

/**
 * @brief Read the baud rate the hardware is actually running.
 *
 * Worked out from the divisor and the UART clock, so it differs slightly from
 * the rate that was requested.
 *
 * @param h_stream Handle to query.
 * @return Achieved baud rate, or 0 if @p h_stream is invalid.
 */
uint32_t u32_uart_stream_get_baud(uart_stream_h_t h_stream);

/**
 * @brief Set the baud rate; returns what the hardware achieved.
 *
 * @warning No TX drain and no RX flush. Call @ref v_uart_stream_tx_flush first
 *          if bytes are on their way out, and discard what was received around
 *          the change.
 *
 * @param h_stream Handle to retune.
 * @param u32_baud Requested rate.
 * @return Achieved rate, or 0 if the rate is unreachable or @p h_stream is
 *         invalid; the rate is then left as it was.
 */
uint32_t u32_uart_stream_set_baud(uart_stream_h_t h_stream, uint32_t u32_baud);

#ifdef __cplusplus
}
#endif

#endif /* UART_STREAM_PICO_H_ */
