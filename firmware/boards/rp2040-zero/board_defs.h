// SPDX-License-Identifier: GPL-2.0-or-later
// Force-included into the portable core for this board.
#ifndef TAPSTER_BOARD_DEFS_H
#define TAPSTER_BOARD_DEFS_H
#include "pico.h"
#define TP_RAMFUNC(name) __not_in_flash_func(name)
#endif
