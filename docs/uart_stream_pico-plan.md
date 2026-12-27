# uart_stream_pico: implementation plan

Written 2026-12-26 to be worked from cold. Status: **all phases done on an RP2040
and an RP2350.** Update the checklist at the end as phases finish.

Labels used below: **[agreed]** the user approved it; **[plan]** a detail chosen while writing
this plan, change it if there is a good reason and say so; **[bench]** reasoned from
documentation, must be confirmed on hardware.

## 1. Goal

A Pico SDK counterpart of G0B1_Skeleton's `uart_stream`: ring-buffered streaming serial I/O on
UART0, UART1 or both, for bare-metal projects. RP2040 first; the same code should build for
RP2350. Two interchangeable implementations: interrupt-driven and DMA.

Agreed design **[agreed]**:

- One public header, identical for both methods. Switching method is one line in the
  application's `CMakeLists.txt`, with no source changes.
- Method-independent code is shared. Each method file holds only its way of moving bytes.
- Method is chosen per build, not per UART. No runtime dispatch.
- Order: header and common code, interrupt version, one test using only the public API, then the
  DMA version, which must pass the same test unchanged.
- DMA becomes the skeleton's default once both pass.

Not in scope: hardware flow control, 9-bit data, RS-485, use from both cores, USB transport,
mixing methods in one build, changes to G0B1_Skeleton.

## 2. Rules for the work

- **Assume nothing about the board or wiring.** The user has many clone boards. Ask which board,
  flash size, probe and console connection are in use before flashing. `PICO_BOARD=pico` in this
  project is a placeholder.
- G0B1_Skeleton and SwitchTester are read-only references. Never edit vendored modules here.
- Never put machine-specific paths in repo files. Build tool paths are in the workspace
  `SETUP.md` ("only PATH needs setting").
- Commit or push only when the user asks. The repo is local; it has no remote yet.
- Follow the STM32 source's style: `x_`/`u8_`/`p_x_`/`v_`/`b_` prefixes, Allman braces, Doxygen
  comments. Say "port", not "seam".
- Test on hardware, not with mocks.

Reference source: `App/uart_stream/uart_stream.{h,c}` in G0B1_Skeleton (read at `1b46671`). Copy
its Doxygen text where the behaviour is the same.

## 3. Files

```text
App/uart_stream_pico/
  uart_stream_pico.h                  public API
  uart_stream_pico_priv.h             instance type and backend interface (module-private)
  uart_stream_pico_common.c           everything method-independent
  uart_stream_pico_irq.c              interrupt backend
  uart_stream_pico_dma.c              DMA backend
  uart_stream_pico_config_template.h  copy to App/Inc/uart_stream_pico_config.h
  CMakeLists.txt                      the two library targets
  README.md
App/Inc/uart_stream_pico_config.h     this project's settings
App/Inc/uart_stream.h                 one line: #include "uart_stream_pico.h"
test/uart_stream_pico_test.c          hardware test, public API only (exceptions in section 9)
```

`App/Inc/uart_stream.h` exists because `automation_console.c` includes that name and must stay
unmodified. Add it in phase 5.

Method selection **[plan]**: the module's `CMakeLists.txt` defines two INTERFACE libraries,
`uart_stream_pico_irq` and `uart_stream_pico_dma`. Each lists the common source plus its own, the
include directory, and its SDK libraries (`hardware_uart`, `hardware_irq`, `hardware_sync`,
`pico_time`; DMA adds `hardware_dma`). An application links exactly one; linking both fails with
duplicate symbols, which is wanted.

## 4. Public API

Function names, argument order and return values match `uart_stream`. Only the UART type differs.

