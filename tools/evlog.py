#!/usr/bin/env python3
# evdev touch logger with CLOCK_MONOTONIC timestamps: evlog.py /dev/input/eventN secs
import fcntl, os, select, struct, sys, time
dev, secs = sys.argv[1], float(sys.argv[2])
fd = os.open(dev, os.O_RDONLY | os.O_NONBLOCK)
fcntl.ioctl(fd, 0x400445a0, struct.pack('i', time.CLOCK_MONOTONIC))  # EVIOCSCLOCKID
names = {(1, 330): 'BTN_TOUCH', (3, 53): 'X', (3, 54): 'Y', (3, 57): 'TRACKING_ID'}
fmt = 'llHHi'; sz = struct.calcsize(fmt); end = time.monotonic() + secs
print('start', '%.6f' % time.monotonic(), flush=True)
while time.monotonic() < end:
    if not select.select([fd], [], [], 0.1)[0]:
        continue
    data = os.read(fd, sz * 64)
    for i in range(0, len(data), sz):
        s, us, ty, code, val = struct.unpack(fmt, data[i:i + sz])
        n = names.get((ty, code))
        if n:
            print('%d.%06d %s %d' % (s, us, n, val), flush=True)
