/******************************************************************************
 * RP2040_Skeleton -- main
 *
 * For now this shows the console: printf() and keyboard input through
 * uart_stream_pico. The menu, jobs and the rest follow; see README.md.
 ******************************************************************************/

#include <stdio.h>

#include "pico/stdlib.h"

#include "device_config.h"
#include "stdio_retarget.h"
#include "uart_stream.h"
#include "utils.h"

DECLARE_UART_STREAM_STATIC_BUFFER(s_au8_console_rx, DEV_CONFIG_CONSOLE_RX_SIZE);
DECLARE_UART_STREAM_STATIC_BUFFER(s_au8_console_tx, DEV_CONFIG_CONSOLE_TX_SIZE);

static void v_console_init(void)
{
    uart_stream_h_t h_stream;

    uart_init(DEV_CONFIG_CONSOLE_UART, DEV_CONFIG_CONSOLE_BAUD);
    gpio_set_function(DEV_CONFIG_CONSOLE_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(DEV_CONFIG_CONSOLE_RX_PIN, GPIO_FUNC_UART);

    h_stream = x_uart_stream_init(DEV_CONFIG_CONSOLE_UART,
                                  sizeof(s_au8_console_rx), s_au8_console_rx,
                                  sizeof(s_au8_console_tx), s_au8_console_tx);
    hard_assert(h_stream != UART_STREAM_HANDLE_INVALID);
    v_stdio_retarget_attach_stream(h_stream);
}

static void v_show_status(void)
{
    uart_stream_h_t h_stream = h_stdio_retarget_get_stream();

    printf("Up %lu s, console %lu baud, %lu interrupts, %lu errors\n",
           (unsigned long) (time_us_64() / 1000000U),
           (unsigned long) u32_uart_stream_get_baud(h_stream),
           (unsigned long) u32_uart_stream_get_isr_service_count(h_stream),
           (unsigned long) u32_uart_stream_get_error_count(h_stream));
}

static void v_enter_line(void)
{
    char ac_line[81];
    int  i_len;

    printf("Type a line: ");
    i_len = i_getline(ac_line, sizeof(ac_line) - 1U);
    if (i_len >= 0)
    {
        printf("Got %d characters: \"%s\"\n", i_len, ac_line);
    }
}

int main(void)
{
    v_console_init();
    printf("\nRP2040_Skeleton, built " __DATE__ " " __TIME__ "\n"
           "S = status, L = enter a line\n");

    while (true)
    {
        /* Never waits, so other work can go in this loop. */
        switch (i_getchar_nonblocking())
        {
            case 's':
            case 'S':
                v_show_status();
                break;

            case 'l':
            case 'L':
                v_enter_line();
                break;

            default:
                break;
        }
    }
}
