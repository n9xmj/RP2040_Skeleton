/**
 * @file    uart_stream_pico_irq.c
 * @brief   Interrupt backend for uart_stream_pico.
 */

#include "hardware/irq.h"
#include "hardware/sync.h"

#include "uart_stream_pico_priv.h"

/**
 * Error flags that belong to the byte they arrive with in UARTDR.
 *
 * Overrun is left out on purpose. The UART puts that flag on the NEXT byte it
 * receives, however much later that is, and nothing clears it before then. The
 * overrun interrupt flag is raised at once, so that is what gets counted.
 */
#define USP_DR_ERRORS   (UART_UARTDR_BE_BITS | UART_UARTDR_PE_BITS | UART_UARTDR_FE_BITS)

/** Interrupt at RX FIFO half full (16 bytes) and TX FIFO a quarter full (8 bytes). */
#define USP_IFLS        ((2U << UART_UARTIFLS_RXIFLSEL_LSB) \
                         | (1U << UART_UARTIFLS_TXIFLSEL_LSB))

/** Every interrupt flag in UARTICR. */
#define USP_ICR_ALL     0x7FFU

/*==============================================================================
 * Moving bytes
 *============================================================================*/

/**
 * Fill the hardware FIFO from the ring. Call with interrupts masked, or from the
 * UART interrupt.
 *
 * The transmit interrupt fires when the FIFO level passes DOWN through its
 * threshold, not while it is below it, so enabling it on an empty FIFO does
 * nothing. Filling until the FIFO is full or the ring is empty means that
 * whenever bytes remain in the ring, that crossing is still to come.
 */
static void v_usp_irq_tx_fill(uart_stream_instance_t *p_x_inst)
{
    uart_hw_t  *p_x_hw   = uart_get_hw(p_x_inst->p_x_uart);
    usp_ring_t *p_x_ring = &p_x_inst->x_tx;
    uint32_t    u32_head = p_x_ring->u32_head;
    uint32_t    u32_tail = p_x_ring->u32_tail;

    __mem_fence_acquire();

    /* Clear before filling. Clearing afterwards could lose the crossing. */
    p_x_hw->icr = UART_UARTICR_TXIC_BITS;

    while ((u32_tail != u32_head) && ((p_x_hw->fr & UART_UARTFR_TXFF_BITS) == 0U))
    {
        p_x_hw->dr = p_x_ring->p_u8_buf[u32_tail & (p_x_ring->u32_size - 1U)];
        u32_tail++;
    }
    p_x_ring->u32_tail = u32_tail;

    if (u32_tail != u32_head)
    {
        hw_set_bits(&p_x_hw->imsc, UART_UARTIMSC_TXIM_BITS);
    }
    else
    {
        hw_clear_bits(&p_x_hw->imsc, UART_UARTIMSC_TXIM_BITS);
    }
}

/** Empty the hardware FIFO into the ring. Only the interrupt reads UARTDR. */
static void v_usp_irq_rx_drain(uart_stream_instance_t *p_x_inst)
{
    uart_hw_t  *p_x_hw   = uart_get_hw(p_x_inst->p_x_uart);
    usp_ring_t *p_x_ring = &p_x_inst->x_rx;
    uint32_t    u32_head = p_x_ring->u32_head;

    while ((p_x_hw->fr & UART_UARTFR_RXFE_BITS) == 0U)
    {
        uint32_t u32_dr = p_x_hw->dr;

        if ((u32_dr & USP_DR_ERRORS) != 0U)
        {
            p_x_inst->u32_error_count++;
        }
        if ((u32_head - p_x_ring->u32_tail) < p_x_ring->u32_size)
        {
            p_x_ring->p_u8_buf[u32_head & (p_x_ring->u32_size - 1U)] = (uint8_t) u32_dr;
            u32_head++;
        }
        else
        {
            p_x_inst->u32_error_count++;    /* ring full - byte lost */
        }
    }

    __mem_fence_release();                  /* data first, then the new total */
    p_x_ring->u32_head = u32_head;
}

static void v_usp_irq_service(uart_stream_instance_t *p_x_inst)
{
    uart_hw_t *p_x_hw  = uart_get_hw(p_x_inst->p_x_uart);
    uint32_t   u32_mis = p_x_hw->mis;

    if (u32_mis == 0U)
    {
        return;
    }
    p_x_inst->u32_isr_service_count++;

    if ((u32_mis & UART_UARTMIS_OEMIS_BITS) != 0U)
    {
        p_x_hw->icr = UART_UARTICR_OEIC_BITS;
        p_x_inst->u32_error_count++;        /* hardware FIFO full - bytes lost */
    }
    if ((u32_mis & (UART_UARTMIS_RXMIS_BITS | UART_UARTMIS_RTMIS_BITS)) != 0U)
    {
        /* Clear the timeout before draining. Afterwards, it could clear one
         * raised for bytes that arrived since, and leave them in the FIFO. */
        p_x_hw->icr = UART_UARTICR_RTIC_BITS;
        v_usp_irq_rx_drain(p_x_inst);
    }
    if ((u32_mis & UART_UARTMIS_TXMIS_BITS) != 0U)
    {
        v_usp_irq_tx_fill(p_x_inst);
    }
}

