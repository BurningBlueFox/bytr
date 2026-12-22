"""Replay the subset of terminal output used by Bytr's PTY tests and timings."""

import os
import re
import select

CLEAR = b'\x1b[H\x1b[2J'
BEGIN = b'\x1b[?2026h'
END = b'\x1b[?2026l'


def read_frame(master, end=END):
    data = b''
    while not data.endswith(end):
        assert select.select([master], [], [], 8)[0], ('incomplete frame', data[-500:])
        data += os.read(master, 65536)
    return data


class Screen:
    def __init__(self, rows=24, cols=80):
        self.lines = [' ' * cols for _ in range(rows)]
        self.initial = True

    def apply(self, data):
        assert data.count(BEGIN) == data.count(END) == 1 and data.endswith(END), data[:100]
        if self.initial:
            assert BEGIN + CLEAR in data, data[:100]
            self.initial = False
            data = data.split(CLEAR, 1)[1]
        else:
            assert b'\x1b[2J' not in data and b'\n' not in data, data[:100]

        self.written = 0
        y = x = 0
        for token in re.split(r'(\x1b\[[?0-9;]*[a-zA-Z]|\n)', data.decode().replace('\r', '')):
            if token.endswith('\n'):
                y, x = y + 1, 0
            elif token == '\x1b[H':
                y = x = 0
            elif token == '\x1b[2K':  # Temporary progress message during reorder.
                self.lines[y] = ' ' * len(self.lines[y])
            elif token.startswith('\x1b['):
                if token.endswith('H'):
                    y, x = (int(n) - 1 for n in token[2:-1].split(';'))
                else:
                    assert token[-1] in 'mhl', token
            elif token:
                # These fixtures use only single-cell characters.
                assert 0 <= y < len(self.lines) and 0 <= x <= len(self.lines[y]) - len(token), (y, x, token)
                row = self.lines[y]
                self.lines[y] = row[:x] + token + row[x + len(token):]
                self.written += len(token)
                x += len(token)
        return '\n'.join(self.lines)
