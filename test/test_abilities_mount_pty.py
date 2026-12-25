#!/usr/bin/env python3
"""Exercise runtime mounts and GNU Readline PTY sizing in a TCG guest.

The probe links against the host's libreadline and libncursesw and carries
them into a copy of the development volume, whose glibc is the host's too.
"""
import pathlib
import subprocess
from test_abilities_signal import run_probe

if __name__ == '__main__':
    root = pathlib.Path(__file__).resolve().parent.parent
    libraries = pathlib.Path('/usr/lib')

    def prepare(volume, _temp):
        subprocess.run(['debugfs', '-w', '-R', 'mkdir /tmp/readline-libs', str(volume)], check=True)
        for source in (libraries / 'libreadline.so.8', libraries / 'libncursesw.so.6',
                       libraries / 'libc.so.6', libraries / 'ld-linux-x86-64.so.2'):
            subprocess.run(['debugfs', '-w', '-R',
                            f'write "{source.resolve()}" /tmp/readline-libs/{source.name}',
                            str(volume)], check=True)

    run_probe('mount_pty', b'mount-pty: all passed', root_shell=True, static=False,
              prepare_volume=prepare,
              link_flags=(str(libraries / 'libreadline.so.8'),
                          f'-Wl,-rpath-link,{libraries}',
                          '-Wl,--disable-new-dtags,-rpath,/tmp/readline-libs',
                          '-Wl,--dynamic-linker,/tmp/readline-libs/ld-linux-x86-64.so.2'))
