cmake_minimum_required(VERSION 3.21)
project(LBView_F103_Test C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_executable(firmware.elf
    src/main.c
    src/sysview_freertos.c
    startup/startup_stm32f103c8.S
    startup/system_stm32f10x.c
    lib/misc.c
    lib/stm32f10x_rcc.c
    lib/stm32f10x_gpio.c
    lib/stm32f10x_usart.c
    freertos/tasks.c
    freertos/queue.c
    freertos/list.c
    freertos/timers.c
    freertos/port/port.c
    freertos/mem/heap_4.c
    segger/SEGGER_RTT.c
    segger/SEGGER_RTT_printf.c
    segger/SEGGER_SYSVIEW.c
)

target_include_directories(firmware.elf PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/startup
    ${CMAKE_CURRENT_SOURCE_DIR}/lib
    ${CMAKE_CURRENT_SOURCE_DIR}/freertos/include
    ${CMAKE_CURRENT_SOURCE_DIR}/freertos/port
    ${CMAKE_CURRENT_SOURCE_DIR}/segger
)

target_compile_definitions(firmware.elf PRIVATE
    STM32F10X_MD
    USE_STDPERIPH_DRIVER
    RTT_USE_ASM=0
)

target_compile_options(firmware.elf PRIVATE
    -mcpu=cortex-m3 -mthumb -O2 -g -Wall -Wno-unused-parameter
    -ffunction-sections -fdata-sections
    $<$<COMPILE_LANGUAGE:ASM>:-x assembler-with-cpp>
)

target_link_options(firmware.elf PRIVATE
    -mcpu=cortex-m3 -mthumb
    -T${CMAKE_CURRENT_SOURCE_DIR}/ld/STM32F103C8T6.ld
    -Wl,--gc-sections
    -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/firmware.map
    --specs=nano.specs --specs=nosys.specs
    -Wl,-u,_printf_float
    -Wl,--print-memory-usage
)

add_custom_command(TARGET firmware.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:firmware.elf> ${CMAKE_CURRENT_BINARY_DIR}/firmware.bin
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:firmware.elf> ${CMAKE_CURRENT_BINARY_DIR}/firmware.hex
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:firmware.elf>
    COMMENT "Generating firmware.bin / firmware.hex"
)
