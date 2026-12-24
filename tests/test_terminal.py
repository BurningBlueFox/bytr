"""Real PTY: incremental updates, history, resize and exact terminal recovery."""

import fcntl
import json
import os
import re
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import termios
from contextlib import contextmanager
from pathlib import Path

binary = Path(sys.argv[1]).resolve()
repo = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(repo / 'bench'))
from pty_screen import Screen, read_frame


@contextmanager
def terminal(*args, mono=False, exit_key=b'q', cwd=None):
    cwd = cwd or root
    master, slave = os.openpty()
    before = termios.tcgetattr(slave)
    screen = None

    def size(rows=24, cols=80):
        nonlocal screen
        screen = Screen(rows, cols)
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
    size()
    env = dict(os.environ, TERM='xterm-256color', BYTR_CACHE_DIR=str(cwd / 'cache'),
               PATH=str(root) + os.pathsep + os.environ['PATH'])
    env.pop('NO_COLOR', None)
    if mono:
        env['NO_COLOR'] = '1'
    p = subprocess.Popen([binary, *args], cwd=cwd, stdin=slave, stdout=slave, stderr=slave, env=env)

    def key(k='', text='', *, max_cells=None):
        if k:
            os.write(master, k.encode())
        if max_cells == 0:
            assert not select.select([master], [], [], .1)[0], ('unexpected redraw', k)
            return
        data = read_frame(master)
        key.raw = data
        if mono:
            assert b'38;2;' not in data
        else:
            assert b'38;2;' in data
        output = screen.apply(data)
        if max_cells is not None:
            assert 0 < screen.written <= max_cells, (k, screen.written, data[:100])
        assert text in output, (text, output)
        return output

    try:
        yield key, size
        if mono:
            p.send_signal(signal.SIGTERM)
        else:
            os.write(master, exit_key)
        read_frame(master, b'\x1b[?7h\x1b[?25h\x1b[?1049l')
        assert p.wait(timeout=3) == 0
        after = termios.tcgetattr(slave)
        # Darwin sets the kernel's transient retype-on-read bit when ICANON returns.
        if sys.platform == 'darwin':
            after[3] &= ~termios.PENDIN
            before[3] &= ~termios.PENDIN
        assert after == before, (before, after)
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
        os.close(master)
        os.close(slave)


def check(mono):
    def check_sizes(frame):
        for text in ('SIMD 128 bits', 'Cache line 128 B', 'Page 2 MiB'):
            assert text in frame, (text, frame)

    with terminal('Render.cpp', '--record', 'render::Emitter', '--', '-Iinclude', mono=mono) as (key, size):
        initial = key(text='render::Emitter')
        assert 'bounds' in initial and len(initial.splitlines()) <= 24
        assert '[h] Reload' in initial.splitlines()[-1] and '↑↓←→ navigate' in initial.splitlines()[-1]
        for text in ('Declared', 'Already optimized', 'Whole objects', 'SIMD 256 bits', 'Cache line 64 B', 'Page 4 KiB'):
            assert text in initial, (text, initial)
        assert initial.count('+00') == 1 and 'saves' not in initial and 'Kept declared' not in initial
        status, = (line for line in initial.splitlines() if 'Already optimized' in line)
        assert status.index('Already optimized') == (80 - len('Already optimized')) // 2
        assert '1 Layout' not in initial and 'Hardware' not in initial and 'Source' not in initial
        key('123', max_cells=0)
        # The full 13-row object fits at 80×24 now. Shrink to test scrolling.
        size(18, 80)
        short = key(text='rows')
        # Scrolling shifts the offsets and one field boundary. Most cells stay put.
        shifted = key('\x1b[C', 'rows 2–10/13', max_cells=80 * 5)
        assert shifted != short and '+00' not in shifted
        assert key('\x1b[D', max_cells=80 * 5) == short
        assert key('\x1b[C') == shifted
        key('\r', 'render::Emitter::Bounds')
        key('\r', 'render::Vec3')
        key('\r', max_cells=0)  # Enter on a scalar
        key('b', 'Bounds')
        assert key('b') == shifted
        size(24, 80)
        assert key() == initial
        # A queued pair of wheel ticks should move two fields in one update.
        key('\x1b[<65;10;6M' * 2, 'weights  +88', max_cells=80)
        assert key('kk', max_cells=80) == initial
        key('j', 'samples  +24', max_cells=80)
        key('\x1b[B', 'weights')
        key('k', 'samples')
        key('c', 'Cache line 128 B', max_cells=80)
        key('v', 'SIMD 512 bits')
        key('v', 'SIMD 128 bits')
        key('p', 'Page 16 KiB')
        configured = key('p', 'Page 2 MiB')
        check_sizes(configured)
        check_sizes(key('\r', 'render::Particle'))
        key('c', 'Cache line 64 B')
        key('v', 'SIMD 256 bits')
        key('p', 'Page 4 KiB')
        assert key('b') == configured
        help_text = key('o?', 'keys')
        assert (root / 'opened').read_text().strip() == f'{root}/Render.cpp:15:14'
        assert 'Hardware' not in help_text and 'Source' not in help_text
        assert 'Already optimized' not in help_text and 'render::Emitter' not in help_text
        assert key('?') == configured
        key('/', 'DEFINITION')
        for k in 'vec3':
            key(k, 'Vec3')
        check_sizes(key('\r', 'render::Vec3'))
        check_sizes(key(']'))
        check_sizes(key('[', 'render::Vec3'))
        key('b', '1 match')
        key('\x1b')
        assert key('b') == configured
        size(8, 44)
        small = key(text='Objects')
        assert '128b' in small and '128B' in small and '2MiB' in small
        assert 'h Reload' in small.splitlines()[-1] and '↑↓←→ navigate' in small.splitlines()[-1]
        assert 'Already optimized' in small
        for frame in (small, key('?', 'SIMD width')):
            assert len(frame.splitlines()) <= 8 and all(len(row) <= 44 for row in frame.splitlines()), frame
        assert key('?') == small
        size(6, 35)
        key(text='Resize')
        size(24, 80)
        assert key() == configured


