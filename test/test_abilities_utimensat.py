#!/usr/bin/env python3
"""Verify timestamp ABI semantics and inspect persisted ext2 inode times after QEMU exits."""
import re
import subprocess
from test_abilities_signal import run_probe


def prepare(volume, temp):
    target = temp / 'timestamp-target'
    target.write_bytes(b'timestamp target\n')
    for command in ('rm /utimensat-link', 'rm /utimensat-target',
                    f'write "{target}" /utimensat-target',
                    'symlink /utimensat-link /utimensat-target'):
        subprocess.run(['debugfs', '-w', '-R', command, str(volume)], check=True,
                       capture_output=True)


def verify(volume, _temp):
    result = subprocess.run(['debugfs', '-R', 'stat /utimensat-persist', str(volume)],
                            check=True, capture_output=True, text=True)
    for field, expected in (('atime', 111111111), ('mtime', 222222222)):
        match = re.search(rf'\b{field}:\s+0x([0-9a-fA-F]+)', result.stdout)
        if match is None or int(match.group(1), 16) != expected:
            raise RuntimeError(f'persisted {field} mismatch:\n{result.stdout}')
    print('utimensat: persisted ext2 atime/mtime verified independently with debugfs')


if __name__ == '__main__':
    run_probe('utimensat',
              b'utimensat: explicit NOW OMIT dirfd permissions symlinks and disk timestamps passed',
              root_shell=True, prepare_volume=prepare, verify_volume=verify)
