/******************************************************************************
 * queue_test.c
 *
 * Hardware test of jobs and event_queue: a timer interrupt adds numbered
 * entries to both every 50 us while the main program takes them out, first
 * keeping up, then falling behind so that both overflow. Every entry must come
 * out once, in order and undamaged, or be counted as lost.
 ******************************************************************************/

#include <stdio.h>
#include <string.h>

#include "device_config.h"
#include "event_queue.h"
#include "jobs.h"
#include "stdio_retarget.h"

DECLARE_UART_STREAM_STATIC_BUFFER(s_au8_rx, DEV_CONFIG_CONSOLE_RX_SIZE);
DECLARE_UART_STREAM_STATIC_BUFFER(s_au8_tx, DEV_CONFIG_CONSOLE_TX_SIZE);

#define TICK_US             50
#define MAX_PAYLOAD         37U
#define FROM_INTERRUPT      0U
#define FROM_MAIN           1U

static event_queue_handle_t s_x_events;
static uint32_t             s_au32_event_ring[256];

/* Written by the interrupt. */
static volatile uint32_t    s_u32_events_offered;
static volatile uint32_t    s_u32_jobs_offered;

/* What came out. */
static uint32_t s_u32_events_got, s_u32_event_gaps, s_u32_events_bad;
static uint32_t s_au32_job_next[2], s_u32_jobs_got, s_u32_job_gaps, s_u32_jobs_reported_lost;
static uint32_t s_u32_main_jobs_offered;
static uint32_t s_u32_passed, s_u32_failed;

static void v_check(const char *pc_name, uint32_t u32_want, uint32_t u32_got)
{
    bool b_ok = (u32_want == u32_got);

    printf("%s  %-44s expected %lu, got %lu\n", b_ok ? "PASS" : "FAIL", pc_name,
           (unsigned long) u32_want, (unsigned long) u32_got);
    if (b_ok) { s_u32_passed++; } else { s_u32_failed++; }
}

static bool b_producer(repeating_timer_t *p_x_timer)
{
    uint8_t  au8_payload[MAX_PAYLOAD];
    uint32_t u32_seq = s_u32_events_offered;
    uint16_t u16_len = (uint16_t) (u32_seq % (MAX_PAYLOAD + 1U));

    (void) p_x_timer;
    memset(au8_payload, (int) (u32_seq & 0xFFU), u16_len);
    (void) x_event_queue_put(&s_x_events, (uint16_t) u32_seq, u16_len, au8_payload);
    s_u32_events_offered = u32_seq + 1U;

    v_job_add_with_params(NULL, JOB_PERIODIC, FROM_INTERRUPT, (uint16_t) s_u32_jobs_offered);
    s_u32_jobs_offered = s_u32_jobs_offered + 1U;
    return true;
}

/* Take out everything that is waiting. */
static void v_drain(void)
{
    uint8_t             au8_payload[MAX_PAYLOAD];
    event_queue_record_t x_record = { .u16_buf_size = sizeof(au8_payload), .pv_data = au8_payload };
    job_t               x_job;
    uint8_t             u8_result;

    while (x_event_queue_get(&s_x_events, &x_record) == EQ_OK)
    {
        uint32_t u32_expected = s_u32_events_got + s_u32_event_gaps;
        uint16_t u16_skipped  = (uint16_t) (x_record.u16_id - (uint16_t) u32_expected);
        uint32_t u32_seq      = u32_expected + u16_skipped;

        s_u32_event_gaps += u16_skipped;
        s_u32_events_got++;
        if (x_record.u16_data_size != (u32_seq % (MAX_PAYLOAD + 1U)))
        {
            s_u32_events_bad++;
        }
        for (uint32_t i = 0U; i < x_record.u16_data_size; i++)
        {
            if (au8_payload[i] != (uint8_t) u32_seq)
            {
                s_u32_events_bad++;
                break;
            }
        }
    }

    while ((u8_result = u8_job_get(NULL, &x_job)) != 0U)
    {
        if (u8_result == 2U)
        {
            s_u32_jobs_reported_lost += x_job.u8_param1;
        }
        else
        {
            uint32_t *p_u32_next = &s_au32_job_next[x_job.u8_param1 & 1U];
            uint16_t u16_skipped = (uint16_t) (x_job.u16_param2 - (uint16_t) *p_u32_next);

            s_u32_job_gaps += u16_skipped;
            *p_u32_next    += u16_skipped + 1U;
            s_u32_jobs_got++;
        }
    }
}

