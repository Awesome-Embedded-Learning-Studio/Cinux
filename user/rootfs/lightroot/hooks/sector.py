#!/usr/bin/env python3
"""Write the Cinux marker in the sector immediately before the ext2 superblock."""

import argparse
import os
from pathlib import Path
import stat


def write_marker(image):
    if not image.is_absolute():
        raise ValueError("expected an absolute image path")
    fd = os.open(image, os.O_RDWR | os.O_NOFOLLOW | os.O_NONBLOCK)
    try:
        if not stat.S_ISREG(os.fstat(fd).st_mode):
            raise ValueError(f"not a regular image file: {image}")
        if os.pread(fd, 2, 1024 + 0x38) != b"\x53\xef":
            raise ValueError(f"missing ext2 magic: {image}")
        marker = bytes(range(255, -1, -1)) * 2
        if os.pwrite(fd, marker, 512) != len(marker):
            raise OSError(f"short write of Cinux sector marker: {image}")
    finally:
        os.close(fd)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    try:
        write_marker(args.image)
    except (OSError, ValueError) as error:
        parser.error(str(error))