```c
typedef uint8_t uart_stream_h_t;
#define UART_STREAM_HANDLE_INVALID ((uart_stream_h_t) 0xFFU)
typedef struct uart_stream_instance uart_stream_instance_t;      /* opaque [plan] */

uart_stream_h_t x_uart_stream_init(uart_inst_t *p_x_uart,
                                   uint16_t u16_rx_buf_size, uint8_t *p_u8_rx_buf,
                                   uint16_t u16_tx_buf_size, uint8_t *p_u8_tx_buf);
void     v_uart_stream_deinit(uart_stream_h_t h_stream);

bool     b_uart_stream_tx_byte(uart_stream_h_t h_stream, uint8_t u8_data);
bool     b_uart_stream_tx_byte_blocking(uart_stream_h_t h_stream, uint8_t u8_data,
                                        uint32_t u32_timeout_ms);
uint16_t u16_uart_stream_tx_multi(uart_stream_h_t h_stream,
                                  const uint8_t *p_u8_src, uint16_t u16_len);
uint16_t u16_uart_stream_tx_multi_blocking(uart_stream_h_t h_stream, const uint8_t *p_u8_src,
                                           uint16_t u16_len, uint32_t u32_timeout_ms);
void     v_uart_stream_tx_flush_timeout(uart_stream_h_t h_stream, uint32_t u32_drain_timeout_ms);
void     v_uart_stream_tx_flush(uart_stream_h_t h_stream);

int16_t  i16_uart_stream_rx_byte(uart_stream_h_t h_stream);      /* -1 when empty */
uint16_t u16_uart_stream_rx_multi(uart_stream_h_t h_stream,
                                  uint8_t *p_u8_dest, uint16_t u16_max_len);

uint16_t u16_uart_stream_tx_queue_used(uart_stream_h_t h_stream);
uint16_t u16_uart_stream_tx_queue_free(uart_stream_h_t h_stream);
uint16_t u16_uart_stream_rx_queue_used(uart_stream_h_t h_stream);
uint16_t u16_uart_stream_rx_queue_free(uart_stream_h_t h_stream);
uint32_t u32_uart_stream_get_error_count(uart_stream_h_t h_stream);
void     v_uart_stream_clear_error_count(uart_stream_h_t h_stream);
uint32_t u32_uart_stream_get_isr_service_count(uart_stream_h_t h_stream);
void     v_uart_stream_clear_isr_service_count(uart_stream_h_t h_stream);
bool     b_uart_stream_is_tx_busy(uart_stream_h_t h_stream);
uart_stream_instance_t *p_x_uart_stream_get_instance(uart_stream_h_t h_stream);
uint32_t u32_uart_stream_get_baud(uart_stream_h_t h_stream);
uint32_t u32_uart_stream_set_baud(uart_stream_h_t h_stream, uint32_t u32_baud);
```

Left out: `b_uart_stream_service_uart()`, the family headers and the target table. They exist
only for the STM32 vector table.

### Rules that hold for both methods

- **Init:** the application calls `uart_init()` and sets the pins first, then binds. The handle
  is the UART index **[plan]**. Init returns `UART_STREAM_HANDLE_INVALID` for a bad argument, a
  UART that is not enabled, one already bound, an interrupt already owned by other code, or no
  free DMA channel. A failed init leaves nothing claimed.
- **Ring sizes:** a power of two from 16 to 32768 **[plan: 16]**. A supplied buffer must be
  aligned to its size, checked in both versions. Provide this macro (compiled with the SDK's
  GCC 15.2 for M0+ and M33: right alignment at file and function scope, build error for 1000
  and 65536):

  ```c
  #define DECLARE_UART_STREAM_STATIC_BUFFER(bufname, size)                    \
      static_assert(((size) >= 16) && ((size) <= 32768)                       \
                    && (((size) & ((size) - 1)) == 0),                        \
                    #bufname ": size must be a power of two, 16 to 32768");   \
      static uint8_t bufname[(size)] __attribute__((aligned(size)))
  ```

  It takes the size, not the exponent **[agreed: user finds size more intuitive]**. It supplies
  `static` itself and needs `<assert.h>`. The linker may leave a gap of up to `size - 1` bytes
  in front of each buffer.
- **`NULL` buffer = allocate.** `malloc` does not align, so allocate `2 * size - 1`, keep the raw
  pointer for `free()` and use the aligned address inside it. This costs twice the RAM: document
  it. The SDK's `malloc` panics on failure by default (`PICO_MALLOC_PANIC=1`), so it only returns
  an invalid handle if that is turned off.