static void v_run(uint32_t u32_ms, uint32_t u32_pause_us, bool b_main_adds_jobs)
{
    repeating_timer_t x_timer;
    uint32_t          u32_start = SYSTEM_TICK();

    s_u32_events_offered = 0U;
    s_u32_jobs_offered = 0U;
    s_u32_events_got = s_u32_event_gaps = s_u32_events_bad = 0U;
    s_au32_job_next[0] = s_au32_job_next[1] = 0U;
    s_u32_jobs_got = s_u32_job_gaps = s_u32_jobs_reported_lost = s_u32_main_jobs_offered = 0U;
    v_event_queue_dropped_reset(&s_x_events);

    hard_assert(add_repeating_timer_us(-TICK_US, b_producer, NULL, &x_timer));
    while (ELAPSED_TIME(u32_start) < u32_ms)
    {
        /* Main adding to the same queue as the interrupt: jobs allow that. */
        for (uint32_t i = 0U; b_main_adds_jobs && (i < 10U); i++)
        {
            v_job_add_with_params(NULL, JOB_PERIODIC, FROM_MAIN, (uint16_t) s_u32_main_jobs_offered++);
        }
        v_drain();
        busy_wait_us(u32_pause_us);
    }
    cancel_repeating_timer(&x_timer);
    v_drain();
}

int main(void)
{
    uart_stream_h_t       h_stream;
    event_queue_config_t  x_config = { .u32_size = sizeof(s_au32_event_ring), .pv_buffer = s_au32_event_ring };

    uart_init(DEV_CONFIG_CONSOLE_UART, DEV_CONFIG_CONSOLE_BAUD);
    gpio_set_function(DEV_CONFIG_CONSOLE_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(DEV_CONFIG_CONSOLE_RX_PIN, GPIO_FUNC_UART);
    h_stream = x_uart_stream_init(DEV_CONFIG_CONSOLE_UART, sizeof(s_au8_rx), s_au8_rx,
                                  sizeof(s_au8_tx), s_au8_tx);
    v_stdio_retarget_attach_stream(h_stream);
    printf("\n=== queue test, " BUILD_CONFIG " build\n");

    v_job_queue_init(NULL, NULL, 0);
    v_check("event queue created", EQ_OK, (uint32_t) x_event_queue_create(&s_x_events, &x_config));

    printf("--- keeping up, 5 s\n");
    v_run(5000U, 200U, true);
    printf("      %lu events, %lu jobs from the interrupt, %lu jobs from main\n",
           (unsigned long) s_u32_events_offered, (unsigned long) s_u32_jobs_offered,
           (unsigned long) s_u32_main_jobs_offered);
    v_check("interrupt ran at full rate", 1U, s_u32_events_offered >= 99900U);
    v_check("events received", s_u32_events_offered, s_u32_events_got);
    v_check("events damaged", 0U, s_u32_events_bad);
    v_check("events dropped", 0U, u32_event_queue_dropped(&s_x_events));
    v_check("jobs received", s_u32_jobs_offered + s_u32_main_jobs_offered, s_u32_jobs_got);
    v_check("jobs missing from the sequence", 0U, s_u32_job_gaps);
    v_check("jobs reported lost", 0U, s_u32_jobs_reported_lost);

    printf("--- falling behind, 2 s\n");
    v_run(2000U, 8000U, false);
    printf("      %lu events, %lu lost; %lu jobs, %lu lost\n",
           (unsigned long) s_u32_events_offered, (unsigned long) s_u32_event_gaps,
           (unsigned long) s_u32_jobs_offered, (unsigned long) s_u32_job_gaps);
    v_check("events were lost", 1U, s_u32_event_gaps > 1000U);
    v_check("events received + dropped", s_u32_events_offered,
            s_u32_events_got + u32_event_queue_dropped(&s_x_events));
    v_check("events damaged", 0U, s_u32_events_bad);
    v_check("jobs were lost", 1U, s_u32_job_gaps > 1000U);
    v_check("jobs received + reported lost", s_u32_jobs_offered, s_u32_jobs_got + s_u32_jobs_reported_lost);

    printf("=== %s: %lu passed, %lu failed\n", s_u32_failed ? "FAILED" : "ALL PASSED",
           (unsigned long) s_u32_passed, (unsigned long) s_u32_failed);
    while (true)
    {
        tight_loop_contents();
    }
}
