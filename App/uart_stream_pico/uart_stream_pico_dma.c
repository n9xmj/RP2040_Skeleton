/**
 * @file    uart_stream_pico_dma.c
 * @brief   DMA backend for uart_stream_pico.
 *
 * Receive: one very long transfer runs from the UART into the ring, wrapping in
 * hardware, and is restarted when it ends. Transmit: everything queued is sent
 * as one transfer; when it ends, whatever was queued meanwhile becomes the next.
 *
 * Progress is always read from TRANS_COUNT, never from READ_ADDR or WRITE_ADDR:
 * on the RP2040 those read wrong while a ring transfer runs (erratum RP2040-E12).
 */

#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/structs/dma_debug.h"
#include "hardware/sync.h"

#include "uart_stream_pico_priv.h"

/* Fallbacks; set these in uart_stream_pico_config.h. */
#ifndef UART_STREAM_PICO_DMA_IRQ_INDEX
#define UART_STREAM_PICO_DMA_IRQ_INDEX      1
#endif
#ifndef UART_STREAM_PICO_DMA_RX_COUNT
#define UART_STREAM_PICO_DMA_RX_COUNT       0x08000000U
#endif

/** The RP2350 count is 28 bits, with a mode above it. No transfer here is longer. */
#define USP_COUNT_MASK      0x0FFFFFFFU

static_assert((UART_STREAM_PICO_DMA_IRQ_INDEX >= 0)
              && (UART_STREAM_PICO_DMA_IRQ_INDEX < NUM_DMA_IRQS),
              "UART_STREAM_PICO_DMA_IRQ_INDEX: no such DMA interrupt");
static_assert((UART_STREAM_PICO_DMA_RX_COUNT > 0U)
              && (UART_STREAM_PICO_DMA_RX_COUNT <= USP_COUNT_MASK),
              "UART_STREAM_PICO_DMA_RX_COUNT must fit in 28 bits");

#define USP_DMA_IRQ         DMA_IRQ_NUM(UART_STREAM_PICO_DMA_IRQ_INDEX)

/** Every interrupt flag in UARTICR. */
#define USP_ICR_ALL         0x7FFU

/* DMA drops the error bits that arrive with each byte, so errors are counted
 * from the UART's interrupt flags. All four sit at the same bit in each register. */
#define USP_ERROR_INTS      (UART_UARTIMSC_OEIM_BITS | UART_UARTIMSC_BEIM_BITS \
                             | UART_UARTIMSC_PEIM_BITS | UART_UARTIMSC_FEIM_BITS)

/*==============================================================================
 * Moving bytes - call all of these with interrupts masked, or from an interrupt
 *============================================================================*/

static uint8_t *p_u8_usp_at(const usp_ring_t *p_x_ring, uint32_t u32_total)
{
    return &p_x_ring->p_u8_buf[u32_total & (p_x_ring->u32_size - 1U)];
}

/** Bytes the channel's current transfer has not finished yet. */
static uint32_t u32_usp_dma_left(uint8_t u8_channel)
{
    return dma_channel_hw_addr(u8_channel)->transfer_count & USP_COUNT_MASK;
}

/** Restart reception if its transfer has ended. The UART FIFO covers the gap. */
static void v_usp_dma_rx_service(uart_stream_instance_t *p_x_inst)
{
    if (!dma_channel_is_busy(p_x_inst->x_dma.u8_rx_channel))
    {
        p_x_inst->x_dma.u32_rx_base += UART_STREAM_PICO_DMA_RX_COUNT;
        dma_channel_transfer_to_buffer_now(p_x_inst->x_dma.u8_rx_channel,
                                           p_u8_usp_at(&p_x_inst->x_rx,
                                                       p_x_inst->x_dma.u32_rx_base),
                                           UART_STREAM_PICO_DMA_RX_COUNT);
    }
}

