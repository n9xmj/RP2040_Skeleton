/******************************************************************************
 * blink.c
 *
 * Demo: blink the onboard LED through the periodic interrupt and the job queue.
 *
 *   1 ms interrupt      v_blink_tick() counts, and adds a JOB_BLINK when due
 *   main loop           takes the job from the queue and calls v_blink_job()
 *   menu and console    change the interval while it runs
 ******************************************************************************/

#include "device_config.h"
#include "blink.h"
#include "jobs.h"

/* Written by the main loop, read by the interrupt. One aligned 32-bit store, so
 * the interrupt never sees half a value. */
static volatile uint32_t s_u32_interval_ms;

static uint32_t s_u32_toggles;

void v_blink_init(void)
{
    (void) b_blink_set_interval(BLINK_INTERVAL_DEFAULT_MS);
}

void v_blink_tick(void)
{
    static uint32_t u32_elapsed_ms;
    uint32_t        u32_interval_ms = s_u32_interval_ms;

    if (u32_interval_ms == 0U)
    {
        u32_elapsed_ms = 0U;
        return;
    }

    u32_elapsed_ms += PERIODIC_TIMER_INTERVAL_MS;
    if (u32_elapsed_ms >= u32_interval_ms)
    {
        u32_elapsed_ms = 0U;
        v_job_add(NULL, JOB_BLINK);
    }
}

void v_blink_job(void)
{
    if (s_u32_interval_ms == 0U)
    {
        return;                         /* stopped while this job was waiting */
    }
    gpio_xor_mask(1U << DEV_CONFIG_LED_PIN);
    s_u32_toggles++;
}

bool b_blink_set_interval(uint32_t u32_ms)
{
    if (u32_ms > BLINK_INTERVAL_MAX_MS)
    {
        return false;
    }

    if ((s_u32_interval_ms == 0U) && (u32_ms != 0U))
    {
        /* Starting: take the pin, whatever it was used for meanwhile. */
        gpio_init(DEV_CONFIG_LED_PIN);
        gpio_set_dir(DEV_CONFIG_LED_PIN, GPIO_OUT);
    }
    else if ((s_u32_interval_ms != 0U) && (u32_ms == 0U))
    {
        /* Stopping: LED off, once. After this the pin is left alone. */
        gpio_put(DEV_CONFIG_LED_PIN, false);
    }
    s_u32_interval_ms = u32_ms;
    return true;
}

uint32_t u32_blink_get_interval(void)
{
    return s_u32_interval_ms;
}

uint32_t u32_blink_get_toggles(void)
{
    return s_u32_toggles;
}

bool b_blink_led_is_on(void)
{
    return gpio_get(DEV_CONFIG_LED_PIN);
}
