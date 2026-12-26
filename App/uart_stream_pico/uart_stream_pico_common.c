/**
 * @file    uart_stream_pico_common.c
 * @brief   The part of uart_stream_pico that does not depend on how bytes move.
 */

#include <stdlib.h>
#include <string.h>

#include "hardware/clocks.h"
#include "hardware/resets.h"
#include "hardware/sync.h"
#include "hardware/timer.h"

#include "uart_stream_pico_priv.h"

uart_stream_instance_t g_x_usp_instances[UART_STREAM_MAX_INSTANCES];

/** Bytes that can still be in the UART once the ring is empty: FIFO + shifter. */
#define USP_HW_TX_BYTES     33U

/** Longest character in bit times: start, 8 data, parity, 2 stop. */
#define USP_BITS_PER_CHAR   12U

/*==============================================================================
 * Internal helpers
 *============================================================================*/

static uart_stream_instance_t *p_x_usp_valid(uart_stream_h_t h_stream)
{
    if ((h_stream >= UART_STREAM_MAX_INSTANCES) || !g_x_usp_instances[h_stream].b_active)
    {
        return NULL;
    }
    return &g_x_usp_instances[h_stream];
}

/** Timer reading at which a timeout starting now expires. Runs with interrupts masked. */
static uint64_t u64_usp_deadline(uint32_t u32_timeout_ms)
{
    return time_us_64() + ((uint64_t) u32_timeout_ms * 1000U);
}

static bool b_usp_buffer_ok(uint16_t u16_size, const uint8_t *p_u8_buf)
{
    uint32_t u32_mask = (uint32_t) u16_size - 1U;

    return (u16_size >= UART_STREAM_MIN_BUFFER_SIZE)
           && (u16_size <= UART_STREAM_MAX_BUFFER_SIZE)
           && ((u16_size & u32_mask) == 0U)
           && (((uintptr_t) p_u8_buf & u32_mask) == 0U);    /* NULL passes */
}

static bool b_usp_ring_init(usp_ring_t *p_x_ring, uint16_t u16_size, uint8_t *p_u8_buf)
{
    p_x_ring->p_v_alloc = NULL;
    if (p_u8_buf == NULL)
    {
        uintptr_t u_mask = (uintptr_t) u16_size - 1U;

        /* Enough that an aligned block of the right size is always inside. */
        p_x_ring->p_v_alloc = malloc((2U * (size_t) u16_size) - 1U);
        if (p_x_ring->p_v_alloc == NULL)
        {
            return false;
        }
        p_u8_buf = (uint8_t *) (((uintptr_t) p_x_ring->p_v_alloc + u_mask) & ~u_mask);
    }
    p_x_ring->p_u8_buf = p_u8_buf;
    p_x_ring->u32_size = u16_size;
    p_x_ring->u32_head = 0U;
    p_x_ring->u32_tail = 0U;
    return true;
}

static void v_usp_ring_release(usp_ring_t *p_x_ring)
{
    free(p_x_ring->p_v_alloc);
    p_x_ring->p_v_alloc = NULL;
    p_x_ring->p_u8_buf  = NULL;
    p_x_ring->u32_size  = 0U;
}

void v_usp_ring_copy_out(const usp_ring_t *p_x_ring, uint32_t u32_from,
                         uint8_t *p_u8_dest, uint32_t u32_len)
{
    uint32_t u32_index = u32_from & (p_x_ring->u32_size - 1U);
    uint32_t u32_first = p_x_ring->u32_size - u32_index;

    if (u32_first > u32_len)
    {
        u32_first = u32_len;
    }
    memcpy(p_u8_dest, &p_x_ring->p_u8_buf[u32_index], u32_first);
    memcpy(&p_u8_dest[u32_first], p_x_ring->p_u8_buf, u32_len - u32_first);
}

static uint32_t u32_usp_tx_used(uart_stream_instance_t *p_x_inst)
{
    return p_x_inst->x_tx.u32_head - u32_usp_backend_tx_consumed(p_x_inst);
}

