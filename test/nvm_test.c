/******************************************************************************
 * nvm_test.c
 *
 * Hardware test of nvmparams with nvm_driver_pico_flash.c. ERASES the stored
 * settings.
 *
 * First, storing and reading back, and damaged copies. Then NUM_CUTS saves that a
 * watchdog reset cuts short at a random moment. After each one the setting must
 * have either the value being saved or the one before it.
 *
 * A reset is not a power failure: the flash chip keeps its power and finishes
 * the step it was doing. What is tested is a save that stops between steps.
 ******************************************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hardware/flash.h"
#include "hardware/watchdog.h"
#include "pico/flash.h"

#include "device_config.h"
#include "nvmparams.h"
#include "stdio_retarget.h"
#include "utils.h"

DECLARE_UART_STREAM_STATIC_BUFFER(s_au8_rx, DEV_CONFIG_CONSOLE_RX_SIZE);
DECLARE_UART_STREAM_STATIC_BUFFER(s_au8_tx, DEV_CONFIG_CONSOLE_TX_SIZE);

#define NUM_COPIES      (DEV_CONFIG_NVM_FLASH_SIZE / FLASH_SECTOR_SIZE)
#define NUM_CUTS        200U
#define STATE_MAGIC     0x4E564D54U

/* Kept through a watchdog reset. */
typedef struct
{
    uint32_t u32_magic;
    uint32_t u32_cuts;
    uint32_t u32_saved;                 /* what the flash certainly holds */
    uint32_t u32_saving;                /* what was being saved at the reset */
    uint32_t u32_save_returned;         /* the save had finished */
    uint32_t u32_save_us_min;
    uint32_t u32_save_us_max;
    uint32_t u32_kept_old;
    uint32_t u32_got_new;
    uint32_t u32_unfinished_copies;
    uint32_t u32_half_written;
    uint32_t u32_wrong;
    uint32_t u32_passed;
    uint32_t u32_failed;
}
state_t;

static state_t __uninitialized_ram(s_x_state);

static nvm_pool_t s_x_pool;
static uint32_t   s_au32_ram[NVM_POOL_SIZE_DEFAULT / sizeof(uint32_t)];

static void v_check(const char *pc_name, int32_t i32_want, int32_t i32_got)
{
    bool b_ok = (i32_want == i32_got);

    printf("%s  %-44s expected %ld, got %ld\n", b_ok ? "PASS" : "FAIL", pc_name,
           (long) i32_want, (long) i32_got);
    if (b_ok) { s_x_state.u32_passed++; } else { s_x_state.u32_failed++; }
}

static nvm_error_t x_open(nvm_init_policy_t x_policy)
{
    const nvm_pool_config_t x_config =
    {
        .p_c_label       = "NVM_TEST",
        .pfn_read        = x_nvm_drv_pico_flash_read,
        .pfn_write       = x_nvm_drv_pico_flash_write,
        .pfn_crc         = u32_crc32,
        .ux_base_address = (uintptr_t) _nvm_start,
        .u32_size        = NVM_POOL_SIZE_DEFAULT,
        .u32_alloc_unit  = FLASH_SECTOR_SIZE,
        .p_v_ram_buffer  = s_au32_ram,
        .u8_wear_blocks  = NUM_COPIES,
        .x_init_policy   = x_policy
    };

    return x_nvm_pool_init(&s_x_pool, &x_config);
}

static uint32_t u32_get(void)
{
    uint32_t u32_value = 0xFFFFFFFFU;

    (void) x_nvm_get(&s_x_pool, NVM_PARAM_TEST_1, &u32_value);
    return u32_value;
}

static nvm_error_t x_save(uint32_t u32_value)
{
    (void) x_nvm_set(&s_x_pool, NVM_PARAM_TEST_1, &u32_value);
    return x_nvm_commit(&s_x_pool);
}

/* Clear one byte of a stored copy, as failing flash might. */
static uint32_t s_u32_damage_offset;

static void v_do_damage(void *p_v_page)
{
    flash_range_program(s_u32_damage_offset, (const uint8_t *) p_v_page, FLASH_PAGE_SIZE);
}

static void v_damage(uint32_t u32_copy, uint32_t u32_byte)
{
    static uint8_t au8_page[FLASH_PAGE_SIZE];

    memset(au8_page, 0xFF, sizeof(au8_page));       /* 0xFF changes nothing */
    au8_page[u32_byte] = 0U;
    s_u32_damage_offset = (uint32_t) ((uintptr_t) _nvm_start - XIP_BASE) + (u32_copy * FLASH_SECTOR_SIZE);
    hard_assert(flash_safe_execute(v_do_damage, au8_page, 100U) == PICO_OK);
}