static void v_usp_irq_handler_uart0(void)
{
    v_usp_irq_service(&g_x_usp_instances[0]);
}

static void v_usp_irq_handler_uart1(void)
{
    v_usp_irq_service(&g_x_usp_instances[1]);
}

static irq_handler_t p_f_usp_irq_handler(uart_inst_t *p_x_uart)
{
    return (uart_get_index(p_x_uart) == 0U) ? v_usp_irq_handler_uart0 : v_usp_irq_handler_uart1;
}

/*==============================================================================
 * Backend interface
 *============================================================================*/

bool b_usp_backend_init(uart_stream_instance_t *p_x_inst)
{
    uart_hw_t *p_x_hw = uart_get_hw(p_x_inst->p_x_uart);
    uint       u_irq  = UART_IRQ_NUM(p_x_inst->p_x_uart);

    /* Installing over another handler would assert, so look first. */
    if (irq_has_handler(u_irq))
    {
        return false;
    }

    p_x_inst->u32_saved_ifls  = p_x_hw->ifls;
    p_x_inst->u32_saved_dmacr = p_x_hw->dmacr;

    p_x_hw->imsc  = 0U;
    p_x_hw->dmacr = 0U;                     /* uart_init() turns DMA requests on */
    p_x_hw->ifls  = USP_IFLS;
    p_x_hw->icr   = USP_ICR_ALL;

    /* Start with an empty FIFO. Bytes that were already in it would not raise
     * the interrupt whose flag was just cleared. */
    while ((p_x_hw->fr & UART_UARTFR_RXFE_BITS) == 0U)
    {
        (void) p_x_hw->dr;
    }

    irq_set_exclusive_handler(u_irq, p_f_usp_irq_handler(p_x_inst->p_x_uart));
    irq_set_enabled(u_irq, true);

    /* The receive timeout covers the last bytes of a message that ends below
     * the FIFO threshold. */
    p_x_hw->imsc = UART_UARTIMSC_RXIM_BITS | UART_UARTIMSC_RTIM_BITS | UART_UARTIMSC_OEIM_BITS;
    return true;
}

void v_usp_backend_deinit(uart_stream_instance_t *p_x_inst)
{
    uart_hw_t *p_x_hw = uart_get_hw(p_x_inst->p_x_uart);
    uint       u_irq  = UART_IRQ_NUM(p_x_inst->p_x_uart);

    p_x_hw->imsc = 0U;
    irq_set_enabled(u_irq, false);
    irq_remove_handler(u_irq, p_f_usp_irq_handler(p_x_inst->p_x_uart));

    p_x_hw->icr   = USP_ICR_ALL;
    p_x_hw->ifls  = p_x_inst->u32_saved_ifls;
    p_x_hw->dmacr = p_x_inst->u32_saved_dmacr;
}

void v_usp_backend_tx_kick(uart_stream_instance_t *p_x_inst)
{
    uint32_t u32_irq_state = save_and_disable_interrupts();

    v_usp_irq_tx_fill(p_x_inst);
    restore_interrupts(u32_irq_state);
}

uint32_t u32_usp_backend_tx_consumed(uart_stream_instance_t *p_x_inst)
{
    return p_x_inst->x_tx.u32_tail;
}

uint32_t u32_usp_backend_rx_produced(uart_stream_instance_t *p_x_inst)
{
    return p_x_inst->x_rx.u32_head;
}

uint16_t u16_usp_backend_rx_read(uart_stream_instance_t *p_x_inst,
                                 uint8_t *p_u8_dest, uint16_t u16_max_len)
{
    usp_ring_t *p_x_ring = &p_x_inst->x_rx;
    uint32_t    u32_tail = p_x_ring->u32_tail;
    uint32_t    u32_len  = p_x_ring->u32_head - u32_tail;

    if (u32_len > u16_max_len)
    {
        u32_len = u16_max_len;
    }
    __mem_fence_acquire();                  /* total first, then the data */
    v_usp_ring_copy_out(p_x_ring, u32_tail, p_u8_dest, u32_len);
    __mem_fence_release();                  /* done with the data, then free it */
    p_x_ring->u32_tail = u32_tail + u32_len;
    return (uint16_t) u32_len;
}
