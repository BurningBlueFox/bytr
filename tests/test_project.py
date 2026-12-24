"""End-to-end compilation, cache, cursor and Zed adapter checks."""

import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

repo = Path(__file__).resolve().parents[1]
binary = Path(sys.argv[1]).resolve()


def run(*args, fail=False, trace=False):
    env = dict(os.environ, BYTR_CACHE_DIR=str(cache))
    if trace and os.name != 'nt':
        env.update({'DYLD_PRINT_LIBRARIES': '1'} if sys.platform == 'darwin' else {'LD_DEBUG': 'libs'})
    p = subprocess.run([binary, *args], cwd=root, env=env, capture_output=True, text=True, timeout=30, check=False)
    assert p.returncode == int(fail), (args, p.returncode, p.stdout, p.stderr)
    assert '\x1b' not in p.stdout
    if fail:
        assert not p.stdout, p.stdout
    return p.stdout, p.stderr


def expect(*args, has):
    text, _ = run(*args)
    for needle in has:
        assert needle in text, (args, needle, text)
    return text


def check_counts(frame, expected):
    rows = {}
    for line in frame.splitlines():
        label, *values = line.split('│')
        if label.strip() in ('Declared', 'Reordered') and values:
            assert label.strip() not in rows, frame
            rows[label.strip()] = tuple(map(int, values))
    assert rows == expected, (expected, frame)


def sample():
    missing = run(fail=True)[1]
    assert 'compile_commands.json' in missing and 'CMAKE_EXPORT_COMPILE_COMMANDS=ON' in missing, missing
    for args in (['-S', '.', '-B', 'build', '-DCMAKE_BUILD_TYPE=Release'], ['--build', 'build']):
        subprocess.run(['cmake', *args], check=True, cwd=root, timeout=30)
    # A redirected first launch must give scripts an actionable error without
    # waiting for input or silently creating an index.
    for args in ([], ['--plain'], ['--list'], ['--build-dir', 'build']):
        log = run(*args, fail=True)[1]
        assert 'bytr index' in log and 'CMAKE_EXPORT_COMPILE_COMMANDS' not in log, log
    assert not list(cache.glob('*.idx'))
    log = run('index', '--build-dir', 'build', trace=True)[1]
    assert '4/4 units parsed' in log, log
    if os.name != 'nt':  # The Windows LLVM archive links statically.
        assert 'libbytr_clang' in log, log
    at = ['--at', 'Simulate.cpp:4:9']
    game = ['--config', 'Game']
    view, log = run(*at, *game, '--cache-info', trace=True)
    assert 'cache hit' in log and '0/4 units parsed' in log and 'libbytr_clang' not in log and 'libclang-cpp' not in log, log
    expect('demo::', has=['5 matches', 'demo::Bullet', 'demo::Pickup', 'demo::RigidBody', 'demo::Snapshot', 'demo::Vec3'])
    for text in ('game::Particle', '32 B', 'align 8', '16 B padding', 'pad 7 B', 'pad 2 B', 'tail pad 7 B',
                 'float speed', '+20 → +8', 'saves 16 B', 'no padding'):
        assert text in view, (text, view)
    check_counts(view, {'Declared': (1, 2, 128), 'Reordered': (2, 4, 256)})
    editor = expect(*at, '--config', 'Editor', has=['40 B', 'debugLabel', 'float speed', '+28 → +16'])
    check_counts(editor, {'Declared': (0, 1, 102), 'Reordered': (1, 2, 170)})
    expect(*at, has=['2 matches', 'Editor', 'Game'])
    for pos in ('Simulate.cpp:2:18', 'Simulate.cpp:3:11', 'Simulate.cpp:4:5', 'include/game/Particle.hpp:3:8'):
        expect('--at', pos, *game, has=['game::Particle', '32 B'])
    expect('--at', 'include/game/Particle.hpp:9:22', *game, has=['unsigned short life', '+16 → +12'])
    for bad in ('Simulate.cpp:0:5', 'Simulate.cpp:4:0', 'Simulate.cpp:4:15', 'Simulate.cpp:4:12'):
        run('--at', bad, fail=True)
    expect('particle', has=['3 matches', 'render::Particle', 'Editor', '40 B', 'Game', '32 B', '16 B'])
    expect('game::Particle', has=['2 matches'])
    expect('include/render/', has=['render::Particle', '16 B'])
    optimized = expect('render::Particle', has=['16 B', 'Already optimized'])
    assert optimized.count('Already optimized') == 1 and optimized.count('+00') == 1
    assert all(text not in optimized for text in ('Kept declared', 'saves', ' → +', 'Reordered'))
    check_counts(optimized, {'Declared': (2, 4, 256)})
    for name, before, after in [('active', 0, 14), ('id', 8, 0), ('life', 16, 12), ('speed', 20, 8), ('kind', 24, 15)]:
        expect('game::Particle', *game, '--field', name, has=[f'+{before} → +{after}'])
    assert run(*game, *at, '--view', 'layout')[0] == view
    for mode in ('hardware', 'cache', 'simd', 'page', 'source'):
        assert 'Unknown view' in run(*game, *at, '--view', mode, fail=True)[1]
    custom = expect(*game, *at, '--line', '128', '--bits', '128', '--page', '2097152',
                    has=['Whole objects', 'SIMD 128 bits', 'Cache line 128 B', 'Page 2 MiB'])
    check_counts(custom, {'Declared': (0, 4, 65536), 'Reordered': (1, 8, 131072)})
    expect('render::Emitter', '--field', 'samples', has=['[4]', '64 B', '+24'])
    expect('render::Emitter', '--field', 'weights', has=['float[4]', '16 B', '+88'])
    check_counts(run('render::Emitter::Bounds')[0], {'Declared': (1, 2, 170)})
    expect('include/game/Particle.hpp', '--', '-DWITH_EDITOR=0', '--target=x86_64-unknown-linux-gnu',
           has=['x86_64', '32 B', 'saves 16 B'])
    original = (root / 'Simulate.cpp').read_bytes()
    (root / 'Simulate.cpp').write_bytes(original.replace(b'    p.speed', b'\n    p.speed'))
    assert '2/4 units parsed' in run('--at', 'Simulate.cpp:5:9', *game, '--cache-info')[1]
    (root / 'Simulate.cpp').write_bytes(original)
    run(*at, *game)
    pointer, = cache.glob('*.project')
    index = pointer.with_suffix('.idx')
    index.write_bytes(b'partial')
    (cache / 'unrelated.idx.tmp').write_bytes(b'incomplete write')
    assert 'cache rebuilt' in run(*at, *game, '--cache-info')[1]


