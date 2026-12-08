#!/usr/bin/env python3
"""Regress temporary signal masks, broken pipes and interruptible pipe I/O."""
from test_abilities_signal import run_probe

if __name__ == '__main__':
    run_probe('pipe_wait', b'pipe/wait: sigsuspend masks SIGPIPE and interruptible reads/writes passed')
