#!/usr/bin/env python3
"""Exercise runtime mounts and GNU Readline PTY sizing in a TCG guest.

The probe links against the host's libreadline and libncursesw and carries
them into a copy of the development volume, whose glibc is the host's too.
"""
import pathlib
import subprocess
from test_abilities_signal import run_probe


def host_library(soname):
    """The host's copy of a shared library, multiarch directory included."""
    for directory in ('/usr/lib', '/usr/lib/x86_64-linux-gnu', '/usr/lib64', '/lib64'):
        candidate = pathlib.Path(directory, soname)
        if candidate.exists():
            return candidate
    raise FileNotFoundError(f'{soname} is not installed on the host')


if __name__ == '__main__':
    libraries = {name: host_library(name) for name in (
        'libreadline.so.8', 'libncursesw.so.6', 'libc.so.6', 'ld-linux-x86-64.so.2')}
    readline = libraries['libreadline.so.8']

    def prepare(volume, _temp):
        subprocess.run(['debugfs', '-w', '-R', 'mkdir /tmp/readline-libs', str(volume)], check=True)
        for source in libraries.values():
            subprocess.run(['debugfs', '-w', '-R',
                            f'write "{source.resolve()}" /tmp/readline-libs/{source.name}',
                            str(volume)], check=True)

    run_probe('mount_pty', b'mount-pty: all passed', root_shell=True, static=False,
              prepare_volume=prepare,
              link_flags=(str(readline),
                          f'-Wl,-rpath-link,{readline.parent}',
                          '-Wl,--disable-new-dtags,-rpath,/tmp/readline-libs',
                          '-Wl,--dynamic-linker,/tmp/readline-libs/ld-linux-x86-64.so.2'))