/** Copy in what fits and start it moving. Always kicks, even if nothing fitted. */
static uint16_t u16_usp_tx_put(uart_stream_instance_t *p_x_inst,
                               const uint8_t *p_u8_src, uint16_t u16_len)
{
    usp_ring_t *p_x_ring  = &p_x_inst->x_tx;
    uint32_t    u32_head  = p_x_ring->u32_head;
    uint32_t    u32_len   = p_x_ring->u32_size - u32_usp_tx_used(p_x_inst);
    uint32_t    u32_index = u32_head & (p_x_ring->u32_size - 1U);
    uint32_t    u32_first = p_x_ring->u32_size - u32_index;

    if (u32_len > u16_len)
    {
        u32_len = u16_len;
    }
    if (u32_first > u32_len)
    {
        u32_first = u32_len;
    }
    memcpy(&p_x_ring->p_u8_buf[u32_index], p_u8_src, u32_first);
    memcpy(p_x_ring->p_u8_buf, &p_u8_src[u32_first], u32_len - u32_first);

    __mem_fence_release();              /* data first, then the new total */
    p_x_ring->u32_head = u32_head + u32_len;

    v_usp_backend_tx_kick(p_x_inst);
    return (uint16_t) u32_len;
}

/** True once the ring, the hardware FIFO and the shift register are all empty. */
static bool b_usp_tx_idle(uart_stream_instance_t *p_x_inst)
{
    uint32_t u32_fr;

    if (u32_usp_tx_used(p_x_inst) != 0U)
    {
        return false;
    }
    u32_fr = uart_get_hw(p_x_inst->p_x_uart)->fr;
    return (u32_fr & (UART_UARTFR_TXFE_BITS | UART_UARTFR_BUSY_BITS)) == UART_UARTFR_TXFE_BITS;
}

static uint32_t u32_usp_rx_used(uart_stream_instance_t *p_x_inst)
{
    uint32_t u32_used = u32_usp_backend_rx_produced(p_x_inst) - p_x_inst->x_rx.u32_tail;

    /* DMA can run past a slow reader; at most one ring of that is still there. */
    return (u32_used > p_x_inst->x_rx.u32_size) ? p_x_inst->x_rx.u32_size : u32_used;
}

/*==============================================================================
 * Bind / unbind
 *============================================================================*/

uart_stream_h_t x_uart_stream_init(uart_inst_t *p_x_uart,
                                   uint16_t u16_rx_buf_size, uint8_t *p_u8_rx_buf,
                                   uint16_t u16_tx_buf_size, uint8_t *p_u8_tx_buf)
{
    uart_stream_instance_t *p_x_inst;
    uint8_t u8_index;

    for (u8_index = 0U; u8_index < UART_STREAM_MAX_INSTANCES; u8_index++)
    {
        if (p_x_uart == uart_get_instance(u8_index))
        {
            break;
        }
    }
    if ((u8_index >= UART_STREAM_MAX_INSTANCES)
        || !b_usp_buffer_ok(u16_rx_buf_size, p_u8_rx_buf)
        || !b_usp_buffer_ok(u16_tx_buf_size, p_u8_tx_buf))
    {
        return UART_STREAM_HANDLE_INVALID;
    }

    /* Check the reset first: a UART held in reset has no registers to read. */
    if (((resets_hw->reset_done & (1U << UART_RESET_NUM(p_x_uart))) == 0U)
        || !uart_is_enabled(p_x_uart))
    {
        return UART_STREAM_HANDLE_INVALID;
    }

    p_x_inst = &g_x_usp_instances[u8_index];
    if (p_x_inst->b_active)
    {
        return UART_STREAM_HANDLE_INVALID;
    }

    if (!b_usp_ring_init(&p_x_inst->x_rx, u16_rx_buf_size, p_u8_rx_buf))
    {
        return UART_STREAM_HANDLE_INVALID;
    }
    if (!b_usp_ring_init(&p_x_inst->x_tx, u16_tx_buf_size, p_u8_tx_buf))
    {
        v_usp_ring_release(&p_x_inst->x_rx);
        return UART_STREAM_HANDLE_INVALID;
    }

    p_x_inst->p_x_uart              = p_x_uart;
    p_x_inst->u32_error_count       = 0U;
    p_x_inst->u32_isr_service_count = 0U;

    if (!b_usp_backend_init(p_x_inst))
    {
        v_usp_ring_release(&p_x_inst->x_rx);
        v_usp_ring_release(&p_x_inst->x_tx);
        return UART_STREAM_HANDLE_INVALID;
    }

    p_x_inst->b_active = true;
    return (uart_stream_h_t) u8_index;
}

