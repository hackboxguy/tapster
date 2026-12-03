#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Install the tapster udev rule and apply it to already-attached devices.
#   sudo tools/install-udev.sh
set -eu
install -m 0644 "$(dirname "$0")/../udev/70-tapster.rules" /etc/udev/rules.d/70-tapster.rules
udevadm control --reload
udevadm trigger --subsystem-match=hidraw --action=change
udevadm settle
ls -l /dev/hidraw*
