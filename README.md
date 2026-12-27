# RP2040_Skeleton

Bare-metal starter application for the RP2040 and RP2350 (Pico SDK 2.3.1), the RP2xxx
counterpart of `G0B1_Skeleton`: same vendored APIs, no STM32 code. One core so far.

**Status 2026-12-27:** the console works on an RP2040 and an RP2350 (Arm cores) through the DMA version of
`App/uart_stream_pico`. A start-up banner with the reset source, a 1 ms periodic interrupt, logging,
the debug menu, the automation console, the job queue, `event_queue`, an LED blink demo and settings
in flash (`nvmparams`) are in. In Debug and Release, `test/skeleton_test.py` passes 46 of 46 checks,
`nvm_test` 22 of 22 and `queue_test` 13 of 13 on both chips. The banner's RUN pin, watchdog, software and system reset
sources were confirmed on both; power-on and debug port were not tried. Next: core 1 (step 7).

Vendored unmodified from `G0B1_Skeleton @ 1b46671`: `App/logging`, `App/menusystem`,
`App/automation_console`, `App/event_queue`, `App/nvmparams`, `App/common/ANSI.h` and
`scripts/hil/acon.py`. `App/Src/jobs.c` and `App/Src/nvm_list.c` are also unmodified copies. This project's own: the job IDs in `App/Inc/jobs.h`, and
the command table in `App/automation_console/automation_commands.c`.

Jobs and events are separate queues. A job is 4 bytes (an ID, an 8-bit and a 16-bit parameter) in a
queue of 50, which interrupts and the main loop may both add to. `event_queue` holds records of any
length up to 64 KB, takes one producer unless given a lock, and is compiled in but not used yet.

**Settings** live in the last four 4 KB sectors of the flash size the board header gives, which
`skeleton_reserve_nvm()` in `CMakeLists.txt` takes away from the program; one that needs them fails to
link. On an RP2350 they are the four before the very last one, because of chip erratum RP2350-E10. Each save writes all settings to the next sector in turn, with a CRC, so a save that is cut short
leaves the one before it. To add a setting: an ID at the end of the list in
`App/Inc/nvmparams_config.h`, and a variable with its default in `v_param_init()` (`App/Src/params.c`).
`x_nvm_set()` changes it; it is saved 5 s after the last change, or at once by `x_nvm_commit()`. The
stored settings survive loading new firmware, and start over if `PRODUCT_NAME` changes.

Findings below are from `G0B1_Skeleton @ 1b46671` and `SwitchTester @ e69974d`.

## What moves, and how

| Part | Verdict | RP2040 work |
|---|---|---|
| `menusystem` | copy as is | none |
| `logging` + `common/ANSI.h` | copy as is | `u32_log_timestamp_ms()` from the SDK timer |
| `event_queue` | copy as is | config header; single core only (see traps) |
| `nvmparams` | copy as is | config header and a new flash driver |
| `automation_console` | copy as is | uses `uart_stream_pico` through a one-line `uart_stream.h` (below) |
| `jobs`, `debug_menu`, `app_main` | app code, adapt | interrupt-lock macros, tick, banner |
| `utils` | split | done: line input and text helpers; RTC, option-byte and HAL tick code left out |
| `stdio_retarget` | rewrite | done: `App/Src/stdio_retarget.c`, an SDK stdio driver |
| `uart_stream` | replaced | by a new module, `uart_stream_pico` (below) |
| `scripts/hil/acon.py` | copy as is | serial-port based, nothing STM32 in it |

The first four modules were compiled unmodified with the SDK's Arm GCC 15.2 for Cortex-M0+
and Cortex-M33: no warnings with `-Wall -Wextra`, 4.4 KB of code in total on the M0+ (`-Os`).
All four have since run on both chips.

## automation_console: the one real coupling

`automation_console.c` includes `uart_stream.h`, `stdio_retarget.h` and `utils.h` by name. It
uses five functions from them: get the console stream handle, blocking transmit, non-blocking
receive byte, stdout mute, and `i_getline()`. With stand-ins for those three headers it
compiles unmodified for the M0+.

**Decided 2026-12-26:** `uart_stream_pico` keeps the `uart_stream` function names, so the
console core needs no change here or in G0B1_Skeleton. The core includes `uart_stream.h` by
name; a one-line header in `App/Inc` of that name includes `uart_stream_pico.h`.