void v_uart_stream_deinit(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    if (p_x_inst == NULL)
    {
        return;
    }
    p_x_inst->b_active = false;
    v_usp_backend_deinit(p_x_inst);     /* nothing touches the rings after this */
    v_usp_ring_release(&p_x_inst->x_rx);
    v_usp_ring_release(&p_x_inst->x_tx);
}

/*==============================================================================
 * Transmit
 *============================================================================*/

bool b_uart_stream_tx_byte(uart_stream_h_t h_stream, uint8_t u8_data)
{
    return u16_uart_stream_tx_multi(h_stream, &u8_data, 1U) == 1U;
}

bool b_uart_stream_tx_byte_blocking(uart_stream_h_t h_stream,
                                    uint8_t u8_data,
                                    uint32_t u32_timeout_ms)
{
    return u16_uart_stream_tx_multi_blocking(h_stream, &u8_data, 1U, u32_timeout_ms) == 1U;
}

uint16_t u16_uart_stream_tx_multi(uart_stream_h_t h_stream,
                                  const uint8_t *p_u8_src, uint16_t u16_len)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    if ((p_x_inst == NULL) || (p_u8_src == NULL) || (u16_len == 0U))
    {
        return 0U;
    }
    return u16_usp_tx_put(p_x_inst, p_u8_src, u16_len);
}

uint16_t u16_uart_stream_tx_multi_blocking(uart_stream_h_t h_stream,
                                           const uint8_t *p_u8_src,
                                           uint16_t u16_len,
                                           uint32_t u32_timeout_ms)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);
    uint64_t u64_deadline;
    uint16_t u16_sent = 0U;

    if ((p_x_inst == NULL) || (p_u8_src == NULL) || (u16_len == 0U))
    {
        return 0U;
    }

    u64_deadline = u64_usp_deadline(u32_timeout_ms);
    do
    {
        /* Each pass also kicks the transmitter, so this ends even if no
         * interrupt can run. */
        u16_sent = (uint16_t) (u16_sent
                               + u16_usp_tx_put(p_x_inst, &p_u8_src[u16_sent],
                                                (uint16_t) (u16_len - u16_sent)));
    }
    while ((u16_sent < u16_len) && (time_us_64() < u64_deadline));

    return u16_sent;
}

void v_uart_stream_tx_flush_timeout(uart_stream_h_t h_stream,
                                    uint32_t u32_drain_timeout_ms)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);
    uint64_t u64_deadline;

    if (p_x_inst == NULL)
    {
        return;
    }

    u64_deadline = u64_usp_deadline(u32_drain_timeout_ms);
    do
    {
        v_usp_backend_tx_kick(p_x_inst);
    }
    while (!b_usp_tx_idle(p_x_inst) && (time_us_64() < u64_deadline));
}

void v_uart_stream_tx_flush(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);
    uint32_t u32_timeout_ms;

    if (p_x_inst == NULL)
    {
        return;
    }

    /* Fits 32 bits: at most (32768 + 33) * 12000. */
    u32_timeout_ms = (((u32_usp_tx_used(p_x_inst) + USP_HW_TX_BYTES)
                       * USP_BITS_PER_CHAR * 1000U)
                      / u32_uart_stream_get_baud(h_stream)) + 2U;
    if (u32_timeout_ms < UART_STREAM_FLUSH_DRAIN_TIMEOUT_MS)
    {
        u32_timeout_ms = UART_STREAM_FLUSH_DRAIN_TIMEOUT_MS;
    }
    v_uart_stream_tx_flush_timeout(h_stream, u32_timeout_ms);
}

