/******************************************************************************
 * nvm_driver_pico_flash.c
 *
 * nvmparams storage driver for the flash chip an RP2040 or RP2350 runs from.
 *
 * It only touches the sectors that skeleton_reserve_nvm() in CMakeLists.txt sets
 * aside, _nvm_start to _nvm_end.
 *
 * The program cannot be read from the flash while the flash is being written,
 * so each step runs with interrupts off and the other core held off, through the
 * SDK's flash_safe_execute(). The longest step is a sector erase, typically tens
 * of ms. If core 1 is running, it must have called
 * flash_safe_execute_core_init(); without that a write fails, or asserts in a
 * Debug build.
 *
 * Call from the main loop, never from an interrupt.
 ******************************************************************************/

#include <string.h>

#include "hardware/flash.h"
#include "pico/flash.h"

#include "nvmparams.h"

#define OTHER_CORE_TIMEOUT_MS   100U

typedef struct
{
    uint32_t       u32_offset;          /* from the start of the flash */
    uint32_t       u32_size;
    const uint8_t *p_u8_data;           /* in RAM; NULL = erase */
}
flash_step_t;

static void v_flash_step(void *p_v_step)
{
    const flash_step_t *p_x_step = (const flash_step_t *) p_v_step;

    if (p_x_step->p_u8_data == NULL)
    {
        flash_range_erase(p_x_step->u32_offset, p_x_step->u32_size);
    }
    else
    {
        flash_range_program(p_x_step->u32_offset, p_x_step->p_u8_data, p_x_step->u32_size);
    }
}

/* Interrupts get a chance to run between one step and the next. */
static bool b_flash_do(uintptr_t ux_address, uint32_t u32_size, const uint8_t *p_u8_data)
{
    flash_step_t x_step =
    {
        .u32_offset = (uint32_t) (ux_address - XIP_BASE),
        .u32_size   = u32_size,
        .p_u8_data  = p_u8_data
    };

    return flash_safe_execute(v_flash_step, &x_step, OTHER_CORE_TIMEOUT_MS) == PICO_OK;
}

static bool b_media_is_valid(const nvm_media_t *p_x_media)
{
    return (p_x_media != NULL) && (p_x_media->p_v_data != NULL) && (p_x_media->u32_size != 0U)
           && (p_x_media->ux_address >= (uintptr_t) _nvm_start)
           && (p_x_media->ux_address <= (uintptr_t) _nvm_end)
           && (p_x_media->u32_size <= (uintptr_t) _nvm_end - p_x_media->ux_address);
}

nvm_error_t x_nvm_drv_pico_flash_read(const nvm_media_t *p_x_media)
{
    if (!b_media_is_valid(p_x_media))
    {
        return NVM_ERROR_PARAMETER;
    }
    memcpy(p_x_media->p_v_data, (const void *) p_x_media->ux_address, p_x_media->u32_size);
    return NVM_ERROR_NONE;
}

/* Erases the sectors, then programs 256-byte pages from the last to the first.
 * The first page holds the pool's signature, so a write that is cut short leaves
 * no signature and cannot be taken for a good copy. */
nvm_error_t x_nvm_drv_pico_flash_write(const nvm_media_t *p_x_media)
{
    static uint8_t au8_page[FLASH_PAGE_SIZE];
    const uint8_t *p_u8_source;
    uint32_t       u32_erase_size;
    uint32_t       u32_page;

    if (!b_media_is_valid(p_x_media) || ((p_x_media->ux_address % FLASH_SECTOR_SIZE) != 0U))
    {
        return NVM_ERROR_PARAMETER;
    }

    p_u8_source    = (const uint8_t *) p_x_media->p_v_data;
    u32_erase_size = (p_x_media->u32_size + FLASH_SECTOR_SIZE - 1U) & ~(FLASH_SECTOR_SIZE - 1U);

    for (uint32_t u32_done = 0U; u32_done < u32_erase_size; u32_done += FLASH_SECTOR_SIZE)
    {
        if (!b_flash_do(p_x_media->ux_address + u32_done, FLASH_SECTOR_SIZE, NULL))
        {
            return NVM_ERROR_DEVICE;
        }
    }

    u32_page = (p_x_media->u32_size + FLASH_PAGE_SIZE - 1U) / FLASH_PAGE_SIZE;
    while (u32_page-- > 0U)
    {
        uint32_t u32_start = u32_page * FLASH_PAGE_SIZE;
        uint32_t u32_left  = p_x_media->u32_size - u32_start;

        memset(au8_page, 0xFF, sizeof(au8_page));           /* 0xFF leaves flash erased */
        memcpy(au8_page, &p_u8_source[u32_start],
               (u32_left < FLASH_PAGE_SIZE) ? u32_left : FLASH_PAGE_SIZE);
        if (!b_flash_do(p_x_media->ux_address + u32_start, FLASH_PAGE_SIZE, au8_page))
        {
            return NVM_ERROR_DEVICE;
        }
    }

    /* The SDK's flash calls report no errors, so compare. */
    return (memcmp((const void *) p_x_media->ux_address, p_u8_source, p_x_media->u32_size) == 0)
           ? NVM_ERROR_NONE : NVM_ERROR_DEVICE;
}

nvm_error_t x_nvm_drv_pico_flash_erase_all(void)
{
    for (uintptr_t ux = (uintptr_t) _nvm_start; ux < (uintptr_t) _nvm_end; ux += FLASH_SECTOR_SIZE)
    {
        if (!b_flash_do(ux, FLASH_SECTOR_SIZE, NULL))
        {
            return NVM_ERROR_DEVICE;
        }
    }
    return NVM_ERROR_NONE;
}
