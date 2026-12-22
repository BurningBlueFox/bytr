
"""Run python3 test_watch.py [path/to/bytr] to check the background indexer."""

import os
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def check(root, binary):
    env = dict(os.environ, BYTR_CACHE_DIR=str(root / "cache"))
    src = root / "src"
    src.mkdir()
    header = src / "model.hpp"
    dep = src / "size.hpp"
    log = root / "watch.log"
    flags = ["--", "-DMODE=1"]
    command = [str(binary), "src/model.hpp"]

    def change(path, text):
        # Keep partially written files out of the parser.
        stage = root / "staged"
        stage.write_text(text)
        stage.replace(path)

    def wait_for(message, start):
        output = ""
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            output = log.read_bytes()[start:].decode("utf-8", "replace")
            if watcher.poll() is not None:
                raise AssertionError(("Watcher exited", watcher.returncode, output))
            if message in output:
                return
            time.sleep(0.04)
        raise AssertionError(("No watcher event", message, output))

    def hit(size):
        p = subprocess.run(command + ["--list", "--cache-info"] + flags,
                           cwd=root, env=env, capture_output=True, check=False, timeout=15)
        if p.returncode or b"cache hit" not in p.stderr or (
                f"Model  {size} B").encode() not in p.stdout:
            raise AssertionError(("Expected warm size", size, p.stdout, p.stderr))

    def edit(path, text, size):
        start = log.stat().st_size
        change(path, text)
        wait_for("cache rebuilt" if size else "deliberate_failure", start)
        if size:
            hit(size)

    code = '#include "size.hpp"\nstruct Model { char data[N + MODE]; };\n'
    change(header, code)
    change(dep, "#define N 4\n")
    with log.open("wb") as err:
        watcher = subprocess.Popen(command + ["--watch"] + flags, cwd=root, env=env,
                                   stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                   stderr=err)
        try:
            wait_for("cache rebuilt", 0)
            hit(5)
            edit(header, code.replace("N + MODE", "N + MODE + 3"), 8)
            edit(dep, "#define N 12\n", 16)
            edit(dep, "#error deliberate_failure\n", None)
            edit(dep, "#define N 20\n", 24)
            if os.name == "nt":
                # Console control events require a shared console, absent on CI.
                watcher.terminate()
            else:
                watcher.send_signal(signal.SIGINT)
            if watcher.wait(timeout=5) != 0 and os.name != "nt":
                raise AssertionError(("SIGINT exit", watcher.returncode, log.read_bytes()))
            hit(24)
        finally:
            if watcher.poll() is None:
                watcher.kill()
                watcher.wait()


if __name__ == "__main__":
    executable = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name("bytr")
    with tempfile.TemporaryDirectory(prefix="bytr-watch-") as tmp:
        check(Path(tmp).resolve(), executable.resolve())
    print("Watch checks passed.")
