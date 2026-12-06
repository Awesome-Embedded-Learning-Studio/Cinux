#!/usr/bin/env python3
"""Probe the selected host glibc pthread implementation in a TCG guest."""
from test_abilities_signal import run_probe

if __name__ == '__main__':
    run_probe('pthread', b'pthread: glibc roundtable and robust owner death passed',
              root_shell=True, link_flags=('-pthread',))
