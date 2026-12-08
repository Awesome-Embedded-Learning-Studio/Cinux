#!/usr/bin/env python3
"""Check that default-ignored signals do not interrupt signal or pipe waits."""
from test_abilities_signal import run_probe

if __name__ == '__main__':
    run_probe('wait_ignored',
              b'ignored wait: sigsuspend and pipe I/O ignore default SIGCHLD/SIGWINCH passed')
