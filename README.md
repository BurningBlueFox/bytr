<h1 align="center">
  <img src="docs/bytr.svg" alt="Bytr" width="280">
</h1>

<p align="center"><em>It does not bite :)</em></p>

**Inspect C++ object layouts and reduce padding in your terminal.** Bytr uses Clang to show the size and offset of each field. Follow a field as it moves, compare the two layouts and preview source changes for one type or the whole project.

[Install the CLI](#install-with-a-package-manager) · [Use the C++ library](#use-bytr-as-an-external-dependency) · [Run Bytr on your project](#run-bytr-on-your-project) · [User guide](docs/guide.md) · [License](LICENSE)

![Bytr highlights speed moving from byte 20 to byte 8 as game::Particle shrinks from 32 bytes to 16](docs/captures/layout.svg)

Reordering the fields in this `Particle` shrinks it from **32 bytes to 16**. Four particles now fit in an aligned 64-byte cache line.

## Install with a package manager

Use the CLI to inspect a header or a whole project without adding a dependency to your application. The [Bytr Homebrew tap](https://github.com/BurningBlueFox/homebrew-tap) installs LLVM and builds the CLI from the [release source](https://github.com/BurningBlueFox/bytr/releases/latest).

| Platform | Where to run the install command |
|---|---|
| **macOS** | In Terminal with Xcode Command Line Tools and [Homebrew](https://brew.sh/) installed. |
| **Windows** | For Linux projects, use [Homebrew inside WSL 2](https://docs.brew.sh/Homebrew-on-Linux). Bytr has no native Windows package yet. For `bytr.exe`, [build from source](docs/guide.md#build-and-try-it). |
| **Linux** | In a shell with [Homebrew for Linux](https://docs.brew.sh/Homebrew-on-Linux) on your `PATH`. |

```sh
brew install burningbluefox/tap/bytr
bytr --version
```

To update, run `brew update` followed by `brew upgrade burningbluefox/tap/bytr`.

### Try it on one header

Save this as `Packet.hpp`. The C++ library example below uses the same file.

```cpp
struct Packet { char tag; int count; char flag; };
```

```sh
bytr Packet.hpp
bytr -optimize --dry-run Packet.hpp
```

The first command opens the layout inspector. Press `r` to preview the field order, `Esc` to cancel and `q` to quit. The second command prints the proposed change without editing the file. **Omitting `--dry-run` from `-optimize` writes changes immediately.**

To browse all the types in your project, [index it from the terminal](#run-bytr-on-your-project).

## Use Bytr as an external dependency

Link the CMake target `bytr-core` and import the C++ module `bytr.core` to inspect layouts from your own tool. The library builds from source independently of the CLI installation.

Use **CMake 3.28+, Ninja 1.11+ and LLVM Clang 18+** with matching `clang-scan-deps` and LLVM and Clang development libraries. Your tool needs C++23. The code it inspects can use an older standard.

### Add Bytr to CMake

This `CMakeLists.txt` uses [FetchContent](https://cmake.org/cmake/help/v3.28/module/FetchContent.html) to download and verify Bytr 1.0.0. `EXCLUDE_FROM_ALL` keeps the terminal application out of the default build.

```cmake
cmake_minimum_required(VERSION 3.28)
project(LayoutReport LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_EXTENSIONS OFF)
if(WIN32)
    set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()

include(FetchContent)
FetchContent_Declare(bytr
    URL https://github.com/BurningBlueFox/bytr/releases/download/v1.0.0/bytr-1.0.0.tar.gz
    URL_HASH SHA256=3f48b0687fbd5089c0ac12c88550d65cf6b6f6de2aadb9c1bca3974e9f68ae70
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(bytr)

add_executable(report report.cpp)
target_link_libraries(report PRIVATE bytr-core)
```

If you already keep the sources in `external/bytr`, replace the block from `include(FetchContent)` through `FetchContent_MakeAvailable(bytr)` with `add_subdirectory(external/bytr EXCLUDE_FROM_ALL)`.

### Read a layout from C++

Save this as `report.cpp` beside `CMakeLists.txt` and the [`Packet.hpp` example](#try-it-on-one-header). The program asks Clang to parse the header as C++17 and prints the declared size and any smaller layout.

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

### Build and run

Select the [LLVM installation for your platform](docs/guide.md#build-and-try-it) before configuring the parent project. On macOS with Homebrew, use the commands below. On Ubuntu with LLVM 18, replace the first line with `export LLVM_ROOT=/usr/lib/llvm-18`.

```sh
export LLVM_ROOT="$(brew --prefix llvm)"
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER="$LLVM_ROOT/bin/clang" -DCMAKE_CXX_COMPILER="$LLVM_ROOT/bin/clang++"
cmake --build build --target report
./build/report
```

<details>
<summary>Native Windows with Developer PowerShell</summary>

Set `$env:LLVM_ROOT` to the extracted LLVM development archive as described in the [Windows build instructions](docs/guide.md#build-and-try-it). Run these commands in an x64 developer shell.

```powershell
cmake -S . -B build -G Ninja "-DCMAKE_C_COMPILER=$env:LLVM_ROOT/bin/clang.exe" "-DCMAKE_CXX_COMPILER=$env:LLVM_ROOT/bin/clang++.exe"
cmake --build build --target report
.\build\report.exe
```

</details>

On a typical 64-bit target, the report prints `Packet  12 B -> 8 B`. On macOS and Linux, keep the Clang plugin in the build tree alongside its dependencies.

[Public API](src/bytr-core/core.cppm) · [Plan edits](docs/guide.md#planning-edits-with-bytr-core) · [How Bytr works](docs/guide.md#how-it-works) · [Contributing](docs/guide.md#development)

## Run Bytr on your project

Open a terminal in the root of your C++ project and run `bytr --version` to check that the [CLI](#install-with-a-package-manager) is on your `PATH`. You can skip the library setup.

### 1. Find your compilation database

Bytr reads `compile_commands.json` to find your source files, include paths and compiler flags. If your build already generates this file, skip to step 2 and use the directory that contains it.

For a CMake project, generate the file in a separate build directory with Ninja. Include your project's usual CMake options so Bytr sees the same settings as your build.

```sh
cmake -S . -B build-bytr -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
```

If your project uses generated headers or [C++ modules](docs/guide.md#build-configurations-and-modules), run `cmake --build build-bytr` before indexing.

### 2. Open Bytr and press Enter to index

```sh
bytr
```

On the first run, Bytr looks for `compile_commands.json` in `build/`, the project root and `build-bytr/`, in that order. If yours is somewhere else, run `bytr --build-dir out/debug` with the directory that contains it.

At **Index this project?**, check the path and press **Enter** to index and open search, or **Esc** to cancel. Bytr remembers the directory. Next time, run `bytr` from the same project root to go straight to search.

Press `/` and type part of a class or struct name. Use **↑** and **↓** to select a match, then press **Enter** to inspect its layout. Press `h` to reload saved changes, `Esc` to return to search or `q` to quit.

### 3. Inspect a type or preview changes

Run `bytr --list` to see indexed types, sizes and source locations. Replace `game::Particle` below with a name from your project.

| Command | What it does |
|---|---|
| `bytr game::Particle` | Open the type or choose between matching build configurations. |
| `bytr game::Particle --plain` | Print one screen of results and return to the shell. |
| `bytr -optimize --dry-run` | Preview field reordering across the project without changing files. |

To review **one type**, select it in Bytr and press `r`. Use `Ctrl+R` to review **all indexed types**. Press `Enter` to apply the preview or `Esc` to cancel.

> [!WARNING]
> `bytr -optimize` writes eligible changes across the project immediately. Review the dry run first. Changing field order can affect binary compatibility, initialization and serialization. Rebuild and test after applying changes.

[Compiler support](docs/guide.md#compiler-support) · [Build configurations](docs/guide.md#build-configurations-and-modules) · [Keyboard shortcuts](docs/guide.md#navigation)

---

**Thiago Leão** created Bytr, designed its workflow and directed the split between the terminal and `bytr-core`. Development included AI assistance from OpenAI Codex for implementation and testing.

[MIT License](LICENSE) · [LLVM and Clang license](https://github.com/llvm/llvm-project/blob/main/llvm/LICENSE.TXT)
