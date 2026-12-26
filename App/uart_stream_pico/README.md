# uart_stream_pico

Ring-buffered streaming serial I/O on UART0, UART1 or both, for the RP2040 and RP2350 (Pico SDK).
Same function names and behaviour as the STM32 `uart_stream` module.

| Version | Link this | Status |
|---|---|---|
| Interrupt-driven | `uart_stream_pico_irq` | tested on an RP2040; builds for the RP2350 but not run there |
| DMA | `uart_stream_pico_dma` | tested on an RP2040; builds for the RP2350 but not run there |

Both use the same header, so changing version is one line in the application's `CMakeLists.txt`.
Link only one.

## Which one?

| | Interrupt-driven | DMA |
|---|---|---|
| Interrupts per MB at 921600 (measured) | 65,579 | 1,028 |
| Receiving while interrupts are off, e.g. a flash erase | 32 bytes, then data is lost | until the ring is full |
| When the receive ring overflows | newest bytes lost | oldest bytes lost |
| Uses | the UART's interrupt | also 2 DMA channels per UART and one shared DMA interrupt |
| Code size, Release, RP2040 | about 3.3 KB | about 4.2 KB |

Prefer DMA unless its channels are needed elsewhere.

## Adding it to a project

1. Copy this directory to `App/uart_stream_pico/`.
2. Copy `uart_stream_pico_config_template.h` to `App/Inc/uart_stream_pico_config.h`.
3. In `CMakeLists.txt`, after `pico_sdk_init()`:

   ```cmake
   add_subdirectory(App/uart_stream_pico)
   # ... after add_executable(my_app ...)
   target_include_directories(my_app PRIVATE App/Inc)
   target_link_libraries(my_app pico_stdlib uart_stream_pico_dma)   # or ..._irq
   ```

4. Initialise the UART and its pins with the SDK, then bind it:

   ```c
   DECLARE_UART_STREAM_STATIC_BUFFER(au8_rx, 1024);
   DECLARE_UART_STREAM_STATIC_BUFFER(au8_tx, 1024);

   uart_init(uart1, 115200);
   gpio_set_function(TX_PIN, GPIO_FUNC_UART);
   gpio_set_function(RX_PIN, GPIO_FUNC_UART);
   h_stream = x_uart_stream_init(uart1, sizeof(au8_rx), au8_rx, sizeof(au8_tx), au8_tx);
   ```

## Rules

- Ring sizes are powers of two, 16 to 32768, and buffers are aligned to their size. The macro
  above takes care of both.
- Turn off the SDK's UART stdio (`pico_enable_stdio_uart(my_app 0)`) if it uses the same UART.
- Use a stream only from the core that bound it.
- Before a reset, call `v_uart_stream_tx_flush()`. It waits until the last bit has left the chip.

The functions are documented in `uart_stream_pico.h`.

## Files

| File | Contents |
|---|---|
| `uart_stream_pico.h` | public API |
| `uart_stream_pico_common.c` | everything that does not depend on how bytes move |
| `uart_stream_pico_irq.c` | interrupt version |
| `uart_stream_pico_dma.c` | DMA version |
| `uart_stream_pico_priv.h` | private: state, and the interface between common code and version |