def target_layout():
    # Omit system headers so both targets work without a cross-compilation SDK.
    (root / 'packet.hpp').write_text('''
static_assert(__cplusplus == 201103L, "expected C++11");
struct Packet { char tag; void* ptr; char flag; };
''')
    for arch, width, before, after in [('i386', 4, 12, 8), ('x86_64', 8, 24, 16)]:
        flags = ['--', '-std=c++11', f'--target={arch}-unknown-linux-gnu']
        expect('packet.hpp', '--field', 'ptr', *flags,
               has=[f'{before} B', f'align {width}', f'ptr {width} B', f'+{width} → +0'])
        expect('-optimize', '--dry-run', 'packet.hpp', *flags,
               has=[f'{before} B → {after} B', 'tag, ptr, flag → ptr, tag, flag'])


def special():
    (root / 'special.hpp').write_text('''
struct Base { int i; };
struct Derived : Base { int x; };
union U { int x; float y; };
struct Bits { unsigned a:3, b:2; };
struct __attribute__((packed)) Pack { char tag; int x; };
#pragma pack(push, 2)
struct Tight { int i; char x; };
#pragma pack(pop)
struct Empty {};
#ifdef _WIN32
struct Overlap { union { int n; float f; }; };
#else
struct Overlap { [[no_unique_address]] Empty e; int n; };
#endif
template<class T> struct Unknown { T data; };
struct Large { char data[8192]; long long last; };
struct Tie { char c; int i; };
''')
    for name, text in [('Derived', 'base classes'), ('U', 'union'), ('Bits', 'bit-fields'), ('Pack', 'packed'),
                       ('Tight', 'packed'), ('Empty', 'No fields'), ('Overlap', 'overlap'), ('Unknown', 'unresolved template')]:
        view = expect('special.hpp', '--record', name, has=['Verified facts only', text])
        assert 'Reordered' not in view and 'padding' not in view and 'saves' not in view
        assert 'Already optimized' not in view
    bits = expect('special.hpp', '--record', 'Bits', has=['offset +3 bits', 'width 2 bits'])
    check_counts(bits, {'Declared': (8, 16, 1024)})
    assert 'Whole objects' not in run('special.hpp', '--record', 'Unknown')[0]
    large = expect('special.hpp', '--record', 'Large', '--field', 'last', has=['+8192', 'rows'])
    check_counts(large, {'Declared': (0, 0, 0)})
    expect('special.hpp', '--record', 'Tie', '--field', 'c', has=['Already optimized', 'char c  +0'])
    with (root / 'many.hpp').open('w') as header:
        subprocess.run([sys.executable, repo / 'bench/generate_fixture.py'], stdout=header, check=True)
    run('many.hpp', '--warm')
    expect('many.hpp', '--record', 'loadtest::Type4999', has=['Type4999', 'saves 16 B'])