def check_escape_search():
    with terminal('Render.cpp', '--record', 'render::Vec3', '--config', 'header', '--', '-Iinclude') as (key, _):
        layout = key(text='render::Vec3')
        key('?', 'keys')
        assert key('\x1b') == layout
        picker = key('\x1b', 'DEFINITION')
        assert '› render::Vec3' in picker and '4 matches' in picker
        assert key('\r') == layout
        key('/', 'DEFINITION')
        for letter in 'emit':
            key(letter)
        selected = key('\x1b[B', '› render::Emitter::Bounds')
        key('\r', 'render::Emitter::Bounds')
        key('\r', 'render::Vec3')
        key('v', 'SIMD 512 bits')
        assert key('\x1b') == selected  # skip the parent layout and restore the search
        key('\r', 'SIMD 512 bits')


def check_picker_groups():
    # Alpha has padding, but moving its fields cannot make it smaller.
    (root / 'Groups.hpp').write_text(
        'struct Alpha { int n; char end; };\n'
        'struct Beta { int n; };\n'
        'struct Yellow { char a; int n; char b; };\n'
        'struct Zebra { char a; int n; char b; };\n')
    with terminal('Groups.hpp', '--record', 'Alpha') as (key, _):
        key(text='Already optimized')
        assert b';49;' in key.raw and b';48;2;' in key.raw
        picker = key('\x1b', '4 matches')
        rows = picker.splitlines()
        assert 'Unoptimized ───' in rows[3] and 'Yellow' in rows[4] and 'Zebra' in rows[5], picker
        assert 'Optimized ───' in rows[6] and '› Alpha' in rows[7] and 'Beta' in rows[8], picker
        assert '[h] Reload' in rows[-1] and '↑↓ navigate' in rows[-1], picker
        key('\x1b[<65;10;6M', max_cells=0)
        selected = key('\x1b[A', '› Zebra')  # Skip the divider.
        # The old selection must return to the terminal background on a partial redraw.
        assert re.search(rb';49;\d+mAlpha', key.raw), key.raw
        assert re.search(rb';48;2;[\d;]+mZebra', key.raw), key.raw
        assert 'Zebra' in key('\r', 'saves 4 B')
        assert key('\x1b') == selected
        assert key('\x1b[B') == picker
        filtered = key('a', '3 matches').splitlines()
        assert '› Zebra' in filtered[4] and 'Optimized ───' in filtered[5] and 'Alpha' in filtered[6], filtered
        key('\x1b[<64;10;6M', max_cells=0)  # Wheel input while typing.
        single = key('l', '1 match')
        assert 'Unoptimized' not in single and 'Optimized' in single and '› Alpha' in single.splitlines()[4]
        key('\x1b')  # Finish editing before quitting.

    with terminal('Groups.hpp', '--record', 'Alpha', mono=True) as (key, size):
        key(text='Already optimized')
        size(11, 44)
        key(text='Already optimized')
        compact = key('\x1b', 'CONFIG SIZE').splitlines()
        assert 'Unoptimized' in compact[2] and 'Optimized ───' in compact[4], compact
        assert 'Zebra' in compact[3] and '› Alpha' in compact[5], compact
        assert '+00' in compact[8], compact  # Keep a preview row below the split.


