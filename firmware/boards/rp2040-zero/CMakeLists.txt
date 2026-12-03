# SPDX-License-Identifier: GPL-2.0-or-later
#
# tapster firmware for the Waveshare RP2040-Zero.
#
#   cmake -S firmware/boards/rp2040-zero -B build/rp2040-zero
#   cmake --build build/rp2040-zero -j
#   -> build/rp2040-zero/tapster-rp2040-zero.uf2

cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD waveshare_rp2040_zero CACHE STRING "Pico SDK board")
include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_fetch.cmake)

project(tapster_rp2040_zero C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

set(TAPSTER_COMMON ${CMAKE_CURRENT_LIST_DIR}/../../common)

add_executable(tapster-rp2040-zero
    main.c
    usb_descriptors.c
    ${TAPSTER_COMMON}/core.c
)
target_include_directories(tapster-rp2040-zero PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
    ${TAPSTER_COMMON}
)
target_compile_options(tapster-rp2040-zero PRIVATE -Wall -Wextra)
# Interrupt-path functions of the portable core run from RAM (see hal.h).
set_source_files_properties(${TAPSTER_COMMON}/core.c PROPERTIES
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/board_defs.h")
target_link_libraries(tapster-rp2040-zero
    pico_stdlib
    pico_unique_id
    pico_bootrom
    hardware_timer
    hardware_watchdog
    hardware_sync
    tinyusb_device
    pico_bootsel_via_double_reset   # RESET pressed twice quickly -> UF2 bootloader
)
pico_add_extra_outputs(tapster-rp2040-zero)