- **Whole ring usable:** `free` is the full size when empty, `used` is the full size when full.
- **Receive overflow:** data was lost and the error count went up. The interrupt version drops
  the newest bytes, the DMA version the oldest. Reception recovers by itself.
- **Error count:** non-zero means errors happened. The exact number differs by method. A byte
  received with a line error is still delivered, as on the STM32.
- **Context:** one producer and one consumer per direction, on the core that called init. Not
  for use from an interrupt handler that can interrupt another call on the same stream.
- **Flush means "it has all left the chip"** (user requirement). It blocks until the transmit
  ring, the hardware FIFO **and** the shift register are empty. Typical use is just before a
  software reset. The timeout only prevents an endless wait; it must never be what normally ends
  a flush.
- **Blocking transmit and flush make progress with interrupts masked** and always end by their
  timeout.
- **`set_baud`** does not drain or flush. It returns 0 and changes nothing if the rate is
  unreachable.

### Config header

`UART_STREAM_FLUSH_DRAIN_TIMEOUT_MS` 50 and `UART_STREAM_TX_BLOCK_TIMEOUT_MS` 100 (as in
`uart_stream`; its `UART_STREAM_FLUSH_TC_TIMEOUT_MS` is not needed), plus
`UART_STREAM_PICO_DMA_IRQ_INDEX` 1 and `UART_STREAM_PICO_DMA_RX_COUNT` 0x08000000. Wrap the last
two in `#ifndef` so a test build can override them. `UART_STREAM_MAX_INSTANCES` is `NUM_UARTS`.

## 5. Common code

Ring state, one per direction. Private names: Skeleton's `queue.h` and the SDK's
`pico/util/queue.h` both define `queue_t`.

```c
typedef struct
{
    uint8_t *p_u8_buf;
    void    *p_v_alloc;     /* raw malloc pointer, or NULL */
    uint32_t u32_size;      /* power of two */
    uint32_t u32_head;      /* total bytes produced, free-running */
    uint32_t u32_tail;      /* total bytes consumed, free-running */
} usp_ring_t;               /* index = count & (size - 1); used = head - tail */
```

Fields shared with an interrupt handler are `volatile`. Put a memory barrier between writing data
and publishing `head`, and between reading a count and reading the data it covers.

Backend interface (`uart_stream_pico_priv.h`) **[plan]**:

```c
bool     b_usp_backend_init(uart_stream_instance_t *p_x_inst);   /* releases all on failure */
void     v_usp_backend_deinit(uart_stream_instance_t *p_x_inst);
void     v_usp_backend_tx_kick(uart_stream_instance_t *p_x_inst);       /* idempotent */
uint32_t u32_usp_backend_tx_consumed(uart_stream_instance_t *p_x_inst); /* total bytes */
uint32_t u32_usp_backend_rx_produced(uart_stream_instance_t *p_x_inst); /* total bytes */
uint16_t u16_usp_backend_rx_read(uart_stream_instance_t *p_x_inst,
                                 uint8_t *p_u8_dest, uint16_t u16_max_len);
```

- Transmit: copy in (at most two `memcpy` calls), publish `head`, then kick. **Kick on every pass
  of a blocking loop**, including passes that queued nothing.
- Timeouts use the SDK timer (`time_us_32()` or `to_ms_since_boot()`), which runs with interrupts
  masked.
- Clamp `rx_queue_used` to the ring size: the DMA version can briefly exceed it.
- **Flush differs from the STM32 code.** Use one loop and one deadline: kick, then finish when
  the ring is empty **and** `UARTFR.BUSY` is 0. Do not copy the STM32's separate second wait: it
  allows one character, but up to 33 are still in the FIFO and shift register here.
  - `v_uart_stream_tx_flush_timeout()`: the caller's timeout covers all three stages.
  - `v_uart_stream_tx_flush()`: work out the timeout from the bytes waiting and the actual baud:
    `((used + 33) * 12 * 1000 / baud) + 2` ms, with `UART_STREAM_FLUSH_DRAIN_TIMEOUT_MS` as the
    **minimum**. A fixed 50 ms would cut a message short: 1 KB at 115200 takes 89 ms.
  - Both return nothing, as on the STM32. A caller that must know checks `is_tx_busy` afterwards.
