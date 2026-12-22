# Bytr measurements

Measured on Apple M6, 32 GiB, arm64 macOS 27.3 (Darwin 27.3.0), Apple Clang 21.0.0, Homebrew LLVM/Clang 23.1.7, CMake 4.5.1, Ninja, `-std=c++23 -O3 -DNDEBUG`, Python 3.9.6. Analysis target `arm64-apple-macosx27.3.0`. Times in ms; **50 fresh processes per row**, median and nearest-rank p95. Machine-specific, not an SLA.

| 80×24 truecolor PTY, launch → complete first frame | median | p95 |
|---|---:|---:|
| Game header, warm | 1.761 | 2.098 |
| Game header, forced parse + write | 24.870 | 25.209 |
| `loadtest::Type4999` of 5,000, warm | 1.768 | 2.092 |
| Same header, forced parse + write | 64.497 | 67.179 |
| `Simulate.cpp:4:9`, Game, warm | 1.747 | 2.235 |
| Same cursor, forced rebuild of all three commands | 27.444 | 27.803 |
| Bare project picker, warm | 1.802 | 2.164 |
| `sh .zed/bytr.sh` with task environment, warm | 3.203 | 4.136 |

| In-session key → complete PTY redraw, 100,000 records | median | p95 |
|---|---:|---:|
| `j` selects next field | 0.061 | 0.067 |
| First filter `e` incl. building lowercase search keys | 5.583 | 5.649 |
| Last character of fuzzy `ety99999` | 1.981 | 2.066 |

All measured warm CLI cases met the 5 ms p95 goal here. Navigation and both synthetic query cases met the 1 ms and 10 ms goals even including PTY delivery. Larger include graphs incur more `stat` calls, and long names/paths can make first search slower. Rebuilds do **not** meet warm latency: they load the compiler, traverse bodies and definitions, collect cursor ranges and write new snapshots. No instrumented phase breakdown. No real project corpus beyond the fixtures was measured.

**Zed:** the adapter row includes `sh` and Bytr, not Zed. Zed 1.33.0's installed CLI can open files but does not trigger an editor shortcut and report terminal-frame delivery. The actual save → task → terminal path and the 50 ms editor goal are unverified. No native Linux runtime timing was taken.

## Reproduce

Build Release with tests enabled as in the [README](../README.md), then:

```sh
python3 bench/run.py build/bytr
./build/bytr index --build-dir build
python3 bench/capture.py build/bytr
```

`bench/run.py` creates `build/Many.hpp`, `build/Search.hpp` and a private `build/measure-cache`. It runs `bench/launch.py` without an interactive shell. PTY allocation precedes the timer. Timing begins immediately before `Popen` and ends on reading the last expected frame byte, excluding display painting and exit. An untimed reference checks for semantic content (including the selected field, offsets and saving on the layout cases), followed by two warmups. Every measured launch must match the full reference and have only the expected terminal cleanup after `q`. Refresh uses `--refresh` each time, not an OS cold disk cache. Game flags are `-Isample/include -DWITH_EDITOR=0` standalone; project commands come from the Release CMake database. `bench/interaction.py` starts a fresh process per observation, warms from one 100,000-record index, and checks redraw content including result counts. The SVGs are exports of captured PTY color/text runs, not the supplied mockups.

For one case:

```sh
python3 bench/launch.py --runs 50 --cols 80 --rows 24 --expect 'float speed' --expect '+20 → +8' -- ./build/bytr --at sample/Simulate.cpp:4:9 --config Game
```

### Prototype before implementation

The supplied reference was named `stride.cpp`. Same host, `c++ -std=c++20 -O2 -ldl`, Homebrew libclang 23.1.7, **108×36** reference harness, 50 launches per case. A throwaway copy of the harness retained the slave until reading the restoration bytes because Darwin discarded pending bytes on close. Different screen sizes, compiler APIs and indexing workloads make these baselines descriptive, not a speedup comparison.

| Reference input | warm median / p95 | refresh median / p95 |
|---|---:|---:|
| `prototype/include/game/Particle.hpp --record game::Particle --field speed -- -DWITH_EDITOR=0` | 1.466 / 1.635 | 11.891 / 12.667 |
| `bench/generate_fixture.py` output, `--record loadtest::Type4999` | 1.814 / 2.127 | 30.325 / 31.252 |

## Platform checks

Run the README commands and `python3 bench/run.py build/bytr` on a native Linux x86-64 host. Confirm an `x86_64` triple, Game `+20 → +8` and Editor `+28 → +16`. Run `NO_COLOR=1 ./build/bytr render::Emitter`, press Enter twice, press `b` twice and resize the terminal. Check that `v`, `c` and `p` update the SIMD, cache line and page sizes in place. Exit with `q` or Ctrl-C and compare `stty -a` before and after. The test suite also checks `LD_DEBUG=libs` on glibc or `DYLD_PRINT_LIBRARIES` on Darwin. Only the cold process should load `libbytr_clang`.

On macOS the independent x86-64 **compile-only** checks also passed (not a Linux executable test):

```sh
/opt/homebrew/opt/llvm/bin/clang++ --target=x86_64-unknown-linux-gnu -std=c++23 -Isample/include -DWITH_EDITOR=0 -fsyntax-only sample/LayoutChecks.cpp sample/Render.cpp sample/Simulate.cpp
/opt/homebrew/opt/llvm/bin/clang++ --target=x86_64-unknown-linux-gnu -std=c++23 -Isample/include -DWITH_EDITOR=1 -fsyntax-only sample/LayoutChecks.cpp sample/Simulate.cpp
```

In Zed, use a worktree whose path contains spaces. Warm it once, then check Ctrl-Alt-M on `speed` in `sample/Simulate.cpp`, on its declaration, and on `p`. On the field, `o` should open `Particle.hpp:10:11`. Change the task's `BYTR_CONFIG` to `Editor` and repeat. Test with and without unsaved changes. To measure the true end-to-end experience, record at high frame rate with visible key events; count from the shortcut to the complete first useful display across at least 50 warm invocations. Report refreshes separately. This includes painting, unlike the PTY measurement.
