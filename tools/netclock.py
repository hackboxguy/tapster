#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Offset between the CLOCK_MONOTONIC of two hosts over UDP.

For tests where the tapster host and the display under test are different
machines (latency = touch event time on the display - tap time on the tapster
host).

  display$  tools/netclock.py serve [--port 5454]
  tapster$  tools/netclock.py offset DISPLAY_HOST [--n 500]
            -> prints "offset_ns <remote - local> rtt_us <min> spread_us <...>"

The offset comes from the round trips with the smallest RTT (midpoint
assumption); on a quiet wired LAN the error is a few tens of us.
"""
import argparse, socket, struct, sys, time

def mono_ns():
    return time.clock_gettime_ns(time.CLOCK_MONOTONIC)

def serve(port):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(('', port))
    while True:
        data, addr = s.recvfrom(64)
        if len(data) == 8:
            s.sendto(data + struct.pack('<Q', mono_ns()), addr)

def offset(host, port, n):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(0.2)
    samples = []
    for i in range(n):
        t1 = mono_ns()
        s.sendto(struct.pack('<Q', i), (host, port))
        try:
            while True:
                data = s.recv(64)
                if len(data) == 16 and struct.unpack('<Q', data[:8])[0] == i:
                    break
        except socket.timeout:
            continue
        t2 = mono_ns()
        remote = struct.unpack('<Q', data[8:])[0]
        samples.append((t2 - t1, remote - (t1 + t2) // 2))
        time.sleep(0.002)
    if not samples:
        sys.exit('no replies from %s:%d' % (host, port))
    samples.sort()
    best = samples[:max(3, len(samples) // 20)]          # fastest 5 %
    offs = sorted(o for _, o in best)
    med = offs[len(offs) // 2]
    print('offset_ns %d rtt_us %.1f spread_us %.1f samples %d' %
          (med, samples[0][0] / 1e3, (offs[-1] - offs[0]) / 1e3, len(samples)))

if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('mode', choices=['serve', 'offset'])
    ap.add_argument('host', nargs='?')
    ap.add_argument('--port', type=int, default=5454)
    ap.add_argument('--n', type=int, default=500)
    a = ap.parse_args()
    serve(a.port) if a.mode == 'serve' else offset(a.host, a.port, a.n)