/*==============================================================================
 * Receive
 *============================================================================*/

int16_t i16_uart_stream_rx_byte(uart_stream_h_t h_stream)
{
    uint8_t u8_byte;

    return (u16_uart_stream_rx_multi(h_stream, &u8_byte, 1U) == 1U) ? (int16_t) u8_byte : -1;
}

uint16_t u16_uart_stream_rx_multi(uart_stream_h_t h_stream,
                                  uint8_t *p_u8_dest, uint16_t u16_max_len)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    if ((p_x_inst == NULL) || (p_u8_dest == NULL) || (u16_max_len == 0U))
    {
        return 0U;
    }
    return u16_usp_backend_rx_read(p_x_inst, p_u8_dest, u16_max_len);
}

/*==============================================================================
 * Status
 *============================================================================*/

uint16_t u16_uart_stream_tx_queue_used(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    return (p_x_inst == NULL) ? 0U : (uint16_t) u32_usp_tx_used(p_x_inst);
}

uint16_t u16_uart_stream_tx_queue_free(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    return (p_x_inst == NULL) ? 0U
           : (uint16_t) (p_x_inst->x_tx.u32_size - u32_usp_tx_used(p_x_inst));
}

uint16_t u16_uart_stream_rx_queue_used(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    return (p_x_inst == NULL) ? 0U : (uint16_t) u32_usp_rx_used(p_x_inst);
}

uint16_t u16_uart_stream_rx_queue_free(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    return (p_x_inst == NULL) ? 0U
           : (uint16_t) (p_x_inst->x_rx.u32_size - u32_usp_rx_used(p_x_inst));
}

uint32_t u32_uart_stream_get_error_count(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    return (p_x_inst == NULL) ? 0U : p_x_inst->u32_error_count;
}

void v_uart_stream_clear_error_count(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    if (p_x_inst != NULL)
    {
        p_x_inst->u32_error_count = 0U;
    }
}

uint32_t u32_uart_stream_get_isr_service_count(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    return (p_x_inst == NULL) ? 0U : p_x_inst->u32_isr_service_count;
}

void v_uart_stream_clear_isr_service_count(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    if (p_x_inst != NULL)
    {
        p_x_inst->u32_isr_service_count = 0U;
    }
}

bool b_uart_stream_is_tx_busy(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);

    return (p_x_inst != NULL) && !b_usp_tx_idle(p_x_inst);
}

uart_stream_instance_t *p_x_uart_stream_get_instance(uart_stream_h_t h_stream)
{
    return (h_stream < UART_STREAM_MAX_INSTANCES) ? &g_x_usp_instances[h_stream] : NULL;
}

uint32_t u32_uart_stream_get_baud(uart_stream_h_t h_stream)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);
    uart_hw_t *p_x_hw;

    if (p_x_inst == NULL)
    {
        return 0U;
    }
    p_x_hw = uart_get_hw(p_x_inst->p_x_uart);

    /* Same sum as uart_set_baudrate(). The divisor is never 0 on an enabled UART. */
    return (4U * clock_get_hz(UART_CLOCK_NUM(p_x_inst->p_x_uart)))
           / ((64U * p_x_hw->ibrd) + p_x_hw->fbrd);
}

uint32_t u32_uart_stream_set_baud(uart_stream_h_t h_stream, uint32_t u32_baud)
{
    uart_stream_instance_t *p_x_inst = p_x_usp_valid(h_stream);
    uint32_t u32_ibrd;

    if ((p_x_inst == NULL) || (u32_baud == 0U))
    {
        return 0U;
    }

    /* uart_set_baudrate() silently clamps a divisor outside 1..65534, so work
     * out the same divisor first and refuse those rates. */
    u32_ibrd = (((8U * clock_get_hz(UART_CLOCK_NUM(p_x_inst->p_x_uart))) / u32_baud) + 1U) >> 7;
    if ((u32_ibrd == 0U) || (u32_ibrd >= 65535U))
    {
        return 0U;
    }
    return uart_set_baudrate(p_x_inst->p_x_uart, u32_baud);
}
