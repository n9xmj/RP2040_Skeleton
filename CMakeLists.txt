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

add_executable(RP2040_Skeleton
        main.c)

pico_set_program_name(RP2040_Skeleton "RP2040_Skeleton")
pico_set_program_version(RP2040_Skeleton "0.1")


# Console on UART0 (SDK default pins GP0 TX, GP1 RX), no USB stdio
pico_enable_stdio_uart(RP2040_Skeleton 1)
pico_enable_stdio_usb(RP2040_Skeleton 0)

# Console UART rate (SDK default 115200).
target_compile_definitions(RP2040_Skeleton PRIVATE PICO_DEFAULT_UART_BAUD_RATE=921600)

target_link_libraries(RP2040_Skeleton
        pico_stdlib)

target_include_directories(RP2040_Skeleton PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
)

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
