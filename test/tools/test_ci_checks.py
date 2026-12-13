"""Exercise CI failure gates with synthetic processes, without claiming KVM coverage."""
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]


class KernelRunnerTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='cinux-ci-test-')
        self.addCleanup(self.temporary.cleanup)
        self.work = pathlib.Path(self.temporary.name)
        tools = self.work / 'tools'
        tools.mkdir()
        # The runner's KVM preflight is mocked only inside this harness.
        (tools / 'test').write_text('#!/bin/sh\nexit 0\n')
        (tools / 'test').chmod(0o755)
        self.qemu = tools / 'qemu'
        self.qemu.write_text(f'#!{sys.executable}\n' + '''import json, os, pathlib, sys
args = sys.argv[1:]
pathlib.Path(os.environ['FAKE_ARGS']).write_text(json.dumps(args))
serial = args[args.index('-serial') + 1].removeprefix('file:')
pathlib.Path(serial).write_text(os.environ['FAKE_SUMMARY'])
sys.exit(int(os.environ['FAKE_EXIT']))
''')
        self.qemu.chmod(0o755)
        self.environment = dict(os.environ, PATH=f'{tools}:{os.environ["PATH"]}',
                                FAKE_ARGS=str(self.work / 'args.json'), FAKE_EXIT='3',
                                FAKE_SUMMARY='=== Results: 2 passed, 0 failed ===\n')

    def run_kernel(self, cpus=1, devices='-smp;2;-display;none', program=None):
        return subprocess.run(
            ['cmake', f'-DQEMU_PROGRAM={program or self.qemu}', f'-DQEMU_DEVICE_ARGS={devices}',
             f'-DCPU_COUNT={cpus}', '-DIMAGE_FILE=fixture.img',
             f'-DTEST_DIR={self.work / "logs"}', '-P',
             str(ROOT / 'cmake/test/run_kernel_tests.cmake')],
            env=self.environment, capture_output=True, text=True)

    def test_qemu_command_can_include_a_launcher_and_arguments(self):
        result = self.run_kernel(program=f'{sys.executable};{self.qemu}')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('-snapshot', json.loads((self.work / 'args.json').read_text()))

    def test_each_cpu_leg_replaces_the_default_and_uses_a_snapshot(self):
        for cpus in (1, 2):
            with self.subTest(cpus=cpus):
                result = self.run_kernel(cpus)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                args = json.loads((self.work / 'args.json').read_text())
                self.assertEqual(args.count('-smp'), 1)
                self.assertEqual(args[args.index('-smp') + 1], str(cpus))
                self.assertIn('-snapshot', args)

    def test_success_exit_cannot_hide_an_empty_or_failing_suite(self):
        for summary in ('', '=== Results: 0 passed, 0 failed ===',
                        '=== Results: 2 passed, 128 failed ==='):
            with self.subTest(summary=summary):
                self.environment['FAKE_SUMMARY'] = summary
                result = self.run_kernel()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('without a nonempty passing test summary', result.stderr)

    def test_failure_exit_cannot_be_overridden_by_a_passing_summary(self):
        self.environment['FAKE_EXIT'] = '5'
        result = self.run_kernel()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('1 failing case(s)', result.stderr)

    def test_early_qemu_death_keeps_its_diagnostic(self):
        self.environment['FAKE_EXIT'] = '1'
        result = self.run_kernel()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('early death', result.stderr)

    def test_invalid_topology_is_rejected_before_qemu(self):
        for cpus, devices in ((3, '-smp;2'), (1, '-display;none')):
            with self.subTest(cpus=cpus, devices=devices):
                result = self.run_kernel(cpus, devices)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse((self.work / 'args.json').exists())


@unittest.skipUnless(sys.platform.startswith('linux') and shutil.which('cc'),
                     'requires Linux ELF dynamic linking and a C compiler')
class QemuWakeupTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix='cinux-qemu-wakeup-')
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.work = pathlib.Path(cls.temporary.name)
        cls.library = cls.work / 'wakeup.so'
        cls.program = cls.work / 'fake-qemu'
        # Use real ELF interposition: the imported input function must run
        # before the executable's exported main-loop notification function.
        (cls.work / 'slirp.c').write_text('''#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
void slirp_input(void *s, const uint8_t *p, int n) {
    if (s != NULL || n != 1 || *p != 42) abort();
    puts("input");
}
''')
        (cls.work / 'qemu.c').write_text('''#include <stdio.h>
#include <stdint.h>
#include <signal.h>
#include <string.h>
void slirp_input(void *, const uint8_t *, int);
void qemu_notify_event(void) { puts("notify"); }
int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--signal") == 0) raise(SIGTERM);
    const uint8_t packet = 42;
    slirp_input(NULL, &packet, 1);
    for (int i = 1; i < argc; ++i) puts(argv[i]);
    return 17;
}
''')
        (cls.work / 'preload.c').write_text('''#include <stdio.h>
__attribute__((constructor)) static void loaded(void) { puts("existing-preload"); }
''')
        commands = [
            ['cc', '-shared', '-fPIC', '-pthread', '-Wall', '-Wextra', '-Werror',
             str(ROOT / 'cmake/qemu/slirp_wakeup.c'), '-ldl', '-o', str(cls.library)],
            ['cc', '-shared', '-fPIC', str(cls.work / 'slirp.c'),
             '-o', str(cls.work / 'libfake-slirp.so')],
            ['cc', str(cls.work / 'qemu.c'), '-L', str(cls.work), '-lfake-slirp',
             '-Wl,--export-dynamic', f'-Wl,-rpath,{cls.work}', '-o', str(cls.program)],
            ['cc', '-shared', '-fPIC', str(cls.work / 'preload.c'),
             '-o', str(cls.work / 'preload.so')],
        ]
        for command in commands:
            subprocess.run(command, check=True, capture_output=True, text=True)

    def launch(self, *arguments, enabled=True, library=None, preload=None):
        environment = dict(os.environ, CINUX_QEMU_SLIRP_WAKEUP='1' if enabled else '0')
        environment.pop('LD_PRELOAD', None)
        if preload:
            environment['LD_PRELOAD'] = str(preload)
        return subprocess.run(
            [sys.executable, str(ROOT / 'scripts/mcp/qemu_launch.py'), str(self.program),
             str(library or self.library), *arguments], env=environment,
            capture_output=True, text=True)

    def test_input_is_followed_by_notification_and_arguments_survive(self):
        result = self.launch('path with spaces', 'literal;$(no-shell)')
        self.assertEqual(result.returncode, 17, result.stderr)
        self.assertEqual(result.stdout.splitlines(),
                         ['input', 'notify', 'path with spaces', 'literal;$(no-shell)'])

    def test_existing_preload_is_preserved(self):
        result = self.launch(preload=self.work / 'preload.so')
        self.assertEqual(result.returncode, 17, result.stderr)
        self.assertEqual(result.stdout.splitlines(), ['existing-preload', 'input', 'notify'])

    def test_opt_out_works_without_the_wakeup_library(self):
        result = self.launch(enabled=False, library=self.work / 'absent.so')
        self.assertEqual(result.returncode, 17, result.stderr)
        self.assertEqual(result.stdout.splitlines(), ['input'])

    def test_missing_library_has_an_actionable_error(self):
        result = self.launch(library=self.work / 'absent.so')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('build the qemu_disks target', result.stderr)

    def test_signal_reaches_the_qemu_process(self):
        result = self.launch('--signal')
        self.assertEqual(result.returncode, -15, result.stderr)


