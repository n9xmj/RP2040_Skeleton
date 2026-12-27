/******************************************************************************
 * reset_source.c
 *
 * Why the chip last started.
 *
 * The chip-reset register records only chip-level resets: power, the RUN pin,
 * the debug port. A system reset request, which is what a debugger normally
 * uses, leaves it showing the one before. To tell them apart, a marker is left in
 * watchdog scratch register 0. Chip-level resets clear it; a system reset does
 * not. The SDK and the boot ROM use only scratch registers 4 to 7.
 ******************************************************************************/

#include "pico.h"
#include "hardware/structs/watchdog.h"

#if PICO_RP2040
#include "hardware/structs/vreg_and_chip_reset.h"
#define CHIP_RESET_REG          (vreg_and_chip_reset_hw->chip_reset)
#define CHIP_RESET_POWER        VREG_AND_CHIP_RESET_CHIP_RESET_HAD_POR_BITS
#define CHIP_RESET_PIN          VREG_AND_CHIP_RESET_CHIP_RESET_HAD_RUN_BITS
#define CHIP_RESET_DEBUG_PORT   VREG_AND_CHIP_RESET_CHIP_RESET_HAD_PSM_RESTART_BITS
#else
#include "hardware/structs/powman.h"
#define CHIP_RESET_REG          (powman_hw->chip_reset)
#define CHIP_RESET_POWER        (POWMAN_CHIP_RESET_HAD_POR_BITS | POWMAN_CHIP_RESET_HAD_BOR_BITS)
#define CHIP_RESET_PIN          POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS
#define CHIP_RESET_DEBUG_PORT   (POWMAN_CHIP_RESET_HAD_DP_RESET_REQ_BITS \
                                 | POWMAN_CHIP_RESET_HAD_RESCUE_BITS)
#endif

#include "reset_source.h"

#define SCRATCH_MARKER          0x52535443U

reset_source_t x_reset_source;

reset_type_t x_get_reset_source(void)
{
    uint32_t     u32_chip   = CHIP_RESET_REG;
    uint32_t     u32_reason = watchdog_hw->reason;
    reset_type_t x_type     = RESET_TYPE_UNKNOWN;

    if ((u32_reason & WATCHDOG_REASON_FORCE_BITS) != 0U)
    {
        x_type = RESET_TYPE_REBOOT;
    }
    else if ((u32_reason & WATCHDOG_REASON_TIMER_BITS) != 0U)
    {
        x_type = RESET_TYPE_WATCHDOG;
    }
    else if (watchdog_hw->scratch[0] == SCRATCH_MARKER)
    {
        x_type = RESET_TYPE_SYSTEM;
    }
    else if ((u32_chip & CHIP_RESET_DEBUG_PORT) != 0U)
    {
        x_type = RESET_TYPE_DEBUG_PORT;
    }
    else if ((u32_chip & CHIP_RESET_PIN) != 0U)
    {
        x_type = RESET_TYPE_PIN;
    }
    else if ((u32_chip & CHIP_RESET_POWER) != 0U)
    {
        x_type = RESET_TYPE_POWER;
    }

    watchdog_hw->scratch[0] = SCRATCH_MARKER;

    x_reset_source.u32_chip_reset      = u32_chip;
    x_reset_source.u32_watchdog_reason = u32_reason;
    x_reset_source.x_reset_type        = x_type;
    return x_type;
}

const char *pc_reset_source_description(reset_type_t x_reset_type)
{
    static const char * const ap_c_text[RESET_TYPE_MAX] =
    {
        [RESET_TYPE_UNKNOWN]    = "UNKNOWN",
        [RESET_TYPE_POWER]      = "POWER-ON/BROWN-OUT",
        [RESET_TYPE_PIN]        = "RUN PIN",
        [RESET_TYPE_DEBUG_PORT] = "DEBUG PORT",
        [RESET_TYPE_WATCHDOG]   = "WATCHDOG TIMEOUT",
        [RESET_TYPE_REBOOT]     = "SOFTWARE REBOOT",
        [RESET_TYPE_SYSTEM]     = "SYSTEM RESET (DEBUGGER OR SOFTWARE)",
    };

    return ((unsigned) x_reset_type < RESET_TYPE_MAX) ? ap_c_text[x_reset_type] : "?";
}
