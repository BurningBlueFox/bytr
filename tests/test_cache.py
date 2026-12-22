
"""Run python3 test_cache.py [path/to/bytr] after building Bytr. Requires the compiler module."""

import os
import subprocess
import sys
import tempfile
from pathlib import Path


def check(root, binary):
    cache = root / "cache"
    env = dict(os.environ, BYTR_CACHE_DIR=str(cache))
    for folder in ("src", "a/pkg", "b/pkg"):
        (root / folder).mkdir(parents=True)
    header = root / "src/model.hpp"
    dep = root / "b/pkg/dep.hpp"
    header.write_text(
        "#include <pkg/dep.hpp>\n"
        "struct Other { int id; };\n"
        "struct Model { char bytes[N + EXTRA]; };\n"
    )
    dep.write_text("#define N 4\n")

    def run(*options, extra=0, status="", error=False):
        args = [str(binary), "src/model.hpp", "--cache-info", *options,
                "--", "-Ia", "-Ib", "-DEXTRA=" + str(extra)]
        p = subprocess.run(args, cwd=root, env=env, capture_output=True, check=False, timeout=20)
        log = p.stderr.decode("utf-8", "replace")
        if p.returncode != int(error) or status not in log:
            raise AssertionError((args, p.returncode, "expected " + status, log))
        return p.stdout

    def verify(size, status, extra=0):
        result = run("--list", extra=extra, status=status)
        if f"Model  {size} B".encode() not in result:
            raise AssertionError((size, result))
        options = ("--plain", "--record", "Model")
        cached = run(*options, extra=extra, status="cache hit")
        direct = run(*options, "--no-cache", extra=extra, status="cache bypass")
        if not cached or cached != direct:
            raise AssertionError("Cached and direct views differ")

    run("--warm", status="cache rebuilt")
    verify(4, "cache hit")
    index, = cache.glob("*.idx")
    index.write_bytes(index.read_bytes()[:12])
    verify(4, "cache rebuilt")
    verify(7, "cache rebuilt", extra=3)
    verify(4, "cache hit")
    dep.write_text("#define N 12\n")
    verify(12, "cache rebuilt")
    dep.write_text("#error deliberate_parse_failure\n")
    if run("--list", status="deliberate_parse_failure", error=True):
        raise AssertionError("Invalid input returned a stale record")
    dep.write_text("#define N 4\n")
    verify(4, "cache rebuilt")
    # The parent a/pkg already exists. Creating a file there leaves a unchanged.
    (root / "a/pkg/dep.hpp").write_text("#define N 8\n")
    verify(8, "cache rebuilt")


if __name__ == "__main__":
    executable = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name("bytr")
    with tempfile.TemporaryDirectory(prefix="bytr-test-") as tmp:
        check(Path(tmp).resolve(), executable.resolve())
    print("Cache checks passed.")