static void v_test_storage(void)
{
    const uint32_t u32_value_byte = sizeof(nvm_header_t) + sizeof(nvm_object_t);
    uint32_t u32_default = 1000U;
    uint32_t u32_copies_used = 0U;
    uint32_t u32_bad = 0U;
    uint8_t  u8_live;
    nvm_media_t x_media = { .ux_address = (uintptr_t) _nvm_start - FLASH_SECTOR_SIZE,
                            .u32_size = sizeof(s_au32_ram), .p_v_data = s_au32_ram };

    printf("--- storing, flash 0x%08lX to 0x%08lX\n", (unsigned long) (uintptr_t) _nvm_start,
           (unsigned long) (uintptr_t) _nvm_end);
    v_check("reserved bytes", DEV_CONFIG_NVM_FLASH_SIZE, _nvm_end - _nvm_start);
    v_check("write below the reserved flash refused", NVM_ERROR_PARAMETER,
            x_nvm_drv_pico_flash_write(&x_media));
    x_media.ux_address = (uintptr_t) _nvm_end;
    v_check("write above the reserved flash refused", NVM_ERROR_PARAMETER,
            x_nvm_drv_pico_flash_write(&x_media));

    v_check("erase all", NVM_ERROR_NONE, x_nvm_drv_pico_flash_erase_all());
    v_check("blank flash is formatted", NVM_ERROR_POOL_FORMATTED, x_open(NVM_INIT_FORMAT_IF_BLANK));
    v_check("setting created", NVM_ERROR_NONE,
            x_nvm_create(&s_x_pool, NVM_PARAM_TEST_1, sizeof(u32_default), &u32_default));

    v_check("saved", NVM_ERROR_NONE, x_nvm_commit(&s_x_pool));

    s_x_state.u32_save_us_min = UINT32_MAX;
    for (uint32_t i = 1U; i <= 2U * NUM_COPIES; i++)
    {
        uint32_t u32_start = time_us_32();
        uint32_t u32_took;

        u32_bad += (x_save(1000U + i) != NVM_ERROR_NONE);
        u32_took = time_us_32() - u32_start;
        s_x_state.u32_save_us_min = MIN(s_x_state.u32_save_us_min, u32_took);
        s_x_state.u32_save_us_max = MAX(s_x_state.u32_save_us_max, u32_took);

        u32_bad += (x_open(NVM_INIT_REQUIRE_VALID) != NVM_ERROR_NONE);
        u32_bad += (u32_get() != 1000U + i);
        u32_copies_used |= 1U << s_x_pool.u8_live_block;
    }
    v_check("8 saves, each read back: errors", 0, (int32_t) u32_bad);
    printf("      a save takes %lu to %lu us\n", (unsigned long) s_x_state.u32_save_us_min,
           (unsigned long) s_x_state.u32_save_us_max);
    v_check("copies used in turn", (1 << NUM_COPIES) - 1, (int32_t) u32_copies_used);

    printf("--- damaged copies\n");
    u8_live = s_x_pool.u8_live_block;
    v_damage(u8_live, u32_value_byte);
    v_check("newest damaged: still opens", NVM_ERROR_NONE, x_open(NVM_INIT_REQUIRE_VALID));
    v_check("previous value loaded", (int32_t) (1000U + 2U * NUM_COPIES - 1U), (int32_t) u32_get());
    v_check("damaged copy repaired", 1, s_x_pool.u8_repaired_blocks);
    v_check("reopened: nothing left to repair", 0,
            (x_open(NVM_INIT_REQUIRE_VALID) != NVM_ERROR_NONE) + s_x_pool.u8_repaired_blocks);

    for (uint32_t i = 0U; i < NUM_COPIES; i++)
    {
        v_damage(i, u32_value_byte);
    }
    v_check("all damaged: refused when told to", NVM_ERROR_POOL_CORRUPT, x_open(NVM_INIT_FORMAT_IF_BLANK));
    v_check("all damaged: starts over when told to", NVM_ERROR_POOL_REFORMATTED,
            x_open(NVM_INIT_FORMAT_IF_INVALID));
    v_check("no old setting left", NVM_ERROR_OBJECT_NOT_FOUND,
            x_nvm_get(&s_x_pool, NVM_PARAM_TEST_1, &u32_default));
}

/* Start a save and have the watchdog reset the chip during it, or just after:
 * one time in four at any moment, otherwise near the end, where the data is
 * being written. */
