/**
 * @file    uart_stream_pico_test.c
 * @brief   Hardware test for uart_stream_pico. The same source tests both versions.
 *
 * Needs no wiring. The UARTs run in internal loopback, where the chip feeds TX
 * back to RX. UART1 is the one under test; UART0 carries the console through
 * the SDK's own stdio and joins in only for test 13.
 *
 * Data moves only through the public API. Setup and fault injection use SDK
 * calls and registers.
 *
 * Results are printed, and also kept in g_ac_test_log so that a debug probe can
 * read them. g_u32_test_done becomes 1 when the run is complete.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "hardware/irq.h"
#include "hardware/sync.h"
#include "pico/stdio_uart.h"
#include "pico/stdlib.h"

#include "uart_stream_pico.h"

#if USP_TEST_DMA
#include "hardware/dma.h"
#include "hardware/flash.h"
#include "pico/flash.h"
#endif

#define BAUD        921600U

/* Big enough for every test. Aligned for the full size, so also for any smaller one. */
DECLARE_UART_STREAM_STATIC_BUFFER(g_au8_rx1, 8192);
DECLARE_UART_STREAM_STATIC_BUFFER(g_au8_tx1, 1024);
DECLARE_UART_STREAM_STATIC_BUFFER(g_au8_rx0, 1024);
DECLARE_UART_STREAM_STATIC_BUFFER(g_au8_tx0, 1024);

char              g_ac_test_log[8192];
volatile uint32_t g_u32_test_done;

static uint32_t g_u32_log_len;
static uint32_t g_u32_passed;
static uint32_t g_u32_failed;
static uint8_t  g_au8_work[8192];

/*==============================================================================
 * Helpers
 *============================================================================*/

static void v_log(const char *p_c_format, ...)
{
    char    ac_line[200];
    va_list x_args;
    size_t  u_len;

    va_start(x_args, p_c_format);
    vsnprintf(ac_line, sizeof(ac_line), p_c_format, x_args);
    va_end(x_args);

    u_len = strlen(ac_line);
    if ((g_u32_log_len + u_len) < sizeof(g_ac_test_log))
    {
        memcpy(&g_ac_test_log[g_u32_log_len], ac_line, u_len);
        g_u32_log_len += u_len;
    }
    printf("%s", ac_line);
}

/** Report one check. The values are only for the reader. */
static void v_check(const char *p_c_what, bool b_ok, uint32_t u32_expected, uint32_t u32_actual)
{
    if (b_ok)
    {
        g_u32_passed++;
    }
    else
    {
        g_u32_failed++;
    }
    v_log("%s  %-44s expected %lu, got %lu\n", b_ok ? "PASS" : "FAIL", p_c_what,
          (unsigned long) u32_expected, (unsigned long) u32_actual);
}

static void v_check_equal(const char *p_c_what, uint32_t u32_expected, uint32_t u32_actual)
{
    v_check(p_c_what, u32_expected == u32_actual, u32_expected, u32_actual);
}

/** Pseudo-random sequence: xorshift32. */
static uint32_t u32_random(uint32_t *p_u32_state)
{
    uint32_t u32_x = *p_u32_state;

    u32_x ^= u32_x << 13;
    u32_x ^= u32_x >> 17;
    u32_x ^= u32_x << 5;
    *p_u32_state = u32_x;
    return u32_x;
}

static void v_fill(uint8_t *p_u8_buf, uint32_t u32_len, uint32_t *p_u32_state)
{
    while (u32_len-- != 0U)
    {
        *p_u8_buf++ = (uint8_t) (u32_random(p_u32_state) >> 24);
    }
}

/** Number of bytes that differ from the sequence. */
static uint32_t u32_compare(const uint8_t *p_u8_buf, uint32_t u32_len, uint32_t *p_u32_state)
{
    uint32_t u32_bad = 0U;

    while (u32_len-- != 0U)
    {
        if (*p_u8_buf++ != (uint8_t) (u32_random(p_u32_state) >> 24))
        {
            u32_bad++;
        }
    }
    return u32_bad;
}

/** Initialise a UART in internal loopback, without binding it. */
static void v_uart_loopback(uart_inst_t *p_x_uart, uint32_t u32_baud)
{
    uart_init(p_x_uart, u32_baud);
    hw_set_bits(&uart_get_hw(p_x_uart)->cr, UART_UARTCR_LBE_BITS);

    /* RX has no pin, so it reads low until loopback is on. Let the receiver
     * finish with whatever it made of that. */
    sleep_us(100U + (30U * 1000000U / u32_baud));
}

static uart_stream_h_t h_open(uint32_t u32_baud, uint16_t u16_rx_size, uint16_t u16_tx_size)
{
    v_uart_loopback(uart1, u32_baud);
    return x_uart_stream_init(uart1, u16_rx_size, g_au8_rx1, u16_tx_size, g_au8_tx1);
}

/** Read and drop everything received. Returns the number of bytes. */
static uint32_t u32_discard_rx(uart_stream_h_t h_stream)
{
    uint32_t u32_total = 0U;
    uint16_t u16_got;

    sleep_ms(2);
    while ((u16_got = u16_uart_stream_rx_multi(h_stream, g_au8_work, sizeof(g_au8_work))) != 0U)
    {
        u32_total += u16_got;
    }
    return u32_total;
}

