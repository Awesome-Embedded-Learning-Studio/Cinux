#!/usr/bin/env python3
"""BASE-01 guest probes on the single card image, driven over the serial console.

These probes use the selected build directory's generated qemu-run-args.txt
to boot the development card and type commands over its serial console.
Every result is appended to <build>/baseline/results-<session>.json, with a
full serial transcript per boot. Ordinary probes use QEMU snapshots so the
persistent development disk is unchanged. The persistence mode writes only
to its dedicated baseline/persist.img copy.

Run a guest configure without starting a build with:
    python3 test/baseline_guest.py selfbuild --build build-baseline --configure-only

A probe that never returns is a result, not an accident: the Runner records
it as "hang", closes that boot and continues with the next case on a fresh
boot.
"""
import argparse
import json
import os
import pathlib
import re
import select
import shutil
import subprocess
import sys
import time

PROMPT = rb"(?:\r?\n)[^\r\n]{0,160}[#$] "
SUFFIX = ""  # appended to session and log names, e.g. "-tcg" or "-kvm"
FAULT = re.compile(rb"exception #|PANIC|\[panic\]|\[kern\] exception|ASSERT")


class Session:
    def __init__(self, build, name, snapshot, args_override=None):
        self.out = build / "baseline"
        self.out.mkdir(exist_ok=True)
        self.log = self.out / f"{name}.serial.log"
        args = list(args_override) if args_override is not None else \
            (build / "qemu-run-args.txt").read_text().splitlines()
        accel = args[args.index("-accel") + 1]
        command = ["qemu-system-x86_64", *args]
        if snapshot:
            command.append("-snapshot")
        command += ["-serial", "stdio", "-monitor", "none"]
        self.transcript = bytearray()
        self.vm = subprocess.Popen(
            command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, env={**os.environ, "TMPDIR": str(build)})
        print(f"[{name}] qemu accel={accel} snapshot={snapshot}", flush=True)

    def pump(self):
        if select.select([self.vm.stdout], [], [], 0.1)[0]:
            chunk = os.read(self.vm.stdout.fileno(), 65536)
            if not chunk:
                return False
            self.transcript.extend(chunk)
            self.log.write_bytes(self.transcript)
            return True
        return False

    def wait_for(self, pattern, timeout, start=0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            match = re.search(pattern, self.transcript[start:])
            if match:
                return match
            fault = FAULT.search(self.transcript[start:])
            if fault:
                raise RuntimeError(f"guest fault marker {fault.group(0)!r}")
            if self.vm.poll() is not None:
                raise RuntimeError(f"QEMU exited: {self.vm.returncode}")
            self.pump()
        raise RuntimeError(f"timeout waiting for {pattern!r}")

    def send(self, text):
        self.vm.stdin.write((text + "\n").encode())
        self.vm.stdin.flush()

    def boot(self, timeout=180):
        self.wait_for(rb"Cinux up", timeout)
        self.wait_for(PROMPT, 60)
        print("[boot] reached shell", flush=True)

    def command(self, text, tag, timeout=90):
        start = len(self.transcript)
        self.send(marked_command(text, tag))
        match = self.wait_for(rb"\r?\nBASE_" + tag.encode() + rb"_(\d+)\r?\n", timeout, start)
        status = int(match.group(1))
        # The marker's own line ending was consumed, so look for the next
        # prompt from just before it instead of after it.
        self.wait_for(PROMPT, 30, start + match.end() - 2)
        output = bytes(self.transcript[start:]).decode(errors="replace")
        print(f"[{tag}] status={status}", flush=True)
        return status, output

    def unserved_since(self, start):
        return len(re.findall(rb"\[kern\] syscall \d+ unserved", self.transcript[start:]))

    def poweroff(self, timeout=60):
        self.send("poweroff")
        deadline = time.monotonic() + timeout
        while self.vm.poll() is None and time.monotonic() < deadline:
            self.pump()
        if self.vm.poll() is None:
            raise RuntimeError("poweroff did not end the VM")
        return self.vm.returncode

    def close(self):
        if self.vm.poll() is None:
            self.vm.terminate()
            try:
                self.vm.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.vm.kill()
                self.vm.wait()
        self.log.write_bytes(self.transcript)


def record(build, session, name, status, detail):
    # One file per session so parallel sessions never rewrite each other's rows.
    path = build / "baseline" / f"results-{session}.json"
    rows = json.loads(path.read_text()) if path.exists() else []
    rows.append({"session": session, "probe": name, "status": status, "detail": detail})
    path.write_text(json.dumps(rows, indent=2, ensure_ascii=False) + "\n")


def swapped_args(build, card):
    """The card's device args with the disk seat pointed at another card image."""
    args = (build / "qemu-run-args.txt").read_text().splitlines()
    for index, argument in enumerate(args):
        if argument.startswith("format=raw,file=") and argument.endswith(",if=none,id=spare"):
            args[index] = f"format=raw,file={card},if=none,id=spare"
    return args


def marked_command(text, tag):
    # A background list already has its terminator. Adding ';' makes '&;'
    # invalid shell syntax, preventing both the command and marker from running.
    text = text.rstrip()
    separator = " " if re.search(r"(?<!&)&$", text) else "; "
    return f"{text}{separator}echo BASE_{tag}_$?"


def ping_summary(sent, received):
    # BusyBox says 'N packets received', iputils says 'N received'. Anchor to
    # the statistics line so a command echo cannot satisfy the assertion.
    return re.compile(rf"^{sent} packets transmitted, {received} (?:packets )?received,",
                      re.MULTILINE)


def wanted(needle, output):
    if needle is None:
        return True
    if isinstance(needle, re.Pattern):
        output = re.sub(r"\x1b\[[0-9;]*m", "", output)
        return needle.search(output) is not None
    return needle[1:] not in output if needle.startswith("!") else needle in output


class Runner:
    """One named probe session that reboots itself after a hung case."""

    def __init__(self, build, name, args_override=None):
        self.build, self.name, self.args_override = build, name + SUFFIX, args_override
        self.boots = 0
        self.session = self._open()

    def _open(self):
        label = self.name if self.boots == 0 else f"{self.name}-boot{self.boots}"
        self.boots += 1
        return Session(self.build, label, snapshot=True, args_override=self.args_override)

    def boot(self):
        self.session.boot()

    def run(self, tag, text, needle=None, timeout=90, expected_status=0):
        start = len(self.session.transcript)
        try:
            status, output = self.session.command(text, tag, timeout)
        except RuntimeError as error:
            flood = self.session.unserved_since(start)
            record(self.build, self.name, tag, "hang",
                   f"{error} (unserved-syscall prints since the command: {flood})")
            self.session.close()
            self.session = self._open()
            self.session.boot()
            return None
        ok = status == expected_status and wanted(needle, output)
        detail = f"exit={status}, expected_exit={expected_status}"
        record(self.build, self.name, tag, "pass" if ok else "fail",
               detail if ok else f"{detail}\n{output[-800:]}")
        return status, output

    def note(self, tag, status, detail):
        record(self.build, self.name, tag, status, detail)

    def close(self):
        self.session.close()


def run_eco(build):
    """The ecosystem lane's own checks: same kernel, static busybox eco volume.

    The single-disk design bakes the boot chain into the volume image, so the
    eco volume rides its own card (boot/cinux-eco.img, assembled with
    scripts/create/assemble_image.py) instead of replacing the root seat.
    """
    runner = Runner(build, "eco", args_override=swapped_args(build, build / "boot" / "cinux-eco.img"))
    try:
        runner.boot()
        cases = [("dynamic_elf", "hello-glibc", "Hello from dynamic glibc on Cinux!")]
        cases += [(f"applet_{name}", name, None)
                  for name in ("uname", "id", "whoami", "pwd", "env", "hostname", "free", "wc")]
        cases += [
            ("passwd_wc", "wc /etc/passwd", None),
            ("init_pid1", "cat /proc/1/stat", "1 (init)"),
            ("mount_all", "mount -a", None),
            ("mounts", "cat /proc/mounts", "none /tmp tmpfs rw 0 0"),
            ("tmpfs_write", "echo tmpfs >/tmp/probe && cat /tmp/probe", "tmpfs"),
            ("ecotest", "ecotest --guest", "ECOSYSTEM_PASS shm unix poll relro"),
            ("pipe_finite", "echo pipe | cat", "pipe"),
            ("ping_gateway", "ping -c 3 -W 2 10.0.2.2", ping_summary(3, 3)),
            ("ping_timeout", "ping -c 1 -W 1 10.0.2.254", ping_summary(1, 0)),
            ("dns_localhost", "nslookup localhost", "Address: 127.0.0.1"),
            ("ping_external", "ping -c 3 -W 3 1.1.1.1", ping_summary(3, 3)),
            ("dns_external", "nslookup github.com", "Address:"),
            ("http_get", "busybox wget -q -O - http://example.com | head -c 200", "Example Domain"),
            ("smpstress", "/bin/smpstress", "SMP_FORK_PASS cpus=2 rounds=96"),
        ]
        for tag, text, needle in cases:
            runner.run(tag, text, needle, timeout=180,
                       expected_status=1 if tag == "ping_timeout" else 0)
    except RuntimeError as error:
        runner.note("session", "error", str(error)[-800:])
    finally:
        runner.close()


def run_probe(build):
    """The development volume a user actually logs into (uid 1000, staged GCC)."""
    runner = Runner(build, "probe")
    try:
        runner.boot()
        cases = [
            ("uname", "uname -a", None),
            ("id", "id", None),
            ("pwd", "pwd", None),
            ("ps", "ps", None),
            ("free", "free", None),
            ("init_pid1", "cat /proc/1/stat", "1 (init)"),
            # uid 1000 cannot mount -a by design; the eco session covers that path.
            ("mounts", "cat /proc/mounts", None),
            ("tmpfs_write", "echo baseline >/tmp/probe && cat /tmp/probe", "baseline"),
            ("pipe_finite", "echo pipe | cat", "pipe"),
            ("smp", "cat /proc/cpuinfo | grep -c processor", "2"),
            ("toolchain_cmake", "cmake --version | head -1", "cmake version"),
            ("toolchain_ninja", "ninja --version", None),
            ("toolchain_python", "python3 -c 'print(\"PY_OK\")'", "PY_OK"),
            ("nativeprobe", "/bin/nativeprobe", None),
            ("gcc_hello", "gcc /hello.c -o /tmp/hello_g && /tmp/hello_g", "Hello from GCC!"),
            ("gxx_hello", "g++ /hello.cpp -o /tmp/hellopp && /tmp/hellopp", "Hello from G++!"),
            ("cxx_exception", "/tmp/hellopp", "exception: caught"),
        ]
        for tag, text, needle in cases:
            runner.run(tag, text, needle, timeout=300)
        # pthread probe: compiled and run in the guest with the staged GCC.
        runner.session.send("cat > ~/pthread_probe.c <<'EOF'")
        for line in (
            "#include <pthread.h>",
            "#include <stdio.h>",
            "static int slots[4];",
            "static void *worker(void *arg) { slots[(long)arg] = 1; return 0; }",
            "int main(void) {",
            "  pthread_t t[4]; long i; int sum = 0;",
            "  for (i = 0; i < 4; ++i) if (pthread_create(&t[i], 0, worker, (void *)i)) return 2;",
            "  for (i = 0; i < 4; ++i) pthread_join(t[i], 0);",
            "  for (i = 0; i < 4; ++i) sum += slots[i];",
            "  printf(\"PTHREAD_SUM %d\\n\", sum);",
            "  return sum == 4 ? 0 : 1;",
            "}",
        ):
            runner.session.send(line)
        runner.session.send("EOF")
        runner.session.wait_for(PROMPT, 60)
        runner.run("pthread_create_join",
                   "gcc -O2 -pthread ~/pthread_probe.c -o ~/pthread_probe && ~/pthread_probe",
                   "PTHREAD_SUM 4", timeout=900)
        for tag, text, needle in (
            ("ping_gateway", "ping -c 3 -W 2 10.0.2.2", ping_summary(3, 3)),
            ("ping_external", "ping -c 3 -W 3 1.1.1.1", ping_summary(3, 3)),
            ("dns_localhost", "nslookup localhost", "Address: 127.0.0.1"),
            ("ifconfig", "ifconfig", "inet addr:10.0.2.15"),
        ):
            runner.run(tag, text, needle, timeout=150)
        # TCP loopback through busybox nc, kept under the tty's 127-column line.
        runner.run("tcp_listen", "(busybox nc -n -v -w 2 -l -p 4410 </dev/null; echo TCP_S-$?) &",
                   "listening on", timeout=60)
        result = runner.run("tcp_loopback",
                            "echo hi | busybox nc -n -v -w 2 127.0.0.1 4410; echo TCP_C-$?",
                            "TCP_C-0", timeout=60)
        runner.run("tcp_wait", "wait", None, timeout=30)
        runner.run("tcp_server_status", "echo done", None, timeout=30)
    except RuntimeError as error:
        runner.note("session", "error", str(error)[-800:])
        print(f"[probe] FAIL: {error}", flush=True)
    finally:
        runner.close()


PTHREAD_SOURCE = (
    "#include <pthread.h>",
    "#include <stdio.h>",
    "static int slots[4];",
    "static void *worker(void *arg) { slots[(long)arg] = 1; return 0; }",
    "int main(void) {",
    "  pthread_t t[4]; long i; int sum = 0;",
    "  for (i = 0; i < 4; ++i) if (pthread_create(&t[i], 0, worker, (void *)i)) return 2;",
    "  for (i = 0; i < 4; ++i) pthread_join(t[i], 0);",
    "  for (i = 0; i < 4; ++i) sum += slots[i];",
    "  printf(\"PTHREAD_SUM %d\\n\", sum);",
    "  return sum == 4 ? 0 : 1;",
    "}",
)


def stage_pthread_source(runner):
    runner.session.send("cat > ~/pthread_probe.c <<'EOF'")
    for line in PTHREAD_SOURCE:
        runner.session.send(line)
    runner.session.send("EOF")
    runner.session.wait_for(PROMPT, 60)


def run_extra(build):
    """Follow-ups the first probe pass could not answer: pthread without the
    missing -lpthread stub, and the TCP loopback with the listener started
    before the client connects."""
    runner = Runner(build, "extra")
    try:
        runner.boot()
        stage_pthread_source(runner)
        runner.run("pthread_libc_only",
                   "gcc -O2 ~/pthread_probe.c -o ~/pthread_probe && ~/pthread_probe",
                   "PTHREAD_SUM 4", timeout=900)
        runner.run("ping_as_cinux", "ping -c 2 -W 2 10.0.2.2", None, timeout=60)
        runner.run("ping_raw_socket_check", "python3 -c 'import socket as s; s.socket(s.AF_INET, s.SOCK_DGRAM, s.IPPROTO_ICMP); print(\"DGRAM_ICMP_OK\")'", "DGRAM_ICMP_OK", timeout=120)
        # This lane logs in as uid 1000. RAW ICMP requires privilege, while
        # the DGRAM ICMP probe above must succeed without it. Check EPERM,
        # not merely a nonzero exit (which could hide an unrelated error).
        runner.run("ping_raw_socket_check2", "python3 -c 'import socket as s; s.socket(s.AF_INET, s.SOCK_RAW, s.IPPROTO_ICMP); print(\"RAW_ICMP_OK\")'",
                   re.compile(r"^PermissionError: \[Errno 1\] Operation not permitted\r?$", re.MULTILINE),
                   timeout=120, expected_status=1)
        session = runner.session
        start = len(session.transcript)
        session.send("(busybox nc -n -v -w 2 -l -p 4410 </dev/null; echo TCP_S-$?) &")
        session.wait_for(rb"listening on", 60, start)
        session.wait_for(PROMPT, 30, start)
        runner.run("tcp_loopback",
                   "echo hi | busybox nc -n -v -w 2 127.0.0.1 4410; echo TCP_C-$?",
                   "TCP_C-0", timeout=60)
        output = bytes(session.transcript[start:]).decode(errors="replace")
        runner.note("tcp_payload", "pass" if re.search(r"\nhi\r?\n", output) else "fail",
                    output[-600:])
        runner.run("tcp_wait", "wait", None, timeout=30)
        output = bytes(session.transcript[start:]).decode(errors="replace")
        runner.note("tcp_server_exit", "pass" if "TCP_S-0" in output else "fail", output[-400:])
    except RuntimeError as error:
        runner.note("session", "error", str(error)[-800:])
    finally:
        runner.close()


def run_pthread(build):
    """Why does pthread_create fail for the staged glibc? Print the error."""
    runner = Runner(build, "pthread")
    try:
        runner.boot()
        runner.session.send("cat > ~/pthread_errno.c <<'EOF'")
        for line in (
            "#include <pthread.h>",
            "#include <stdio.h>",
            "#include <string.h>",
            "static void *worker(void *a){ return a; }",
            "int main(void){ pthread_t t; void *v; int r;",
            "  r = pthread_create(&t, 0, worker, 0);",
            "  printf(\"CREATE r=%d %s\\n\", r, strerror(r));",
            "  if (r) return 1;",
            "  r = pthread_join(t, &v);",
            "  printf(\"JOIN r=%d %s\\n\", r, strerror(r));",
            "  return r != 0; }",
        ):
            runner.session.send(line)
        runner.session.send("EOF")
        runner.session.wait_for(PROMPT, 60)
        start = len(runner.session.transcript)
        result = runner.run("pthread_errno", "gcc -O2 ~/pthread_errno.c -o ~/pthread_errno && ~/pthread_errno",
                            None, timeout=900)
        flood = runner.session.unserved_since(start)
        runner.note("pthread_errno_unserved_prints", "info", str(flood))
        numbers = sorted(set(re.findall(rb"\[kern\] syscall (\d+) unserved",
                                        runner.session.transcript[start:])))
        runner.note("pthread_errno_unserved_numbers", "info", str([n.decode() for n in numbers]))
        runner.run("ldd_self", "python3 -c 'import ctypes; print(ctypes.CDLL(None).pthread_create)'", "pthread_create", timeout=120)
    except RuntimeError as error:
        runner.note("session", "error", str(error)[-800:])
    finally:
        runner.close()


def run_hangs(build):
    """Probes that may never return get their own boot, so a hang is a result."""
    for index, (tag, text) in enumerate((
        ("yes_head", "yes | head -1"),
        ("bg_wait", "/bin/busybox sleep 1 & wait"),
    )):
        session = Session(build, f"hangs-{SUFFIX.lstrip('-')}-{index}" if SUFFIX else f"hangs-{index}", snapshot=True)
        try:
            session.boot()
            start = len(session.transcript)
            session.send(f"{text}; echo BASE_{tag}_$?")
            try:
                match = session.wait_for(
                    rb"\r?\nBASE_" + tag.encode() + rb"_(\d+)\r?\n", 45, start)
                session.wait_for(PROMPT, 30, start + match.end() - 2)
                status = int(match.group(1))
                output = bytes(session.transcript[start:start + match.start()])
                passed = status == 0 and session.unserved_since(start) == 0
                if tag == "yes_head":
                    passed = passed and re.search(rb"(?:^|\n)y\r?$", output) is not None
                record(build, "hangs" + SUFFIX, tag, "pass" if passed else "fail",
                       f"exit={status}, unserved={session.unserved_since(start)}")
            except RuntimeError:
                flood = session.unserved_since(start)
                numbers = sorted(set(re.findall(rb"\[kern\] syscall (\d+) unserved",
                                                session.transcript[start:])))
                record(build, "hangs" + SUFFIX, tag, "hang",
                       f"no exit marker in 45s; unserved-syscall prints since: {flood}, "
                       f"numbers {[n.decode() for n in numbers]}")
                # Does Ctrl-C on the console bring the shell back?
                mark = len(session.transcript)
                session.vm.stdin.write(b"\x03")
                session.vm.stdin.flush()
                try:
                    session.wait_for(PROMPT, 30, mark)
                    record(build, "hangs" + SUFFIX, f"{tag}_ctrl_c_recovery", "pass", "prompt returned")
                except RuntimeError:
                    record(build, "hangs" + SUFFIX, f"{tag}_ctrl_c_recovery", "hang",
                           "no prompt within 30s of Ctrl-C")
        except RuntimeError as error:
            record(build, "hangs" + SUFFIX, f"{tag}_session", "error", str(error)[-800:])
        finally:
            session.close()


def run_selfbuild(build, configure_only=False):
    runner = Runner(build, "selfbuild")
    try:
        runner.boot()
        started = time.monotonic()
        result = runner.run(
            "configure", "cd ~/Cinux && cmake -B build -S . > ~/b-configure.out 2>&1",
            timeout=900)
        if result is None or result[0] != 0:
            runner.run("configure_tail", "tail -20 ~/b-configure.out", timeout=120)
            return
        if configure_only:
            return
        result = runner.run("full_build", "cmake --build build -j > ~/b-build.out 2>&1",
                            timeout=4 * 3600)
        if result is None:
            return
        elapsed = time.monotonic() - started
        runner.note("full_build_seconds", "info", f"{elapsed:.0f}")
        runner.run("build_tail", "tail -8 ~/b-build.out", timeout=300)
        runner.run("products", "ls -la build/boot/", timeout=120)
        result = runner.run("unchanged_rebuild", "cmake --build build -j > ~/b-rebuild.out 2>&1",
                            timeout=3600)
        runner.run("rebuild_tail", "tail -3 ~/b-rebuild.out", timeout=120)
    except RuntimeError as error:
        runner.note("session", "error", str(error)[-800:])
        print(f"[selfbuild] FAIL: {error}", flush=True)
    finally:
        runner.close()


def run_persist(build):
    image = build / "boot" / "cinux.img"
    copy = build / "baseline" / "persist.img"
    if not copy.exists():
        with image.open("rb") as source, copy.open("wb") as target:
            shutil.copyfileobj(source, target, 1024 * 1024)
    args = swapped_args(build, copy)
    (build / "baseline" / f"persist-args{SUFFIX}.txt").write_text("\n".join(args) + "\n")
    for turn, text, tag in (
        ("persist-save", "printf 'persisted\\n' > ~/.cinux-baseline-check && sync && echo BASE_SAVED",
         "BASE_SAVED"),
        ("persist-reboot", "test \"$(head -n 1 ~/.cinux-baseline-check)\" = persisted && echo BASE_RETAINED",
         "BASE_RETAINED"),
    ):
        session = Session(build, turn + SUFFIX, snapshot=False, args_override=args)
        try:
            session.boot()
            start = len(session.transcript)
            session.send(text)
            session.wait_for(rb"\r?\n" + tag.encode() + rb"\r?\n", 120, start)
            record(build, "persist" + SUFFIX, turn, "pass", "marker seen")
        except RuntimeError as error:
            record(build, "persist" + SUFFIX, turn, "fail", str(error)[-800:])
        finally:
            try:
                code = session.poweroff()
                record(build, "persist" + SUFFIX, f"{turn}_poweroff", "pass" if code == 0 else "fail",
                       f"exit={code}")
            except RuntimeError as error:
                record(build, "persist" + SUFFIX, f"{turn}_poweroff", "fail", str(error)[-300:])
            session.close()


def scan(build):
    # Unserved syscall numbers printed by the kernel during the sessions:
    # a catalogue for BASE-02/BASE-05, not a failure by itself.
    unserved = {}
    for log in sorted((build / "baseline").glob("*.serial.log")):
        for number in re.findall(rb"\[kern\] syscall (\d+) unserved", log.read_bytes()):
            key = f"{log.name}:{int(number)}"
            unserved[key] = unserved.get(key, 0) + 1
    (build / "baseline" / "unserved-syscalls.json").write_text(json.dumps(unserved, indent=2) + "\n")
    print(f"unserved syscall prints: {len(unserved)} log/number pairs (baseline/unserved-syscalls.json)")
    for path in sorted((build / "baseline").glob("results-*.json")):
        for item in json.loads(path.read_text()):
            print(f"{item['session']:>10} {item['probe']:<26} {item['status']}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", choices=("probe", "eco", "extra", "pthread", "hangs", "selfbuild", "persist", "scan"))
    parser.add_argument("--build", type=pathlib.Path, default=pathlib.Path("build-baseline"))
    parser.add_argument("--tag", default="", help="suffix for session and log names, e.g. kvm")
    parser.add_argument("--configure-only", action="store_true",
                        help="selfbuild: stop after guest CMake configuration succeeds")
    args = parser.parse_args()
    if args.configure_only and args.mode != "selfbuild":
        parser.error("--configure-only requires selfbuild mode")
    global SUFFIX
    SUFFIX = f"-{args.tag}" if args.tag else ""
    build = args.build.resolve()
    if args.mode == "scan":
        scan(build)
        return
    runners = {"probe": run_probe, "eco": run_eco, "extra": run_extra, "pthread": run_pthread,
               "hangs": run_hangs, "selfbuild": run_selfbuild, "persist": run_persist}
    if args.mode == "selfbuild":
        run_selfbuild(build, configure_only=args.configure_only)
    else:
        runners[args.mode](build)
    for item in json.loads((build / "baseline" / f"results-{args.mode}{SUFFIX}.json").read_text()):
        print(f"{item['session']:>10} {item['probe']:<26} {item['status']}")


if __name__ == "__main__":
    sys.exit(main())
