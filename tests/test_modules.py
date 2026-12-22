"""Build and index a CMake named module plus an importer in a path with spaces."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile

binary = Path(sys.argv[1]).resolve()


def run(*args, fail=False):
    proc = subprocess.run(args, cwd=root, env=env, capture_output=True, text=True, timeout=30)
    assert (proc.returncode != 0) == fail, (args, proc.stdout, proc.stderr)
    return proc.stdout + proc.stderr


with tempfile.TemporaryDirectory(prefix='bytr modules ') as folder:
    root = Path(folder).resolve()
    env = dict(os.environ, BYTR_CACHE_DIR=str(root / 'cache'))
    (root / 'CMakeLists.txt').write_text('''cmake_minimum_required(VERSION 3.28)
project(Modules LANGUAGES CXX)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
add_library(Fixture STATIC use.cpp)
target_compile_features(Fixture PUBLIC cxx_std_23)
target_sources(Fixture PUBLIC FILE_SET CXX_MODULES FILES packet.cppm)
''')
    interface = root / 'packet.cppm'
    source = 'export module packet;\nexport struct Packet { char a; int id; char b; };\n'
    interface.write_text(source)
    (root / 'use.cpp').write_text('import packet;\nstruct Envelope { Packet payload; int count; };\n')
    run('cmake', '-S', '.', '-B', 'build', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release')
    run('cmake', '--build', 'build')
    assert '2/2 units parsed' in run(binary, 'index', '--build-dir', 'build')
    assert 'saves 4 B' in run(binary, 'Packet', '--plain')
    assert '16 B' in run(binary, 'Envelope', '--plain')
    assert '0/2 units parsed' in run(binary, '--list', '--cache-info')
    preview = run(binary, '-optimize', '--dry-run')
    # The first translation unit to see Packet can be the importer.
    assert 'Packet  skipped' in preview and '0 records in 0 files' in preview, preview
    assert 'module interface' in preview or 'imported declaration' in preview, preview
    assert interface.read_text() == source

    # CMake module maps and their PCMs participate in cache validation.
    interface.write_text(source.replace('int id', 'long long id'))
    run('cmake', '--build', 'build')
    assert '32 B' in run(binary, 'Envelope', '--plain')
    module_map, = (root / 'build').rglob('use.cpp.*.modmap')
    module_map.write_text('@nested-options\n')
    assert 'Unsupported CMake module directive' in run(binary, '--list', fail=True)

print('Module checks passed.')