typedef struct
{
    uart_stream_h_t h_stream;
    uint32_t        u32_total;
    uint32_t        u32_max_block;
    uint32_t        u32_tx_seq, u32_rx_seq, u32_sizes;
    uint32_t        u32_sent, u32_received, u32_bad;
}
transfer_t;

static void v_transfer_start(transfer_t *p_x_xfer, uart_stream_h_t h_stream,
                             uint32_t u32_total, uint32_t u32_max_block, uint32_t u32_seed)
{
    memset(p_x_xfer, 0, sizeof(*p_x_xfer));
    p_x_xfer->h_stream      = h_stream;
    p_x_xfer->u32_total     = u32_total;
    p_x_xfer->u32_max_block = u32_max_block;
    p_x_xfer->u32_tx_seq    = u32_seed;
    p_x_xfer->u32_rx_seq    = u32_seed;
    p_x_xfer->u32_sizes     = u32_seed ^ 0x5A5A5A5AU;
}

/** Send one block and receive one block. Returns true if any byte moved. */
static bool b_transfer_step(transfer_t *p_x_xfer)
{
    uint8_t  au8_block[256];
    uint32_t u32_len;
    uint32_t u32_seq = p_x_xfer->u32_tx_seq;
    uint16_t u16_sent = 0U;
    uint16_t u16_got;

    u32_len = 1U + ((u32_random(&p_x_xfer->u32_sizes) >> 8) % p_x_xfer->u32_max_block);
    if (u32_len > (p_x_xfer->u32_total - p_x_xfer->u32_sent))
    {
        u32_len = p_x_xfer->u32_total - p_x_xfer->u32_sent;
    }
    if (u32_len != 0U)
    {
        v_fill(au8_block, u32_len, &u32_seq);
        u16_sent = u16_uart_stream_tx_multi(p_x_xfer->h_stream, au8_block, (uint16_t) u32_len);

        /* Move the sequence on only by what was accepted. */
        v_fill(au8_block, u16_sent, &p_x_xfer->u32_tx_seq);
        p_x_xfer->u32_sent += u16_sent;
    }

    u32_len = 1U + ((u32_random(&p_x_xfer->u32_sizes) >> 8) % p_x_xfer->u32_max_block);
    u16_got = u16_uart_stream_rx_multi(p_x_xfer->h_stream, au8_block, (uint16_t) u32_len);
    p_x_xfer->u32_bad      += u32_compare(au8_block, u16_got, &p_x_xfer->u32_rx_seq);
    p_x_xfer->u32_received += u16_got;

    return (u16_sent != 0U) || (u16_got != 0U);
}

/** Run a whole transfer. Returns true if every byte came back in order. */
static bool b_transfer(uart_stream_h_t h_stream, uint32_t u32_total, uint32_t u32_max_block)
{
    transfer_t x_xfer;
    uint32_t   u32_last_ms = to_ms_since_boot(get_absolute_time());

    v_transfer_start(&x_xfer, h_stream, u32_total, u32_max_block, 0x12345678U);
    while (x_xfer.u32_received < u32_total)
    {
        uint32_t u32_now_ms = to_ms_since_boot(get_absolute_time());

        if (b_transfer_step(&x_xfer))
        {
            u32_last_ms = u32_now_ms;
        }
        else if ((u32_now_ms - u32_last_ms) > 200U)
        {
            break;                                  /* stalled */
        }
    }
    if ((x_xfer.u32_received != u32_total) || (x_xfer.u32_bad != 0U))
    {
        v_log("      sent %lu, received %lu of %lu, %lu wrong\n",
              (unsigned long) x_xfer.u32_sent, (unsigned long) x_xfer.u32_received,
              (unsigned long) u32_total, (unsigned long) x_xfer.u32_bad);
        return false;
    }
    return true;
}

static void v_dummy_handler(void)
{
}

/*==============================================================================
 * Tests, numbered as in docs/uart_stream_pico-plan.md
 *============================================================================*/

