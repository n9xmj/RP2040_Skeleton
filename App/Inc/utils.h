/******************************************************************************
 * utils.h
 *
 * Console input and text helpers, from the STM32 skeleton's utils module.
 ******************************************************************************/

#ifndef UTILS_H
#define UTILS_H

#include <stdint.h>

/* Called over and over while a function here waits for input. Does nothing
 * unless the application defines its own version. */
void v_app_polling_task(void);

/* Get a character from the console, waiting until there is one. */
int i_getchar_blocking(void);

/* Get one line of text, with echo and editing, waiting until it is complete.
 *
 * Backspace deletes, Ctrl-X clears the line. The echo goes to stderr, so it
 * shows even while stdout is muted.
 *
 * p_c_entry needs room for u16_length_limit characters plus the final zero.
 * Returns the length, -1 if cancelled with ESC, or -2 if abandoned with Ctrl-C,
 * which prints nothing. */
int i_getline(char *p_c_entry, uint16_t u16_length_limit);

void v_newline(void);                               /* CR/LF */
void v_conditional_newline(void);                   /* CR/LF unless already at the start of a line */
void v_repeat_char(char c_char, int16_t i16_repeat); /* If negative, |i16_repeat| times plus CR/LF */
uint8_t u8_hexchar_to_int(char c_digit);            /* 0..15, or 0xFF if not a hex digit */
char u8_int_to_hexchar(uint8_t u8_digit);           /* '0'..'9', 'A'..'F' */

/* CRC-32 as used by zip and Ethernet. */
uint32_t u32_crc32(const void *p_v_data, uint32_t u32_size);

#endif // UTILS_H
