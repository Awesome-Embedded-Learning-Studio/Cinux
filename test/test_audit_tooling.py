#!/usr/bin/env python3
"""Host-only regressions for audit tooling, without booting or modifying disks."""
import importlib.util
import pathlib
import re
import subprocess
import sys
import unittest
from unittest import mock

ROOT = pathlib.Path(__file__).resolve().parent.parent


def load_script(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


proof = load_script("native_build_proof", ROOT / "test/native-build-proof.py")
baseline = load_script("baseline_guest", ROOT / "test/baseline_guest.py")


class NativeProofTests(unittest.TestCase):
    def test_stamp_current_banner_and_idempotence(self):
        source = ROOT / proof.BANNER_SOURCE
        self.assertTrue(source.is_file())
        text = source.read_text()
        needle = 'Println("[kern] 64-bit C++ world alive");'
        self.assertIn(needle, text)
        with mock.patch.object(proof, "BANNER_SOURCE") as target, \
                mock.patch.object(sys, "argv", ["native-build-proof.py", "--stamp"]):
            target.read_text.return_value = text
            proof.main()
            stamped = target.write_text.call_args.args[0]
            self.assertEqual(stamped.count(proof.MARKER), 1)
            self.assertIn(needle + '\n    Println("' + proof.MARKER + '");', stamped)
            target.reset_mock()
            target.read_text.return_value = stamped
            proof.main()
            target.write_text.assert_not_called()

    def test_missing_banner_is_an_error(self):
        with mock.patch.object(proof, "BANNER_SOURCE") as target, \
                mock.patch.object(sys, "argv", ["native-build-proof.py", "--stamp"]):
            target.read_text.return_value = "// no banner"
            with self.assertRaisesRegex(RuntimeError, "boot marker not found"):
                proof.main()
            target.write_text.assert_not_called()


class BaselineTests(unittest.TestCase):
    def test_ping_summary_supports_both_implementations(self):
        matcher = baseline.ping_summary(3, 3)
        for summary in ("3 packets transmitted, 3 packets received, 0% packet loss",
                        "3 packets transmitted, 3 received, 0% packet loss, time 2000ms"):
            self.assertTrue(baseline.wanted(matcher, "\r\n" + summary + "\r\n"))
        for wrong in ("3 packets transmitted, 2 received, 33% packet loss",
                      "13 packets transmitted, 3 received, 0% packet loss",
                      "echo 3 packets transmitted, 3 received, 0% packet loss"):
            self.assertFalse(baseline.wanted(matcher, wrong))
        self.assertTrue(baseline.wanted(baseline.ping_summary(1, 0),
                                       "1 packets transmitted, 0 packets received, 100% packet loss"))

    def test_background_marker_is_valid_shell(self):
        for text in ("true", "true &", "true &  ", "true && true"):
            command = baseline.marked_command(text, "check")
            self.assertNotIn("&;", command)
            result = subprocess.run(["bash", "-c", command], text=True,
                                    capture_output=True, check=True)
            self.assertEqual(result.stdout, "BASE_check_0\n")
        session = baseline.Session.__new__(baseline.Session)
        session.transcript = bytearray()
        session.send = mock.Mock()
        session.wait_for = mock.Mock(side_effect=[re.search(rb"(0)", b"0"), None])
        session.command("true &", "check")
        session.send.assert_called_once_with("true & echo BASE_check_$?")

    def test_probe_configuration_expects_timeout_and_raw_rejection(self):
        runner = mock.Mock()
        runner.session.transcript = bytearray()
        with mock.patch.object(baseline, "Runner", return_value=runner), \
                mock.patch.object(baseline, "swapped_args", return_value=[]):
            baseline.run_eco(ROOT)
            calls = {call.args[0]: call for call in runner.run.call_args_list}
            self.assertEqual(calls["ping_timeout"].kwargs["expected_status"], 1)
            runner.reset_mock()
            baseline.run_extra(ROOT)
            calls = {call.args[0]: call for call in runner.run.call_args_list}
            rejection = calls["ping_raw_socket_check2"]
            self.assertEqual(rejection.kwargs["expected_status"], 1)
            self.assertTrue(baseline.wanted(rejection.args[2],
                                           "PermissionError: [Errno 1] Operation not permitted\n"))
            self.assertNotIn("expected_status", calls["ping_raw_socket_check"].kwargs)

    def test_configure_only_stops_before_build(self):
        for result, expected_tags in (((0, "configured"), ["configure"]),
                                      ((1, "failed"), ["configure", "configure_tail"]),
                                      (None, ["configure", "configure_tail"])):
            runner = mock.Mock()
            runner.run.return_value = result
            with mock.patch.object(baseline, "Runner", return_value=runner):
                baseline.run_selfbuild(ROOT, configure_only=True)
            self.assertEqual([call.args[0] for call in runner.run.call_args_list], expected_tags)
            runner.close.assert_called_once_with()
        runner = mock.Mock()
        runner.run.return_value = (0, "ok")
        with mock.patch.object(baseline, "Runner", return_value=runner):
            baseline.run_selfbuild(ROOT)
        self.assertIn("full_build", [call.args[0] for call in runner.run.call_args_list])

    def test_configure_only_cli_dispatch_and_mode_validation(self):
        with mock.patch.object(sys, "argv", ["baseline_guest.py", "selfbuild", "--configure-only"]), \
                mock.patch.object(baseline, "run_selfbuild") as run, \
                mock.patch.object(pathlib.Path, "read_text", return_value="[]"):
            baseline.main()
            run.assert_called_once_with((ROOT / "build-baseline").resolve(), configure_only=True)
        with mock.patch.object(sys, "argv", ["baseline_guest.py", "probe", "--configure-only"]), \
                mock.patch.object(sys, "stderr"), \
                mock.patch.object(baseline, "Runner") as runner:
            with self.assertRaises(SystemExit) as error:
                baseline.main()
            self.assertEqual(error.exception.code, 2)
            runner.assert_not_called()

    def test_expected_rejection_needs_status_and_errno(self):
        matcher = re.compile(r"^PermissionError: \[Errno 1\] Operation not permitted\r?$", re.MULTILINE)
        denied = "\x1b[1;35mPermissionError\x1b[0m: \x1b[35m[Errno 1] Operation not permitted\x1b[0m\r\n"
        runner = baseline.Runner.__new__(baseline.Runner)
        runner.build, runner.name = ROOT, "test"
        runner.session = mock.Mock(transcript=bytearray())
        for status, output, expected, verdict in (
                (1, denied, 1, "pass"),
                (0, denied, 1, "fail"),
                (1, "PermissionError: [Errno 13] Permission denied\n", 1, "fail"),
                (1, denied, 0, "fail"),
                (1, "1 packets transmitted, 0 packets received, 100% packet loss", 1, "pass")):
            runner.session.command.return_value = status, output
            needle = baseline.ping_summary(1, 0) if output.startswith("1 packets") else matcher
            with mock.patch.object(baseline, "record") as record:
                runner.run("check", "probe", needle, expected_status=expected)
                self.assertEqual(record.call_args.args[3], verdict)
                self.assertIn(f"expected_exit={expected}", record.call_args.args[4])


class StagingTests(unittest.TestCase):
    def test_pthread_inputs_are_staged_and_fingerprinted(self):
        script = (ROOT / "scripts/create/build-toolchain-staging.sh").read_text()
        loops = re.findall(r"for name in (.*?); do", script, re.DOTALL)
        self.assertEqual(len(loops), 2)
        for loop in loops:
            for artifact in ("libpthread.a", "libpthread.so", "libpthread.so.0"):
                self.assertIn(artifact, loop.split())
        self.assertIn('sha256sum "$script_abs"', script)
        cmake = (ROOT / "cmake/rootfs.cmake").read_text()
        self.assertRegex(cmake, r"DEPENDS selfhost_seed_checks\s+\$\{CMAKE_SOURCE_DIR\}/scripts/create/build-toolchain-staging.sh")


if __name__ == "__main__":
    unittest.main()
