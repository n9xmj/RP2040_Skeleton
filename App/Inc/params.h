/******************************************************************************
 * params.h
 *
 * The application's settings, kept in flash by nvmparams.
 *
 * A setting changed with x_nvm_set() is saved a few seconds after the last
 * change, or at once by x_nvm_commit(). Main loop only, except where noted.
 ******************************************************************************/

#ifndef PARAMS_H
#define PARAMS_H

#include "nvmparams.h"

extern nvm_pool_t g_x_nvm_param;

/* Example setting. Replace with your project's own. */
extern uint32_t g_u32_test_param_1;

/* Loads every setting, or its default if it was never saved. */
void v_param_init(void);

/* Every periodic interrupt: counts the time since the last change. */
void v_param_tick(void);

/* From the main loop: saves changes once DEV_CONFIG_NVM_COMMIT_DELAY_MS has
 * passed since the last one. */
void v_param_service(void);

#endif // PARAMS_H