def check_first_run():
    def project(name, build_dir):
        folder = root / name
        build = folder / build_dir
        build.mkdir(parents=True)
        (folder / 'widget.cpp').write_text('struct Widget { int value; };\n')
        command = {'directory': str(folder), 'file': 'widget.cpp',
                   'arguments': ['clang++', '-std=c++20', '-c', 'widget.cpp']}
        (build / 'compile_commands.json').write_text(json.dumps([command]))
        return folder

    folder = project('first run', 'build')
    with terminal(cwd=folder, exit_key=b'\x1b') as (key, _):
        prompt = key(text='Index this project?')
        assert 'build/compile_commands.json' in prompt and 'Enter' in prompt and 'Esc' in prompt, prompt
    assert not list((folder / 'cache').iterdir())

    with terminal(cwd=folder) as (key, _):
        key(text='Index this project?')
        picker = key('\r', 'DEFINITION')
        assert b'Indexing project' in key.raw
        assert '› Widget' in picker and 'Index this project?' not in picker, picker
    with terminal(cwd=folder) as (key, _):
        assert key(text='DEFINITION') == picker

    # Keep the requested record and custom build directory after accepting.
    folder = project('named launch', 'out/debug')
    with terminal('Widget', '--build-dir', 'out/debug', cwd=folder, mono=True) as (key, _):
        key(text='out/debug/compile_commands.json')
        assert 'Widget' in key('\r', 'Declared')
    with terminal(cwd=folder) as (key, _):
        key(text='› Widget')

    for directory in ('.', 'build-bytr'):
        folder = project('discover ' + directory, directory)
        with terminal(cwd=folder) as (key, resize):
            key(text='Index this project?')
            resize(8, 44)
            prompt = key(text=str(Path(directory) / 'compile_commands.json'))
            assert 'Enter' in prompt and 'Esc' in prompt, prompt
            key('\r', '› Widget')


def check_reload():
    source = root / 'live.cpp'
    compact = 'struct Holder { int value; char a; char b; };\n'
    padded = 'struct Holder { char a; int value; char b; };\n'
    base = 'struct Base { int n; };\n'
    zulu = padded.replace('Holder', 'Zulu')
    source.write_text(padded)
    build = root / 'reload-db'
    build.mkdir()
    command = {'directory': str(root), 'file': source.name,
               'arguments': ['clang++', '-std=c++20', '-c', source.name]}
    (build / 'compile_commands.json').write_text(json.dumps([command]))
    subprocess.run([binary, 'index', '--build-dir', build], cwd=root, check=True, timeout=30,
                   env=dict(os.environ, BYTR_CACHE_DIR=str(root / 'cache')))

    with terminal() as (key, _):
        initial = key(text='› Holder')
        assert 'Unoptimized' in initial and 'Optimized' not in initial
        # The selected type moves to a new line, record ID and optimization group.
        source.write_text(base + compact + zulu)
        picker = key('h', '3 matches')
        assert picker.index('Zulu') < picker.index('Base') < picker.index('› Holder'), picker
        assert 'Reloaded' in picker
        key('/', 'DEFINITION')
        assert '› Holder' in key('h', '1 match')  # Still a normal letter while typing.
        key('\x1b')
        key('\r', 'Already optimized')
        source.write_text('#error incomplete_edit\n')
        failed = key('h', 'Reload failed')
        assert 'incomplete_edit' in failed and 'Already optimized' in failed, failed
        source.write_text(base + padded + zulu)
        # Retry with the footer button. The old query is still available on Esc.
        x = failed.splitlines()[-1].index('Reload') + 1
        assert 'Reloaded' in key(f'\x1b[<0;{x};24M', 'saves 4 B')
        assert '› Holder' in key('\x1b', '1 match')
        source.write_text(base + compact + zulu)
        key('h', 'Reloaded')

    with terminal('Holder') as (key, _):
        key(text='Already optimized')
        key('v', 'SIMD 512 bits')
        source.write_text(base + padded + zulu)
        layout = key('h', 'saves 4 B')
        assert 'Holder' in layout and '› int value' in layout and 'SIMD 512 bits' in layout, layout
        source.write_text(base + zulu)
        picker = key('h', '2 matches')
        assert 'DEFINITION' in picker and 'Holder' not in picker, picker
        key('\r', 'Declared')

    # Reload a standalone file with the selected field removed, then all records removed.
    header = root / 'local.hpp'
    header.write_text(compact)
    with terminal(header.name, '--no-cache', mono=True) as (key, _):
        key(text='Holder')
        header.write_text('struct Holder { int fresh; };\nunion Bits { int word; };\n')
        assert 'fresh' in key('h', 'Reloaded')
        picker = key('\x1b', '2 matches')
        assert picker.index('Optimized') < picker.index('› Holder') < picker.index('Facts only') < picker.index('Bits')
        header.write_text('// Work in progress\n')
        empty = key('h', 'No matches')
        assert 'Optimized' not in empty and 'Facts only' not in empty
        header.write_text(padded)
        x = empty.splitlines()[-1].index('Reload') + 1
        assert '› Holder' in key(f'\x1b[<0;{x};24M', 'Unoptimized')