- "Transmitter idle" is `UARTFR.BUSY == 0`. It stays set until the FIFO and shift register are
  empty. `is_tx_busy` is ring not empty, or `BUSY`.
- Actual baud: `4 * uart_clock_get_hz(uart) / (64 * IBRD + FBRD)`.
- `uart_set_baudrate()` **clamps** out-of-range rates instead of failing. Check first: reject 0,
  anything above clock/16, and anything needing an integer divisor of 65535 or more. It also
  disables the UART for about 15 bit times.

## 6. Interrupt backend

- Vector: `UART_IRQ_NUM(uart)`, one handler per UART. If `irq_has_handler()` is already true,
  fail init; `irq_set_exclusive_handler()` would hard-assert.
- **Clear both DMA enables in `UARTDMACR`** and restore them at deinit. `uart_init()` always sets
  them. They are harmless without a channel, but this keeps the state explicit.
- FIFO levels **[plan]**: receive 1/2 (16 bytes), transmit 1/4 (8 bytes), set in `UARTIFLS`.
  Receive must also enable the timeout interrupt (`RTIM`), or a short message stays in the FIFO.
  Do not use the SDK's `uart_set_irqs_enabled()`: it sets different levels.
- Receive handler: read `UARTDR` until `RXFE`. Bits 8 to 10 are framing, parity and break;
  count one error if any is set. Do not use bit 11, see below. Store the byte, or drop it and count an error if the
  ring is full. Only the handler reads `UARTDR`.
- **Overrun trap (measured on an RP2040, 2026-12-26):** the overrun flag in `UARTDR` arrives with
  the *next* byte received, however much later, and nothing clears it first: not draining the
  FIFO, not writing `UARTRSR`, not toggling the FIFO. Using it reports a lost message tail late,
  or blames a new stream for an old overrun. Count the overrun **interrupt** flag instead
  (`OEIM` / `OEIC`): it is raised at once, and clearing it at init is enough.
- **Transmit trap:** the transmit interrupt fires when the FIFO level *passes down through* the
  threshold, not while it is below it. Enabling the interrupt with an empty FIFO does nothing.
  So one fill routine serves both the kick and the handler:
  1. With interrupts masked (`save_and_disable_interrupts()`), clear `TXIC`.
  2. Write bytes until `TXFF` or the ring is empty.
  3. Enable `TXIM` if bytes remain, otherwise disable it.

  This keeps the invariant "ring not empty means the FIFO was just full", so a downward crossing
  always follows. Clear `TXIC` **before** filling; clearing it after can lose a crossing.
- The mask in step 1 lasts for at most 32 register writes.
- `tx_consumed` is `tail`; `rx_produced` is `head`.
- Deinit: mask all UART interrupts, disable the vector, remove the handler, restore FIFO levels.

## 7. DMA backend

### Hardware facts (SDK 2.3.1 headers and the two datasheets)

- `TRANS_COUNT`, read while running, is the number of transfers left, updated as each **write
  completes**. So a byte it counts is already in RAM.
- **Never use live `READ_ADDR` / `WRITE_ADDR` for position.** On the RP2040 they read wrong when
  ring wrap is on or an address does not increment (erratum RP2040-E12). The erratum's workaround
  is `TRANS_COUNT`. The RP2350 fixes this, but use one method for both.
- Writing `TRANS_COUNT` sets the length of the *next* run. A running transfer cannot be extended.
- Ring wrap: 2 to 32768 bytes, naturally aligned, on the read **or** the write address.
- The address registers are not reloaded when a channel restarts; it continues where it stopped.
- RP2040 count: 32 bits. RP2350: 28 bits, with a mode in the top 4 bits that must be masked off
  when reading. Its ENDLESS mode does not count, so it gives no position.
