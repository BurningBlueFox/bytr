<h1 align="center">
  <img src="docs/bytr.svg" alt="Bytr" width="280">
</h1>

<p align="center"><em>It does not bite :)</em></p>

**Inspect C++ object layouts and reduce padding in your terminal.** Bytr uses Clang to show the size and offset of each field. Follow a field as it moves, compare the two layouts and preview source changes for one type or the whole project.

[Install](#install-with-homebrew) · [Build](#build-and-try-it) · [Try the demo](#try-a-reorder) · [Compiler support](#compiler-support) · [Inspect a project](#inspect-a-project) · [Shortcuts](#navigation) · [How it works](#how-it-works) · [License](#license)

![Bytr highlights speed moving from byte 20 to byte 8 as game::Particle shrinks from 32 bytes to 16](docs/captures/layout.svg)

The five fields in this `game::Particle` occupy 16 bytes. In the original order, Clang adds seven bytes before `id`, two before `speed` and seven at the end. Moving the most strictly aligned fields first removes all 16 bytes of padding. In an array of one million particles, that saves **16 MB**.

| Layout | Size | Per 256-bit SIMD vector | Per 64 B cache line | Per 4 KiB page |
|---|---:|---:|---:|---:|
| Declared | 32 B | 1 | 2 | 128 |
| Reordered | 16 B | 2 | 4 | 256 |

These counts assume an aligned start and include only whole objects. They measure byte capacity. Actual performance depends on the code that uses the data.

## Install with Homebrew

```sh
brew install burningbluefox/tap/bytr
bytr --version
```

The [Bytr tap](https://github.com/BurningBlueFox/homebrew-tap) installs LLVM and builds Bytr from the [release source](https://github.com/BurningBlueFox/bytr/releases/latest). On macOS, install Xcode Command Line Tools first. To update, run `brew update` followed by `brew upgrade burningbluefox/tap/bytr`.

Try a standalone header from your project with `bytr path/to/header.hpp` or [index a project](#inspect-a-project). Bytr only writes source files when you confirm a reorder or use `-optimize` without `--dry-run`.

## Build and try it

Build Bytr from source using the [CMake presets](CMakePresets.json). Bytr uses C++23 modules and requires [CMake 3.28+ and Ninja 1.11+](https://cmake.org/cmake/help/latest/manual/cmake-cxxmodules.7.html). Use LLVM Clang 18+ with matching `clang++`, `clang-scan-deps` and LLVM and Clang development libraries. The tests require Python 3.9+. Use a UTF-8 terminal.

| Platform | Preset | Setup |
|---|---|---|
| macOS | `macos` | Install Xcode Command Line Tools, then run `brew install cmake ninja llvm`. Bytr uses Homebrew Clang for C++23 modules. |
| Ubuntu 24.04 | `linux` | Run `sudo apt install build-essential cmake ninja-build clang-18 clang-tools-18 llvm-18-dev libclang-18-dev libclang-cpp18-dev python3`. |
| Windows 10 1903+ or Windows 11, x64 | `windows` | Use a Visual Studio 2022 x64 developer shell with the Windows SDK, CMake, Ninja and Python on `PATH`. Extract [the LLVM development archive](https://github.com/llvm/llvm-project/releases/tag/llvmorg-22.1.3) named `clang+llvm-22.1.3-x86_64-pc-windows-msvc.tar.xz`. Set `$env:LLVM_ROOT` to the extracted directory containing `bin` and `lib`. |

From the Bytr source directory, substitute your preset name for `macos` in all three commands.

```sh
cmake --preset macos
cmake --build --preset macos
ctest --preset macos
```

Run `./build/bytr` on macOS and Linux or `./build/bytr.exe` on Windows. To install outside the build tree, run `cmake --install build --prefix /path/to/prefix` and add the prefix's `bin` directory to your `PATH`. Keep the LLVM installation in place. On macOS and Linux, CMake installs the private Clang plugin under `libexec/bytr`. Windows links the backend into the executable.

<details>
<summary>Toolchain selection and build options</summary>

CMake looks for `llvm-config` and uses the compiler and module scanner from that installation. To switch toolchains, configure again with `cmake --preset macos --fresh -DLLVM_ROOT=/path/to/llvm`, adjusting the preset and path for your machine. The Windows preset uses the MSVC ABI and static runtime. See the [native build workflow](.github/workflows/build.yml) for each platform's setup.

Pass `-DBUILD_TESTING=OFF` at configure time to omit the sample targets and test suite.

</details>

### Try a reorder

Copy the [original Particle definition](tests/fixtures/Particle.hpp) into the build directory so you can experiment without editing the test fixture. This example needs no project index.

```sh
cmake -E copy tests/fixtures/Particle.hpp build/Particle.hpp
./build/bytr build/Particle.hpp --record game::Particle --field speed -- -DWITH_EDITOR=0
```

1. Follow the highlighted `speed` field from offset `+20` to `+8`. Press `v`, `c` or `p` to change the capacity comparison.
2. Press `r` to review the proposed field order. Browsing and previewing leave the source untouched.
3. Press `Esc` to cancel or `Enter` to apply the change to the copy. After applying, Bytr refreshes the index, clears the search and selects the first result. Open the type again to see **Already optimized**.
4. Press `q` to quit. Repeat the copy command to reset the demo.

To see the proposed edit in a terminal log, run this on the original fixture.

```sh
./build/bytr -optimize --dry-run tests/fixtures/Particle.hpp -- -DWITH_EDITOR=0
```

```text
tests/fixtures/Particle.hpp:3  game::Particle  would reorder  32 B → 16 B  (saves 16 B)
  active, id, life, speed, kind → id, speed, life, active, kind
Preview  1 record in 1 file, 0 unchanged, 0 skipped
```

### Browse the sample

The default build exports a compilation database for Bytr and the sample. Index it once, then try a search, a type name or a cursor location.

```sh
./build/bytr index --build-dir build
./build/bytr demo::
./build/bytr bytr::Theme
./build/bytr --at sample/Simulate.cpp:4:9 --config Editor
```

Explore [the demo types](sample/Examples.cpp) from the 8-byte `Bullet` to the 2 KiB `Snapshot`. Open `RigidBody`, select `position` and press `Enter` to inspect the nested `Vec3`. The [picker screenshot](docs/captures/picker.svg) shows the examples before reordering. The sample now contains the compact versions.

To index just the sample, run `cmake -S sample -B build/sample-db -G Ninja` followed by `./build/bytr index --build-dir build/sample-db`. Run `./build/bytr` without a query to browse the current index.

## Compiler support

**Building Bytr** requires LLVM Clang 18+ with matching libraries and module scanner, C++23, CMake 3.28+ and Ninja 1.11+. On macOS use upstream LLVM Clang. On Windows use the GNU-style `clang++` driver in an MSVC developer shell.

**Inspecting your project** has no fixed minimum C++ standard. Bytr runs its own Clang frontend with the target, language mode, defines and include paths it can read from your build. A standalone header defaults to C++23. Pass `-- -std=c++11`, `-- -std=c++17` or another supported mode to match your project.

| Your project's build | How to use it with Bytr |
|---|---|
| LLVM `clang++` | Use your compilation database directly. For named modules, use the same LLVM Clang as Bytr and build the modules first. |
| GCC or Apple Clang | Compatible flags and headers can work. If Clang rejects the build flags, generate a separate Clang build directory for analysis. Check ABI-sensitive layouts with your production compiler. |
| MSVC `cl.exe` or `clang-cl` | Use a separate `clang++` configuration targeting the Windows MSVC ABI. Bytr does not translate MSVC-style flags or read IFC files. |

The compiler named in the database is never executed. The target shown by Bytr is the one Clang analyzed. When a compiler relies on implicit defaults, make the target and language standard explicit in the analysis build.

## Inspect a project

Run Bytr as a separate developer tool. Your application needs no Bytr headers, libraries or runtime changes. The commands below assume `bytr` is on your `PATH`. You can also use the absolute path to the executable.

From your project's root, point Bytr at the directory containing `compile_commands.json`. If you already have this file, skip the first command. CMake can [export the database](https://cmake.org/cmake/help/latest/variable/CMAKE_EXPORT_COMPILE_COMMANDS.html) with Ninja or a Makefile generator.

```sh
cmake -S . -B build -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
bytr index --build-dir build
bytr
```

Bytr reads saved source and inspects headers through the translation units that include them. Build any generated headers first. Use `bytr -optimize --dry-run` to preview project-wide edits without changing sources.

If you need a separate analysis build, select the LLVM compiler explicitly and carry over the configuration options, dependencies and target settings that affect your types.

```sh
cmake -S . -B build-bytr -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
bytr index --build-dir build-bytr
bytr --list
```

- **Search** with `bytr particle` or `bytr game::Particle`. A unique match opens directly. Use `bytr --list` for definitions, sizes, targets and configurations.
- **Inspect a token** with `bytr --at Simulate.cpp:4:9 --config Game`. Positions use one-based lines and UTF-8 byte columns.
- **Refresh** with `h` after saving. Bytr preserves the current query, type and field where possible. If parsing fails, the previous view stays available.
- **Print one frame** with `bytr particle --plain`. Redirecting output also produces plain text.
- **Switch directories** with `bytr --root /path/to/project`. Bytr remembers the database for each project root.

### Build configurations and modules

When the same type has several layouts, use `--config` to select one for browsing. Bytr derives configuration names from CMake's `CMakeFiles/NAME.dir/` output paths. You can also map substrings of compiler arguments or output paths. The first matching rule wins, with the detected name or `default` as fallback.

```sh
bytr index --build-dir build --map Game=-DWITH_EDITOR=0 --map Editor=-DWITH_EDITOR=1
bytr game::Particle --config Game
bytr game::Particle --config Editor
```

For named modules, build your project with CMake, Ninja and the same LLVM Clang used by Bytr before indexing it. Bytr reads the resulting module maps and compiled interfaces. Rebuild after changing an interface. Bytr skips edits to imported declarations and module interfaces because it cannot rebuild every importer during preview.

### Standalone headers

Put compiler flags after `--`. Use the same working directory, environment and flag order when warming the cache, inspecting a header or watching it for changes.

```sh
bytr Particle.hpp --warm -- -Iinclude -DWITH_EDITOR=0
bytr Particle.hpp --record game::Particle --field speed -- -Iinclude -DWITH_EDITOR=0
bytr Particle.hpp --watch -- -Iinclude -DWITH_EDITOR=0
```

## Reorder fields

> [!WARNING]
> Changing field order can break binary compatibility, initialization order, serialization and callers outside the index. Save your work, keep a recoverable copy and review the diff. Rebuild and test affected targets and their consumers.

From the picker or a layout, choose the scope of your preview.

- `r` **Reorder type** targets only the selected definition, even when several types share a file.
- `Ctrl+R` **Reorder all** considers all eligible indexed definitions, including project headers reached from a standalone file. A search or `--config` filter affects browsing only.

Review the before and after orders, sizes and reasons for skipped types. Use the arrow keys or `PgUp` and `PgDn` to scroll. **Enter applies the entire preview. Esc cancels.** If writing or reloading fails, the review stays open with the error.

### Command line

Start with a preview from your project root or limit it to a single file.

```sh
bytr -optimize --dry-run
bytr -optimize --dry-run --build-dir out/debug
bytr -optimize --dry-run Particle.hpp -- -Iinclude -DWITH_EDITOR=0
```

**Removing `--dry-run` writes eligible changes immediately, without a confirmation prompt.** For example, `bytr -optimize` applies a project-wide reorder and prints a summary. The spelling `--optimize` also works.

Project mode checks all recorded configurations. It uses the remembered database, then looks in `build/` or the project root if none is set. Edits stay under the project root and exclude a separate build directory inside it. Passing a file to `-optimize` restricts edits to that file and limits validation to uses visible in that translation unit.

## Navigation

The picker lists **Unoptimized** types in yellow first, followed by **Optimized** and **Facts only**. A smaller layout is a candidate for review. Clang may still find a reason to skip the edit.

| Key | Action |
|---|---|
| `↑` `↓` / `←` `→` | Select a result or field / scroll a layout |
| `PgUp` `PgDn` | Scroll six layout rows or page through a review |
| `/` | Start a search by name or path, including names that start with a shortcut key |
| `Enter` | Open a result, inspect a nested type or apply a preview |
| `Esc` | Finish typing, return from a layout to search or cancel a preview |
| `b` / `[` `]` | Go back one step / move between records |
| `h` | Reload saved changes |
| `r` / `Ctrl+R` | Preview one type / all indexed types |
| `v` / `c` / `p` | Cycle SIMD width, cache line size or page size |
| `o` / `?` / `q` | Open the definition in Zed / show help / quit |

While typing, press `Esc` once to keep your query and enable shortcuts. You can also click the footer buttons. The mouse wheel selects fields and scrolls reviews. The search list ignores it.

The default settings are `--bits 256 --line 64 --page 4096`. Run `bytr --help` for supported sizes. Bytr uses your terminal background. Set `NO_COLOR=1` for monochrome navigation.

### Zed integration

Open this directory in Zed and run **Bytr: build and index sample**. Merge the [Ctrl-Alt-M binding](keymap.example.json) into your keymap, place the cursor on `speed` in [Simulate.cpp](sample/Simulate.cpp#L4) and press the shortcut. The [task](.zed/tasks.json) saves the current buffer and the [POSIX shell adapter](.zed/bytr.sh) passes the cursor position to Bytr. Set `BYTR_CONFIG` in the task environment to `Editor` to switch from `Game`.

For another project, copy the task and adapter, adjust the executable path and configuration, and index that root. Install the `zed` CLI on `PATH` for the `o` shortcut. Cursor lookup uses indexed identifiers. Macro expansions, implicit template instantiations, anonymous records and system declarations may have no selectable token.

## How it works

The [terminal UI](src/view.cppm) and [command line](src/main.cpp) share **bytr-core**, a C++23 library. Both use the same layout calculations, edit planner and validation rules.

1. **Measure.** The [Clang backend](src/bytr-core/clang/records.cpp) gets each record's size, alignment and field offsets from Clang's `ASTRecordLayout`. It queries Clang for each field type's size and alignment and respects explicit alignment requirements. The [index](src/bytr-core/index/index.cpp) maps names and cursor positions to definitions and build configurations.
2. **Compare.** The [layout model](src/bytr-core/layout.cpp) represents fields and gaps as byte ranges. A large array takes one range. Bytr sorts fields by decreasing alignment, keeps ties in declaration order and rounds the size up to the record alignment. **Already optimized** means this strategy found no smaller layout.
3. **Verify.** The [edit planner](src/bytr-core/optimize.cpp) moves eligible declarations with adjacent comments. It asks Clang to parse the proposed source in memory across recorded translation units and checks the resulting field orders and sizes. Changed inputs invalidate the preview. Writes use staged replacements with a rollback attempt on failure.

<details>
<summary>Follow an analysis through the source</summary>

- Start at [openIndex](src/bytr-core/index/open.cppm). It resolves the project, tries the saved index and requests analysis for any missing or stale [translation units](src/bytr-core/index/units.cppm).
- On a cache miss, [database.cpp](src/bytr-core/clang/database.cpp) reads the build commands. [arguments.cpp](src/bytr-core/clang/arguments.cpp) selects the flags for syntax analysis. [backend.cpp](src/bytr-core/clang/backend.cpp) runs Clang and [visitor.cpp](src/bytr-core/clang/visitor.cpp) walks the syntax tree. [records.cpp](src/bytr-core/clang/records.cpp) extracts layouts and [edits.cpp](src/bytr-core/clang/edits.cpp) checks which declarations can move.
- [build.cppm](src/bytr-core/index/build.cppm) merges repeated definitions and links cursor positions to record IDs. [snapshot.cppm](src/bytr-core/index/snapshot.cppm) reads these tables on demand. [dependencies.cppm](src/bytr-core/index/dependencies.cppm) checks freshness and [format.cppm](src/bytr-core/index/format.cppm) defines the binary encoding.

</details>

### Limits of the analysis

- Padding counts include gaps between direct fields and at the end of the object. Nested fields keep their internal padding. For unions, base classes, bit-fields, packed or overlapping members and unresolved layouts, Bytr shows available facts only. A `?` marks an unknown value.
- Bytr can skip an edit for reasons such as macros, mixed access, nontrivial fields, user-declared constructors, aggregate initialization, structured bindings or conflicting build configurations.
- Bytr reads `command` and `arguments` entries with Clang-style flags. It strips build outputs and rejects unsupported switches, plugins and general response files. It accepts module mappings from matching CMake Clang `.modmap` files.

<details>
<summary>Use bytr-core from C++</summary>

If you're writing your own analysis tool, you can link `bytr-core` and import its [public interface](src/bytr-core/core.cppm). This requires a C++23 consumer using the same LLVM Clang toolchain as Bytr. The sources you analyze can use an older language mode.

With Bytr's source tree at `external/bytr`, use this `CMakeLists.txt`.

```cmake
cmake_minimum_required(VERSION 3.28)
project(LayoutReport LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_EXTENSIONS OFF)
add_subdirectory(external/bytr EXCLUDE_FROM_ALL)
add_executable(report report.cpp)
target_link_libraries(report PRIVATE bytr-core)
```

For a file named `Packet.hpp` containing `struct Packet { char x; int y; char z; };`, this `report.cpp` prints the declared size and any smaller candidate. Run the executable from the directory containing the header.

```cpp
#include <iostream>
import bytr.core;

int main() {
    bytr::Request request;
    request.header = "Packet.hpp";
    request.flags = {"-std=c++17"};
    bytr::Index index(request);
    for (auto hit : index.lookup("Packet", {})) {
        const auto& record = index.load(hit.id);
        auto candidate = bytr::layout(record, true);
        std::cout << record.name << "  " << record.size << " B";
        if (candidate.size) std::cout << " -> " << candidate.size << " B";
        std::cout << '\n';
    }
}
```

Configure the parent project with Ninja and the LLVM `clang++` compiler, then build the `report` target. Keep the Clang backend in the build tree on macOS and Linux. To preview source edits, choose a scope in the [planner API](src/bytr-core/core.cppm).

| Scope | Plan |
|---|---|
| One definition | `bytr::planOptimization(index, {}, recordId)` |
| One file | `bytr::planOptimization(index, document)` |
| Entire project | `bytr::planOptimization(index)` |

Inspect `plan.changes`, call `plan.apply(index)` to write the reviewed plan, then reload the index. The [terminal](src/terminal.cppm), [theme](src/theme.cppm) and view modules belong to the executable.

</details>

<details>
<summary>Indexing, cache and performance</summary>

Warm starts memory-map the index and use binary search for names or cursor positions. A direct hit validates accessed translation units. Project rebuilds can reuse unchanged units. The renderer compares terminal frames and writes changed cells together to reduce flicker.

- `bytr index --watch` checks dependencies every 200 ms. An open terminal session keeps a snapshot until you press `h`.
- `--cache-info` reports cache status and parse counts. Use `--refresh` after changes to SDKs, implicit search paths or generated inputs that metadata checks may miss.
- `--no-cache` bypasses cache reads and writes. Supply `--build-dir` in project mode.

The cache stores paths, flags, environment context and layouts. Avoid caching sensitive flags. It has no automatic eviction. Set `BYTR_CACHE_DIR` to an absolute directory private to your account to override the defaults.

| Platform | Default location |
|---|---|
| macOS | `~/Library/Caches/bytr` |
| Linux | `~/.cache/bytr` |
| Windows | `%LOCALAPPDATA%/bytr` |

On macOS and Linux, `$XDG_CACHE_HOME/bytr` takes precedence when set. See the [benchmark measurements and methodology](docs/measurements.md) for launch and redraw timings. The original benchmarks assume the padded Particle layout. To regenerate the terminal captures from your current sample, index it and run `python3 bench/capture.py build/bytr`.

</details>

## Development

**Thiago Leão** created Bytr, designed its workflow and directed the split between the terminal and `bytr-core`. Development included AI assistance from OpenAI Codex for implementation and testing.

For a bug report or change request, include a small reproducible example, your platform and compiler, and the behavior you expected. Remove private code, paths and build flags before sharing. For a code change, run the [build and test commands](#build-and-try-it) and include a regression test where possible.

### Releases

The [build and release workflow](.github/workflows/build.yml) tests the Homebrew formula on pull requests. After a merge into `main`, the [publisher](packaging/homebrew/release.sh) waits for the Homebrew install test and macOS suite, tags the release, uploads a source archive to GitHub and updates the tap with its SHA-256 checksum. Linux and Windows run separate checks.

The first release uses [VERSION](VERSION) as written. Subsequent merges automatically increment the patch number and commit the new version to `main`. For a minor or major release, set a higher version in the PR. Direct pushes run checks only. To publish manually or recover an interrupted release, choose **Actions → Build and release → Run workflow**, select `main` and enable publishing. Running it again on a tagged commit reuses the version.

Only the publish job uses `HOMEBREW_TAP_DEPLOY_KEY`, a write-enabled deploy key for the tap. The repository's GitHub Actions token writes tags, releases and version commits in Bytr.

## License

Bytr is available under the [MIT License](LICENSE). Copyright © 2026 Thiago Leão.

LLVM and Clang are separate dependencies covered by the [LLVM project's license](https://github.com/llvm/llvm-project/blob/main/llvm/LICENSE.TXT).