static void v_test_1_bad_init(void)
{
    static const uint16_t au16_bad_sizes[] = { 0U, 8U, 100U, 1000U, 33000U };
    uart_stream_h_t h_stream;
    uint32_t        u32_refused = 0U;
    uint8_t         u8_byte = 0U;

    v_log("--- 1 init arguments\n");
    v_uart_loopback(uart1, BAUD);
    for (uint32_t i = 0U; i < count_of(au16_bad_sizes); i++)
    {
        u32_refused += x_uart_stream_init(uart1, au16_bad_sizes[i], g_au8_rx1, 64U, g_au8_tx1)
                       == UART_STREAM_HANDLE_INVALID;
        u32_refused += x_uart_stream_init(uart1, 64U, g_au8_rx1, au16_bad_sizes[i], g_au8_tx1)
                       == UART_STREAM_HANDLE_INVALID;
    }
    v_check_equal("bad sizes refused", 2U * count_of(au16_bad_sizes), u32_refused);
    v_check_equal("misaligned buffer refused", UART_STREAM_HANDLE_INVALID,
                  x_uart_stream_init(uart1, 64U, &g_au8_rx1[32], 64U, g_au8_tx1));
    v_check_equal("NULL UART refused", UART_STREAM_HANDLE_INVALID,
                  x_uart_stream_init(NULL, 64U, g_au8_rx1, 64U, g_au8_tx1));

    irq_set_exclusive_handler(UART1_IRQ, v_dummy_handler);
    v_check_equal("interrupt in use refused", UART_STREAM_HANDLE_INVALID,
                  x_uart_stream_init(uart1, 64U, g_au8_rx1, 64U, g_au8_tx1));
    irq_remove_handler(UART1_IRQ, v_dummy_handler);

    uart_deinit(uart1);
    v_check_equal("UART in reset refused", UART_STREAM_HANDLE_INVALID,
                  x_uart_stream_init(uart1, 64U, g_au8_rx1, 64U, g_au8_tx1));

    h_stream = h_open(BAUD, 64U, 64U);
    v_check_equal("good init accepted", 1U, h_stream);
    v_check_equal("second bind refused", UART_STREAM_HANDLE_INVALID,
                  x_uart_stream_init(uart1, 64U, g_au8_rx1, 64U, g_au8_tx1));
    v_check_equal("transfer still works", 1U, b_transfer(h_stream, 1000U, 40U));
    v_uart_stream_deinit(h_stream);

    v_check_equal("calls on a closed handle do nothing", 0U,
                  (uint32_t) b_uart_stream_tx_byte(h_stream, 1U)
                  + u16_uart_stream_rx_multi(h_stream, &u8_byte, 1U)
                  + (uint32_t) (i16_uart_stream_rx_byte(UART_STREAM_HANDLE_INVALID) != -1));
}

static void v_test_2_full_ring(void)
{
    uart_stream_h_t h_stream = h_open(BAUD, 1024U, 256U);
    uint32_t        u32_seq = 1U;

    v_log("--- 2 whole ring usable\n");
    v_check_equal("empty TX ring: free", 256U, u16_uart_stream_tx_queue_free(h_stream));
    v_check_equal("empty RX ring: free", 1024U, u16_uart_stream_rx_queue_free(h_stream));

    v_fill(g_au8_work, 1024U, &u32_seq);
    v_check_equal("one call fills the TX ring", 256U,
                  u16_uart_stream_tx_multi(h_stream, g_au8_work, 1024U));
    v_check_equal("rest sent", 768U,
                  u16_uart_stream_tx_multi_blocking(h_stream, &g_au8_work[256], 768U, 100U));
    v_uart_stream_tx_flush(h_stream);
    sleep_ms(2);
    v_check_equal("full RX ring: used", 1024U, u16_uart_stream_rx_queue_used(h_stream));
    v_check_equal("full RX ring: free", 0U, u16_uart_stream_rx_queue_free(h_stream));

    memset(g_au8_work, 0, sizeof(g_au8_work));
    v_check_equal("read back", 1024U, u16_uart_stream_rx_multi(h_stream, g_au8_work, 2000U));
    u32_seq = 1U;
    v_check_equal("wrong bytes", 0U, u32_compare(g_au8_work, 1024U, &u32_seq));
    v_check_equal("errors", 0U, u32_uart_stream_get_error_count(h_stream));
    v_uart_stream_deinit(h_stream);
}

static void v_test_3_long_stream(void)
{
    uart_stream_h_t h_stream = h_open(BAUD, 1024U, 1024U);
    uint64_t        u64_start = time_us_64();
    uint32_t        u32_ms;

    v_log("--- 3 1 MB stream, random block sizes\n");
    v_check_equal("all bytes in order", 1U, b_transfer(h_stream, 1024U * 1024U, 200U));
    u32_ms = (uint32_t) ((time_us_64() - u64_start) / 1000U);
    v_check_equal("errors", 0U, u32_uart_stream_get_error_count(h_stream));
    v_check("time, ms (line never idle)", u32_ms < 11600U, 11378U, u32_ms);
    v_log("      %lu interrupts\n", (unsigned long) u32_uart_stream_get_isr_service_count(h_stream));
    v_uart_stream_deinit(h_stream);
}

static void v_test_4_single_bytes(void)
{
    uart_stream_h_t h_stream = h_open(BAUD, 64U, 16U);
    uint32_t        u32_tx_seq = 7U;
    uint32_t        u32_rx_seq = 7U;
    uint32_t        u32_got = 0U;
    uint32_t        u32_bad = 0U;
    uint32_t        u32_not_queued = 0U;

    v_log("--- 4 one byte at a time\n");
    for (uint32_t i = 0U; i < 20000U; i++)
    {
        int16_t i16_byte;
        uint8_t u8_byte = (uint8_t) (u32_random(&u32_tx_seq) >> 24);

        u32_not_queued += !b_uart_stream_tx_byte_blocking(h_stream, u8_byte, 10U);
        while ((i16_byte = i16_uart_stream_rx_byte(h_stream)) >= 0)
        {
            u32_bad += (uint8_t) i16_byte != (uint8_t) (u32_random(&u32_rx_seq) >> 24);
            u32_got++;
        }
    }
    v_uart_stream_tx_flush(h_stream);
    sleep_ms(1);
    for (int16_t i16_byte; (i16_byte = i16_uart_stream_rx_byte(h_stream)) >= 0; u32_got++)
    {
        u32_bad += (uint8_t) i16_byte != (uint8_t) (u32_random(&u32_rx_seq) >> 24);
    }
    v_check_equal("not queued", 0U, u32_not_queued);
    v_check_equal("received", 20000U, u32_got);
    v_check_equal("wrong bytes", 0U, u32_bad);
    v_check_equal("errors", 0U, u32_uart_stream_get_error_count(h_stream));
    v_uart_stream_deinit(h_stream);
}