def check_selected_type():
    source = root / 'Selected.hpp'
    fields = 'bool active; float speed; unsigned short lifetime; unsigned char damage;'
    original = (
        'namespace demo {\n'
        f'class Bullet {{ public: {fields} }};\n'
        'struct Pickup { char a; int b; char c; };\n'
        '}\n'
        'namespace other { struct Bullet { char a; int b; char c; }; }\n')
    source.write_text(original)
    # Back should exit the root picker after Apply, without reopening the old layout.
    with terminal(source.name, '--record', 'demo::Bullet', exit_key=b'b') as (key, _):
        layout = key(text='demo::Bullet')
        plan = key('r', 'Preview')
        assert 'demo::Bullet' in plan and 'Pickup' not in plan and 'other::Bullet' not in plan, plan
        assert key('\x1b') == layout
        picker = key('\x1b', '› demo::Bullet')
        all_types = key('\x12', 'Reorder all')
        assert all(name in all_types for name in ('demo::Bullet', 'demo::Pickup', 'other::Bullet')), all_types
        assert key('\x1b') == picker
        assert source.read_text() == original
        key('/', 'DEFINITION')
        key('b', '2 matches')
        key('\x1b', '› demo::Bullet')
        assert key('r', 'Reorder type') == plan
        refreshed = key('\r', '› demo::Pickup')
        assert '/ Search' in refreshed and '3 matches' in refreshed and 'DEFINITION' in refreshed, refreshed
        expected = original.replace(fields, 'float speed; unsigned short lifetime; bool active; unsigned char damage;')
        assert source.read_text() == expected
        key('\x1b[A', '› demo::Bullet')  # Wrap from the first result to the optimized type.
        unchanged = key('r', 'Reorder type')
        assert 'Apply' not in unchanged and 'Pickup' not in unchanged and 'other::Bullet' not in unchanged, unchanged
        key('\x1b', 'DEFINITION')


