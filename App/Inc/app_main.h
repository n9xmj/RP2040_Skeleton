/******************************************************************************
 * app_main.h
 ******************************************************************************/

#ifndef APP_MAIN_H
#define APP_MAIN_H

#include <stdint.h>

/* Calls of the periodic service since start-up. Written by its interrupt. */
extern volatile uint32_t g_u32_periodic_ticks;

#endif // APP_MAIN_H