static void v_test_5_large_blocking(void)
{
    uart_stream_h_t h_stream = h_open(BAUD, 8192U, 64U);
    uint32_t        u32_seq = 3U;

    v_log("--- 5 blocking send larger than the ring\n");
    v_fill(g_au8_work, 8000U, &u32_seq);
    v_check_equal("sent", 8000U,
                  u16_uart_stream_tx_multi_blocking(h_stream, g_au8_work, 8000U, 200U));
    v_uart_stream_tx_flush(h_stream);
    sleep_ms(1);
    memset(g_au8_work, 0, sizeof(g_au8_work));
    v_check_equal("received", 8000U,
                  u16_uart_stream_rx_multi(h_stream, g_au8_work, sizeof(g_au8_work)));
    u32_seq = 3U;
    v_check_equal("wrong bytes", 0U, u32_compare(g_au8_work, 8000U, &u32_seq));
    v_uart_stream_deinit(h_stream);
}

static void v_test_6_blocking_timeout(void)
{
    uart_stream_h_t h_stream = h_open(1200U, 1024U, 64U);
    uint64_t        u64_start = time_us_64();
    uint32_t        u32_ms;
    uint16_t        u16_sent;

    v_log("--- 6 blocking send that times out\n");
    u16_sent = u16_uart_stream_tx_multi_blocking(h_stream, g_au8_work, 1000U, 100U);
    u32_ms   = (uint32_t) ((time_us_64() - u64_start) / 1000U);

    /* Ring and FIFO hold 96; 12 more go out in 100 ms. */
    v_check("partial count", (u16_sent >= 96U) && (u16_sent <= 112U), 108U, u16_sent);
    v_check("time, ms", (u32_ms >= 100U) && (u32_ms <= 102U), 100U, u32_ms);
    v_check_equal("ring full: byte refused", 0U, b_uart_stream_tx_byte(h_stream, 0U));
    v_uart_stream_deinit(h_stream);                 /* with bytes still queued */
}

static void v_test_7_interrupts_masked(void)
{
    uart_stream_h_t h_stream = h_open(BAUD, 1024U, 16U);
    uint32_t        u32_seq = 9U;
    uint32_t        u32_irq_state;
    uint32_t        u32_got;
    uint32_t        u32_errors;
    uint16_t        u16_sent;
    bool            b_busy;

    v_log("--- 7 sending with interrupts masked\n");

    /* 32 bytes: as many as the receive FIFO can hold meanwhile. */
    v_fill(g_au8_work, 32U, &u32_seq);
    u32_irq_state = save_and_disable_interrupts();
    u16_sent = u16_uart_stream_tx_multi_blocking(h_stream, g_au8_work, 32U, 50U);
    v_uart_stream_tx_flush(h_stream);
    b_busy = b_uart_stream_is_tx_busy(h_stream);
    restore_interrupts(u32_irq_state);
    sleep_ms(1);
    v_check_equal("32 bytes: sent", 32U, u16_sent);
    v_check_equal("busy after flush", 0U, b_busy);
    v_check_equal("received", 32U, u16_uart_stream_rx_multi(h_stream, g_au8_work, 100U));
    u32_seq = 9U;
    v_check_equal("wrong bytes", 0U, u32_compare(g_au8_work, 32U, &u32_seq));

    /* Far more than ring and FIFO hold. Reception may overrun; only the sending counts. */
    u32_irq_state = save_and_disable_interrupts();
    u16_sent = u16_uart_stream_tx_multi_blocking(h_stream, g_au8_work, 500U, 50U);
    v_uart_stream_tx_flush(h_stream);
    b_busy = b_uart_stream_is_tx_busy(h_stream);
    restore_interrupts(u32_irq_state);
    v_check_equal("500 bytes: sent", 500U, u16_sent);
    v_check_equal("busy after flush", 0U, b_busy);

    /* Whether bytes are lost depends on the version. Losing them silently is
     * wrong in both. */
    u32_got    = u32_discard_rx(h_stream);
    u32_errors = u32_uart_stream_get_error_count(h_stream);
    v_log("      %lu of 500 received, %lu errors\n", (unsigned long) u32_got,
          (unsigned long) u32_errors);
    v_check_equal("error reported if bytes were lost", u32_got < 500U, u32_errors != 0U);
    v_check_equal("transfer still works", 1U, b_transfer(h_stream, 1000U, 40U));
    v_uart_stream_deinit(h_stream);
}