def check_reorder():
    one, two = root / 'one.cpp', root / 'two.cpp'
    first = 'struct First { char a; int b; char c; };\n'
    second = first.replace('First', 'Second')
    one.write_text(first)
    two.write_text(second)
    build = root / 'build'
    build.mkdir()
    commands = [{'directory': str(root), 'file': path.name,
                 'arguments': ['clang++', '-std=c++20', '-c', path.name]} for path in (one, two)]
    (build / 'compile_commands.json').write_text(json.dumps(commands))
    subprocess.run([binary, 'index', '--build-dir', 'build'], cwd=root, check=True, timeout=30,
                   env=dict(os.environ, BYTR_CACHE_DIR=str(root / 'cache')))

    with terminal() as (key, size):
        footer = key(text='› First').splitlines()[-1]
        assert '[r] Reorder type' in footer and '[Ctrl+R] Reorder all' in footer
        key('\x01', max_cells=0)  # Ctrl+A no longer starts a reorder.
        selected = key('\x1b[B', '› Second')
        plan = key('r', 'Preview')
        assert 'Reorder type' in plan and 'Second' in plan and 'First' not in plan, plan
        assert key('\x1b[<0;20;24M') == selected  # click Cancel
        plan = key('\x12', 'Preview')  # Ctrl+R includes both files.
        assert 'Reorder all' in plan and 'First' in plan and 'Second' in plan, plan
        size(8, 44)
        compact = key(text='Preview')
        assert len(compact.splitlines()) <= 8 and all(len(line) <= 44 for line in compact.splitlines())
        scrolled = key('\x1b[<65;10;6M')  # The review still scrolls over the picker.
        assert scrolled != compact
        assert key('\x1b[<64;10;6M') == compact
        assert key('\x1b[6~') != compact
        size(24, 80)
        key(text='Preview')
        assert key('\x1b') == selected
        key('/', 'DEFINITION')
        key('r', '1 match')  # In a query, r still filters names.
        key('\x1b', '› First')
        assert 'Second' not in key('r', 'Preview')
        key('\x1b', 'DEFINITION')
        key('\r', 'First')
        assert one.read_text() == first and two.read_text() == second

    with terminal('First') as (key, _):
        initial = key(text='Reorder type')
        footer = initial.splitlines()[-1]
        assert '[r] Reorder type' in footer and '[Ctrl+R] Reorder all' in footer
        assert '12 B' in initial
        key('R\x01', max_cells=0)  # Old all-files shortcuts.
        plan = key('r', 'Preview')
        assert 'First' in plan and 'Second' not in plan and 'Apply' in plan and 'Cancel' in plan
        assert key('\x1b') == initial
        assert one.read_text() == first and two.read_text() == second
        x = footer.index('Reorder type') + 1
        assert key(f'\x1b[<0;{x};24M') == plan  # The button and shortcut have the same scope.
        applied = key('\r', '› Second')
        assert 'DEFINITION' in applied and 'Unoptimized' in applied and 'Optimized' in applied, applied
        assert one.read_text() == first.replace('char a; int b;', 'int b; char a;')
        assert two.read_text() == second
        key('\x1b[B', '› First')
        refreshed = key('\r', 'Already optimized')
        assert 'First' in refreshed and '8 B' in refreshed and '12 B' not in refreshed
        key(']', 'Second')
        assert 'Second' in key('\x12', 'Preview')
        applied = key('\x1b[<0;6;24M', '› First')  # Click Apply on Reorder all.
        assert 'DEFINITION' in applied and 'Unoptimized' not in applied and 'Optimized' in applied, applied
        assert two.read_text() == second.replace('char a; int b;', 'int b; char a;')
        key('\r', 'Already optimized')

    # An edit made while the all-files preview is open must stop both writes.
    one.write_text(first)
    two.write_text(second)
    with terminal('First', mono=True) as (key, _):
        x = key(text='Reorder all').splitlines()[-1].index('Reorder all') + 1
        plan = key(f'\x1b[<0;{x};24M', 'Preview')
        assert 'First' in plan and 'Second' in plan
        edited = second + '// external change\n'
        two.write_text(edited)
        key('\r', 'changed')
        assert one.read_text() == first and two.read_text() == edited

    # The preview checks untouched translation units too, even on cache bypass.
    with terminal('First', '--no-cache', '--build-dir', 'build', mono=True) as (key, _):
        key(text='Reorder type')
        key('r', 'Preview')
        two.write_text(second)
        key('\r', 'changed')
        assert one.read_text() == first


with tempfile.TemporaryDirectory(prefix='bytr tui ') as tmp:
    root = Path(tmp).resolve()
    shutil.copytree(repo / 'sample', root, dirs_exist_ok=True, ignore=shutil.ignore_patterns('build*'))
    (root / 'zed').write_text('#!/bin/sh\n[ "$#" = 1 ] || exit 1\nprintf "%s\\n" "$1" > opened\n')
    (root / 'zed').chmod(0o700)
    for mono in (False, True):
        check(mono)
    check_escape_search()
    check_picker_groups()
    check_first_run()
    check_reload()
    check_selected_type()
    check_reorder()
print('Terminal checks passed.')
