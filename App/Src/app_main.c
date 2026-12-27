/******************************************************************************
 * app_main.c
 *
 * Generic starting point for an RP2040 or RP2350 application: start-up banner, logging,
 * console debug menu and automation console. See README.md for what comes next.
 ******************************************************************************/

#include <stdio.h>

#include "hardware/clocks.h"
#include "pico/version.h"

#include "device_config.h"
#include "app_main.h"
#include "blink.h"
#include "debug_menu.h"
#include "jobs.h"
#include "params.h"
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

void v_print_startup_banner(void)
{
#if PICO_RP2040
    const char    *pc_chip = "RP2040 B";
    const unsigned u_revision = rp2040_chip_version();      /* 1 = B0/B1, 2 = B2 */
#else
    const char    *pc_chip = "RP2350 A";
    const unsigned u_revision = rp2350_rom_version();       /* rp2350_chip_version() is 3 for A3 and A4 */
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

#define PERIODIC_JOB_INTERVAL_MS        1000

volatile uint32_t g_u32_periodic_ticks;

static repeating_timer_t s_x_periodic_timer;

/* Runs in an interrupt every PERIODIC_TIMER_INTERVAL_MS. Keep it short, and do
 * not print: count time here, and do the work in the main loop. */
static void v_periodic_service(void)
{
    static uint16_t u16_ms;

    g_u32_periodic_ticks++;
    v_blink_tick();
    v_param_tick();

    u16_ms += PERIODIC_TIMER_INTERVAL_MS;
    if (u16_ms >= PERIODIC_JOB_INTERVAL_MS)
    {
        u16_ms -= PERIODIC_JOB_INTERVAL_MS;
        v_job_add(NULL, JOB_PERIODIC);
    }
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
 * JOB DISPATCHER
 *==========================================================================*/

uint32_t g_u32_jobs_run;

/* Takes one job from the default queue, if there is one, and does it. */
static void v_process_next_job(void)
{
    job_t x_job;

    if (!u8_job_get(NULL, &x_job))
    {
        return;
    }

    g_u32_jobs_run++;
    LOGCT(LOG_JOBS, "Next job: #%u", x_job.u8_id);

    switch (x_job.u8_id)
    {
        case JOB_PERIODIC:              /* once a second; nothing to do yet */
            break;

        case JOB_BLINK:
            v_blink_job();
            break;

        case JOB_QUEUE_OVERFLOW:
            LOGC(LOG_SYSTEM, LOGC_WARNING, "Job queue overflow, %u job(s) lost", x_job.u8_param1);
            break;

        default:
            break;
    }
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
    v_process_next_job();
    v_param_service();
}

int main(void)
{
    x_get_reset_source();
    v_console_init();                   /* first: earlier output would be lost */
    v_print_startup_banner();
    v_job_queue_init(NULL, NULL, 0);    /* before the interrupt that adds jobs */
    v_param_init();                     /* before anything that uses a setting */
    v_blink_init();
    v_periodic_init();
    v_debug_menu_init();

    while (true)
    {
        v_app_polling_task();
    }
}
