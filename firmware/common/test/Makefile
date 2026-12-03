# SPDX-License-Identifier: GPL-2.0-or-later
# Host unit test for the portable core:  make -C firmware/common/test
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined
test: test_core
	./test_core
test_core: test_core.c ../core.c ../core.h ../hal.h ../tapster_proto.h
	$(CC) $(CFLAGS) -I.. -o $@ test_core.c ../core.c
clean:
	rm -f test_core
.PHONY: test clean
