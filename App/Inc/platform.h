/******************************************************************************
 * platform.h
 *
 * Hardware-interface macros, with the STM32 skeleton's names.
 ******************************************************************************/

#ifndef PLATFORM_H
#define PLATFORM_H

#include "hardware/sync.h"
#include "pico/stdlib.h"

#define MAYBE_UNUSED        __attribute__((unused))
#define NEVER_RETURNS       __attribute__((noreturn))

/* Interrupts off on the calling core only; the other core keeps running. Use
 * both in the same block of code. */
#define SAVE_AND_DISABLE_INTERRUPTS()   uint32_t u32_irq_state = save_and_disable_interrupts()
#define RESTORE_INTERRUPTS()            restore_interrupts(u32_irq_state)

/* Milliseconds since reset, 32 bits. From the 1 us hardware timer, so nothing
 * has to be running to keep it going. */
#define SYSTEM_TICK()       to_ms_since_boot(get_absolute_time())
#define ELAPSED_TIME(ts)    (SYSTEM_TICK() - (ts))

/* How often v_periodic_service() in app_main.c is called, from an interrupt. */
#define PERIODIC_TIMER_INTERVAL_MS  1

/* Called over and over by anything that waits, so the rest of the application
 * keeps running. Defined in app_main.c; the version in utils.c does nothing. */
void v_app_polling_task(void);
#define PUMP_POLLING_TASK() v_app_polling_task()

/* No watchdog yet. */
#define KICK_WATCHDOG()     do { } while (0)

#endif // PLATFORM_H