class BuildGraphTests(unittest.TestCase):
    def test_parallel_images_share_one_font_producer(self):
        # A successful link alone misses concurrent writes of identical bytes.
        with tempfile.TemporaryDirectory(prefix='cinux-font-') as tmp:
            work = pathlib.Path(tmp)
            build = work / 'build'
            font = work / 'assets/font.psf'
            font.parent.mkdir()
            font.write_bytes(b'A')
            (work / 'main.c').write_text('''#include <stdio.h>
extern const unsigned char g_font_psf_start[];
int main(void) { putchar(g_font_psf_start[0]); }
''')
            (work / 'CMakeLists.txt').write_text('''cmake_minimum_required(VERSION 3.20)
project(Font C)
include("${MODULES}/kernel/font.cmake")
cinux_kernel_font(elf64-x86-64 i386:x86-64)
foreach(i RANGE 1 4)
    add_executable(image${i} main.c)
    target_link_libraries(image${i} PRIVATE cinux_font)
endforeach()
''')
            subprocess.run(['cmake', '-G', 'Unix Makefiles', '-S', work, '-B', build,
                            f'-DMODULES={ROOT / "cmake"}'], check=True, capture_output=True)

            def check_build(expected_runs, expected_byte):
                result = subprocess.run(['cmake', '--build', build, '--parallel', '4', '--verbose'],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(result.stdout.count('--redefine-sym _binary_font_psf_start='),
                                 expected_runs, result.stdout)
                for i in range(1, 5):
                    self.assertEqual(subprocess.check_output([build / f'image{i}']), expected_byte)

            check_build(1, b'A')
            check_build(0, b'A')
            font.write_bytes(b'B')
            check_build(1, b'B')

    def test_helper_files_are_not_architecture_profiles(self):
        with tempfile.TemporaryDirectory(prefix='cinux-target-') as build:
            result = subprocess.run(['cmake', '-S', ROOT, '-B', build,
                                     '-DCINUX_ARCHITECTURE=target'], capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('Unknown CINUX_ARCHITECTURE', result.stderr)

    def test_custom_run_volume_never_reaches_kernel_tests(self):
        # Configure only the device and test modules. No kernel compiler or VM required.
        with tempfile.TemporaryDirectory(prefix='cinux-volume-') as tmp:
            work = pathlib.Path(tmp)
            (work / 'CMakeLists.txt').write_text('''cmake_minimum_required(VERSION 3.20)
project(Devices NONE)
enable_testing()
set(CINUX_QEMU_ACCEL tcg CACHE STRING "")
set(CINUX_QEMU_PROGRAM "${CMAKE_COMMAND}" CACHE STRING "")
set(CINUX_QEMU_SLIRP_WAKEUP OFF CACHE BOOL "")
set(CINUX_QEMU_ROOTFS "${CMAKE_BINARY_DIR}/my disk.ext2" CACHE FILEPATH "")
set(CINUX_EXT2_KTEST_IMG "${CMAKE_BINARY_DIR}/fixture.img")
set(CINUX_KTEST_NAMES example)
add_custom_target(boot_ktest_example)
set_property(TARGET boot_ktest_example PROPERTY CINUX_IMAGE example.img)
add_custom_target(ext2_ktest_img)
include("${MODULES}/qemu/devices.cmake")
include("${MODULES}/test/kernel.cmake")
''')
            build = work / 'build'
            subprocess.run(['cmake', '-S', work, '-B', build, f'-DMODULES={ROOT / "cmake"}'],
                           capture_output=True, check=True)
            self.assertIn('my disk.ext2', (build / 'qemu-device-args.txt').read_text())
            tests = json.loads(subprocess.check_output(
                ['ctest', '--test-dir', build, '--show-only=json-v1']))['tests']
            self.assertEqual(len(tests), 2)
            for case in tests:
                devices = next(s for s in case['command'] if s.startswith('-DQEMU_DEVICE_ARGS='))
                self.assertIn('fixture.img,if=none,id=spare', devices)
                self.assertNotIn('my disk.ext2', devices)


class CardLayoutTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix='cinux-card-')
        self.addCleanup(temporary.cleanup)
        self.work = pathlib.Path(temporary.name)
        self.card = self.work / 'card.img'
        self.layout = ROOT / 'scripts/create/meta/cinux-x86_64.json'
        self.command = [sys.executable, ROOT / 'scripts/create/assemble_image.py',
                        '--output', self.card]
        for name in ('mbr', 'stage2', 'kernel', 'volume'):
            path = self.work / name
            path.write_bytes(name.encode().ljust(512, b'!'))
            self.command.extend(['--source', f'{name}={path}'])

    def test_first_partition_follows_kernel_at_mib_boundary(self):
        kernel_start = 32 * 512
        for extra, sector in ((0, 2048), (1, 4096)):
            with self.subTest(extra=extra):
                kernel = b'K' * (1024 * 1024 - kernel_start + extra)
                (self.work / 'kernel').write_bytes(kernel)
                subprocess.run(self.command + ['--layout', self.layout], check=True, capture_output=True)
                data = self.card.read_bytes()
                self.assertEqual(data[kernel_start:kernel_start + len(kernel)], kernel)
                self.assertEqual(int.from_bytes(data[454:458], 'little'), sector)
                self.assertEqual(int.from_bytes(data[458:462], 'little'), 1)
                self.assertEqual(data[sector * 512:], (self.work / 'volume').read_bytes())

    def test_overlapping_fixed_payloads_are_rejected_before_writing(self):
        layout = json.loads(self.layout.read_text())
        volume = next(e for e in layout['entries'] if e['name'] == 'volume')
        del volume['align_lba']
        volume['at_lba'] = 32
        bad = self.work / 'invalid.json'
        bad.write_text(json.dumps(layout))
        self.card.write_bytes(b'previous image')
        for mode in (['--plan'], []):
            result = subprocess.run(self.command + ['--layout', bad] + mode,
                                    capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('overlaps kernel', result.stderr)
            self.assertEqual(self.card.read_bytes(), b'previous image')


class ArmBootTests(unittest.TestCase):
    def test_boot_requires_every_literal_from_this_run(self):
        with tempfile.TemporaryDirectory(prefix='cinux-arm-') as temporary:
            work = pathlib.Path(temporary)
            qemu = work / 'fake-qemu'
            qemu.write_text(f'#!{sys.executable}\n' +
                            'import sys\nassert "-snapshot" in sys.argv\nprint("banner + [ok]")\n')
            qemu.chmod(0o755)
            log = work / 'serial.log'
            command = ['cmake', f'-DQEMU_PROGRAM={qemu}', f'-DSERIAL_LOG={log}',
                       '-DIMAGE_FILE=kernel', '-DSD_FILE=card', '-DRUN_SECONDS=1',
                       '-DEXPECTED=banner + [ok]']
            runner = ['-P', str(ROOT / 'cmake/qemu/armv7/boot_check.cmake')]
            subprocess.run(command + runner, check=True, timeout=5, capture_output=True)
            log.write_text('banner + [ok]\nprevious boot\n')
            result = subprocess.run(command + ['-DEXPECTED_EXTRA=previous boot'] + runner,
                                    timeout=5, text=True, capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('previous boot', result.stderr)
            self.assertNotIn('previous boot', log.read_text())


class InventoryTests(unittest.TestCase):
    def test_removing_a_suite_fails_even_when_other_suites_remain(self):
        baseline = json.loads((ROOT / 'test/ctest-baseline.json').read_text())
        with tempfile.TemporaryDirectory(prefix='cinux-inventory-test-') as temporary:
            build = pathlib.Path(temporary)
            (build / 'test').mkdir()
            registry = build / 'test/CTestTestfile.cmake'
            for names, expected_status in ((baseline, 0), (baseline[1:], 1)):
                registry.write_text(''.join(f'add_test({name} /bin/true)\n' for name in names))
                result = subprocess.run(
                    [sys.executable, str(ROOT / 'scripts/checks/test-inventory.py'),
                     '--build-dir', str(build)], capture_output=True, text=True)
                self.assertEqual(result.returncode, expected_status, result.stdout + result.stderr)
                if expected_status:
                    self.assertIn(baseline[0], result.stderr)

    def test_native_cell_refuses_an_existing_development_volume_before_configuring(self):
        with tempfile.TemporaryDirectory(prefix='cinux-native-guard-') as temporary:
            build = pathlib.Path(temporary)
            (build / 'boot').mkdir()
            volume = build / 'boot/native-build.ext2'
            volume.write_bytes(b'existing developer data')
            result = subprocess.run(
                ['bash', str(ROOT / 'scripts/checks/run-cell.sh'), 'native', 'Release',
                 'checks', str(build)], capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('refusing to overwrite a development volume', result.stderr)
            self.assertFalse((build / 'CMakeCache.txt').exists())
            self.assertEqual(volume.read_bytes(), b'existing developer data')


class LibstdcxxAssertionTests(unittest.TestCase):
    def test_library_contract_violations_reach_the_kernel_panic_bridge(self):
        with tempfile.TemporaryDirectory(prefix='cinux-stdlib-test-') as temporary:
            work = pathlib.Path(temporary)
            source = work / 'probe.cpp'
            source.write_text('''#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <memory_resource>
#include <string_view>
#include <vector>
#include "kernel/console/console.hpp"
#include "kernel/debug/panic.hpp"
namespace cinux::console {
void PutString(const char* text, bool newline) {
    std::fputs(text, stdout);
    if (newline) std::fputc('\\n', stdout);
}
}
namespace cinux::debug {
[[noreturn]] void PanicDump(unsigned long long) { std::exit(73); }
}
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "terminate") std::terminate();
    if (argc == 2 && std::string_view(argv[1]) == "abort") std::abort();
    if (argc == 2 && std::string_view(argv[1]) == "range") return std::vector<int>{}.at(9);
    if (argc == 2 && std::string_view(argv[1]) == "length") {
        std::vector<int> words;
        words.reserve(words.max_size() + 1);
    }
    if (argc == 2 && std::string_view(argv[1]) == "function") return std::function<int()>{}();
    if (argc == 2 && std::string_view(argv[1]) == "resource") {
        std::pmr::vector<int> values(std::pmr::null_memory_resource());
        values.push_back(1);
    }
    std::atomic<unsigned int> word{0};
    auto order = std::memory_order_release;
    __asm__ volatile("" : "+r"(order));
    return static_cast<int>(word.load(order));
}
''')
            binary = work / 'probe'
            # A configured build generates the port shims the neutral
            # arch headers forward to; recreate them here so this
            # standalone compile sees the same surface.
            port = work / 'generated/cinux/port'
            port.mkdir(parents=True)
            for neutral in sorted((ROOT / 'kernel/arch').glob('*.hpp')):
                if (ROOT / 'kernel/arch/x86_64' / neutral.name).is_file():
                    (port / neutral.name).write_text(
                        '#pragma once\n#include "kernel/arch/x86_64/'
                        + neutral.name + '"\n')
            compiler = os.environ.get('CXX', shutil.which('g++'))
            result = subprocess.run(
                [compiler, '-std=c++23', '-O0', '-D_GLIBCXX_ASSERTIONS',
                 '-I', str(work / 'generated'), '-I', str(ROOT),
                 '-I', str(ROOT / 'base/include'), str(source),
                 '-fno-exceptions', '-fno-rtti', str(ROOT / 'kernel/lib/assert.cpp'),
                 str(ROOT / 'kernel/lib/runtime/termination.cpp'),
                 str(ROOT / 'kernel/lib/runtime/failure.cpp'),
                 str(ROOT / 'kernel/lib/runtime/memory_resource.cpp'),
                 str(ROOT / 'kernel/boot/print.cpp'),
                 str(ROOT / 'base/src/format/entry.cpp'),
                 str(ROOT / 'base/src/format/radix.cpp'), '-o', str(binary)],
                capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 73, result.stdout + result.stderr)
            self.assertIn('[panic] libstdc++ assertion:', result.stdout)
            self.assertIn('memory_order_release', result.stdout)
            for action, message in [('terminate', 'std::terminate'), ('abort', 'abort'),
                                    ('length', 'vector::reserve'), ('range', 'vector::'),
                                    ('function', 'empty std::function'),
                                    ('resource', 'allocation from null_memory_resource')]:
                with self.subTest(action=action):
                    result = subprocess.run([str(binary), action], capture_output=True, text=True)
                    self.assertEqual(result.returncode, 73, result.stdout + result.stderr)
                    self.assertIn(f'[panic] {message}', result.stdout)


class MatrixTests(unittest.TestCase):
    def run_matrix(self, fail_worker='', fail_smoke=''):
        temporary = tempfile.TemporaryDirectory(prefix='cinux-matrix-test-')
        self.addCleanup(temporary.cleanup)
        root = pathlib.Path(temporary.name)
        checks = root / 'scripts/checks'
        checks.mkdir(parents=True)
        shutil.copy2(ROOT / 'scripts/checks/matrix.sh', checks / 'matrix.sh')
        (checks / 'run-cell.sh').write_text('''#!/bin/sh
printf '%s\\n' "$1:$2:$3" >> "$CINUX_MATRIX_DIR/worker-calls"
if [ "$1:$2:$3" = "$FAIL_WORKER" ]; then exit 7; fi
''')
        (root / 'test').mkdir()
        (root / 'test/test_ecosystem.py').write_text('''import os, sys
with open(os.environ['CINUX_MATRIX_DIR'] + '/smoke-calls', 'a') as log:
    log.write(sys.argv[2] + '\\n')
if os.environ['FAIL_SMOKE'] and os.environ['FAIL_SMOKE'] in sys.argv[2]:
    sys.exit(9)
''')
        output = root / 'output'
        result = subprocess.run(
            ['bash', str(checks / 'matrix.sh')], capture_output=True, text=True,
            env=dict(os.environ, CINUX_MATRIX_DIR=str(output), FAIL_WORKER=fail_worker,
                     FAIL_SMOKE=fail_smoke))
        statuses = {p.stem: p.read_text().strip() for p in (output / 'logs').glob('*.status')}
        self.assertEqual(len((output / 'worker-calls').read_text().splitlines()), 11)
        self.assertEqual(len(statuses), 11)
        return result, output, statuses

    def test_complete_matrix_runs_all_seven_production_boots(self):
        result, output, statuses = self.run_matrix()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(set(statuses.values()), {'OK'})
        self.assertEqual(len((output / 'smoke-calls').read_text().splitlines()), 7)

    def test_worker_failure_is_reported_after_other_cells_run(self):
        result, _, statuses = self.run_matrix(fail_worker='host:Release:asan')
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(statuses['host-Release-asan'], 'FAILED')
        self.assertEqual(statuses['ecosystem-Release-checks'], 'OK')

    def test_failed_production_boot_fails_a_passing_kernel_cell(self):
        result, _, statuses = self.run_matrix(fail_smoke='Debug-ubsan')
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(statuses['kernel-Debug-ubsan'], 'FAILED')
        self.assertEqual(statuses['ecosystem-Release-checks'], 'OK')


if __name__ == '__main__':
    unittest.main()