## uart_stream_pico

A new module, `App/uart_stream_pico/`: buffered streaming I/O on UART0, UART1 or both.

- Same handle-based API as `uart_stream`. Init takes a `uart_inst_t *` instead of a HAL handle.
- No target table and no interrupt-file edits; the module installs its own handlers.
- Its ring type gets a private name: Skeleton's `queue.h` and the SDK's `pico/util/queue.h`
  both define `queue_t`.
- Each UART is used from the core that bound it.
- `printf` and input reach it through an SDK stdio driver. The SDK's own UART stdio is turned
  off, or both would take bytes from the same FIFO.
- Limitation: console on UART only. USB would need transport hooks in `automation_console`.

**Decided 2026-12-26:** two versions, interrupt-driven and DMA, behind one identical header. The
method is chosen per build with one line in `CMakeLists.txt`. DMA is the default once both pass
the same test. Design, hardware facts, tests and progress:
[docs/uart_stream_pico-plan.md](docs/uart_stream_pico-plan.md).

## Traps the port has to handle

1. **`getchar()` blocks forever under the Pico SDK.** The STM32 code relies on it returning
   EOF when idle, in the menu service and in `i_getline()`. Copied as is, the main loop stops
   at the first menu poll. Use `i_getchar_nonblocking()` from `stdio_retarget.h`.
2. **The SDK's UART console has no software receive buffer**, only the 32-byte hardware FIFO:
   about 350 us at 921600 baud. `printf` also waits for the UART to drain. Console commands
   can be 511 characters, so `uart_stream_pico` must buffer receive in the background.
3. **Muting stdout has to move.** The SDK's `printf`, `puts` and `putchar` bypass `_write()`,
   where the STM32 code does the muting, and stdout and stderr share one output path.
   Done in `stdio_retarget.c`. A panic message goes to stdout, so it is lost while muted.
4. **Flash writes stop the program.** Code runs from the same flash, so a commit disables
   interrupts for the whole 4 KB sector erase; a save took 21 to 34 ms on the RP2040
   bench board and 33 to 54 ms on the RP2350 one, which has a different flash chip. Use
   `flash_safe_execute()`; expect late ticks during a commit, and lost console input
   unless the DMA version is used. The write unit is 256 bytes. The missed ticks then all
   come at once, so the tick must not add a job for as long as a save is due: `params.c`
   checks for that in the main loop. If core 1 runs, it must call
   `flash_safe_execute_core_init()` first, or saving fails.
5. **The SDK linker script reserves nothing for parameters.** `CMakeLists.txt` does. "Last sectors"
   follows the board header's flash size: `pico` says 2 MB and `pico2` 4 MB, and a larger chip's remainder is unused.
   `pico_override_flash_size()` cannot be used for this: the SDK would then refuse to write there.
   The SDK's Bluetooth storage uses the same place by default.
6. **Both queues assume one core.** `jobs` masks interrupts on the calling core only;
   `event_queue` uses compiler barriers only. Sharing either between cores needs extra locking.
7. **The RP2040 remembers a watchdog reset too long.** Its watchdog reason register keeps its value
   through later debugger resets until the chip is power-cycled or reset by the RUN pin, and cannot
   be cleared. After a watchdog reset, or a UF2 or `picotool` load, the banner can repeat that
   reset source when the debugger was the real cause. The RP2350 clears it (confirmed).

## Found upstream in G0B1_Skeleton (not changed)

- `i_getline()` ignores Ctrl-C, though the console menu says "Ctrl-C or 'Q' to return".
  SwitchTester has the fix (returns -2).
- The foreign-pool wipe erases only the live block. With wear levelling on, a surviving block
  would bring the foreign pool back. Neither project enables wear levelling today.
- **To do: fix the repeated save jobs** in G0B1_Skeleton and F103_Skeleton. This is in the application
  code, `v_timer_update()`, not in `nvmparams`: the tick interrupt adds a `JOB_NVM_COMMIT` on every
  tick from when a save is due until it is done, and without end if saving fails. Check in the main
  loop instead, and call `v_nvm_commit_timer_reset()` after a failure, as `v_param_service()` in
  `App/Src/params.c` does here. SwitchTester adds the job only once, so it does not have the problem.
