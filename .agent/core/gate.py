"""Identify a Git review snapshot and check independent reviewers' JSON records."""

import argparse
import hashlib
import json
import os
import subprocess
import sys
from fnmatch import fnmatchcase
from pathlib import Path


CORE = {"reuse", "shape", "proof"}


def git(*args):
    return subprocess.check_output(["git", *args])


def paths(data):
    return {os.fsdecode(item) for item in data.split(b"\0") if item}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def text(value):
    return isinstance(value, str) and bool(value.strip())


def unique_fields(pairs):
    fields = dict(pairs)
    require(len(fields) == len(pairs), "duplicate JSON field")
    return fields


def snapshot(base, extra):
    require(not git("rev-parse", "--show-prefix").strip(), "run from repository root")
    require(not git("ls-files", "--unmerged", "-z"), "resolve conflicts before review")
    commit = git("rev-parse", "--verify", "--end-of-options", base + "^{commit}").strip()
    digest = hashlib.sha256()

    def add(data):
        digest.update(len(data).to_bytes(8, "big"))
        digest.update(data)

    add(commit)
    files = set()
    # Preserve both sides of a partially staged file, even if they cancel out.
    opts = ("--no-ext-diff", "--no-textconv", "--no-renames", "--ignore-submodules=none")
    for source in [("--cached", commit.decode()), ()]:
        files.update(paths(git("diff", *opts, *source, "--name-only", "-z", "--")))
        add(git("diff", *opts, *source, "--binary", "--no-color", "--"))

    for name in sorted(paths(git("ls-files", "--others", "--exclude-standard", "-z"))):
        files.add(name)
        path = Path(name)
        add(os.fsencode(name))
        add(str(path.lstat().st_mode).encode())
        if path.is_symlink():
            add(os.fsencode(os.readlink(path)))
        else:
            require(path.is_file(), f"cannot review special file or embedded repository: {name}")
            add(path.read_bytes())

    require(files, "no changes to review against this base")
    # A parent Git diff only says '-dirty', not which submodule bytes changed.
    for entry in git("status", "--porcelain=v2", "--no-renames", "-z",
                     "--untracked-files=normal", "--ignore-submodules=none").split(b"\0"):
        if entry.startswith(b"1 "):
            sub = entry.split(b" ", 3)[2]
            require(sub[2:] == b"..", "review and commit dirty submodule contents separately")

    config = Path(".agent/review.json").read_bytes()
    add(config)
    rules = json.loads(config, object_pairs_hook=unique_fields)
    require(isinstance(rules, dict), "review routes must be an object")
    checks = CORE.union(extra)
    for role, patterns in rules.items():
        require(text(role) and isinstance(patterns, list) and patterns and all(map(text, patterns)),
                f"invalid review route: {role}")
        if any(fnmatchcase(name, pattern) for name in files for pattern in patterns):
            checks.add(role)
    require(all(map(text, checks)), "empty review role")
    add(json.dumps(sorted(checks)).encode())
    return {"base": commit.decode(), "snapshot": digest.hexdigest(),
            "files": sorted(files), "checks": sorted(checks)}


def check(scope, records):
    require(isinstance(records, list) and records, "expected a nonempty review array")
    missing = set(scope["checks"])
    for record in records:
        require(isinstance(record, dict) and text(record.get("reviewer")), "missing reviewer")
        require(record.get("snapshot") == scope["snapshot"], "stale or missing snapshot")
        require(record.get("verdict") == "PASS" and record.get("findings") == [],
                "review incomplete or unresolved findings")
        evidence = record.get("checks")
        require(isinstance(evidence, dict) and evidence and
                all(text(v) and v.strip().lower() not in {"pass", "ok", "通过"}
                    for v in evidence.values()), "missing evidence")
        missing.difference_update(evidence)
    require(not missing, "missing reviews: " + ", ".join(sorted(missing)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("scope", "check"))
    parser.add_argument("--base", default="HEAD")
    parser.add_argument("--require", action="append", default=[])
    args = parser.parse_args()
    try:
        # Read stdin first so edits made while awaiting the receipt invalidate it.
        records = (json.load(sys.stdin, object_pairs_hook=unique_fields)
                   if args.action == "check" else None)
        scope = snapshot(args.base, args.require)
        if args.action == "scope":
            print(json.dumps(scope, indent=2))
        else:
            check(scope, records)
            print("PASS", scope["snapshot"])
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(f"BLOCKED: {error}")


if __name__ == "__main__":
    main()
