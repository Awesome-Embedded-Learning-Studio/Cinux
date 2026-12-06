#!/usr/bin/env python3
"""Verify CPython's CPU-clock fallback to sampled getrusage in a TCG guest."""
import argparse
import pathlib
import subprocess
import tempfile
from guest import Guest


def main():
    root = pathlib.Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=pathlib.Path, default=root / 'build-tcg')
    parser.add_argument('--volume', type=pathlib.Path, default=root / 'build/boot/native-build.ext2')
    parser.add_argument('--timeout', type=int, default=45)
    args = parser.parse_args()
    build = args.build.resolve()
    devices = (build / 'qemu-device-args.txt').read_text().splitlines()
    if '-accel' not in devices or devices[devices.index('-accel') + 1] != 'tcg':
        parser.error('this probe requires explicit CINUX_QEMU_ACCEL=tcg')
    with tempfile.TemporaryDirectory(dir='/tmp', prefix='cinux-clock-library-') as temp:
        volume = pathlib.Path(temp) / 'volume.img'
        subprocess.run(['cp', '--reflink=auto', '--sparse=always', str(args.volume), str(volume)],
                       check=True)
        guest = Guest(build / 'boot/cinux-boot.img', volume,
                      build / 'test/abilities/clock-python-runtime.log', args.timeout, memory=1024)
        try:
            guest.wait_for_prompt()
            script = ('import time,sys; print(sys.version); '
                      'info=time.get_clock_info("process_time"); print(info); '
                      'assert info.implementation=="getrusage(RUSAGE_SELF)"; '
                      'a=time.process_time(); sum(i*i for i in range(300000)); '
                      'b=time.process_time(); assert b>a; '
                      'print("clock: CPython process_time fallback passed",a,b)')
            transcript = guest.command(f"/usr/bin/python3 -c '{script}'; echo CLOCK_LIBRARY_$?",
                                       'CLOCK_LIBRARY')
            if b'clock: CPython process_time fallback passed' not in transcript:
                raise RuntimeError('CPython did not complete the CPU-clock fallback')
            print(transcript.decode(errors='replace'))
        finally:
            guest.close()


if __name__ == '__main__':
    main()