static void __attribute__((noreturn)) v_cut_a_save(void)
{
    uint32_t u32_from_us = 0U;
    uint32_t u32_to_us = s_x_state.u32_save_us_max + 4000U;
    uint32_t u32_cut_us;
    uint32_t u32_watchdog_ms;

    s_x_state.u32_cuts++;
    s_x_state.u32_saving = s_x_state.u32_saved + 1U;
    s_x_state.u32_save_returned = 0U;

    srand(s_x_state.u32_cuts * 2654435761U);
    if ((s_x_state.u32_cuts % 4U) != 0U)
    {
        u32_from_us = s_x_state.u32_save_us_min - 1000U;
    }
    u32_cut_us = u32_from_us + ((uint32_t) rand() % (u32_to_us - u32_from_us));

    /* The watchdog counts whole ms, so wait before starting to save. */
    u32_watchdog_ms = (u32_cut_us / 1000U) + 1U;
    watchdog_reboot(0, 0, u32_watchdog_ms);
    busy_wait_us((u32_watchdog_ms * 1000U) - u32_cut_us);
    if (x_save(s_x_state.u32_saving) == NVM_ERROR_NONE)
    {
        s_x_state.u32_save_returned = 1U;
    }
    while (true)
    {
        tight_loop_contents();
    }
}

/* Copies with their last page written, but not the first, which has the signature. */
static uint32_t u32_count_half_written(void)
{
    uint32_t u32_count = 0U;

    for (uint32_t i = 0U; i < NUM_COPIES; i++)
    {
        const uint32_t *p_u32 = (const uint32_t *) (const void *) &_nvm_start[i * FLASH_SECTOR_SIZE];
        const uint32_t u32_last = (NVM_POOL_SIZE_DEFAULT / sizeof(uint32_t)) - 1U;

        u32_count += (p_u32[0] != NVM_DATA_SIGNATURE) && (p_u32[u32_last] != 0xFFFFFFFFU);
    }
    return u32_count;
}

static void v_check_after_cut(void)
{
    uint32_t    u32_half_written = u32_count_half_written();
    nvm_error_t x_status = x_open(NVM_INIT_REQUIRE_VALID);
    uint32_t    u32_value = u32_get();

    s_x_state.u32_half_written += u32_half_written;
    s_x_state.u32_unfinished_copies += s_x_pool.u8_repaired_blocks;
    if ((x_status == NVM_ERROR_NONE) && (u32_value == s_x_state.u32_saving))
    {
        s_x_state.u32_got_new++;
    }
    else if ((x_status == NVM_ERROR_NONE) && (u32_value == s_x_state.u32_saved)
             && !s_x_state.u32_save_returned)
    {
        s_x_state.u32_kept_old++;
    }
    else
    {
        s_x_state.u32_wrong++;
    }
    s_x_state.u32_saved = u32_value;
}

int main(void)
{
    uart_stream_h_t h_stream;
    uint32_t        u32_first = 0U;

    uart_init(DEV_CONFIG_CONSOLE_UART, DEV_CONFIG_CONSOLE_BAUD);
    gpio_set_function(DEV_CONFIG_CONSOLE_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(DEV_CONFIG_CONSOLE_RX_PIN, GPIO_FUNC_UART);
    h_stream = x_uart_stream_init(DEV_CONFIG_CONSOLE_UART, sizeof(s_au8_rx), s_au8_rx,
                                  sizeof(s_au8_tx), s_au8_tx);
    v_stdio_retarget_attach_stream(h_stream);

    if (!watchdog_caused_reboot() || (s_x_state.u32_magic != STATE_MAGIC))
    {
        memset(&s_x_state, 0, sizeof(s_x_state));
        printf("\n=== NVM test, " BUILD_CONFIG " build\n");
        v_test_storage();

        printf("--- %u saves cut short by a reset\n", (unsigned) NUM_CUTS);
        v_check("setting created again", NVM_ERROR_NONE,
                x_nvm_create(&s_x_pool, NVM_PARAM_TEST_1, sizeof(u32_first), &u32_first));
        v_check("saved", NVM_ERROR_NONE, x_nvm_commit(&s_x_pool));
        v_uart_stream_tx_flush(h_stream);
        s_x_state.u32_magic = STATE_MAGIC;
        v_cut_a_save();
    }

    v_check_after_cut();
    if (s_x_state.u32_cuts < NUM_CUTS)
    {
        v_cut_a_save();
    }

    s_x_state.u32_magic = 0U;
    printf("\n      %lu kept the old value, %lu had the new one\n"
           "      %lu unfinished copies repaired, %lu of them half written\n",
           (unsigned long) s_x_state.u32_kept_old, (unsigned long) s_x_state.u32_got_new,
           (unsigned long) s_x_state.u32_unfinished_copies, (unsigned long) s_x_state.u32_half_written);
    v_check("wrong or missing values", 0, (int32_t) s_x_state.u32_wrong);
    v_check("resets really hit unfinished saves", 1, s_x_state.u32_unfinished_copies > (NUM_CUTS / 4U));
    v_check("some of them half written", 1, s_x_state.u32_half_written > 0U);
    v_check("some saves finished first", 1, s_x_state.u32_got_new >= 10U);

    printf("=== %s: %lu passed, %lu failed\n", s_x_state.u32_failed ? "FAILED" : "ALL PASSED",
           (unsigned long) s_x_state.u32_passed, (unsigned long) s_x_state.u32_failed);
    while (true)
    {
        tight_loop_contents();
    }
}