/** Account for a finished transfer and send whatever has been queued since. */
static void v_usp_dma_tx_service(uart_stream_instance_t *p_x_inst)
{
    usp_ring_t *p_x_ring = &p_x_inst->x_tx;
    uint32_t    u32_len;

    if (p_x_inst->x_dma.u32_tx_len != 0U)
    {
        if (dma_channel_is_busy(p_x_inst->x_dma.u8_tx_channel))
        {
            return;                         /* a running transfer cannot be extended */
        }
        p_x_ring->u32_tail         += p_x_inst->x_dma.u32_tx_len;
        p_x_inst->x_dma.u32_tx_len  = 0U;
    }

    u32_len = p_x_ring->u32_head - p_x_ring->u32_tail;
    if (u32_len != 0U)
    {
        __mem_fence_release();              /* data in RAM before the DMA reads it */
        p_x_inst->x_dma.u32_tx_len = u32_len;
        dma_channel_transfer_from_buffer_now(p_x_inst->x_dma.u8_tx_channel,
                                             p_u8_usp_at(p_x_ring, p_x_ring->u32_tail), u32_len);
    }
}

/*==============================================================================
 * Interrupts
 *============================================================================*/

/** One shared handler for every bound UART. */
static void v_usp_dma_handler(void)
{
    for (uint u_index = 0U; u_index < UART_STREAM_MAX_INSTANCES; u_index++)
    {
        uart_stream_instance_t *p_x_inst = &g_x_usp_instances[u_index];

        if (!p_x_inst->x_dma.b_running)
        {
            continue;
        }

        /* Acknowledge before servicing. A transfer that ends in between raises
         * the flag again; the other way round, it would be lost. */
        if (dma_irqn_get_channel_status(UART_STREAM_PICO_DMA_IRQ_INDEX,
                                        p_x_inst->x_dma.u8_rx_channel))
        {
            dma_irqn_acknowledge_channel(UART_STREAM_PICO_DMA_IRQ_INDEX,
                                         p_x_inst->x_dma.u8_rx_channel);
            p_x_inst->u32_isr_service_count++;
            v_usp_dma_rx_service(p_x_inst);
        }
        if (dma_irqn_get_channel_status(UART_STREAM_PICO_DMA_IRQ_INDEX,
                                        p_x_inst->x_dma.u8_tx_channel))
        {
            dma_irqn_acknowledge_channel(UART_STREAM_PICO_DMA_IRQ_INDEX,
                                         p_x_inst->x_dma.u8_tx_channel);
            p_x_inst->u32_isr_service_count++;
            v_usp_dma_tx_service(p_x_inst);
        }
    }
}

/** Line errors only. This must not touch UARTDR, which belongs to the DMA. */
static void v_usp_dma_error_service(uart_stream_instance_t *p_x_inst)
{
    uart_hw_t *p_x_hw    = uart_get_hw(p_x_inst->p_x_uart);
    uint32_t   u32_flags = p_x_hw->mis & USP_ERROR_INTS;

    if (u32_flags != 0U)
    {
        p_x_hw->icr = u32_flags;
        p_x_inst->u32_isr_service_count++;
        p_x_inst->u32_error_count++;
    }
}

static void v_usp_dma_error_handler_uart0(void)
{
    v_usp_dma_error_service(&g_x_usp_instances[0]);
}

static void v_usp_dma_error_handler_uart1(void)
{
    v_usp_dma_error_service(&g_x_usp_instances[1]);
}

static irq_handler_t p_f_usp_dma_error_handler(uart_inst_t *p_x_uart)
{
    return (uart_get_index(p_x_uart) == 0U) ? v_usp_dma_error_handler_uart0
                                            : v_usp_dma_error_handler_uart1;
}

/** True if any bound UART is using the shared DMA handler. */
static bool b_usp_dma_handler_in_use(void)
{
    for (uint u_index = 0U; u_index < UART_STREAM_MAX_INSTANCES; u_index++)
    {
        if (g_x_usp_instances[u_index].x_dma.b_running)
        {
            return true;
        }
    }
    return false;
}

/*==============================================================================
 * Backend interface
 *============================================================================*/

/** Set up a channel without starting it. */
static void v_usp_dma_configure(uint u_channel, uart_inst_t *p_x_uart,
                                const usp_ring_t *p_x_ring, bool b_tx)
{
    dma_channel_config_t x_config = dma_channel_get_default_config(u_channel);
    volatile void       *p_v_dr   = &uart_get_hw(p_x_uart)->dr;

    channel_config_set_transfer_data_size(&x_config, DMA_SIZE_8);
    channel_config_set_dreq(&x_config, uart_get_dreq_num(p_x_uart, b_tx));
    channel_config_set_read_increment(&x_config, b_tx);
    channel_config_set_write_increment(&x_config, !b_tx);
    channel_config_set_ring(&x_config, !b_tx, (uint) __builtin_ctz(p_x_ring->u32_size));

    dma_channel_configure(u_channel, &x_config,
                          b_tx ? p_v_dr : p_x_ring->p_u8_buf,
                          b_tx ? p_x_ring->p_u8_buf : p_v_dr,
                          0U, false);

    /* Forget requests counted for the channel's previous user. */
    dma_debug_hw->ch[u_channel].dbg_ctdreq = 0U;
    dma_irqn_acknowledge_channel(UART_STREAM_PICO_DMA_IRQ_INDEX, u_channel);
    dma_irqn_set_channel_enabled(UART_STREAM_PICO_DMA_IRQ_INDEX, u_channel, true);
}

