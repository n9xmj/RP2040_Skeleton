/******************************************************************************
 * blink.h
 *
 * Demo: blink the onboard LED through the periodic interrupt and the job queue.
 *
 * To remove it: delete blink.c and blink.h, and every line that mentions blink
 * in app_main.c, debug_menu.c, automation_commands.c, jobs.h, CMakeLists.txt
 * and test/skeleton_test.py.
 ******************************************************************************/

#ifndef BLINK_H
#define BLINK_H

#include <stdbool.h>
#include <stdint.h>

#define BLINK_INTERVAL_DEFAULT_MS   500U
#define BLINK_INTERVAL_MAX_MS       60000U

void v_blink_init(void);

/* Every periodic interrupt: adds a JOB_BLINK to the job queue when it is time. */
void v_blink_tick(void);

/* The job itself, in the main loop: toggles the LED. */
void v_blink_job(void);

/* Time from one toggle to the next, so a full blink takes twice this.
 *
 * 0 turns the LED off and stops: no more jobs are added, and the pin is not
 * touched again until a nonzero interval is set. Set it to 0 to use the LED for
 * something else. Setting a nonzero interval takes the pin back.
 *
 * Returns false, changing nothing, if above BLINK_INTERVAL_MAX_MS. Main loop
 * only. */
bool b_blink_set_interval(uint32_t u32_ms);

uint32_t u32_blink_get_interval(void);
uint32_t u32_blink_get_toggles(void);       /* since start-up */
bool     b_blink_led_is_on(void);           /* read back from the pin */

#endif // BLINK_H