- The UART requests DMA service when the receive FIFO holds one byte, so there is no idle-line
  delay.
- Aborts have errata on both chips (RP2040-E13, RP2350-E5). `dma_channel_cleanup()` follows the
  safe sequence: disable and unchain, mask interrupts, abort and wait for `BUSY`, clear the flag.
- Nothing else may read `UARTDR` or write it while DMA serves the UART.

### Setup

- Two channels per UART from `dma_claim_unused_channel(false)`. Byte transfers. DREQ from
  `uart_get_dreq_num()`. `CHAIN_TO` = itself (the SDK default config).
- `channel_config_set_ring(&cfg, write, log2(size))`: `write` true for receive, false for
  transmit.
- Interrupt line `DMA_IRQ_1` **[plan]**, since example code tends to take `DMA_IRQ_0`
  exclusively. Use `irq_add_shared_handler()`, one handler for all bound UARTs. If
  `irq_get_exclusive_handler()` is non-NULL, fail init: adding a shared handler would assert.
- Before starting: clear `UARTDMACR`, empty the receive FIFO, configure the channels, clear each
  channel's DREQ counter (write `DBG_CTDREQ`), then set `RXDMAE` and `TXDMAE`. Confirmed.
- Leave `DMAONERR` clear, so reception continues after a line error.

### Receive

One long transfer of `UART_STREAM_PICO_DMA_RX_COUNT` bytes into the ring, restarted when it
finishes. The default is 0x08000000 on both chips, about 24 minutes at 921600. The UART FIFO
(about 350 us) covers the restart. Do not use the RP2350 self-trigger mode: the count reloads
before the software total is updated, which makes the position ambiguous.

```c
/* All three steps with interrupts masked. */
if (!dma_channel_is_busy(ch)) { u32_rx_base += COUNT; restart; }
u32_left = trans_count & MASK;
u32_produced = u32_rx_base + (COUNT - u32_left);
```

The same service routine runs from the interrupt and from every read, so a late interrupt does
not matter. Confirmed on the RP2040 over 3000 transfers: `BUSY` reads 1 right after a start, and
`TRANS_COUNT` reads 0 once the channel is idle and never while it is busy.

Limit: if interrupts are masked for more than about 350 us (at 921600) just as the long transfer
ends, and nothing reads the stream, the UART FIFO overruns. That is counted as an error. With the
default count it can only happen once every 128 MB.

Reading, with the DMA possibly lapping the consumer:

1. `p = produced`. If `p - tail > size`: count an error and set `tail = p - size / 2`.
2. Copy up to `max_len` bytes from `tail`.
3. Read `produced` again. If it is more than `size` past the `tail` used in step 2, the copy may
   be damaged: count an error, set `tail = produced - size / 2`, and go back to step 2 once. If
   it fails again, return 0.
4. Otherwise advance `tail`.

Resuming half a ring behind **[plan]** leaves room to finish the copy; resuming at the oldest
byte would be overwritten at once.

### Transmit

State: `tail` (bytes finished in completed transfers), `u32_tx_len`, `b_tx_active`. One
idempotent service routine, called with interrupts masked from the kick and from the handler:

1. If active and the channel is not busy: `tail += u32_tx_len`, clear active.
2. If not active and `head != tail`: set the read address to `&buf[tail & (size - 1)]`, start a
   transfer of `head - tail` bytes, set active.

- `tx_consumed` = `tail + (u32_tx_len - left)` while active, otherwise `tail`. Take the snapshot
  with interrupts masked. The producer can therefore fill right up behind the DMA.
- Ring wrap lets one transfer cross the end of the buffer.
- In the handler, **acknowledge the DMA flag before** running the service routine. A completion
  in between then raises the flag again and is not lost.

### Errors

Bytes read by DMA lose their error bits. Enable only the four error interrupts (`FEIM`, `PEIM`,
`BEIM`, `OEIM`) on the UART vector; the handler counts one and clears them in `UARTICR`. It must
not touch `UARTDR`. Confirmed: a break is counted while DMA is reading.

