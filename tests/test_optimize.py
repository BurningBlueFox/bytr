"""Exercise noninteractive optimization on disposable C++ sources."""

import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
from pathlib import Path

binary = Path(sys.argv[1]).resolve()


def run(*args, codes=(0,)):
    p = subprocess.run([binary, *args], cwd=root, env=dict(os.environ, BYTR_CACHE_DIR=str(cache)),
                       text=True, capture_output=True, timeout=30)
    assert p.returncode in codes, (args, p.returncode, p.stdout, p.stderr)
    assert '\x1b' not in p.stdout + p.stderr
    return p.stdout


def standalone():
    other = root / 'include' / 'other.hpp'
    other.parent.mkdir()
    included = 'struct Other { char tag; int id; char kind; };\n'
    other.write_text(included)
    header = root / 'My Types.hpp'
    prefix = b'#include <other.hpp>\r\nstruct Packet {\r\n'
    fields = [b'    char first; // first flag\r\n', b'    int id; // identifier\r\n', b'    char last; // last flag\r\n']
    tail = b'};\r\nstruct Tie { char a; int b; };\r\n'
    original = prefix + b''.join(fields) + tail
    header.write_bytes(original)
    if os.name != 'nt':
        header.chmod(0o640)
    args = [header.name, '--', '-Iinclude']
    plan = run('--optimize', '--dry-run', *args)
    assert 'Packet' in plan and '12' in plan and '8' in plan, plan
    assert header.read_bytes() == original
    log = run('-optimize', *args)
    assert 'Packet' in log and '12' in log and '8' in log, log
    expected = prefix + fields[1] + fields[0] + fields[2] + tail
    assert header.read_bytes() == expected
    if os.name != 'nt':
        assert stat.S_IMODE(header.stat().st_mode) == 0o640
    assert other.read_text() == included
    changed = header.stat().st_mtime_ns
    run('-optimize', *args)
    assert header.read_bytes() == expected and header.stat().st_mtime_ns == changed


def project():
    shared = root / 'shared.hpp'
    first = root / 'one.cpp'
    second = root / 'two.cpp'
    original = ('struct Shared { char a; int b; char c; };\n'
                'struct Positional { char x; int y; char z; };\n')
    shared.write_text(original)
    source = '#include "shared.hpp"\nstruct Local { char a; double b; char c; };\n'
    first.write_text(source)
    # This use still compiles if the fields move, but its meaning changes.
    second.write_text('#include "shared.hpp"\nPositional p{1, 2, 3};\n')
    build = root / 'build'
    build.mkdir()
    commands = [{'directory': str(root), 'file': path.name,
                 'arguments': ['clang++', '-std=c++20', '-c', path.name]} for path in (first, second)]
    (build / 'compile_commands.json').write_text(json.dumps(commands))
    run('index', '--build-dir', 'build')
    plan = run('-optimize', '--dry-run')
    assert plan.count('Shared') == 1 and 'Local' in plan and 'Positional' in plan, plan
    assert shared.read_text() == original and first.read_text() == source
    log = run('-optimize')
    assert 'shared.hpp' in log and 'one.cpp' in log, log
    assert shared.read_text() == original.replace('char a; int b;', 'int b; char a;')
    assert first.read_text() == source.replace('char a; double b;', 'double b; char a;')
    assert 'Already optimized' in run('Shared', '--plain')


def guarded():
    header = root / 'guarded.hpp'
    source = '''#define MEMBER int id
struct Macro { char a; MEMBER; char b; };
struct Conditional {
    char a;
#if 1
    int id;
#endif
    char b;
};
struct Bits { char a; unsigned id : 3; char b; };
struct Multi { char a; int id; char b, c; };
union Overlay { char a; int b; };
struct Bound { char a; int id; char b; };
Bound bound{};
auto [a, id, b] = bound;
'''
    header.write_text(source)
    log = run('--optimize', header.name)
    assert 'Macro' in log and 'Conditional' in log and 'Bound' in log, log
    assert header.read_text() == source
    frozen = 'struct Frozen { char a; int b; char c; };\nstatic_assert(sizeof(Frozen) == 12);\n'
    header.write_text(frozen)
    run('-optimize', header.name, codes=(1,))
    assert header.read_text() == frozen


def nested():
    header = root / 'nested.hpp'
    header.write_text('''struct Inner {
    // Tag
    char a;
    /// Identifier
    int b;
    char c;
};
struct Outer { char x; Inner in; char y; };
''')
    log = run('-optimize', header.name)
    assert '20 B → 12 B' in log, log
    assert '/// Identifier\n    int b;\n    // Tag\n    char a;' in header.read_text()
    assert 'Outer { Inner in; char x; char y; }' in header.read_text()


def sample():
    with tempfile.TemporaryDirectory(prefix='bytr sample ') as tmp:
        source = Path(__file__).resolve().parents[1] / 'sample'
        copy = Path(tmp).resolve() / 'sample'
        shutil.copytree(source, copy, ignore=shutil.ignore_patterns('build*'))
        shutil.copyfile(Path(__file__).parent / 'fixtures/Particle.hpp', copy / 'include/game/Particle.hpp')
        build = copy / 'build'
        subprocess.run(['cmake', '-S', copy, '-B', build], cwd=copy, check=True, timeout=30)
        log = subprocess.check_output([binary, '-optimize', '--build-dir', build], cwd=copy, text=True, timeout=30,
                                      env=dict(os.environ, BYTR_CACHE_DIR=str(copy.parent / 'cache')))
        assert 'Game  32 B → 16 B' in log and 'Editor  40 B → 24 B' in log, log
        assert log.count('game::Particle') == 1
        header = (copy / 'include/game/Particle.hpp').read_text()
        assert header.index('unsigned long long id;') < header.index('bool active;'), header
        frame = subprocess.check_output([binary, 'game::Particle', '--config', 'Editor', '--field', 'life'],
                                        cwd=copy, text=True, timeout=30,
                                        env=dict(os.environ, BYTR_CACHE_DIR=str(copy.parent / 'cache')))
        assert frame.count('Already optimized') == 1 and frame.count('debugLabel') == 1, frame
        counts = [row for row in frame.splitlines() if '│' in row]
        assert len(counts) == 2 and counts[-1].replace(' ', '') == 'Declared│1│2│170', frame
        subprocess.run(['cmake', '--build', build], cwd=copy, check=True, timeout=30)


with tempfile.TemporaryDirectory(prefix='bytr optimize ') as tmp:
    root = Path(tmp).resolve() / 'project'
    cache = root.parent / 'cache'
    root.mkdir()
    standalone()
    project()
    guarded()
    nested()
sample()
print('Optimizer checks passed.')