static void v_test_8_overflow(void)
{
    uart_stream_h_t h_stream = h_open(BAUD, 64U, 256U);
    uint32_t        u32_errors;

    v_log("--- 8 receive overflow\n");
    (void) u16_uart_stream_tx_multi_blocking(h_stream, g_au8_work, 200U, 50U);
    v_uart_stream_tx_flush(h_stream);
    sleep_ms(2);
    v_check_equal("used stays at the ring size", 64U, u16_uart_stream_rx_queue_used(h_stream));
    (void) u32_discard_rx(h_stream);
    u32_errors = u32_uart_stream_get_error_count(h_stream);
    v_check("errors counted", u32_errors != 0U, 1U, u32_errors);

    v_uart_stream_clear_error_count(h_stream);
    v_check_equal("next transfer correct", 1U, b_transfer(h_stream, 5000U, 40U));
    v_check_equal("no new errors", 0U, u32_uart_stream_get_error_count(h_stream));
    v_uart_stream_deinit(h_stream);
}

static void v_flush_at(uint32_t u32_baud)
{
    uart_stream_h_t h_stream = h_open(u32_baud, 2048U, 1024U);
    uint32_t        u32_seq = 11U;
    uint32_t        u32_least_us = (uint32_t) ((1024ULL * 10U * 1000000U) / u32_baud);
    uint32_t        u32_us;
    uint32_t        u32_fr;
    uint16_t        u16_queued;
    uint16_t        u16_used;
    bool            b_busy;
    uint64_t        u64_start;

    v_log("  %lu baud\n", (unsigned long) u32_baud);
    v_fill(g_au8_work, 1024U, &u32_seq);
    u64_start  = time_us_64();
    u16_queued = u16_uart_stream_tx_multi(h_stream, g_au8_work, 1024U);
    v_uart_stream_tx_flush(h_stream);
    u32_fr   = uart_get_hw(uart1)->fr;              /* read at once, before anything else */
    u16_used = u16_uart_stream_tx_queue_used(h_stream);
    b_busy   = b_uart_stream_is_tx_busy(h_stream);
    u32_us   = (uint32_t) (time_us_64() - u64_start);

    v_check_equal("queued", 1024U, u16_queued);
    v_check_equal("ring used on return", 0U, u16_used);
    v_check_equal("UART busy flag on return", 0U, (u32_fr & UART_UARTFR_BUSY_BITS) != 0U);
    v_check_equal("is_tx_busy on return", 0U, b_busy);
    v_check("time, us", (u32_us >= ((u32_least_us / 100U) * 98U))
                        && (u32_us <= ((u32_least_us / 100U) * 103U) + 100U), u32_least_us, u32_us);

    sleep_us(100U + (50U * 1000000U / u32_baud));   /* receive timeout for the last bytes */
    v_check_equal("received", 1024U,
                  u16_uart_stream_rx_multi(h_stream, g_au8_work, sizeof(g_au8_work)));
    u32_seq = 11U;
    v_check_equal("wrong bytes", 0U, u32_compare(g_au8_work, 1024U, &u32_seq));
    v_uart_stream_deinit(h_stream);
}

static void v_test_9_flush(void)
{
    uart_stream_h_t h_stream;
    uint64_t        u64_start;
    uint32_t        u32_ms;

    v_log("--- 9 flush\n");
    v_flush_at(BAUD);
    v_flush_at(9600U);

    v_log("  timeout too short\n");
    h_stream = h_open(9600U, 2048U, 1024U);
    (void) u16_uart_stream_tx_multi(h_stream, g_au8_work, 1024U);
    u64_start = time_us_64();
    v_uart_stream_tx_flush_timeout(h_stream, 20U);
    u32_ms = (uint32_t) ((time_us_64() - u64_start) / 1000U);
    v_check("time, ms", (u32_ms >= 20U) && (u32_ms <= 21U), 20U, u32_ms);
    v_check_equal("is_tx_busy on return", 1U, b_uart_stream_is_tx_busy(h_stream));
    v_uart_stream_deinit(h_stream);
}

static void v_test_10_baud(void)
{
    static const uint32_t au32_good[] = { 9600U, 115200U, 921600U, 2000000U };
    static const uint32_t au32_bad[]  = { 0U, 50U, 100000000U };
    uart_stream_h_t h_stream = h_open(BAUD, 1024U, 1024U);

    v_log("--- 10 baud rate\n");
    for (uint32_t i = 0U; i < count_of(au32_good); i++)
    {
        uint32_t u32_want = au32_good[i];
        uint32_t u32_set  = u32_uart_stream_set_baud(h_stream, u32_want);
        uint32_t u32_diff = (u32_set > u32_want) ? (u32_set - u32_want) : (u32_want - u32_set);

        v_check("set, within 1%", u32_diff <= (u32_want / 100U), u32_want, u32_set);
        v_check_equal("read back", u32_set, u32_uart_stream_get_baud(h_stream));
        (void) u32_discard_rx(h_stream);
        v_check_equal("transfer", 1U, b_transfer(h_stream, u32_want / 100U, 100U));
    }
    for (uint32_t i = 0U; i < count_of(au32_bad); i++)
    {
        uint32_t u32_before = u32_uart_stream_get_baud(h_stream);

        v_check_equal("unreachable rate refused", 0U,
                      u32_uart_stream_set_baud(h_stream, au32_bad[i]));
        v_check_equal("rate unchanged", u32_before, u32_uart_stream_get_baud(h_stream));
    }
    v_uart_stream_deinit(h_stream);
}

