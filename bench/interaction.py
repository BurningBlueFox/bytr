"""Time live keypress to complete redraw, using a fresh warm PTY per observation."""
import fcntl
import math
import os
import statistics
import struct
import subprocess
import sys
import termios
import time
from pathlib import Path

from pty_screen import Screen, read_frame

binary, header = map(Path, sys.argv[1:3])
count = 50
os.environ.pop('NO_COLOR', None)
os.environ["TERM"] = "xterm-256color"


def sample():
    master, slave = os.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 24, 80, 0, 0))
    p = subprocess.Popen([binary, header, '--record', 'bench::Entry99999'],
                         stdin=slave, stdout=slave, stderr=slave)
    screen = Screen()

    def key(k, expected):
        start = time.perf_counter_ns()
        if k:
            os.write(master, k.encode())
        frame = read_frame(master)
        elapsed = (time.perf_counter_ns() - start) / 1e6
        text = screen.apply(frame)
        assert expected in text, (expected, text)
        return elapsed
    try:
        key('', 'bench::Entry99999')
        nav = key('j', 'float value')
        key('/', '100000 matches')
        first = key('e', '100000 matches')
        for c in 'ty9999':
            key(c, 'matches')
        search = key('9', '1 match')
        key('\r', 'bench::Entry99999')
        os.write(master, b'q')
        assert p.wait(timeout=5) == 0
        return nav, first, search
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
        os.close(master)
        os.close(slave)


with header.open('w') as f:
    print('namespace bench {', file=f)
    for i in range(100000):
        print(f'struct Entry{i} {{ float x; float value; }};', file=f)
    print('}', file=f)
subprocess.run([binary, header, '--warm'], check=True)
sample()
for label, times in zip(('navigate + redraw', 'first filter (e)', 'fuzzy (ety99999)'), zip(*(sample() for _ in range(count)))):
    print(f'{label} n={count}: median={statistics.median(times):.3f} ms, p95={sorted(times)[math.ceil(.95*count)-1]:.3f} ms')
