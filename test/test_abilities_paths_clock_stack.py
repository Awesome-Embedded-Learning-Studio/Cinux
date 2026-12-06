#!/usr/bin/env python3
"""Run glibc path, clock and demand stack acceptance under explicit TCG."""
import subprocess
from test_abilities_signal import run_probe


def prepare(volume, _temp):
    # Symlink creation is outside this acceptance; seed on-disk ext2 links.
    for command in ['mkdir /tmp/abilities-path-fixtures',
                    'symlink /tmp/abilities-path-fixtures/link target',
                    'symlink /tmp/abilities-path-fixtures/dangling absent',
                    'symlink /tmp/abilities-path-fixtures/loop loop']:
        subprocess.run(['debugfs', '-w', '-R', command, str(volume)], check=True)


if __name__ == '__main__':
    run_probe('paths_clock_stack', b'paths-clock-stack: all passed', root_shell=True,
              prepare_volume=prepare)
