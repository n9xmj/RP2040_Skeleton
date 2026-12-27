# RP2040_Skeleton: bare-metal starter application for the RP2040 (Pico SDK).

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico CACHE STRING "Board type")

# Default to a Debug build (-Og -g); with no build type the SDK picks Release (-O3).
# The Pico sidebar's "Switch Build Type" (or -DCMAKE_BUILD_TYPE=...) overrides this.
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(RP2040_Skeleton C CXX ASM)

pico_sdk_init()

# Vendorable modules. Each defines library targets for the application to link.
add_subdirectory(App/uart_stream_pico)

# printf() and keyboard input through uart_stream_pico, for any program here.
# Link uart_stream_pico_irq instead to use the interrupt version.
add_library(skeleton_console INTERFACE)
target_sources(skeleton_console INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/App/Src/stdio_retarget.c
        ${CMAKE_CURRENT_LIST_DIR}/App/Src/utils.c)
target_include_directories(skeleton_console INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/App/Inc
        ${CMAKE_CURRENT_LIST_DIR}/App/common
        ${CMAKE_CURRENT_LIST_DIR}/App/logging)
target_link_libraries(skeleton_console INTERFACE pico_stdlib uart_stream_pico_dma)
# DEBUG in Debug builds: turns logging on, among others (App/Inc/logging_config.h).
target_compile_definitions(skeleton_console INTERFACE $<$<CONFIG:Debug>:DEBUG>)

add_executable(RP2040_Skeleton
        App/Src/app_main.c
        App/Src/blink.c
        App/Src/debug_menu.c
        App/Src/jobs.c
        App/Src/logging_port.c
        App/Src/reset_source.c
        App/automation_console/automation_commands.c
        App/automation_console/automation_console.c
        App/event_queue/event_queue.c
        App/logging/logging.c
        App/menusystem/menusystem.c)

target_include_directories(RP2040_Skeleton PRIVATE
        App/automation_console
        App/event_queue
        App/menusystem)

pico_set_program_name(RP2040_Skeleton "RP2040_Skeleton")
pico_set_program_version(RP2040_Skeleton "0.1")


# The SDK's own UART console must be off: it would take received characters
# away from uart_stream_pico. Pins and baud rate are in App/Inc/device_config.h.
pico_enable_stdio_uart(RP2040_Skeleton 0)
pico_enable_stdio_usb(RP2040_Skeleton 0)

target_link_libraries(RP2040_Skeleton skeleton_console hardware_watchdog)

pico_add_extra_outputs(RP2040_Skeleton)

# Hardware tests. Not part of the default build: "ninja -C build usp_test_dma".
# Arguments after LIBRARY are extra compile definitions.
function(add_usp_test NAME METHOD LIBRARY)
    add_executable(${NAME} EXCLUDE_FROM_ALL test/uart_stream_pico_test.c)
    target_include_directories(${NAME} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/App/Inc)
    target_compile_definitions(${NAME} PRIVATE
            PICO_DEFAULT_UART_BAUD_RATE=921600
            USP_TEST_METHOD="${METHOD}"
            USP_TEST_BUILD="${CMAKE_BUILD_TYPE}"
            ${ARGN})
    target_link_libraries(${NAME} pico_stdlib ${LIBRARY})
    pico_enable_stdio_uart(${NAME} 1)
    pico_enable_stdio_usb(${NAME} 0)
    pico_add_extra_outputs(${NAME})
endfunction()

add_usp_test(usp_test_irq "interrupt" uart_stream_pico_irq)
add_usp_test(usp_test_dma "DMA" uart_stream_pico_dma USP_TEST_DMA=1)
target_link_libraries(usp_test_dma pico_flash hardware_flash)

# The same, with the receive transfer restarted every 4 KB instead of every 128 MB.
add_usp_test(usp_test_dma_restart "DMA, 4 KB restarts" uart_stream_pico_dma
        USP_TEST_DMA=1 UART_STREAM_PICO_DMA_RX_COUNT=4096)
target_link_libraries(usp_test_dma_restart pico_flash hardware_flash)

# Console test, driven from the PC by test/console_test.py.
add_executable(console_test EXCLUDE_FROM_ALL test/console_test.c)
target_link_libraries(console_test skeleton_console)
pico_enable_stdio_uart(console_test 0)
pico_enable_stdio_usb(console_test 0)
pico_add_extra_outputs(console_test)

# Job queue and event queue test. Runs once per reset and prints its result.
add_executable(queue_test EXCLUDE_FROM_ALL
        test/queue_test.c App/Src/jobs.c App/event_queue/event_queue.c)
target_include_directories(queue_test PRIVATE App/event_queue)
target_link_libraries(queue_test skeleton_console)
pico_enable_stdio_uart(queue_test 0)
pico_enable_stdio_usb(queue_test 0)
pico_add_extra_outputs(queue_test)
