#!/usr/bin/env python3
"""Exercise Linux signal headers and a real glibc restorer inside a TCG guest."""
import argparse
import pathlib
import subprocess
import tempfile

from guest import Guest


def run_probe(probe, expected, *, root_shell=False, prepare_volume=None, verify_volume=None,
              link_flags=(), static=True):
    root = pathlib.Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description=f'Run the {probe} capability probe in a TCG guest')
    parser.add_argument('--build', type=pathlib.Path, default=root / 'build-tcg')
    parser.add_argument('--volume', type=pathlib.Path,
                        default=root / 'build/boot/native-build.ext2')
    parser.add_argument('--timeout', type=int, default=45)
    parser.add_argument('--runs', type=int, default=1)
    args = parser.parse_args()
    build = args.build.resolve()
    devices = (build / 'qemu-device-args.txt').read_text().splitlines()
    if '-accel' not in devices or devices[devices.index('-accel') + 1] != 'tcg':
        parser.error('configure this test build with explicit CINUX_QEMU_ACCEL=tcg')
    log_name = 'signals' if probe == 'signal' else probe
    log = build / f'test/abilities/{log_name}-runtime.log'
    log.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=f'cinux-{probe}-', dir='/tmp') as temp:
        temp = pathlib.Path(temp)
        binary, volume = temp / f'{probe}-probe', temp / 'volume.img'
        subprocess.run(['cc', '-O2', *(['-static'] if static else []),
                        '-fno-pie', '-no-pie', '-Wall', '-Wextra',
                        '-Werror', str(root / f'test/guest/abilities_{probe}.c'),
                        *link_flags, '-o', str(binary)], check=True)
        subprocess.run(['cp', '--reflink=auto', '--sparse=always', str(args.volume),
                        str(volume)], check=True)
        subprocess.run(['debugfs', '-w', '-R',
                        f'write "{binary}" /bin/abilities-{probe}', str(volume)], check=True)
        if root_shell:
            inittab = temp / 'inittab'
            inittab.write_text('::sysinit:/bin/echo Cinux up\nconsole::respawn:/bin/sh\n')
            subprocess.run(['debugfs', '-w', '-R', 'rm /etc/inittab', str(volume)], check=True)
            subprocess.run(['debugfs', '-w', '-R',
                            f'write "{inittab}" /etc/inittab', str(volume)], check=True)
        installed = temp / 'installed-probe'
        subprocess.run(['debugfs', '-R',
                        f'dump /bin/abilities-{probe} "{installed}"', str(volume)], check=True)
        if installed.read_bytes() != binary.read_bytes():
            raise RuntimeError(f'the disk did not receive the freshly built {probe} probe')
        if prepare_volume is not None:
            prepare_volume(volume, temp)
        guest = Guest(build / 'boot/cinux-boot.img', volume, log, args.timeout, memory=1024)
        try:
            guest.wait_for_prompt()
            if args.runs < 1:
                parser.error('--runs must be positive')
            for run in range(args.runs):
                transcript = guest.command(f'/bin/abilities-{probe}; echo CAPABILITY_PROBE_$?',
                                           'CAPABILITY_PROBE')
                if expected not in transcript:
                    raise RuntimeError(f'guest did not report the complete {probe} roundtrip')
                print(f'{probe} round {run + 1}:', transcript.decode(errors='replace'))
        finally:
            guest.close()
        if verify_volume is not None:
            verify_volume(volume, temp)


if __name__ == '__main__':
    run_probe('signal', b'signal: glibc siginfo ucontext altstack x87 SSE roundtrip passed')