static void v_test_11_break(void)
{
    uart_stream_h_t h_stream = h_open(BAUD, 1024U, 1024U);
    uint32_t        u32_errors;

    v_log("--- 11 line error\n");
    v_check_equal("errors before", 0U, u32_uart_stream_get_error_count(h_stream));
    uart_set_break(uart1, true);
    sleep_ms(1);
    uart_set_break(uart1, false);
    (void) u32_discard_rx(h_stream);
    u32_errors = u32_uart_stream_get_error_count(h_stream);
    v_check("errors after a break", u32_errors != 0U, 1U, u32_errors);

    v_uart_stream_clear_error_count(h_stream);
    v_check_equal("next transfer correct", 1U, b_transfer(h_stream, 5000U, 100U));
    v_check_equal("no new errors", 0U, u32_uart_stream_get_error_count(h_stream));
    v_uart_stream_deinit(h_stream);
}

static void v_test_12_reopen(void)
{
    uart_stream_h_t h_stream;
    uint32_t        u32_opened = 0U;

    v_log("--- 12 open and close 100 times\n");
    v_uart_loopback(uart1, BAUD);
    for (uint32_t i = 0U; i < 100U; i++)
    {
        h_stream = x_uart_stream_init(uart1, 1024U, g_au8_rx1, 1024U, g_au8_tx1);
        u32_opened += h_stream != UART_STREAM_HANDLE_INVALID;
        (void) u16_uart_stream_tx_multi(h_stream, g_au8_work, 100U);    /* close mid-send */
        v_uart_stream_deinit(h_stream);
    }
    v_check_equal("opened", 100U, u32_opened);
    sleep_ms(2);
    h_stream = x_uart_stream_init(uart1, 1024U, g_au8_rx1, 1024U, g_au8_tx1);
    v_check_equal("transfer", 1U, b_transfer(h_stream, 20000U, 200U));
    v_check_equal("errors", 0U, u32_uart_stream_get_error_count(h_stream));
    v_uart_stream_deinit(h_stream);

    /* Overrun the hardware FIFO while nothing is bound. The UART flags the next
     * byte it receives, which must not count against the new stream. */
    uart_write_blocking(uart1, g_au8_work, 60U);
    uart_tx_wait_blocking(uart1);
    sleep_ms(1);
    h_stream = x_uart_stream_init(uart1, 1024U, g_au8_rx1, 1024U, g_au8_tx1);
    v_check_equal("old bytes discarded", 0U, u16_uart_stream_rx_queue_used(h_stream));
    v_check_equal("transfer after an old overrun", 1U, b_transfer(h_stream, 1000U, 200U));
    v_check_equal("old overrun not counted", 0U, u32_uart_stream_get_error_count(h_stream));
    v_uart_stream_deinit(h_stream);
}

static void v_test_13_both_uarts(void)
{
    uart_stream_h_t h_stream0;
    uart_stream_h_t h_stream1;
    transfer_t      x_xfer0;
    transfer_t      x_xfer1;
    uint32_t        u32_errors;
    uint64_t        u64_deadline;

    v_log("--- 13 both UARTs at once (console pauses)\n");

    /* Take UART0 from the console. The pull-up keeps the line idle meanwhile. */
    stdio_flush();
    uart_tx_wait_blocking(uart0);
    stdio_set_driver_enabled(&stdio_uart, false);
    gpio_pull_up(PICO_DEFAULT_UART_TX_PIN);
    gpio_set_function(PICO_DEFAULT_UART_TX_PIN, GPIO_FUNC_NULL);
    gpio_set_function(PICO_DEFAULT_UART_RX_PIN, GPIO_FUNC_NULL);

    v_uart_loopback(uart0, BAUD);
    h_stream0 = x_uart_stream_init(uart0, 1024U, g_au8_rx0, 1024U, g_au8_tx0);
    h_stream1 = h_open(BAUD, 1024U, 1024U);
    v_transfer_start(&x_xfer0, h_stream0, 200000U, 200U, 0xAAAA0001U);
    v_transfer_start(&x_xfer1, h_stream1, 200000U, 200U, 0x5555FFFEU);

    u64_deadline = time_us_64() + 5000000U;
    while (((x_xfer0.u32_received < x_xfer0.u32_total)
            || (x_xfer1.u32_received < x_xfer1.u32_total)) && (time_us_64() < u64_deadline))
    {
        (void) b_transfer_step(&x_xfer0);
        (void) b_transfer_step(&x_xfer1);
    }
    u32_errors = u32_uart_stream_get_error_count(h_stream0)
                 + u32_uart_stream_get_error_count(h_stream1);
    v_uart_stream_deinit(h_stream0);
    v_uart_stream_deinit(h_stream1);

    stdio_uart_init();                              /* console back, pins included */
    v_check_equal("UART0 handle", 0U, h_stream0);
    v_check_equal("UART1 handle", 1U, h_stream1);
    v_check_equal("UART0 received", 200000U, x_xfer0.u32_received);
    v_check_equal("UART1 received", 200000U, x_xfer1.u32_received);
    v_check_equal("wrong bytes", 0U, x_xfer0.u32_bad + x_xfer1.u32_bad);
    v_check_equal("errors", 0U, u32_errors);
}

