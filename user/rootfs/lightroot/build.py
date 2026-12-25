"""Publish a verified LightRoot output without deleting the previous volume on failure."""

from pathlib import Path
import subprocess
import sys
import tempfile


def build(binary, profile, output):
    output = Path(output)
    parent = output.parent
    if parent.is_symlink() or output.is_symlink():
        raise ValueError(f"refusing symlink in LightRoot output: {output}")
    parent.mkdir(parents=True, exist_ok=True)
    artifacts = ('rootfs.tar', 'rootfs.ext2', 'verify.json', 'build.json')
    if output.exists() and any(p.name not in artifacts or p.is_symlink() or not p.is_file()
                               for p in output.iterdir()):
        raise ValueError(f"unexpected files in LightRoot output: {output}")
    with tempfile.TemporaryDirectory(dir=parent) as scratch:
        fresh = Path(scratch) / 'verified'
        subprocess.run([binary, '--output', fresh, profile], cwd=scratch, check=True)
        if not all((fresh / name).is_file() for name in artifacts):
            raise RuntimeError('LightRoot did not produce all expected artifacts')
        output.mkdir(exist_ok=True)
        for name in artifacts:
            (fresh / name).replace(output / name)


if __name__ == '__main__':
    build(*sys.argv[1:])
