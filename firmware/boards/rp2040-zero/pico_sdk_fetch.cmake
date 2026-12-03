# SPDX-License-Identifier: GPL-2.0-or-later
#
# Locate the Pico SDK. Must be included before project().
#
#   1. -DPICO_SDK_PATH=... or $PICO_SDK_PATH  -> use that checkout
#   2. otherwise fetch the pinned release below (only the tinyusb submodule)
#
# Bump TAPSTER_PICO_SDK_TAG deliberately; builds are reproducible against it.

set(TAPSTER_PICO_SDK_TAG "2.3.1" CACHE STRING "Pico SDK release to fetch")

if (NOT PICO_SDK_PATH AND DEFINED ENV{PICO_SDK_PATH})
    set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
endif ()

if (NOT PICO_SDK_PATH)
    include(FetchContent)
    FetchContent_Declare(pico_sdk
        GIT_REPOSITORY https://github.com/raspberrypi/pico-sdk.git
        GIT_TAG        ${TAPSTER_PICO_SDK_TAG}
        GIT_SHALLOW    TRUE
        GIT_SUBMODULES lib/tinyusb
        GIT_PROGRESS   TRUE
        # Populate only: pico_sdk_init.cmake is included below, not added.
        SOURCE_SUBDIR  tapster-populate-only
    )
    message(STATUS "tapster: fetching Pico SDK ${TAPSTER_PICO_SDK_TAG}")
    FetchContent_MakeAvailable(pico_sdk)
    set(PICO_SDK_PATH ${pico_sdk_SOURCE_DIR})
endif ()

get_filename_component(PICO_SDK_PATH "${PICO_SDK_PATH}" REALPATH)
set(PICO_SDK_PATH ${PICO_SDK_PATH} CACHE PATH "Path to the Pico SDK" FORCE)
include(${PICO_SDK_PATH}/pico_sdk_init.cmake)
