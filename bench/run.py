"""Run from the repository root: python3 bench/run.py build/bytr"""

import os
import platform
import subprocess
import sys
from pathlib import Path

binary = Path(sys.argv[1]).resolve()
build = binary.parent
repo = Path(__file__).resolve().parents[1]
os.chdir(repo)
os.environ['BYTR_CACHE_DIR'] = str(build / 'measure-cache')
print(platform.platform(), platform.machine(), sys.version, flush=True)
fixture = build / 'sample-db'
subprocess.run(['cmake', '-S', 'sample', '-B', fixture, '-DCMAKE_BUILD_TYPE=Release'], check=True)
subprocess.run([binary, 'index', '--build-dir', fixture], check=True)
with (build / 'Many.hpp').open('w') as f:
    subprocess.run([sys.executable, 'bench/generate_fixture.py'], stdout=f, check=True)


def measure(name, command, *expected):
    print(name, flush=True)
    args = [sys.executable, 'bench/launch.py', '--cols', '80', '--rows', '24', '--runs', '50']
    for check in expected:
        args.extend(['--expect', check])
    subprocess.run([*args, '--', *command], check=True)


for label, args, name in [
        ('standalone', ['sample/include/game/Particle.hpp', '--record', 'game::Particle', '--field', 'speed',
                        '--', '-Isample/include', '-DWITH_EDITOR=0'], 'game::Particle'),
        ('5,000 records', [build / 'Many.hpp', '--record', 'loadtest::Type4999'], 'loadtest::Type4999'),
        ('project cursor', ['--at', 'sample/Simulate.cpp:4:9', '--config', 'Game'], 'game::Particle')]:
    for flags in [[], ['--refresh']]:
        measure(label + (' full refresh' if flags else ' warm'), [binary, *flags, *args], name, 'float speed', '+20 → +8', 'saves 16 B')
measure('picker warm', [binary], 'DEFINITION', '11 matches', 'demo::Bullet', 'Optimized')
os.environ.update(BYTR_ROOT=str(repo), BYTR_FILE=str(repo / 'sample/Simulate.cpp'), BYTR_ROW='4', BYTR_COLUMN='9', BYTR_CONFIG='Game')
if build == repo / 'build':
    measure('task adapter (excludes editor)', ['sh', '.zed/bytr.sh'], 'float speed', '+20 → +8')
subprocess.run([sys.executable, 'bench/interaction.py', binary, build / 'Search.hpp'], check=True)
subprocess.run([binary, 'index', '--build-dir', build], check=True)
measure('Bytr + sample, cursor warm', [binary, '--at', 'sample/Simulate.cpp:4:9', '--config', 'Game'], 'float speed', '+20 → +8')
measure('Bytr + sample, picker warm', [binary], 'DEFINITION', 'bytr::')
