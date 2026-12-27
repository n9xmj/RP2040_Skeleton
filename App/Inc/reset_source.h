/******************************************************************************
 * reset_source.h
 *
 * Why the chip last started.
 ******************************************************************************/

#ifndef RESET_SOURCE_H
#define RESET_SOURCE_H

#include <stdint.h>

typedef enum
{
    RESET_TYPE_UNKNOWN = 0,
    RESET_TYPE_POWER,           /* power-on or brown-out                       */
    RESET_TYPE_PIN,             /* RUN pin                                     */
    RESET_TYPE_DEBUG_PORT,      /* debugger restarted the whole chip           */
    RESET_TYPE_WATCHDOG,        /* watchdog timed out                          */
    RESET_TYPE_REBOOT,          /* watchdog triggered on purpose: software
                                   reboot, or a UF2 / picotool load            */
    RESET_TYPE_SYSTEM,          /* system reset request: debugger or software  */
    RESET_TYPE_MAX
}
reset_type_t;

typedef struct
{
    uint32_t     u32_chip_reset;        /* chip reset register                 */
    uint32_t     u32_watchdog_reason;   /* watchdog reason register            */
    reset_type_t x_reset_type;
}
reset_source_t;

extern reset_source_t x_reset_source;

/* Work out the reset source and keep it in x_reset_source. Call once, early:
 * it marks watchdog scratch register 0, and a second call would misread that. */
reset_type_t x_get_reset_source(void);

const char *pc_reset_source_description(reset_type_t x_reset_type);

#endif // RESET_SOURCE_H
