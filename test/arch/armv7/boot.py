"""Wait for literal ARM boot markers, optionally feeding a console probe."""
import argparse
import os
from pathlib import Path
import selectors
import subprocess
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seconds', required=True, type=int)
    parser.add_argument('--log', required=True, type=Path)
    parser.add_argument('--expect', action='append', required=True)
    parser.add_argument('--input', type=Path)
    parser.add_argument('--after', default='Cinux up')
    parser.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    pending = {text.encode() for text in args.expect}
    lines = args.input.read_bytes().splitlines() if args.input else []
    feed_at = None
    output = bytearray()
    deadline = time.monotonic() + args.seconds
    # Opening the log before launch also prevents a previous run satisfying a check.
    with args.log.open('wb') as log, Path(str(args.log) + '.qemu.err').open('wb') as errors, \
            selectors.DefaultSelector() as poll:
        process = subprocess.Popen(args.command[1:], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                   stderr=errors, env={**os.environ, 'TMPDIR': str(args.log.parent)})
        try:
            poll.register(process.stdout, selectors.EVENT_READ)
            while pending and time.monotonic() < deadline:
                if poll.select(0.2):
                    chunk = os.read(process.stdout.fileno(), 8192)
                    if not chunk:
                        break
                    log.write(chunk)
                    log.flush()
                    output.extend(chunk)
                    pending = {text for text in pending if text not in output}
                if lines and feed_at is None and args.after.encode() in output:
                    # Allow the shell to finish attaching to the UART after init.
                    feed_at = time.monotonic() + 1
                if lines and feed_at is not None and time.monotonic() >= feed_at:
                    process.stdin.write(lines.pop(0) + b'\n')
                    process.stdin.flush()
                    feed_at = time.monotonic() + 0.4
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            process.stdin.close()
            process.stdout.close()
    if pending:
        missing = ', '.join(text.decode() for text in sorted(pending))
        raise SystemExit(f'ARM boot missing: {missing}\nSee {args.log} and {args.log}.qemu.err')
    print(f'ARM boot: {len(args.expect)} expected markers found')


if __name__ == '__main__':
    main()
