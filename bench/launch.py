
"""Measure fresh Bytr processes through delivery of a full TUI frame to a PTY.

Example: python3 launch.py --runs 50 --warmups 2 -- ./bytr foo.hpp
The reference pass and warmups prime caches. Shell and display paint are excluded.
"""
import argparse
import errno
import fcntl
import math
import os
import select
import statistics
import struct
import subprocess
import termios
import time


def launch(command, size, expected=None):
    master, slave = os.openpty()
    proc = None
    data = bytearray()
    elapsed = 0
    try:
        fcntl.ioctl(slave, termios.TIOCSWINSZ, size)
        start = time.perf_counter_ns()
        proc = subprocess.Popen(command, stdin=slave, stdout=slave, stderr=slave)
        # Keep the slave open until the tail is drained (Darwin discards pending bytes).
        deadline = start + 30_000_000_000
        while expected is None or len(data) < len(expected):
            remaining = (deadline - time.perf_counter_ns()) / 1e9
            if remaining <= 0:
                raise SystemExit("First frame timed out")
            # An idle wait is used only once, to learn the exact frame length.
            calibrating = expected is None and b"\x1b[?1049h" in data and b"\n" in data
            timeout = min(.1, remaining) if calibrating else remaining
            if expected is not None and data:
                timeout = min(1.0, timeout)
            if not select.select([master], [], [], timeout)[0]:
                if calibrating:
                    break
                raise SystemExit("First frame timed out or became shorter")
            try:
                chunk = os.read(master, 65536)
            except OSError as exc:
                if exc.errno != errno.EIO:
                    raise
                chunk = b""
            if not chunk:
                raise SystemExit(f"TUI exited before its first frame: {bytes(data[-280:])!r}")
            data.extend(chunk)
            elapsed = time.perf_counter_ns() - start
        if expected is not None and data != expected:
            raise SystemExit("First frame changed, results discarded")
        os.write(master, b"q")
        if proc.wait(timeout=5) != 0:
            raise SystemExit("Nonzero exit after first frame")
        # A longer-than-expected frame might have matched the reference prefix.
        tail = bytearray()
        while select.select([master], [], [], 0)[0]:
            try:
                extra = os.read(master, 65536)
            except OSError as exc:
                if exc.errno != errno.EIO:
                    raise
                break
            if not extra:
                break
            tail.extend(extra)
        if tail != b"\x1b[0m\x1b[?1006l\x1b[?1000l\x1b[?7h\x1b[?25h\x1b[?1049l":
            raise SystemExit("Unexpected output after the predicted frame end")
        return elapsed / 1e6, bytes(data)
    finally:
        if proc and proc.poll() is None:
            proc.kill()
            proc.wait()
        os.close(master)
        if slave is not None:
            os.close(slave)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name, default in (("runs", 50), ("warmups", 2), ("cols", 108), ("rows", 36)):
        parser.add_argument("--" + name, type=int, default=default)
    parser.add_argument("--expect", action="append", default=[])
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if not command or args.runs < 1 or args.warmups < 0 or not (50 <= args.cols <= 65535 and 8 <= args.rows <= 65535):
        parser.error("Provide a command, positive run count, nonnegative warmups, and PTY of at least 50x8")
    size = struct.pack("HHHH", args.rows, args.cols, 0, 0)
    os.environ.pop("NO_COLOR", None)
    os.environ["TERM"] = "xterm-256color"
    _, reference = launch(command, size)
    import re
    text = re.sub(rb"\x1b\[[0-9;?]*[A-Za-z]", b"", reference).decode()
    if not all(s in text for s in args.expect) or not any(s in text for s in ("Declared", "DEFINITION")):
        raise SystemExit("Not the requested first screen: " + text)
    for _ in range(args.warmups):
        launch(command, size, reference)
    times = sorted(launch(command, size, reference)[0] for _ in range(args.runs))
    print(f"{args.cols}x{args.rows} PTY, n={len(times)}, {len(reference)} bytes, "
          f"median={statistics.median(times):.3f} ms, p95={times[math.ceil(.95*len(times))-1]:.3f} ms")


if __name__ == "__main__":
    main()
