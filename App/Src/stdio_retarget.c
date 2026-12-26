/******************************************************************************
 * stdio_retarget.c
 *
 * Connects the SDK's stdio to a uart_stream, as a stdio driver.
 *
 * Output: printf(), puts() and putchar() go straight from the SDK to the driver
 * below. They do not pass through _write(), so the mute is applied in the driver.
 * _write() only sees output from the C library's own calls (fputs, fprintf...),
 * and is overridden here to tell stderr from stdout.
 *
 * Input: characters are received in the background by uart_stream, and handed
 * over here when something asks for them.
 *
 * Line endings: the SDK turns "\n" into "\r\n" on the way to this driver and
 * leaves an existing "\r\n" alone, so both styles work.
 *
 * As with uart_stream, print only from the core that bound the console, and not
 * from interrupt handlers.
 ******************************************************************************/

#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>

#include "pico/error.h"
#include "pico.h"
#include "pico/stdio.h"
#include "pico/stdio/driver.h"

#include "stdio_retarget.h"

/* Output is handed over in pieces, each with its own deadline of
 * UART_STREAM_TX_BLOCK_TIMEOUT_MS. The deadline is then for this many bytes, not
 * for a text of any length, and is long enough down to 9600 baud. */
#define STDIO_TX_PIECE      64

static uart_stream_h_t s_h_stream = UART_STREAM_HANDLE_INVALID;
static unsigned int    s_ui_chars_after_cr;
static uint8_t         s_u8_stdout_muted;
static bool            s_b_writing_stderr;

/*============================================================================
 * THE STDIO DRIVER
 *==========================================================================*/

static void v_stdio_out_chars(const char *p_c_buf, int i_len)
{
    if (s_u8_stdout_muted && !s_b_writing_stderr)
    {
        return;
    }

    for (int i = 0; i < i_len; i++)
    {
        if (p_c_buf[i] == '\r')
        {
            s_ui_chars_after_cr = 0;
        }
        else if (p_c_buf[i] != '\n')
        {
            s_ui_chars_after_cr++;
        }
    }

    while (i_len > 0)
    {
        uint16_t u16_piece = (uint16_t) ((i_len < STDIO_TX_PIECE) ? i_len : STDIO_TX_PIECE);

        if (u16_uart_stream_tx_multi_blocking(s_h_stream, (const uint8_t *) p_c_buf, u16_piece,
                                              UART_STREAM_TX_BLOCK_TIMEOUT_MS) != u16_piece)
        {
            return;                     /* line is stuck: drop the rest */
        }
        p_c_buf += u16_piece;
        i_len   -= u16_piece;
    }
}

static int i_stdio_in_chars(char *p_c_buf, int i_len)
{
    uint16_t u16_max = (uint16_t) ((i_len < UINT16_MAX) ? i_len : UINT16_MAX);
    uint16_t u16_got = u16_uart_stream_rx_multi(s_h_stream, (uint8_t *) p_c_buf, u16_max);

    return (u16_got != 0U) ? (int) u16_got : PICO_ERROR_NO_DATA;
}

/* No out_flush: the SDK calls it after every printf() and puts(), and waiting
 * for the wire each time would undo the buffering. To wait until everything has
 * left the chip, call v_uart_stream_tx_flush(). */
static stdio_driver_t s_x_driver =
{
    .out_chars    = v_stdio_out_chars,
    .in_chars     = i_stdio_in_chars,
    .crlf_enabled = true,
};

/*============================================================================
 * C LIBRARY HOOKS (these replace weak versions in the SDK)
 *==========================================================================*/

int _write(int i_fd, char *p_c_buf, int i_len)
{
    if ((i_fd != STDOUT_FILENO) && (i_fd != STDERR_FILENO))
    {
        return -1;
    }
    s_b_writing_stderr = (i_fd == STDERR_FILENO);
    stdio_put_string(p_c_buf, i_len, false, true);
    s_b_writing_stderr = false;
    return i_len;
}

/* Where exit(), panic() and a failed assert end up. Same as the SDK's version,
 * except that it sends what is still buffered first, even with interrupts off. */
void __attribute__((noreturn)) _exit(int i_status)
{
    (void) i_status;
    v_uart_stream_tx_flush(s_h_stream);
    while (true)
    {
        __breakpoint();
    }
}

/*============================================================================
 * PUBLIC FUNCTIONS
 *==========================================================================*/

void v_stdio_retarget_attach_stream(uart_stream_h_t h_stream)
{
    /* The SDK's printf() bypasses the C library's buffers. Turn them off, or
     * text from fputs() and the like would come out later than it should. */
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    s_h_stream          = h_stream;
    s_ui_chars_after_cr = 0;
    stdio_set_driver_enabled(&s_x_driver, h_stream != UART_STREAM_HANDLE_INVALID);
}

uart_stream_h_t h_stdio_retarget_get_stream(void)
{
    return s_h_stream;
}

int i_getchar_nonblocking(void)
{
    int i_char = stdio_getchar_timeout_us(0);

    return (i_char >= 0) ? i_char : -1;
}

void v_stdout_mute(uint8_t u8_mute)
{
    s_u8_stdout_muted = (uint8_t) (u8_mute != 0U);
}

uint8_t u8_stdout_is_muted(void)
{
    return s_u8_stdout_muted;
}

unsigned int ui_stdout_chars_after_crlf(void)
{
    return s_ui_chars_after_cr;
}
