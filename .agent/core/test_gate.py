"""Exercise the public commands in isolated Git repositories, not the user's index."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


GATE = Path(__file__).with_name("gate.py").resolve()


class ReviewGateTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        # A parent Git hook may export GIT_DIR or GIT_INDEX_FILE for the real repo.
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
        self.env.update(GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL=os.devnull)
        self.git("init", "-q")
        self.git("config", "user.name", "Review test")
        self.git("config", "user.email", "test@example.invalid")
        self.git("config", "core.hooksPath", ".disabled-hooks")
        self.git("config", "commit.gpgsign", "false")
        self.rules = self.root / ".agent/review.json"
        self.rules.parent.mkdir()
        self.rules.write_text('{"platform": ["src/*"]}')
        self.source = self.root / "src/sub/a file"
        self.source.parent.mkdir(parents=True)
        self.source.write_text("original")
        self.git("add", ".")
        self.git("commit", "-qm", "baseline")

    def git(self, *args):
        subprocess.run(["git", *args], check=True, cwd=self.root, env=self.env)

    def gate(self, *args, records=None, ok=True):
        result = subprocess.run([sys.executable, str(GATE), *args], cwd=self.root, env=self.env,
                                input=json.dumps(records), text=True, capture_output=True)
        if ok:
            self.assertEqual(result.returncode, 0, result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertIn("BLOCKED:", result.stderr)
        return result.stdout

    def receipt(self, *args):
        scope = json.loads(self.gate("scope", *args))
        return {"snapshot": scope["snapshot"], "reviewer": "independent-test",
                "verdict": "PASS", "findings": [],
                "checks": {key: "checked fixture" for key in scope["checks"]}}

    def test_partial_staging_and_new_files(self):
        self.gate("scope", ok=False)
        self.source.write_text("staged")
        self.git("add", ".")
        self.source.write_text("original")
        new = self.root / "new\nfile"
        new.write_bytes(b"\x00bytes")
        scope = json.loads(self.gate("scope"))
        self.assertEqual(scope["files"], [new.name, "src/sub/a file"])
        self.assertEqual(scope["checks"], ["platform", "proof", "reuse", "shape"])
        records = [self.receipt()]
        self.gate("check", records=records)
        new.write_bytes(b"\x00other")
        self.gate("check", records=records, ok=False)
        new.write_bytes(b"\x00bytes")
        self.source.write_text("unstaged")
        self.gate("check", records=records, ok=False)
        self.git("add", "src")
        self.source.write_text("original")
        self.gate("check", records=records, ok=False)

    def test_split_reviews_and_rejections(self):
        self.source.write_text("changed")
        first = self.receipt()
        second = dict(first, reviewer="another", checks={"platform": first["checks"].pop("platform")})
        self.gate("check", records=[first, second])
        for bad in ([], [first], [first, None], {}, [dict(first, verdict="BLOCKED"), second],
                    [dict(first, findings=["unresolved"]), second],
                    [first, dict(second, reviewer=" ")], [first, dict(second, checks={"platform": ""})]):
            with self.subTest(bad=bad):
                self.gate("check", records=bad, ok=False)

    def test_committed_range_and_extra_checks(self):
        (self.root / "notes").write_text("change")
        self.git("add", "notes")
        self.git("commit", "-qm", "new change")
        args = ["--base", "HEAD~1"]
        record = self.receipt(*args)
        self.assertEqual(set(record["checks"]), {"reuse", "shape", "proof"})
        self.gate("check", *args, records=[record])
        args.extend(["--require", "ordering"])
        self.gate("check", *args, records=[record], ok=False)
        self.gate("check", *args, records=[self.receipt(*args)])

    def test_deleted_path_still_routes_and_invalid_policy_blocks(self):
        (self.root / ".git/info/exclude").write_text("src/\n")
        self.git("update-index", "--force-remove", "--", "src/sub/a file")
        self.assertIn("platform", self.receipt()["checks"])
        for invalid in ('{"platform": "src/*"}', '{"role": ["a"], "role": ["b"]}'):
            self.rules.write_text(invalid)
            self.gate("scope", ok=False)

    def test_untracked_symlink_tracks_target_name_not_external_content(self):
        (self.root / "link").symlink_to("ignored")
        (self.root / ".git/info/exclude").write_text("ignored\n")
        record = self.receipt()
        (self.root / "ignored").write_text("external to review")
        self.gate("check", records=[record])
