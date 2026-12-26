/******************************************************************************
 * console_test.c
 *
 * Board side of the console test: one keypress runs one case, and
 * console_test.py on the PC checks every byte that comes back. Each case ends
 * with an EOT character (0x04).
 ******************************************************************************/

#include <stdio.h>

#include "pico/stdlib.h"
#include "hardware/sync.h"

#include "device_config.h"
#include "stdio_retarget.h"
#include "utils.h"

DECLARE_UART_STREAM_STATIC_BUFFER(s_au8_rx, DEV_CONFIG_CONSOLE_RX_SIZE);
DECLARE_UART_STREAM_STATIC_BUFFER(s_au8_tx, DEV_CONFIG_CONSOLE_TX_SIZE);

static uint32_t s_u32_polls;

void v_app_polling_task(void)
{
    s_u32_polls++;
}

static void v_mute_case(void)
{
    printf("a");
    v_stdout_mute(1);
    printf("LOST");
    puts("LOST");
    putchar('X');
    fputs("LOST", stdout);
    fputs("err", stderr);
    fprintf(stderr, "%d", u8_stdout_is_muted());
    v_stdout_mute(0);
    fputs("b", stdout);
    printf("c%d", u8_stdout_is_muted());
}

static void v_column_case(void)
{
    printf("\r");
    v_conditional_newline();            /* at the start of a line: nothing */
    printf("abc");
    printf("%u", ui_stdout_chars_after_crlf());
    v_conditional_newline();
    printf("%u", ui_stdout_chars_after_crlf());
}

static void v_getline_case(void)
{
    char ac_line[11];
    int  i_len;

    s_u32_polls = 0U;
    v_stdout_mute(1);                   /* the echo must show regardless */
    i_len = i_getline(ac_line, 10U);
    v_stdout_mute(0);
    printf("[%d|%s|%d]", i_len, ac_line, s_u32_polls > 1U);
}

static void v_big_case(void)
{
    absolute_time_t x_start = get_absolute_time();

    for (int i = 0; i < 1000; i++)
    {
        printf("%04d ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz\n", i);
    }
    printf("%lld", absolute_time_diff_us(x_start, get_absolute_time()) / 1000);
}

static void v_quick_case(void)
{
    absolute_time_t x_start = get_absolute_time();
    int64_t         i64_us;

    printf("0123456789012345678901234567890123456789012345678901234567890123456789\n");
    i64_us = absolute_time_diff_us(x_start, get_absolute_time());
    printf("%lld", i64_us);
}

static void v_busy_case(void)
{
    uint32_t u32_count = 0U;
    uint32_t u32_sum = 0U;
    int      i_char;

    printf("go");
    sleep_ms(100);                      /* the PC sends 600 characters now */
    while ((i_char = i_getchar_nonblocking()) >= 0)
    {
        u32_count++;
        u32_sum += (uint32_t) i_char;
    }
    printf("%lu,%lu,%lu", (unsigned long) u32_count, (unsigned long) u32_sum,
           (unsigned long) u32_uart_stream_get_error_count(h_stdio_retarget_get_stream()));
}

int main(void)
{
    uart_stream_h_t h_stream;

    uart_init(DEV_CONFIG_CONSOLE_UART, DEV_CONFIG_CONSOLE_BAUD);
    gpio_set_function(DEV_CONFIG_CONSOLE_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(DEV_CONFIG_CONSOLE_RX_PIN, GPIO_FUNC_UART);
    h_stream = x_uart_stream_init(DEV_CONFIG_CONSOLE_UART, sizeof(s_au8_rx), s_au8_rx,
                                  sizeof(s_au8_tx), s_au8_tx);
    v_stdio_retarget_attach_stream(h_stream);
    printf("ready");

    while (true)
    {
        putchar(0x04);

        switch (i_getchar_blocking())
        {
            case 'n': printf("one\ntwo\r\nthree"); puts(""); fputs("four\n", stdout);   break;
            case 'm': v_mute_case();                                                    break;
            case 'c': v_column_case();                                                  break;
            case 'l': v_getline_case();                                                 break;
            case 'b': v_big_case();                                                     break;
            case 'q': v_quick_case();                                                   break;
            case 'w': v_busy_case();                                                    break;
            case 'r': v_repeat_char('-', -5); v_repeat_char('=', 3);                     break;
            case 'e': printf("%d", i_getchar_nonblocking());                            break;
            case 'P': printf("before\n"); (void) save_and_disable_interrupts();
                      panic("test %d", 42);                                             break;
            default:  printf("?");                                                      break;
        }
    }
}
