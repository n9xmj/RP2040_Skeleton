/******************************************************************************
 * logging_port.c
 *
 * Gives the logging module its millisecond timestamp.
 ******************************************************************************/

#include "logging.h"
#include "platform.h"

uint32_t u32_log_timestamp_ms(void)
{
    return SYSTEM_TICK();
}