static void v_test_14_allocated(void)
{
    uart_stream_h_t h_stream;
    uint32_t        u32_opened = 0U;

    v_log("--- 14 allocated buffers\n");
    v_uart_loopback(uart1, BAUD);

    /* 100 rounds of 16 KB: a leak would run out of memory and panic. */
    for (uint32_t i = 0U; i < 100U; i++)
    {
        h_stream = x_uart_stream_init(uart1, 4096U, NULL, 4096U, NULL);
        u32_opened += h_stream != UART_STREAM_HANDLE_INVALID;
        v_uart_stream_deinit(h_stream);
    }
    v_check_equal("opened", 100U, u32_opened);
    h_stream = x_uart_stream_init(uart1, 1024U, NULL, 1024U, NULL);
    v_check_equal("transfer", 1U, b_transfer(h_stream, 20000U, 200U));
    v_check_equal("errors", 0U, u32_uart_stream_get_error_count(h_stream));
    v_uart_stream_deinit(h_stream);
}

/*==============================================================================
 * Tests for the DMA version only
 *============================================================================*/

#if USP_TEST_DMA

/** Last sector of the flash size the board header gives. Must be free. */
#define TEST_SECTOR     (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)

extern char __flash_binary_end;

static void v_erase_sector(void *p_v_unused)
{
    (void) p_v_unused;
    flash_range_erase(TEST_SECTOR, FLASH_SECTOR_SIZE);
}

static void v_program_page(void *p_v_data)
{
    flash_range_program(TEST_SECTOR, p_v_data, FLASH_PAGE_SIZE);
}

static void v_test_d2_no_channels(void)
{
    bool            ab_claimed[NUM_DMA_CHANNELS] = { false };
    uart_stream_h_t h_stream;
    int             i_channel;
    uint32_t        u32_free = 0U;

    v_log("--- D2 no free DMA channels\n");
    v_uart_loopback(uart1, BAUD);
    while ((i_channel = dma_claim_unused_channel(false)) >= 0)
    {
        ab_claimed[i_channel] = true;
    }
    v_check_equal("none free: refused", UART_STREAM_HANDLE_INVALID,
                  x_uart_stream_init(uart1, 1024U, g_au8_rx1, 1024U, g_au8_tx1));

    dma_channel_unclaim(5U);
    ab_claimed[5] = false;
    v_check_equal("one free: refused", UART_STREAM_HANDLE_INVALID,
                  x_uart_stream_init(uart1, 1024U, g_au8_rx1, 1024U, g_au8_tx1));
    v_check_equal("that one is still free", 0U, dma_channel_is_claimed(5U));

    for (uint i = 0U; i < NUM_DMA_CHANNELS; i++)
    {
        if (ab_claimed[i])
        {
            dma_channel_unclaim(i);
        }
    }
    h_stream = x_uart_stream_init(uart1, 1024U, g_au8_rx1, 1024U, g_au8_tx1);
    v_check_equal("all free: transfer", 1U, b_transfer(h_stream, 5000U, 200U));
    v_uart_stream_deinit(h_stream);
    for (uint i = 0U; i < NUM_DMA_CHANNELS; i++)
    {
        u32_free += !dma_channel_is_claimed(i);
    }
    v_check_equal("channels free after closing", NUM_DMA_CHANNELS, u32_free);
}

static void v_test_d3_flash_erase(void)
{
    uart_stream_h_t h_stream;
    uint32_t        u32_seq = 21U;
    uint32_t        u32_us;
    uint64_t        u64_start;
    uint16_t        u16_during;
    int             i_result;

    v_log("--- D3 streaming during a flash erase\n");
    if ((uintptr_t) &__flash_binary_end > (XIP_BASE + TEST_SECTOR))
    {
        v_check_equal("test sector is free", 1U, 0U);
        return;
    }

    /* Leave data in the sector so that the erase has something to do. */
    memset(g_au8_work, 0x5A, FLASH_PAGE_SIZE);
    i_result = flash_safe_execute(v_erase_sector, NULL, 100U);
    if (i_result == PICO_OK)
    {
        i_result = flash_safe_execute(v_program_page, g_au8_work, 100U);
    }
    v_check_equal("flash prepared", PICO_OK, (uint32_t) i_result);

    v_uart_loopback(uart1, BAUD);
    h_stream = x_uart_stream_init(uart1, 8192U, g_au8_rx1, 8192U, NULL);
    v_fill(g_au8_work, 4096U, &u32_seq);
    v_check_equal("queued", 4096U, u16_uart_stream_tx_multi(h_stream, g_au8_work, 4096U));

    u64_start  = time_us_64();
    i_result   = flash_safe_execute(v_erase_sector, NULL, 100U);
    u16_during = u16_uart_stream_rx_queue_used(h_stream);
    u32_us     = (uint32_t) (time_us_64() - u64_start);
    v_check_equal("erased", PICO_OK, (uint32_t) i_result);
    v_log("      erase took %lu us; %u bytes had arrived when it ended\n",
          (unsigned long) u32_us, (unsigned) u16_during);
    v_check("kept receiving during the erase", u16_during > 64U, 64U, u16_during);

    v_uart_stream_tx_flush(h_stream);
    sleep_ms(1);
    memset(g_au8_work, 0, 4096U);
    v_check_equal("received", 4096U, u16_uart_stream_rx_multi(h_stream, g_au8_work, 8192U));
    u32_seq = 21U;
    v_check_equal("wrong bytes", 0U, u32_compare(g_au8_work, 4096U, &u32_seq));
    v_check_equal("errors", 0U, u32_uart_stream_get_error_count(h_stream));
    v_uart_stream_deinit(h_stream);
}