bool b_usp_backend_init(uart_stream_instance_t *p_x_inst)
{
    uart_hw_t *p_x_hw = uart_get_hw(p_x_inst->p_x_uart);
    uint       u_irq  = UART_IRQ_NUM(p_x_inst->p_x_uart);
    int        i_rx;
    int        i_tx;

    /* Installing over another handler would assert, so look first. */
    if (irq_has_handler(u_irq) || (irq_get_exclusive_handler(USP_DMA_IRQ) != NULL))
    {
        return false;
    }

    i_rx = dma_claim_unused_channel(false);
    i_tx = dma_claim_unused_channel(false);
    if ((i_rx < 0) || (i_tx < 0))
    {
        if (i_rx >= 0)
        {
            dma_channel_unclaim((uint) i_rx);
        }
        return false;
    }

    p_x_inst->u32_saved_ifls  = p_x_hw->ifls;
    p_x_inst->u32_saved_dmacr = p_x_hw->dmacr;

    p_x_hw->imsc  = 0U;
    p_x_hw->dmacr = 0U;                     /* no requests while setting up */
    while ((p_x_hw->fr & UART_UARTFR_RXFE_BITS) == 0U)
    {
        (void) p_x_hw->dr;                  /* bytes from before binding */
    }
    p_x_hw->icr = USP_ICR_ALL;

    p_x_inst->x_dma.u8_rx_channel = (uint8_t) i_rx;
    p_x_inst->x_dma.u8_tx_channel = (uint8_t) i_tx;
    p_x_inst->x_dma.u32_rx_base   = 0U;
    p_x_inst->x_dma.u32_tx_len    = 0U;
    v_usp_dma_configure((uint) i_rx, p_x_inst->p_x_uart, &p_x_inst->x_rx, false);
    v_usp_dma_configure((uint) i_tx, p_x_inst->p_x_uart, &p_x_inst->x_tx, true);

    if (!b_usp_dma_handler_in_use())
    {
        irq_add_shared_handler(USP_DMA_IRQ, v_usp_dma_handler,
                               PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
        irq_set_enabled(USP_DMA_IRQ, true);
    }
    irq_set_exclusive_handler(u_irq, p_f_usp_dma_error_handler(p_x_inst->p_x_uart));
    irq_set_enabled(u_irq, true);

    /* Start receiving before the handler or a reader can look at the channel:
     * an idle receive channel means "restart it". */
    dma_channel_transfer_to_buffer_now((uint) i_rx, p_x_inst->x_rx.p_u8_buf,
                                       UART_STREAM_PICO_DMA_RX_COUNT);
    p_x_inst->x_dma.b_running = true;

    p_x_hw->dmacr = UART_UARTDMACR_RXDMAE_BITS | UART_UARTDMACR_TXDMAE_BITS;
    p_x_hw->imsc  = USP_ERROR_INTS;
    return true;
}

void v_usp_backend_deinit(uart_stream_instance_t *p_x_inst)
{
    uart_hw_t *p_x_hw        = uart_get_hw(p_x_inst->p_x_uart);
    uint       u_irq         = UART_IRQ_NUM(p_x_inst->p_x_uart);
    uint32_t   u32_irq_state = save_and_disable_interrupts();

    p_x_inst->x_dma.b_running = false;      /* the handler ignores this UART from here */
    p_x_hw->imsc  = 0U;
    p_x_hw->dmacr = 0U;

    /* The SDK's cleanup stops a running channel the way both chips' abort errata
     * require, and disables its interrupts. */
    dma_channel_cleanup(p_x_inst->x_dma.u8_rx_channel);
    dma_channel_cleanup(p_x_inst->x_dma.u8_tx_channel);
    restore_interrupts(u32_irq_state);

    dma_channel_unclaim(p_x_inst->x_dma.u8_rx_channel);
    dma_channel_unclaim(p_x_inst->x_dma.u8_tx_channel);

    irq_set_enabled(u_irq, false);
    irq_remove_handler(u_irq, p_f_usp_dma_error_handler(p_x_inst->p_x_uart));
    if (!b_usp_dma_handler_in_use())
    {
        irq_remove_handler(USP_DMA_IRQ, v_usp_dma_handler);
        if (!irq_has_handler(USP_DMA_IRQ))  /* other code may share the line */
        {
            irq_set_enabled(USP_DMA_IRQ, false);
        }
    }

    p_x_hw->icr   = USP_ICR_ALL;
    p_x_hw->ifls  = p_x_inst->u32_saved_ifls;
    p_x_hw->dmacr = p_x_inst->u32_saved_dmacr;
}

void v_usp_backend_tx_kick(uart_stream_instance_t *p_x_inst)
{
    uint32_t u32_irq_state = save_and_disable_interrupts();

    v_usp_dma_tx_service(p_x_inst);
    restore_interrupts(u32_irq_state);
}

uint32_t u32_usp_backend_tx_consumed(uart_stream_instance_t *p_x_inst)
{
    uint32_t u32_irq_state = save_and_disable_interrupts();
    uint32_t u32_total     = p_x_inst->x_tx.u32_tail;

    if (p_x_inst->x_dma.u32_tx_len != 0U)
    {
        u32_total += p_x_inst->x_dma.u32_tx_len
                     - u32_usp_dma_left(p_x_inst->x_dma.u8_tx_channel);
    }
    restore_interrupts(u32_irq_state);
    return u32_total;
}

uint32_t u32_usp_backend_rx_produced(uart_stream_instance_t *p_x_inst)
{
    uint32_t u32_irq_state = save_and_disable_interrupts();
    uint32_t u32_total;

    v_usp_dma_rx_service(p_x_inst);
    u32_total = p_x_inst->x_dma.u32_rx_base
                + (UART_STREAM_PICO_DMA_RX_COUNT
                   - u32_usp_dma_left(p_x_inst->x_dma.u8_rx_channel));
    restore_interrupts(u32_irq_state);
    return u32_total;
}

/** Count an overflow. The UART error handler changes the same counter. */
static void v_usp_dma_count_overflow(uart_stream_instance_t *p_x_inst)
{
    uint32_t u32_irq_state = save_and_disable_interrupts();

    p_x_inst->u32_error_count++;
    restore_interrupts(u32_irq_state);
}

uint16_t u16_usp_backend_rx_read(uart_stream_instance_t *p_x_inst,
                                 uint8_t *p_u8_dest, uint16_t u16_max_len)
{
    usp_ring_t *p_x_ring = &p_x_inst->x_rx;
    uint32_t    u32_size = p_x_ring->u32_size;
    uint32_t    u32_tail = p_x_ring->u32_tail;
    uint32_t    u32_head = u32_usp_backend_rx_produced(p_x_inst);

    /* The DMA does not know where the reader is, so it can overwrite bytes that
     * were never read, even while they are being copied out here. Check before
     * and after. When it has happened, carry on from half a ring back: the oldest
     * byte still there would be overwritten next. */
    for (uint u_try = 0U; u_try < 2U; u_try++)
    {
        uint32_t u32_len;

        if ((u32_head - u32_tail) > u32_size)
        {
            v_usp_dma_count_overflow(p_x_inst);
            u32_tail = u32_head - (u32_size / 2U);
        }
        u32_len = u32_head - u32_tail;
        if (u32_len > u16_max_len)
        {
            u32_len = u16_max_len;
        }

        __mem_fence_acquire();              /* total first, then the data */
        v_usp_ring_copy_out(p_x_ring, u32_tail, p_u8_dest, u32_len);
        __mem_fence_acquire();              /* data first, then check the total */

        u32_head = u32_usp_backend_rx_produced(p_x_inst);
        if ((u32_head - u32_tail) <= u32_size)
        {
            p_x_ring->u32_tail = u32_tail + u32_len;
            return (uint16_t) u32_len;
        }
    }

    /* Overrun twice in a row. Skip it all; the caller can try again. */
    v_usp_dma_count_overflow(p_x_inst);
    p_x_ring->u32_tail = u32_head;
    return 0U;
}
