# SPDX-License-Identifier: GPL-2.0-or-later
#
# Host side: libtapster + tapsterctl.
#   cmake -S host -B build/host && cmake --build build/host -j

cmake_minimum_required(VERSION 3.13)
project(tapster_host C)
set(CMAKE_C_STANDARD 11)

find_package(PkgConfig REQUIRED)
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    pkg_check_modules(HIDAPI REQUIRED IMPORTED_TARGET hidapi-hidraw>=0.10)
else ()
    pkg_check_modules(HIDAPI REQUIRED IMPORTED_TARGET hidapi>=0.10)
endif ()

set(TAPSTER_PROTO_DIR ${CMAKE_CURRENT_LIST_DIR}/../firmware/common)

add_library(tapster libtapster/tapster.c)
target_include_directories(tapster PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/libtapster
    ${TAPSTER_PROTO_DIR})
target_link_libraries(tapster PUBLIC PkgConfig::HIDAPI)
target_compile_options(tapster PRIVATE -Wall -Wextra)
set_target_properties(tapster PROPERTIES
    PUBLIC_HEADER "libtapster/tapster.h;${TAPSTER_PROTO_DIR}/tapster_proto.h")

add_executable(tapsterctl tapsterctl/tapsterctl.c tapsterctl/latency.c)
find_package(Threads REQUIRED)
target_link_libraries(tapsterctl PRIVATE m Threads::Threads)
target_link_libraries(tapsterctl PRIVATE tapster)
target_compile_options(tapsterctl PRIVATE -Wall -Wextra)

include(GNUInstallDirs)
install(TARGETS tapster tapsterctl
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/tapster)
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    install(FILES ${CMAKE_CURRENT_LIST_DIR}/../udev/70-tapster.rules
        DESTINATION lib/udev/rules.d)
endif ()