/**
 * A reader that is often too slow, at a rate where bytes arrive about as fast as
 * they are copied. Losing whole stretches is expected. Handing over a block with
 * a jump inside it, or losing bytes without counting an error, is not.
 */
static void v_test_d4_lapped_reader(void)
{
    uart_stream_h_t h_stream = h_open(7500000U, 64U, 1024U);
    uint8_t         au8_block[64];
    uint8_t         u8_tx = 0U;
    uint8_t         u8_expected = 0U;
    uint32_t        u32_random_state = 99U;
    uint32_t        u32_received = 0U;
    uint32_t        u32_gaps = 0U;
    uint32_t        u32_silent_gaps = 0U;
    uint32_t        u32_broken_blocks = 0U;
    uint32_t        u32_errors_before = 0U;
    uint64_t        u64_end = time_us_64() + 2000000U;

    v_log("--- D4 slow reader at 7.5 Mbaud\n");
    for (uint32_t i = 0U; i < 2048U; i++)
    {
        g_au8_work[i] = (uint8_t) i;
    }
    while (time_us_64() < u64_end)
    {
        uint32_t u32_errors;
        uint16_t u16_got;

        /* g_au8_work repeats 0..255, so any run of it continues the sequence. */
        u8_tx = (uint8_t) (u8_tx + u16_uart_stream_tx_multi(h_stream, &g_au8_work[u8_tx], 1024U));

        /* A full ring takes about 85 us, so this lands on both sides of it. */
        busy_wait_us_32((u32_random(&u32_random_state) >> 8) % 100U);
        u16_got    = u16_uart_stream_rx_multi(h_stream, au8_block, sizeof(au8_block));
        u32_errors = u32_uart_stream_get_error_count(h_stream);
        if (u16_got == 0U)
        {
            continue;
        }
        if (au8_block[0] != u8_expected)
        {
            u32_gaps++;
            u32_silent_gaps += u32_errors == u32_errors_before;
        }
        for (uint16_t i = 1U; i < u16_got; i++)
        {
            if (au8_block[i] != (uint8_t) (au8_block[i - 1U] + 1U))
            {
                u32_broken_blocks++;
                break;
            }
        }
        u8_expected       = (uint8_t) (au8_block[u16_got - 1U] + 1U);
        u32_errors_before = u32_errors;
        u32_received     += u16_got;
    }
    v_log("      %lu bytes received, %lu gaps, %lu errors\n", (unsigned long) u32_received,
          (unsigned long) u32_gaps, (unsigned long) u32_uart_stream_get_error_count(h_stream));
    v_check("reader was overtaken", u32_gaps != 0U, 1U, u32_gaps);
    v_check_equal("blocks with a jump inside", 0U, u32_broken_blocks);
    v_check_equal("gaps without an error", 0U, u32_silent_gaps);
    v_uart_stream_deinit(h_stream);
}

#endif /* USP_TEST_DMA */

/*==============================================================================
 * Main
 *============================================================================*/

int main(void)
{
    stdio_init_all();
    v_log("\n=== uart_stream_pico test: %s version, %s build, %s\n", USP_TEST_METHOD,
          USP_TEST_BUILD, PICO_BOARD);

    v_test_1_bad_init();
    v_test_2_full_ring();
    v_test_3_long_stream();
    v_test_4_single_bytes();
    v_test_5_large_blocking();
    v_test_6_blocking_timeout();
    v_test_7_interrupts_masked();
    v_test_8_overflow();
    v_test_9_flush();
    v_test_10_baud();
    v_test_11_break();
    v_test_12_reopen();
    v_test_13_both_uarts();
    v_test_14_allocated();
#if USP_TEST_DMA
    v_test_d2_no_channels();
    v_test_d3_flash_erase();
    v_test_d4_lapped_reader();
#endif

    v_log("=== %s: %lu passed, %lu failed\n", (g_u32_failed == 0U) ? "ALL PASSED" : "FAILED",
          (unsigned long) g_u32_passed, (unsigned long) g_u32_failed);
    g_u32_test_done = 1U;

    while (true)
    {
        tight_loop_contents();
    }
}
