#!/usr/bin/env python3
"""Run two-identity filesystem permission acceptance inside a TCG guest."""
from test_abilities_signal import run_probe

if __name__ == '__main__':
    run_probe('permissions', b'permissions: glibc two identities DAC umask fork exec passed', root_shell=True)
