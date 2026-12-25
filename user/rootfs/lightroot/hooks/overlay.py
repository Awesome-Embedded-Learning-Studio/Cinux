#!/usr/bin/env python3
"""Generate the Cinux development layer by running Cinux's own overlay generator.

Every Cinux-specific location arrives through hooks.overlay.inputs so this
hook never encodes the Cinux checkout layout:

    CINUX_SOURCE             Source tree excluded from the temporary workspace.
    CINUX_OVERLAY_GENERATOR  Path to the trusted overlay generator.
    CINUX_OVERLAY_OUTPUT     Expected path under CINUX_BUILD, rebased to the private copy.
    CINUX_BUILD              Cinux build directory holding toolchain-staging/,
                             glibc/vesper-desk (x86_64) or armv7-vesper/desk (armv7).

The generator is invoked as
    python3 -IB <generator> --overlay-only --arch <arch> --build-dir <private>
with the private directory as cwd.
"""

import argparse
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile

ARCHITECTURES = {"x86_64": "x86_64", "arm": "armv7"}


def input_directory(name):
    path = Path(os.environ.get(name, ""))
    if not path.is_absolute() or not path.is_dir():
        raise ValueError(f"{name} must name an existing absolute directory")
    return path.resolve(strict=True)


def input_file(name):
    path = Path(os.environ.get(name, ""))
    if not path.is_absolute():
        raise ValueError(f"{name} must be an absolute path to the overlay generator")
    if not path.is_file():
        raise ValueError(f"overlay generator not found: {path}")
    return path.resolve(strict=True)


def check_staging(staging):
    # The generator preserves these links, then writes through the copied tree.
    # Directory aliases and links to bin/ping are unsafe: it replaces bin/ping
    # with an absolute guest symlink before finishing the overlay.
    for link in staging.rglob("*"):
        if not link.is_symlink():
            continue
        # Check each hop before following the chain. A path that leaves staging
        # and re-enters it by name would resolve differently after copying.
        target = link.parent
        for part in link.readlink().parts:
            target = target.parent if part == ".." else target / part
            if not target.is_relative_to(staging):
                raise ValueError(f"unsafe staging link: {link}")
        if target == staging / "bin/ping" or not link.is_file():
            raise ValueError(f"unsafe staging link: {link}")


def generate(output):
    arch = os.environ.get("LIGHTROOT_ARCH")
    if arch not in ARCHITECTURES:
        raise ValueError(f"LIGHTROOT_ARCH must be one of {sorted(ARCHITECTURES)}, got {arch!r}")
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        raise ValueError("the Cinux development overlay requires an x86-64 Linux host")
    generator = input_file("CINUX_OVERLAY_GENERATOR")
    source = input_directory("CINUX_SOURCE")
    build = input_directory("CINUX_BUILD")
    expected = Path(os.environ.get("CINUX_OVERLAY_OUTPUT", ""))
    root = Path(os.environ["CINUX_BUILD"])
    if not expected.is_relative_to(root) or expected == root or ".." in expected.parts:
        raise ValueError("CINUX_OVERLAY_OUTPUT must be below CINUX_BUILD")
    relative = expected.relative_to(root)
    work = Path.cwd()
    if work.is_relative_to(source) or work.is_relative_to(build):
        raise ValueError("the private work directory must be outside the Cinux inputs")
    if not output.is_absolute() or output.parent != work or os.path.lexists(output):
        raise ValueError(f"expected a new overlay directory directly under {work}")

    cinux_arch = ARCHITECTURES[arch]
    if cinux_arch == "x86_64":
        staging = build / "toolchain-staging"
        desk = build / "glibc/vesper-desk"
    else:
        staging = None
        desk = build / "armv7-vesper/desk"
    if desk.is_symlink() or not desk.is_file():
        raise ValueError(f"expected the vesper desk artifact at {desk}")
    if staging is not None and (staging.is_symlink() or not staging.is_dir()):
        raise ValueError(f"expected toolchain-staging in {build}")

    # The generator clears its destination. Never give it the original build.
    with tempfile.TemporaryDirectory(dir=work) as scratch:
        private = Path(scratch)
        if staging is not None:
            shutil.copytree(staging, private / "toolchain-staging", symlinks=True)
            check_staging(private / "toolchain-staging")
            (private / "glibc").mkdir()
            shutil.copy2(desk, private / "glibc/vesper-desk")
        else:
            (private / "armv7-vesper").mkdir()
            shutil.copy2(desk, private / "armv7-vesper/desk")
        overlay = private / relative
        if os.path.lexists(overlay):
            raise ValueError(f"overlay would replace a staged input: {relative}")
        subprocess.run(
            [sys.executable, "-IB", str(generator), "--overlay-only", "--arch", cinux_arch,
             "--build-dir", str(private)], cwd=private, check=True,
            env={"HOME": scratch, "TMPDIR": scratch, "LC_ALL": "C", "PATH": os.environ["PATH"]},
        )
        if not overlay.is_dir() or overlay.resolve(strict=True) != overlay:
            raise ValueError("Cinux generator did not produce a private overlay directory")
        overlay.rename(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        generate(args.output)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))
