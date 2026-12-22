"""Exercise the installed CLI and its private Clang plugin outside the build tree."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile


with tempfile.TemporaryDirectory(prefix='bytr install ') as directory:
    root = Path(directory).resolve()
    prefix = root / 'package'
    subprocess.run(['cmake', '--install', '.', '--prefix', prefix], check=True)
    binary = prefix / 'bin' / Path(sys.argv[1]).name
    if os.name != 'nt':
        # Homebrew links the command into its own bin directory.
        link = root / 'bytr'
        link.symlink_to(binary)
        binary = link
    (root / 'packet.hpp').write_text(
        '#include <stddef.h>\n'
        'struct Packet { char a; int id; char b; };\n'
        'static_assert(offsetof(Packet, id) == 4);\n'
    )

    def inspect(status):
        result = subprocess.run([binary, 'packet.hpp', '--list', '--cache-info'], cwd=root,
                                env=dict(os.environ, BYTR_CACHE_DIR=str(root / 'cache')),
                                capture_output=True, text=True)
        assert result.returncode == 0, result.stderr
        assert 'Packet  12 B' in result.stdout, result.stdout
        assert 'cache ' + status in result.stderr, result.stderr

    inspect('rebuilt')
    inspect('hit')
    if os.name != 'nt':
        # Replacing the installed plugin must invalidate a warm result.
        plugin, = (prefix / 'libexec' / 'bytr').glob('libbytr_clang.*')
        plugin.touch()
        inspect('rebuilt')