### Flash erase

While a flash erase or program has interrupts off, a running DMA transfer should continue, since
it needs neither the CPU nor the flash. Confirmed: about 2600 bytes
arrived during a 27 ms erase, all correct. A typical 45 ms sector erase is about 4 KB at
921600, so the ring must be larger than the traffic expected during it. A transmit transfer that
finishes during the erase waits for interrupts before the next one starts.

## 8. Phases

1. **Header, config, common code, CMake.** Done when both library targets compile (stub backend
   allowed for this phase only).
2. **Interrupt backend.**
3. **Test program**, two executables from one source: `usp_test_irq` and `usp_test_dma`.
   Done when `usp_test_irq` passes on hardware.
4. **DMA backend.** Done when `usp_test_dma` passes with the common tests unchanged, plus the
   DMA-only tests.
5. **Skeleton integration.** Link `uart_stream_pico_dma`; set `pico_enable_stdio_uart` to 0, or
   both drain the same FIFO; register an SDK `stdio_driver_t`:
   - `out_chars` uses the blocking transmit and applies the mute flag.
   - `in_chars` returns `PICO_ERROR_NO_DATA` when empty.
   - Leave `out_flush` NULL, or `printf` may wait for the wire.
   - SDK `printf`, `puts` and `putchar` bypass `_write()`, so muting there has no effect.
   - Add `App/Inc/uart_stream.h`. Then continue with the main README's steps.

Build each phase with `-Wall -Wextra`, no warnings from this module, for both `PICO_BOARD=pico`
and `pico2` (separate build directories). Also build once with `CMAKE_BUILD_TYPE=Release`:
missing `volatile` or barriers often only show there.

## 9. Test program

**No jumpers or UART1 pins are needed.** The UART has an internal loopback: set
`UART_UARTCR_LBE_BITS` in `UARTCR` after `uart_init()`, and TX feeds RX inside the chip. Do not
assign UART1 to any pins. Run the tests on UART1 and report through the SDK's ordinary UART0
stdio, which does not involve the module under test.

Print `PASS`/`FAIL` per test with expected and actual values, then one summary line. Keep the
total under about a minute at 921600.

Common tests, run unchanged on both versions:

| # | Test | Expect |
|---|---|---|
| 1 | Bad size, misaligned buffer, double bind, disabled UART | invalid handle; a good init still works afterwards |
| 2 | Send exactly `size` bytes without reading | `used == size`, all correct, no errors |
| 3 | 1 MB pseudo-random stream, varied block sizes | every byte in order, no errors |
| 4 | One byte at a time, both directions | same |
| 5 | Blocking send much larger than the ring | full length returned, data correct |
| 6 | Blocking send at a low baud rate, short timeout | partial count, returns on time |
| 7 | Blocking send with interrupts masked | completes; at most `size` bytes, so receive cannot overflow |
| 8 | Overflow receive, then drain and send a new pattern | error count rises, new pattern correct |
| 9 | Default flush: full 1 KB ring at 921600, and at 9600 (about 1.1 s) | the instant it returns: ring empty, `BUSY` clear, `is_tx_busy` false; every byte received |
| 9a | Flush with a timeout that is too short | returns on time, `is_tx_busy` true |
| 10 | Baud: read back, valid change, unreachable rates | within 1%; 0 and unchanged when unreachable |
| 11 | Send a break with `uart_set_break()` | error count rises, reception recovers |
| 12 | Deinit and init 100 times, then transfer | works; nothing leaks |
| 13 | Both UARTs at once | both streams correct |
| 14 | `NULL` buffers | works; freed at deinit |

Test 7: in the interrupt version, bytes wait in the 32-byte receive FIFO while interrupts are
masked, so limit that case to 32 bytes or the FIFO overruns.

Test 13 also puts UART0 in loopback: flush stdio, turn SDK UART stdio off, detach UART0's pins,
run, then restore pins and stdio and print the result.

DMA-only tests:

