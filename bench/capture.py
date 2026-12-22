"""Convert real, unmodified Bytr PTY first frames into fixed-cell SVGs."""

import os
import re
import struct
import sys
from html import escape
from pathlib import Path

from launch import launch

repo = Path(__file__).resolve().parents[1]
cols, rows = 80, 24
width, height = 10, 21


def svg(raw):
    frame = raw.split(b'\x1b[H\x1b[2J', 1)[1].decode('utf-8').removesuffix('\x1b[0m\x1b[?2026l')
    lines = frame.replace('\r', '').split('\n')
    assert len(lines) == rows
    out = [(f'<svg xmlns="http://www.w3.org/2000/svg" width="{width*cols}" height="{height*rows}" '
            'font-family="Menlo,DejaVu Sans Mono,monospace" font-size="16" xml:space="preserve">')]
    # Standalone documentation images simulate a dark terminal.
    terminal_bg = [16, 21, 29]
    fg, bg, bold = [255, 255, 255], terminal_bg, False
    for y, row in enumerate(lines):
        x = 0
        for run in re.split(r'(\x1b\[[\d;]+m)', row):
            if run.startswith('\x1b['):
                n = [int(i) for i in run[2:-1].split(';')]
                assert n[:2] == [38, 2] and (n[5] == 49 or n[5:7] == [48, 2])
                fg, bg, bold = n[2:5], terminal_bg if n[5] == 49 else n[7:10], n[-1] == 1
            elif run:
                size = width * len(run)
                out.append(f'<rect x="{x}" y="{y*height}" width="{size}" height="{height}" fill="rgb{tuple(bg)}"/>')
                for part in re.finditer(r'\S+', run):
                    weight = ' font-weight="bold"' if bold else ''
                    left = x + width * part.start()
                    length = width * len(part.group())
                    out.append(f'<text x="{left}" y="{y*height+16}" fill="rgb{tuple(fg)}"{weight} '
                               f'textLength="{length}" lengthAdjust="spacingAndGlyphs">{escape(part.group())}</text>')
                x += size
        assert x == width * cols, (x, row)
    return '\n'.join(out + ['</svg>', ''])


if __name__ == '__main__':
    binary = Path(sys.argv[1]).resolve()
    os.chdir(repo)
    os.environ.pop('NO_COLOR', None)
    os.environ["TERM"] = "xterm-256color"
    for name, args in (
        ('layout', ['--at', 'sample/Simulate.cpp:4:9', '--config', 'Game']),
        ('picker', ['demo::']),
    ):
        _, raw = launch([binary, *args], struct.pack('HHHH', rows, cols, 0, 0))
        path = repo / 'docs/captures' / (name + '.svg')
        path.write_text(svg(raw))
        print(name, len(raw), 'PTY bytes')