- The strategy doc and backlog still say nvmparams wear levelling is not built. It arrived in
  `c081edc`. The strategy doc also says `automation_console` depends only on its config header.

## Proposed steps

1. Settle the open decisions below.
2. `uart_stream_pico`: follow its plan in `docs/`. Then the console on top: stdio driver,
   non-blocking read, mute, line input. **Done 2026-12-26.**
3. `menusystem` + `logging` + banner with reset cause. First useful skeleton. **In, 2026-12-26.**
4. 1 ms tick, `jobs`, `event_queue`, polling loop (**in, 2026-12-26**). The watchdog hook
   (`KICK_WATCHDOG()`) is there but empty.
   - **Blink demo** (`App/Src/blink.c`), a small throwaway example of these parts working together.
     The periodic interrupt adds a job every *n* ms; the main loop takes it and toggles the onboard
     LED (`PICO_DEFAULT_LED_PIN`). At 0 it adds no jobs and leaves the pin alone. The `b` submenu and the automation console's `B` command change *n*.
5. `nvmparams` with the RP flash driver and the reserved region. **In, 2026-12-26.**
6. `automation_console` + `acon.py`; then a small hardware test script. **In, 2026-12-26.**
7. RP2350 build: **runs on an RP2350A (A4 stepping), 2026-12-27**, with every test passing in Debug and Release.
   The only change needed was the stepping shown in the banner. Not tried: the RISC-V cores, an RP2350B.
   Then core 1 as a separate topic.

Open decisions, with the suggested default:

- Console link: **UART0 first**, USB later as a build option.
- Directory layout: **same `App/<module>`, `App/Inc`, `App/Src`** as the STM32 skeleton, so
  modules compare directly.
- Board: `PICO_BOARD=pico` is a placeholder. It says 2 MB of flash (`pico2`: 4 MB); the bench boards have 16 MB.

## Later / maybe

- **To do: a job queue both cores can use.** There is one consumer; the point is to let either core,
  and its interrupts, add jobs. `jobs.c` protects itself with `SAVE_AND_DISABLE_INTERRUPTS()`, which
  does nothing about the other core. What it needs:
  - Interrupts off *and* a spin lock, held for the few instructions that touch the queue. The SDK has
    both in one call: `spin_lock_blocking()` / `spin_unlock()`, or `critical_section_t`.
  - The consumer must take the lock too, because `u8_job_get()` writes the same head, tail and full
    fields as the producers.
  - `jobs.c` could stay an unmodified copy if its two macros used the lock, but a spin lock cannot be
    taken twice, so nothing else may use those macros while holding it. A lock per queue is cleaner,
    and would be a change to `jobs.c`.
  - To compare: one queue per producing core with no shared lock, and the SDK's own `queue_t`
    (`pico/util/queue.h`), which already works between cores.
  - A wake-up for a consumer that sleeps when idle: `__sev()` after adding, `__wfe()` while empty.
- **RTS/CTS hardware handshaking in `uart_stream_pico`.** The UART can drive RTS from its FIFO
  level and obey CTS by itself, but both versions empty that FIFO even when the ring is full, so
  RTS would never stop the sender. To protect the ring, the interrupt version must stop emptying
  the FIFO when the ring is full, and the DMA version must receive in transfers no longer than
  the free space. Flush and blocking transmit also need a rule for a CTS that stays off.

## Build

Open the folder in VS Code (Pico extension), or with the SDK tools on PATH:

```powershell
cmake -G Ninja -B build -S .
ninja -C build
```

For an RP2350, add `-DPICO_BOARD=pico2` and use a separate build folder, such as `-B build_rp2350`; in VS Code, use the
Pico extension's "Switch Board".

Console: UART0, GP0 TX / GP1 RX, 921600 8N1.

Tests, with no other program holding the serial port: flash `RP2040_Skeleton` and run
`python test/skeleton_test.py <port>`; or build and flash `console_test` and run
`python test/console_test.py <port>`. Both need `pyserial`. `queue_test` and `nvm_test` print their own results.
`nvm_test` erases the stored settings, and cuts 200 saves short with watchdog resets. A real power
failure, which can also stop the flash chip in the middle of an erase, was not tested. `usp_test_dma`
erases one of the four copies; the skeleton repairs it at the next start.
