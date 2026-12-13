cmake_minimum_required(VERSION 3.13)

if(NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
endif()
if(NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH "${CMAKE_CURRENT_LIST_DIR}/../build/deps/pico-sdk")
endif()
include("${PICO_SDK_PATH}/pico_sdk_init.cmake")

project(customos_pico_bridge C CXX ASM)
pico_sdk_init()
if(NOT TARGET tinyusb_device)
    message(FATAL_ERROR "Initialize the Pico SDK's lib/tinyusb submodule before building.")
endif()

add_executable(customos_pico_bridge bridge.c usb_descriptors.c)
target_include_directories(customos_pico_bridge PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(customos_pico_bridge PRIVATE
    pico_stdlib pico_unique_id hardware_uart tinyusb_device)
pico_enable_stdio_uart(customos_pico_bridge 0)
pico_enable_stdio_usb(customos_pico_bridge 0)
pico_add_extra_outputs(customos_pico_bridge)
