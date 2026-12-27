/******************************************************************************
 * utils.c
 *
 * Console input and text helpers, from the STM32 skeleton's utils module. The
 * reset-cause, delay, RTC and option-byte parts of that module are STM32-only
 * and are not here.
 ******************************************************************************/

#include <stdio.h>

#include "stdio_retarget.h"
#include "utils.h"

#define KEY_CTRL(c)     ((c) - 0x40)
#define KEY_ESC         0x1B
#define KEY_DELETE      0x7F            /* some terminals send this for Backspace */

void __attribute__((weak)) v_app_polling_task(void)
{
}

int i_getchar_blocking(void)
{
    int i_char;

    do
    {
        v_app_polling_task();
        i_char = i_getchar_nonblocking();
    }
    while (i_char < 0);

    return i_char;
}

static void v_erase_echo(int i_count)
{
    while (i_count-- > 0)
    {
        fputs("\b \b", stderr);
    }
}

int i_getline(char *p_c_entry, uint16_t u16_length_limit)
{
    int i_len = 0;

    while (1)
    {
        int i_key = i_getchar_blocking();

        if (i_key == '\r')
        {
            fputs("\r\n", stderr);
            p_c_entry[i_len] = 0;
            return i_len;
        }
        else if ((i_key == '\b') || (i_key == KEY_DELETE))
        {
            if (i_len > 0)
            {
                v_erase_echo(1);
                i_len--;
            }
        }
        else if (i_key == KEY_ESC)
        {
            v_erase_echo(i_len);
            fputs("<Cancel>\r\n", stderr);
            p_c_entry[0] = 0;
            return -1;
        }
        else if (i_key == KEY_CTRL('X'))
        {
            v_erase_echo(i_len);
            i_len = 0;
        }
        else if (i_key == KEY_CTRL('C'))
        {
            /* Prints nothing on purpose: the automation console leaves its
             * interactive mode this way, and a host may be reading the output. */
            p_c_entry[0] = 0;
            return -2;
        }
        else if ((i_key >= 0x20) && (i_len < u16_length_limit))
        {
            fputc(i_key, stderr);
            p_c_entry[i_len++] = (char) i_key;
        }
    }
}

void v_newline(void)
{
    fputs("\r\n", stdout);
}

void v_conditional_newline(void)
{
    if (ui_stdout_chars_after_crlf() != 0U)
    {
        v_newline();
    }
}

void v_repeat_char(char c_char, int16_t i16_repeat)
{
    int i_count = (i16_repeat >= 0) ? i16_repeat : -i16_repeat;

    while (i_count-- > 0)
    {
        putchar(c_char);
    }
    if (i16_repeat < 0)
    {
        v_newline();
    }
}

uint8_t u8_hexchar_to_int(char c_digit)
{
    if ((c_digit >= '0') && (c_digit <= '9'))
    {
        return (uint8_t) (c_digit - '0');
    }
    if ((c_digit >= 'A') && (c_digit <= 'F'))
    {
        return (uint8_t) (c_digit - 'A' + 10);
    }
    if ((c_digit >= 'a') && (c_digit <= 'f'))
    {
        return (uint8_t) (c_digit - 'a' + 10);
    }
    return 0xFF;
}

char u8_int_to_hexchar(uint8_t u8_digit)
{
    return "0123456789ABCDEF"[u8_digit & 0x0FU];
}

uint32_t u32_crc32(const void *p_v_data, uint32_t u32_size)
{
    const uint8_t *p_u8 = (const uint8_t *) p_v_data;
    uint32_t       u32_crc = 0xFFFFFFFFU;

    while (u32_size-- > 0U)
    {
        u32_crc ^= *p_u8++;
        for (uint32_t i = 0U; i < 8U; i++)
        {
            u32_crc = (u32_crc >> 1) ^ (0xEDB88320U & (0U - (u32_crc & 1U)));
        }
    }
    return ~u32_crc;
}
