/******************************************************************************
 * params.c
 *
 * The application's settings, kept in flash by nvmparams.
 *
 * Every save writes the whole pool to the next of NVM_COPIES flash sectors in
 * turn, so the previous save stays intact until the new one is complete.
 ******************************************************************************/

#include <string.h>

#include "hardware/flash.h"

#include "device_config.h"
#include "params.h"
#include "utils.h"

#define NVM_COPIES      (DEV_CONFIG_NVM_FLASH_SIZE / FLASH_SECTOR_SIZE)

/* Marks the pool as this project's. Changing the product name therefore starts
 * the settings over from their defaults. */
#define NVM_POOL_LABEL  PRODUCT_NAME

_Static_assert(sizeof(NVM_POOL_LABEL) - 1U <= NVM_LABEL_MAX_LENGTH,
               "PRODUCT_NAME does not fit the pool's label: define a shorter NVM_POOL_LABEL");
_Static_assert(NVM_POOL_SIZE_DEFAULT <= FLASH_SECTOR_SIZE,
               "each copy of the pool must fit one flash sector, or NVM_COPIES is wrong");

nvm_pool_t g_x_nvm_param;
uint32_t   g_u32_test_param_1;

static uint32_t s_au32_pool[NVM_POOL_SIZE_DEFAULT / sizeof(uint32_t)];

static void v_pool_open(void)
{
    const nvm_pool_config_t x_config =
    {
        .p_c_label       = NVM_POOL_LABEL,
        .pfn_read        = x_nvm_drv_pico_flash_read,
        .pfn_write       = x_nvm_drv_pico_flash_write,
        .pfn_crc         = u32_crc32,
        .ux_base_address = (uintptr_t) _nvm_start,
        .u32_size        = NVM_POOL_SIZE_DEFAULT,
        .u32_alloc_unit  = FLASH_SECTOR_SIZE,
        .p_v_ram_buffer  = s_au32_pool,
        .u8_wear_blocks  = NVM_COPIES,

        /* If no copy at all is good, start over: the flash holds something that
         * is not a pool, and refusing would leave the settings unusable. */
        .x_init_policy   = NVM_INIT_FORMAT_IF_INVALID
    };
    nvm_error_t x_status = x_nvm_pool_init(&g_x_nvm_param, &x_config);

    if (x_status == NVM_ERROR_POOL_REFORMATTED)
    {
        LOGCT(LOG_NVM, "no good copy of the settings: starting from defaults");
    }
    else if ((x_status != NVM_ERROR_NONE) && (x_status != NVM_ERROR_POOL_FORMATTED))
    {
        LOGCT(LOG_NVM, "settings not available, status %d", (int) x_status);
    }
}

/* A pool left behind by another project is valid in every other way: its values
 * would be read as ours. */
static bool b_pool_is_ours(void)
{
    char ac_label[NVM_LABEL_MAX_LENGTH] = {0};

    if (g_x_nvm_param.p_v_data == NULL)
    {
        return true;                    /* not open: nothing to judge */
    }
    memcpy(ac_label, NVM_POOL_LABEL, sizeof(NVM_POOL_LABEL) - 1U);
    return memcmp(((const nvm_header_t *) g_x_nvm_param.p_v_data)->c_label,
                  ac_label, sizeof(ac_label)) == 0;
}

/* Reads one setting into *p_v_value, which holds the default. */
static void v_param_load(nvm_param_id_t x_id, uint16_t u16_size, void *p_v_value)
{
    (void) x_nvm_create(&g_x_nvm_param, x_id, u16_size, p_v_value);
    (void) x_nvm_get(&g_x_nvm_param, x_id, p_v_value);
}

void v_param_init(void)
{
    v_pool_open();
    if (!b_pool_is_ours())
    {
        /* Erase every copy: with one left, that one would be loaded next. */
        LOGCT(LOG_NVM, "settings are another project's: erasing them");
        (void) x_nvm_drv_pico_flash_erase_all();
        v_pool_open();
    }

    g_u32_test_param_1 = 0xDEAD;
    v_param_load(NVM_PARAM_TEST_1, sizeof(g_u32_test_param_1), &g_u32_test_param_1);

    (void) x_nvm_commit(&g_x_nvm_param);    /* writes only if a setting was new */
}

void v_param_tick(void)
{
    v_nvm_commit_timer_tick(&g_x_nvm_param, PERIODIC_TIMER_INTERVAL_MS);
}

/* Not a job from the interrupt: the "time is up" state lasts until the save is
 * done, so every tick until then would add another job. */
void v_param_service(void)
{
    nvm_error_t x_status;

    if (!b_nvm_commit_time_elapsed(&g_x_nvm_param, DEV_CONFIG_NVM_COMMIT_DELAY_MS))
    {
        return;
    }

    x_status = x_nvm_commit(&g_x_nvm_param);
    if ((x_status != NVM_ERROR_NONE) && (x_status != NVM_ERROR_NO_CHANGE))
    {
        LOGCT(LOG_NVM, "saving the settings failed, status %d", (int) x_status);
        v_nvm_commit_timer_reset(&g_x_nvm_param);           /* wait before trying again */
    }
}