| # | Test | Expect |
|---|---|---|
| D1 | Build with `UART_STREAM_PICO_DMA_RX_COUNT=4096`, repeat test 3 | no errors across many restarts |
| D2 | Claim all channels but one, then init | invalid handle; that channel still free |
| D4 | Slow reader, 64-byte ring, 7.5 Mbaud | no block has a jump inside it; every loss is counted |
| D3 | 8 KB rings, start a 4 KB send, erase a flash sector during it | all 4 KB correct, no errors |

D3 erases flash. Use the last sector, check that the program does not reach it, and **tell the
user before running it**. Use `flash_safe_execute()`.

Tests may use SDK and register calls for setup and fault injection (loopback, break, claiming
channels, erase). All data transfer goes through the public API.

Internal loopback uses one clock for both ends, so it does not test rate mismatch or wiring. The
console in phase 5 covers that. A wired UART0-UART1 test is optional and must not be done while a
probe drives the UART0 RX pin.

### Running it

Build with `ninja -C build usp_test_irq`, flash `build/usp_test_irq.elf` over SWD, and read UART0 at
921600. It runs once per reset and takes about 20 seconds. The output is also kept in RAM, so a
probe can read it while a terminal holds the port: wait for `g_u32_test_done` to become 1, then dump
8192 bytes from `g_ac_test_log` (addresses from `arm-none-eabi-nm`).

The console test is separate: build and flash `console_test`, then run
`python test/console_test.py <port>`. Its 60 KB check gets three tries, because the probe's serial
link to the PC drops single bytes now and then: on the bench, with none of our code involved, the SDK's
own console lost a byte or two in about 1 run in 10 with one USB cable; with a better cable, 1 run in 70. The loopback tests do not use that link, and
allow no loss.

The DMA targets are `usp_test_dma` and `usp_test_dma_restart` (D1). They erase the last sector of the
flash size given by the board header.

## 10. Needed from the user

On 2026-12-26 the user said the bench RP2040 board may be flashed at any time and
holds nothing that matters, which covers D3's sector erase on that board. Ask again for any other
board.

## 11. Progress

- [x] 1 Header, config, common code, CMake (2026-12-26)
- [x] 2 Interrupt backend (2026-12-26). Built for `pico` and `pico2`, Debug
  and Release, no module warnings with `-Wall -Wextra -Wshadow`.
- [x] 3 Test program; interrupt version passes (2026-12-26): 96 of 96 checks on an RP2040, Debug and
  Release. 1 MB took 11388 ms against 11378 in theory, with 65579 interrupts. The same on
  an RP2350 (2026-12-27).
- [x] 4 DMA backend (2026-12-26): the 96 common checks unchanged plus 15 DMA-only ones, on an RP2040,
  Debug and Release, with 128 MB and 4 KB receive transfers. 1 MB took 1028 interrupts (interrupt
  version: 65579). D4 fails, as it should, if the driver's check after copying is removed.
  All 111 also pass on an RP2350 (2026-12-27).
- [x] 5 Skeleton integration (2026-12-26): `App/Src/stdio_retarget.c` and `utils.c`, linked with the
  DMA version as CMake target `skeleton_console`. `test/console_test.c` with `console_test.py` on the
  PC passes 17 of 17 on an RP2040, Debug and Release. A 71-character `printf` returns in about 50 us
  (780 us on the wire). G0B1_Skeleton's `automation_console` compiles unmodified against it.
  17 of 17 on an RP2350 too (2026-12-27).

Differences from the plan so far:

- Init also checks that the UART is out of reset before reading its registers.
- "Transmitter idle" also requires `UARTFR.TXFE`, besides `BUSY` clear.
- Shared CMake settings are in a third library, `uart_stream_pico_common`, not linked directly.
- To build with warnings on, set the `CFLAGS` environment variable before the first `cmake` run.
  Passing `-DCMAKE_C_FLAGS` replaces the SDK's processor flags.

- [x] Every **[bench]** item above confirmed or corrected here (values measured on an RP2040; the tests also pass on an RP2350)