def context_and_zed():
    src = root / 'src with spaces'
    src.mkdir()
    cpp = src / 'Run π here.cpp'
    cpp.write_text('#include "forward.hpp"\nvoid go(Actor& a) { /* π 🏁 */ a.tempo = 0; }\nstruct 方 { int durée; };\n')
    (src / 'forward.hpp').write_text('#include "extra.hpp"\nstruct Actor { char bytes[N + ADD]; float tempo; };\n')
    extra = src / 'extra.hpp'
    extra.write_text('#define N 4\n')
    db = root / 'build/compile_commands.json'
    cmd = ['not-a-compiler', '-std=c++20', '-DADD=0', '-I.', '-c', cpp.name, '-o', 'actor.o']

    def change(args):
        db.write_text(json.dumps([{'directory': str(src), 'file': cpp.name, 'arguments': args}]))
    change(cmd)
    run('index', '--build-dir', 'build', '--map', 'Game=-DADD=')
    prefix = cpp.read_bytes().splitlines()[1].split(b'tempo')[0]
    column = len(prefix) + 1
    args = ['--at', f'{cpp}:2:{column}', '--config', 'Game']
    expect(*args, has=['Actor', 'float tempo  +4'])
    expect('--at', f'{cpp}:3:19', has=['方', 'int durée'])
    if os.name != 'nt':
        zed_adapter(cpp, column)
    extra.write_text('#define N 12\n')
    expect(*args, has=['float tempo  +12'])
    extra.write_text('#error deliberate_failure\n')
    assert 'deliberate_failure' in run(*args, fail=True)[1]
    extra.write_text('#define N 8\n')
    expect(*args, has=['float tempo  +8'])
    cmd[2] = '-DADD=4'
    change(cmd)
    expect(*args, has=['float tempo  +12'])
    for bad in [['-Xclang', '-load', 'evil'], ['@options'], [';', 'touch', 'unexpected']]:
        change(cmd + bad)
        run(*args, fail=True)
        assert not (src / 'unexpected').exists()


def zed_adapter(cpp, column):
    # Simulate the task host's one-based Point (byte column), with no shell interpolation.
    task = json.loads((repo / '.zed/tasks.json').read_text())[0]
    assert task['save'] == 'current' and task['cwd'] == '$ZED_WORKTREE_ROOT'
    assert json.loads((repo / 'keymap.example.json').read_text())[0]['bindings']['ctrl-alt-m'][1]['task_name'] == task['label']
    variables = {'ZED_WORKTREE_ROOT': str(root), 'ZED_FILE': str(cpp), 'ZED_ROW': '2', 'ZED_COLUMN': str(column)}
    env = dict(os.environ, BYTR_CACHE_DIR=str(cache), BYTR_CONFIG='Game')
    env.update({k: variables[v[1:]] for k, v in task['env'].items()})
    (root / 'build/bytr').symlink_to(binary)
    shutil.copytree(repo / '.zed', root / '.zed')
    out = subprocess.check_output([task['command'], *task['args']], cwd=root, env=env, text=True)
    assert 'float tempo  +4' in out, out


with tempfile.TemporaryDirectory(prefix='bytr project ') as tmp:
    root = Path(tmp).resolve() / 'project space'
    cache = root.parent / 'cache'
    shutil.copytree(repo / 'sample', root, ignore=shutil.ignore_patterns('build*'))
    # The user's sample may have already been optimized in place.
    shutil.copyfile(repo / 'tests/fixtures/Particle.hpp', root / 'include/game/Particle.hpp')
    sample()
    target_layout()
    special()
    context_and_zed()
print('Project checks passed.')
