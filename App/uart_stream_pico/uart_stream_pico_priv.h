#ifndef UART_STREAM_PICO_PRIV_H_
#define UART_STREAM_PICO_PRIV_H_

/**
 * @file    uart_stream_pico_priv.h
 * @brief   Instance state and the interface between the common code and the
 *          interrupt or DMA backend. Not for application use.
 */

#include "uart_stream_pico.h"

/**
 * @brief One ring buffer.
 *
 * The counts are running totals that wrap at 2^32. The size is a power of two,
 * so a total masked with (size - 1) is the buffer index, head - tail is the
 * number of bytes held, and the whole buffer is usable.
 */
typedef struct
{
    uint8_t           *p_u8_buf;    /**< Storage, aligned to its size.         */
    void              *p_v_alloc;   /**< What to free(), or NULL.              */
    uint32_t           u32_size;    /**< Bytes; a power of two.                */
    volatile uint32_t  u32_head;    /**< Total bytes put in.                   */
    volatile uint32_t  u32_tail;    /**< Total bytes taken out.                */
}
usp_ring_t;

/** @brief State used only by the DMA backend. Guard it by masking interrupts. */
typedef struct
{
    volatile uint32_t  u32_rx_base;     /**< Bytes received by finished transfers.   */
    volatile uint32_t  u32_tx_len;      /**< Length of the transfer in hand, or 0.   */
    uint8_t            u8_rx_channel;
    uint8_t            u8_tx_channel;
    volatile bool      b_running;       /**< Channels claimed and in use.            */
}
usp_dma_t;

/** @brief Per-UART state. */
struct uart_stream_instance
{
    uart_inst_t       *p_x_uart;
    usp_ring_t         x_rx;
    usp_ring_t         x_tx;
    volatile uint32_t  u32_error_count;
    volatile uint32_t  u32_isr_service_count;
    usp_dma_t          x_dma;
    uint32_t           u32_saved_ifls;      /**< UARTIFLS before binding.      */
    uint32_t           u32_saved_dmacr;     /**< UARTDMACR before binding.     */
    bool               b_active;            /**< Bound.                        */
};

/** @brief Instances, indexed by UART number. */
extern uart_stream_instance_t g_x_usp_instances[UART_STREAM_MAX_INSTANCES];

/*==============================================================================
 * Provided by the common code
 *============================================================================*/

/**
 * @brief Copy bytes out of a ring, starting at a running total.
 *
 * Does not change the ring.
 */
void v_usp_ring_copy_out(const usp_ring_t *p_x_ring, uint32_t u32_from,
                         uint8_t *p_u8_dest, uint32_t u32_len);

/*==============================================================================
 * Provided by each backend
 *============================================================================*/

/**
 * @brief Claim what the backend needs and start receiving.
 *
 * The UART, both rings and the counters are already set up.
 *
 * @retval false Something is not available. Nothing is left claimed.
 */
bool b_usp_backend_init(uart_stream_instance_t *p_x_inst);

/** @brief Stop both directions and undo @ref b_usp_backend_init. */
void v_usp_backend_deinit(uart_stream_instance_t *p_x_inst);

/**
 * @brief Move the transmit side along.
 *
 * Safe to call at any time, including with interrupts masked and when there is
 * nothing to do. Repeated calls alone must be enough to empty the ring.
 */
void v_usp_backend_tx_kick(uart_stream_instance_t *p_x_inst);

/** @brief Running total of bytes handed from the TX ring to the UART. */
uint32_t u32_usp_backend_tx_consumed(uart_stream_instance_t *p_x_inst);

/** @brief Running total of bytes received into the RX ring. */
uint32_t u32_usp_backend_rx_produced(uart_stream_instance_t *p_x_inst);

/** @brief Take up to @p u16_max_len bytes from the RX ring. */
uint16_t u16_usp_backend_rx_read(uart_stream_instance_t *p_x_inst,
                                 uint8_t *p_u8_dest, uint16_t u16_max_len);

#endif /* UART_STREAM_PICO_PRIV_H_ */
