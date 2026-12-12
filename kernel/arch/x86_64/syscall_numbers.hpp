/**
 * @file    syscall_numbers.hpp
 * @brief   Linux x86-64 numbers consumed by userspace and the SYSCALL dispatcher.
 *
 * @author  Charliechen114514
 * @date    2026-10-07
 * @version 0.1
 * @since   0.1.0
 * @ingroup kernel_syscall
 * @copyright Copyright (c) 2026
 */

#pragma once

#include <cstdint>

namespace cinux::syscall {

/**
 * @brief   Syscall numbers, matching Linux x86_64.
 * @note    Matching the host ABI of busybox-land is the whole point:
 *          a static musl binary issues these numbers verbatim.
 * @since   0.1.0
 * @ingroup kernel_syscall
 */
// NOLINTNEXTLINE(performance-enum-size)
enum class SyscallNr : std::uint16_t {
    kRead             = 0,    ///< read(fd, buf, count)
    kWrite            = 1,    ///< write(fd, buf, count)
    kFsync            = 74,   ///< Flush a file and its filesystem metadata.
    kFlock            = 73,   ///< flock(fd, operation): an open's whole-file advisory lock
    kFdatasync        = 75,   ///< Flush file data.
    kSync             = 162,  ///< Flush pending filesystem data and metadata.
    kOpen             = 2,    ///< open(path, flags)
    kCloseRange       = 436,  ///< close_range(first, last, flags).
    kClose            = 3,    ///< close(fd)
    kStat             = 4,    ///< stat(path, out): one node's metadata
    kLstat            = 6,    ///< lstat(path, out): the same promise — no links exist to follow
    kLseek            = 8,    ///< lseek(fd, offset, whence): move one open's shared cursor
    kMmap             = 9,    ///< mmap(hint, len, prot, flags, fd, offset)
    kMprotect         = 10,
    kMsync            = 26,   ///< msync(addr, len, flags): the write-back promise
    kMunmap           = 11,   ///< munmap(addr, len)
    kBrk              = 12,   ///< brk(target): returns the break, not an errno
    kRtSigaction      = 13,   ///< rt_sigaction(sig, act, oact, size): install a handler
    kRtSigprocmask    = 14,   ///< rt_sigprocmask(how, set, oldset, size): move the mask
    kSigaltstack      = 131,  ///< Install an alternate signal stack.
    kRtSigsuspend     = 130,  ///< rt_sigsuspend(mask, size): wait in a borrowed mask
    kRtSigreturn      = 15,   ///< rt_sigreturn(): the trampoline's way home
    kPwrite64         = 18,   ///< Positioned write.
    kTruncate         = 76,   ///< Resize by pathname.
    kFtruncate        = 77,   ///< Resize by descriptor.
    kPwritev          = 296,  ///< Positioned vector write.
    kPread64          = 17,   ///< pread64(fd, buf, count, offset): read at a position, cursor still
    kYield            = 24,   ///< cooperative yield to the scheduler
    kShmget           = 29,   ///< Creates or finds a shared segment.
    kShmat            = 30,   ///< Attaches shared pages.
    kShmctl           = 31,   ///< Removes or inspects a shared segment.
    kShmdt            = 67,   ///< Detaches a shared segment.
    kGetitimer        = 36,
    kAlarm            = 37,
    kSetitimer        = 38,
    kGetpid           = 39,   ///< getpid(): the caller's own identity
    kClone            = 56,   ///< clone(flags, stack, ...): fork with a say in what stays shared
    kFork             = 57,   ///< fork(): one call, two returns
    kVfork            = 58,   ///< vfork(): fork held until exec — served as plain fork
    kExecve           = 59,   ///< execve(path): replace this world with a program
    kExit             = 60,   ///< exit(code), never returns
    kExitGroup        = 231,  ///< exit_group(code): the whole task group leaves at once
    kWaitid           = 247,
    kWait4            = 61,   ///< wait4(pid, status): block for one child
    kKill             = 62,   ///< kill(pid, sig): deliver a signal to one task
    kSetpgid          = 109,  ///< setpgid(pid, pgid): move a task into a group
    kSetsid           = 112,  ///< setsid(): become a session of one's own
    kGetpgid          = 121,  ///< getpgid(pid): read a task's group
    kGetsid           = 124,  ///< getsid(pid): read a task's session
    kGetppid          = 110,  ///< getppid(): who the caller may be waited on by
    kGetpgrp          = 111,  ///< getpgrp(): caller's process group.
    kGetgroups        = 115,  ///< Lists supplementary groups.
    kSetgroups        = 116,  ///< Replaces supplementary groups.
    kGetcwd           = 79,   ///< getcwd(buf, size): the caller's working directory
    kChdir            = 80,   ///< chdir(path): move the caller's working directory
    kReboot           = 169,  ///< reboot(): power the machine off through ACPI
    kMkdir            = 83,   ///< mkdir(path)
    kUnlink           = 87,   ///< unlink(path)
    kGetdents         = 217,  ///< getdents(fd, entry): one directory entry per call
    kArchPrctl        = 158,  ///< arch_prctl(op, addr): move a thread-pointer base
    kGettid           = 186,  ///< gettid(): the caller's own thread identity
    kFutex            = 202,  ///< futex(uaddr, op, val): park or wake on a user word
    kSetTidAddress    = 218,  ///< set_tid_address(addr): name the word to clear at death
    kFstat            = 5,    ///< fstat(fd, out): one open's metadata
    kIoctl            = 16,   ///< ioctl(fd, cmd, arg): device questions
    kWritev           = 20,   ///< writev(fd, iov, count): scatter write in one call
    kAccess           = 21,   ///< access(path, mode): does the path answer
    kPipe             = 22,   ///< pipe(fds): one ring, read end first
    kDup              = 32,   ///< dup(fd): the same open, lowest free number
    kDup2             = 33,   ///< dup2(fd, target): the same open at target
    kPipe2            = 293,  ///< pipe2(fds, flags): optional close-on-exec ends
    kUname            = 63,   ///< uname(buf): name the system to the caller
    kFcntl            = 72,   ///< fcntl(fd, cmd, arg): descriptor knobs
    kGettimeofday     = 96,   ///< gettimeofday(tv, tz): wall clock, coarse
    kGetuid           = 102,  ///< getuid(): the caller's user id
    kGetgid           = 104,  ///< getgid(): the caller's group id
    kSetuid           = 105,  ///< setuid(uid): adopt a user id
    kSetgid           = 106,  ///< setgid(gid): adopt a group id
    kGeteuid          = 107,  ///< geteuid(): the effective user id
    kGetegid          = 108,  ///< getegid(): the effective group id
    kPrctl            = 157,  ///< prctl(op, ...): process knobs
    kCapget           = 125,  ///< Reads the supported empty capability sets.
    kCapset           = 126,  ///< Drops capabilities; grants remain unsupported.
    kTime             = 201,  ///< time(tloc): seconds since the epoch
    kClockGettime     = 228,  ///< clock_gettime(clk, tp): seconds and nanoseconds
    kClockNanosleep   = 230,  ///< Relative or absolute sleep on a selected clock.
    kPrlimit64        = 302,  ///< prlimit64(pid, res, new, old): resource ceilings
    kSendfile         = 40,
    kEpollWait        = 232,
    kEpollCtl         = 233,
    kEpollPwait       = 281,
    kIoUringSetup     = 425,
    kEventfd2         = 290,
    kClockGetres      = 229,
    kSchedGetaffinity = 204,
    kEpollCreate1     = 291,  ///< Optional readiness facility.
    kMremap           = 25,   ///< Optional remapping; callers may copy instead.
    kMadvise          = 28,
    kGetrusage        = 98,
    kRtSigpending     = 127,
    kRmdir            = 84,
    kCreat            = 85,
    kRename           = 82,
    kChmod            = 90,
    kUmask            = 95,
    kSetRobustList    = 273,
    kRseq             = 334,
    kClone3           = 435,
    kFaccessat        = 269,
    kFaccessat2       = 439,
    kGetrandom        = 318,  ///< getrandom(buf, len, flags): bytes no one can predict
    kUtimensat        = 280,  ///< Update access/modification timestamps.
    kOpenat           = 257,  ///< openat(dirfd, path, flags): open, relative to a descriptor
    kNewfstatat       = 262,  ///< newfstatat(dirfd, path, out): stat, relative to a descriptor
    kPpoll            = 271,  ///< ppoll(ufds, nfds, tmo, mask): answered no-events
    kPoll             = 7,    ///< poll(ufds, nfds, timeout_ms): ppoll's older spelling.
    kReadlinkat       = 267,
    kReadlink         = 89,   ///< readlink(path, buf, size): what the one link stands for.
    kSysinfo          = 99,   ///< sysinfo(info): the machine's signs in one record.
    kNanosleep        = 35,   ///< nanosleep(asked, remain): park until the clock says.
    kTkill            = 200,  ///< tkill(tid, sig).
    kTgkill           = 234,  ///< tgkill(tgid, tid, sig): raise's own spelling.
    kRtSigtimedwait   = 128,  ///< rt_sigtimedwait: answered try-again, never parked
    kMount            = 165,  ///< mount(source, target, type): seat a fresh tmpfs
    kUmount2          = 166,  ///< umount2(target, flags): take one runtime seat back
    kSocket           = 41,   ///< socket(domain, type, protocol): open a communications end
    kConnect          = 42,   ///< connect(fd, addr, len): name the far end
    kAccept           = 43,   ///< accept(fd, addr, len): answer one knocking caller
    kSendto           = 44,   ///< sendto(fd, buf, len, flags, addr, len): one datagram out
    kRecvfrom         = 45,   ///< recvfrom(fd, buf, len, flags, addr, len): one datagram in
    kSendmsg          = 46,   ///< Gather one socket message from iovecs.
    kRecvmsg          = 47,   ///< Scatter one socket message and ancillary data.
    kShutdown         = 48,   ///< shutdown(fd, how): end one or both directions
    kBind             = 49,   ///< bind(fd, addr, len): seat the socket on an address
    kListen           = 50,   ///< listen(fd, backlog): offer to answer knocks
    kGetsockname      = 51,   ///< getsockname(fd, addr, len): the seated address
    kGetpeername      = 52,   ///< getpeername(fd, addr, len): the named far end
    kSocketpair       = 53,   ///< socketpair(domain, type, protocol, fds): two ends at once
    kSetsockopt       = 54,   ///< setsockopt(fd, level, name, val, len): one knob
    kGetsockopt       = 55,   ///< getsockopt(fd, level, name, val, len): read one knob
    kAccept4          = 288,  ///< accept4(fd, addr, len, flags): accept with descriptor flags
};

}  // namespace cinux::syscall
