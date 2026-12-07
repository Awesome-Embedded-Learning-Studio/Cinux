#!/usr/bin/env python3
"""Exercise epoll ET and ONESHOT using glibc inside a TCG guest."""
from test_abilities_signal import run_probe

if __name__ == '__main__':
    run_probe('epoll', b'epoll: glibc pipe local UDP TCP ET ONESHOT roundtrip passed')
