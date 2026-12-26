# uart_stream_pico: link exactly ONE of these into an application.
#
#   uart_stream_pico_irq    bytes moved by the UART interrupt
#   uart_stream_pico_dma    bytes moved by DMA
#
# The application must have uart_stream_pico_config.h on its include path.

add_library(uart_stream_pico_common INTERFACE)
target_sources(uart_stream_pico_common INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/uart_stream_pico_common.c)
target_include_directories(uart_stream_pico_common INTERFACE
        ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(uart_stream_pico_common INTERFACE
        hardware_clocks
        hardware_irq
        hardware_resets
        hardware_sync
        hardware_timer
        hardware_uart)

add_library(uart_stream_pico_irq INTERFACE)
target_sources(uart_stream_pico_irq INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/uart_stream_pico_irq.c)
target_link_libraries(uart_stream_pico_irq INTERFACE
        uart_stream_pico_common)

add_library(uart_stream_pico_dma INTERFACE)
target_sources(uart_stream_pico_dma INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/uart_stream_pico_dma.c)
target_link_libraries(uart_stream_pico_dma INTERFACE
        uart_stream_pico_common
        hardware_dma)
