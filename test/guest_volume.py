#!/usr/bin/env python3
"""Copies of the development volume with the fixtures the guest tests add.

lightroot writes one development volume, boot/native-build.ext2. A guest test
boots it as is, or boots a copy when it needs something the volume does not
carry: a root shell, an fstab, or test programs. The copy lives under the
build directory and goes away when the fixture closes, so the development
volume is never modified.
"""
import pathlib
import re
import shutil
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]

ROOT_INITTAB = b'::sysinit:/bin/echo Cinux up\n::once:/bin/sh /etc/init.d/desktop\nconsole::respawn:/bin/sh\n'
FSTAB = b'none /tmp tmpfs rw 0 0\n'

# Guest programs the tests type by name, by their build-tree source.
PROGRAMS = {
    '/bin/hello-glibc': 'glibc/hello-glibc',
    '/bin/ecotest': 'glibc/ecotest',
    '/bin/ttydemo': 'user/ttydemo.elf',
    '/bin/hello': 'user/hello.elf',
    '/bin/smpstress': 'user/smpstress.elf',
}
# And the one script that is kept in the source tree.
SCRIPTS = {'/etc/smp-stress.sh': ROOT / 'scripts/create/ext2_seed/smp-stress.sh'}


def development_volume(image):
    """The volume lightroot wrote for the build directory owning `image`."""
    return pathlib.Path(image).resolve().parent.parent / 'boot/native-build.ext2'


def put(volume, guest_path, source, mode=None):
    """Replace `guest_path` in the ext2 image with a host file or with bytes.

    debugfs reports most failures on stdout with exit status 0, so the
    inode is read back and its size compared before returning.
    """
    with tempfile.TemporaryDirectory(dir=volume.parent, prefix='put-') as scratch:
        if isinstance(source, bytes):
            host = pathlib.Path(scratch) / 'payload'
            host.write_bytes(source)
        else:
            host = pathlib.Path(source).resolve()
        expected = host.stat().st_size
        for command in (f'rm {guest_path}', f'write {host} {guest_path}'):
            subprocess.run(['debugfs', '-w', '-R', command, str(volume)],
                           capture_output=True, check=False)
        if mode is not None:
            subprocess.run(['debugfs', '-w', '-R', f'sif {guest_path} mode {0o100000 | mode:o}',
                            str(volume)], capture_output=True, check=True)
        listing = subprocess.run(['debugfs', '-R', f'stat {guest_path}', str(volume)],
                                 capture_output=True, text=True, check=True).stdout
    if not re.search(rf'\bSize:\s+{expected}\b', listing):
        raise RuntimeError(f'{guest_path} was not written to {volume}: {listing}')


class Fixture:
    """A private copy of the development volume."""

    def __init__(self, image, volume=None):
        self.build = pathlib.Path(image).resolve().parent.parent
        self.work = pathlib.Path(tempfile.mkdtemp(prefix='guest-fixture-', dir=self.build))
        self.volume = self.work / 'volume.ext2'
        shutil.copyfile(volume or development_volume(image), self.volume)

    def root_shell(self):
        """Respawn a root /bin/sh on the console instead of logging cinux in."""
        put(self.volume, '/etc/inittab', ROOT_INITTAB)

    def fstab(self, content=FSTAB):
        put(self.volume, '/etc/fstab', content)

    def programs(self, *guest_paths):
        """Seat the named build-tree programs; no argument seats all of them."""
        for path in guest_paths or PROGRAMS:
            put(self.volume, path, self.build / PROGRAMS[path], mode=0o755)

    def scripts(self, *guest_paths):
        for path in guest_paths or SCRIPTS:
            put(self.volume, path, SCRIPTS[path], mode=0o755)

    def close(self):
        shutil.rmtree(self.work, ignore_errors=True)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()
