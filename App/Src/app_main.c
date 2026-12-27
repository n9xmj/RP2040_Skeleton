/******************************************************************************
 * app_main.c
 *
 * Generic starting point for an RP2040 application: start-up banner, logging,
 * console debug menu and automation console. See README.md for what comes next.
 ******************************************************************************/

#include <stdio.h>

#include "hardware/clocks.h"
#include "pico/version.h"

#include "device_config.h"
#include "app_main.h"
#include "debug_menu.h"
#include "reset_source.h"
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

static void v_print_startup_banner(void)
{
#if PICO_RP2040
    const char    *pc_chip = "RP2040 B";
    const unsigned u_revision = rp2040_chip_version();      /* 1 = B0/B1, 2 = B2 */
#else
    const char    *pc_chip = "RP2350 A";
    const unsigned u_revision = rp2350_chip_version();
#endif

    v_newline();
    v_repeat_char('*', -64);
    RPRINTF("Product             : " PRODUCT_NAME "\r\n"
            "Firmware version    : " FIRMWARE_VERSION "\r\n"
            "Board definition    : " PLATFORM_NAME "\r\n"
            "Chip                : %s%u, %lu MHz\r\n"
            "Pico SDK            : " PICO_SDK_VERSION_STRING "\r\n"
            "Build config        : " BUILD_CONFIG "\r\n"
            "Build date          : " __DATE__ "\r\n"
            "Build time          : " __TIME__ "\r\n"
            "\r\n"
            "Reset source        : [%08lX %lX] #%u-%s\r\n",
            pc_chip, u_revision,
            (unsigned long) (clock_get_hz(clk_sys) / 1000000U),
            (unsigned long) x_reset_source.u32_chip_reset,
            (unsigned long) x_reset_source.u32_watchdog_reason,
            (unsigned) x_reset_source.x_reset_type,
            pc_reset_source_description(x_reset_source.x_reset_type));
    v_repeat_char('*', -64);
    v_newline();
}

/*============================================================================
 * PERIODIC SERVICE (interrupt)
 *==========================================================================*/

volatile uint32_t g_u32_periodic_ticks;

static repeating_timer_t s_x_periodic_timer;

/* Runs in an interrupt every PERIODIC_TIMER_INTERVAL_MS. Keep it short, and do
 * not print: count time here, and do the work in the main loop. */
static void v_periodic_service(void)
{
    g_u32_periodic_ticks++;
}

static bool b_periodic_callback(repeating_timer_t *p_x_timer)
{
    (void) p_x_timer;
    v_periodic_service();
    return true;                        /* keep going */
}

static void v_periodic_init(void)
{
    /* Negative means "from one start to the next", so the rate does not drift.
     * If interrupts are held off for a while, the missed calls follow at once. */
    bool b_ok = add_repeating_timer_ms(-PERIODIC_TIMER_INTERVAL_MS, b_periodic_callback,
                                       NULL, &s_x_periodic_timer);

    hard_assert(b_ok);
}

/*============================================================================
 * MAIN LOOP
 *==========================================================================*/

/* Everything that must run all the time. The main loop calls it, and so does
 * anything that waits (see PUMP_POLLING_TASK()), so it can be entered again
 * while a menu command is still running. */
void v_app_polling_task(void)
{
    KICK_WATCHDOG();
    v_debug_menu_service();
}

int main(void)
{
    x_get_reset_source();
    v_console_init();                   /* first: earlier output would be lost */
    v_print_startup_banner();
    v_periodic_init();
    v_debug_menu_init();

    while (true)
    {
        v_app_polling_task();
    }
}
