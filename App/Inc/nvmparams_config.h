/******************************************************************************
 * nvmparams_config.h
 *
 * This project's configuration for the vendored nvmparams module. See
 * App/nvmparams/nvmparams_config.h.example for every setting explained.
 *
 * DO NOT #include THIS FILE DIRECTLY. nvmparams.h includes it for you.
 ******************************************************************************/

#ifndef NVMPARAMS_H_INSIDE
#error "Do not include nvmparams_config.h directly -- include nvmparams.h instead."
#endif

#ifndef NVMPARAMS_CONFIG_H
#define NVMPARAMS_CONFIG_H

#include "logging_config.h"

/* Bytes, and RAM used for as long as the pool is open. Each copy takes at least
 * one 4 KB flash sector, so up to 0x1000 costs no more flash. */
#define NVM_POOL_SIZE_DEFAULT               0x200

/* Part of the stored layout. SET ONCE, NEVER CHANGE: a different value misreads
 * every pool already written. Must be a multiple of 4. */
#define NVM_LABEL_MAX_LENGTH                16

/* The pool's RAM is a static buffer in params.c. */
#define NVM_ENABLE_INTERNAL_MALLOC          0

#define NVM_LOG_ERROR(fmt, ...)             LOGCT(LOG_NVM, fmt, ##__VA_ARGS__)

/* Parameter IDs. Add new ones AT THE END: inserting one renumbers those after
 * it, and their stored values are then read as something else. */
typedef enum
{
    /* Example parameter. Replace with your project's own. */
    NVM_PARAM_TEST_1 = NVM_ID_APP_FIRST,

    NVM_PARAM_APP_LAST                      /* marker, not a parameter */
}
app_nvm_param_t;

_Static_assert(NVM_PARAM_APP_LAST <= NVM_ID_APP_MAX, "too many NVM parameter IDs");

/* Storage driver: nvm_driver_pico_flash.c. Addresses are memory addresses in
 * the flash that CMakeLists.txt reserves. */
extern nvm_error_t x_nvm_drv_pico_flash_read (const nvm_media_t *p_x_media);
extern nvm_error_t x_nvm_drv_pico_flash_write(const nvm_media_t *p_x_media);

/* Erases all reserved flash, whatever it holds. */
extern nvm_error_t x_nvm_drv_pico_flash_erase_all(void);

/* The reserved flash, from the linker script. */
extern uint8_t _nvm_start[];
extern uint8_t _nvm_end[];

#endif /* NVMPARAMS_CONFIG_H */
