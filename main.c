/******************************************************************************
 * RP2040_Skeleton -- placeholder main
 *
 * Proves the project builds and the console works. Nothing has been ported
 * from G0B1_Skeleton yet; see README.md for the findings and the plan.
 ******************************************************************************/

#include <stdio.h>
#include "pico/stdlib.h"

int main(void)
{
    uint32_t u32_count = 0;

    stdio_init_all();
    printf("\r\nRP2040_Skeleton placeholder, built " __DATE__ " " __TIME__ "\r\n");

    while (true)
    {
        printf("alive %lu\r\n", (unsigned long) u32_count++);
        sleep_ms(1000);
    }
}
