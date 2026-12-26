/******************************************************************************
 * stdio_retarget.h
 *
 * Connects the SDK's stdio (printf, puts, getchar...) to a uart_stream.
 ******************************************************************************/

#ifndef STDIO_RETARGET_H
#define STDIO_RETARGET_H

#include <stdint.h>

#include "uart_stream.h"

/* Route stdio through a bound stream. Output printed before this call is lost,
 * so bind and attach the console first thing in main(). Attach
 * UART_STREAM_HANDLE_INVALID to disconnect stdio again. */
void v_stdio_retarget_attach_stream(uart_stream_h_t h_stream);

/* Console stream handle, or UART_STREAM_HANDLE_INVALID while not attached. */
uart_stream_h_t h_stdio_retarget_get_stream(void);

/* Next character from the console, or -1 at once if there is none.
 *
 * Use this where STM32 code polls getchar(). Under the Pico SDK getchar() never
 * returns until a character arrives, which would stop the main loop. */
int i_getchar_nonblocking(void);

/* v_stdout_mute(1) discards stdout until v_stdout_mute(0). stderr always gets
 * through. A panic message goes to stdout, so it is discarded too while muted. */
void v_stdout_mute(uint8_t u8_mute);
uint8_t u8_stdout_is_muted(void);

/* Characters sent since the last carriage return; 0 at the start of a line. */
unsigned int ui_stdout_chars_after_crlf(void);

#endif // STDIO_RETARGET_H
