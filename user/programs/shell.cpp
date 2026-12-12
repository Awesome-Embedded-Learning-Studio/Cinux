#include "api/syscall.hpp"
#include "cinux/byte_order.hpp"
#include "kernel/fs/fs_config.hpp"
#include "kernel/syscall/syscall.hpp"
#include "common/output.hpp"

namespace {

constexpr unsigned long kMaxLine  = 128;
constexpr unsigned long kMaxWords = 16;

bool str_eq(const char* left, const char* right) {
    unsigned long i = 0;
    for (; left[i] != '\0' && right[i] != '\0'; ++i) {
        if (left[i] != right[i]) {
            return false;
        }
    }
    return left[i] == right[i];
}

unsigned long read_line(char* line) {
    unsigned long pos = 0;
    while (pos + 1 < kMaxLine) {
        char glyph = 0;
        if (user::Read(0, &glyph, 1) != 1) {
            continue;
        }
        if (glyph == '\n') {
            break;
        }
        line[pos] = glyph;
        ++pos;
    }
    line[pos] = '\0';
    return pos;
}

unsigned long tokenize(char* line, char** words) {
    unsigned long count = 0;
    unsigned long i     = 0;
    while (line[i] != '\0' && count < kMaxWords) {
        while (line[i] == ' ' || line[i] == '\t') {
            ++i;
        }
        if (line[i] == '\0') {
            break;
        }
        words[count] = &line[i];
        ++count;
        while (line[i] != '\0' && line[i] != ' ' && line[i] != '\t') {
            ++i;
        }
        if (line[i] != '\0') {
            line[i] = '\0';
            ++i;
        }
    }
    words[count] = nullptr;
    return count;
}

void report_errno(const char* what, long long code) {
    user::Put(what);
    user::Put(" failed: errno ");
    const unsigned long kMagnitude = code < 0 ? -static_cast<unsigned long>(code) : 0;
    user::PutUnsigned(kMagnitude);
    user::Put("\n");
}

const char* or_root(const char* arg) {
    return arg == nullptr ? "/" : arg;
}

void run_echo(unsigned long words, const char* const* argv) {
    unsigned long end = words;
    for (unsigned long i = 1; i < words; ++i) {
        if (str_eq(argv[i], ">") && i + 1 < words) {
            end = i;
            break;
        }
    }
    const bool      kRedirect = end != words;
    const long long kFile =
        kRedirect ? user::Open(argv[end + 1], cinux::syscall::kOpenCreat) : 1;
    if (kFile < 0) {
        report_errno("open", kFile);
        return;
    }
    const auto kOutput = static_cast<unsigned long long>(kFile);
    for (unsigned long i = 1; i < end; ++i) {
        if (i > 1) {
            user::Put(" ", kOutput);
        }
        user::Put(argv[i], kOutput);
    }
    user::Put("\n", kOutput);
    if (kRedirect) {
        user::Close(kOutput);
    }
}

void run_ls(const char* arg) {
    const long long kDir = user::Open(or_root(arg), 0);
    if (kDir < 0) {
        report_errno("open", kDir);
        return;
    }
    unsigned char packed[512];
    for (;;) {
        const long long kGot = user::Getdents(kDir, packed, sizeof(packed));
        if (kGot == 0) {
            break;
        }
        if (kGot < 0) {
            report_errno("getdents", kGot);
            break;
        }
        unsigned long walked = 0;
        while (walked + cinux::syscall::kDirent64NameAt <= static_cast<unsigned long>(kGot)) {
            const auto kLen =
                cinux::base::ReadWord16(packed + walked, cinux::syscall::kDirent64LenAt);
            if (kLen <= cinux::syscall::kDirent64NameAt ||
                walked + kLen > static_cast<unsigned long>(kGot)) {
                break;
            }
            const char* const kName =
                reinterpret_cast<const char*>(packed + walked + cinux::syscall::kDirent64NameAt);
            user::Put(kName);
            const unsigned char kType = packed[walked + cinux::syscall::kDirent64TypeAt];
            user::Put(kType == cinux::syscall::kDirentTypeDirectory ? "/\n" : "\n");
            walked += kLen;
        }
    }
    user::Close(kDir);
}

void run_cat(const char* arg) {
    const long long kFile = user::Open(or_root(arg), 0);
    if (kFile < 0) {
        report_errno("open", kFile);
        return;
    }
    char chunk[128];
    for (;;) {
        const long long kGot = user::Read(kFile, chunk, sizeof(chunk));
        if (kGot <= 0) {
            break;
        }
        user::Write(1, chunk, static_cast<unsigned long long>(kGot));
    }
    user::Close(kFile);
}

void run_touch(const char* arg) {
    const long long kFile = user::Open(or_root(arg), cinux::syscall::kOpenCreat);
    if (kFile < 0) {
        report_errno("open", kFile);
        return;
    }
    user::Close(kFile);
}

void run_mkdir(const char* arg) {
    const long long kMade = user::Mkdir(or_root(arg));
    if (kMade < 0) {
        report_errno("mkdir", kMade);
    }
}

void run_rm(const char* arg) {
    const long long kGone = user::Unlink(or_root(arg));
    if (kGone < 0) {
        report_errno("rm", kGone);
    }
}

void run_cd(const char* arg) {
    const long long kMoved = user::Chdir(or_root(arg));
    if (kMoved < 0) {
        report_errno("cd", kMoved);
    }
}

void run_pwd() {
    char            path[cinux::fs::kFsPathMax];
    const long long kLen = user::Getcwd(path, sizeof(path));
    if (kLen < 0) {
        report_errno("getcwd", kLen);
        return;
    }
    user::Put(path);
    user::Put("\n");
}

void run_stat(const char* arg) {
    // NOLINTNEXTLINE(misc-const-correctness) the kernel fills it via the syscall
    cinux::syscall::SyscallStat probed{};
    const long long             kAsked = user::Stat(or_root(arg), &probed);
    if (kAsked < 0) {
        report_errno("stat", kAsked);
        return;
    }
    user::Put("  inode: ");
    user::PutUnsigned(probed.ino);
    user::Put("\n   mode: ");
    user::PutUnsigned(probed.mode);
    user::Put("\n  links: ");
    user::PutUnsigned(probed.links);
    user::Put("\n   size: ");
    user::PutUnsigned(probed.size);
    user::Put("\n  mtime: ");
    user::PutUnsigned(probed.mtime);
    user::Put("\n");
}

void run_help() {
    user::Put(
        "commands: echo [text...] [> file], ls [dir], cat <file>, stat <path>, "
        "touch <file>, mkdir <dir>, rm <path>, cd [dir], pwd, run <prog>, "
        "help, yield, exit, poweroff\n");
}

void report_child(long long pid, int code) {
    const auto kStatus = static_cast<unsigned long long>(code);
    user::Put("[");
    user::PutUnsigned(static_cast<unsigned long long>(pid));
    if ((kStatus & 0xFFULL) != 0ULL) {
        user::Put("] killed by signal ");
        user::PutUnsigned(kStatus & 0xFFULL);
    } else {
        user::Put("] exited with ");
        user::PutUnsigned((kStatus >> 8ULL) & 0xFFULL);
    }
    user::Put("\n");
}

void run_program(const char* path) {
    if (path == nullptr) {
        user::Put("run: need a program path\n");
        return;
    }
    const long long kPid = user::Fork();
    if (kPid < 0) {
        user::Put("run: fork refused ");
        user::PutSigned(kPid);
        user::Put("\n");
        return;
    }
    if (kPid == 0) {
        user::Execve(path);
        user::Put("run: exec refused\n");
        user::Exit(1);
    }
    int             code    = 0;
    const long long kReaped = user::Wait4(-1, &code);
    if (kReaped < 0) {
        user::Put("run: wait refused ");
        user::PutSigned(kReaped);
        user::Put("\n");
        return;
    }
    report_child(kReaped, code);
}

void run_yield() {
    user::Yield();
    user::Put("yielded and back\n");
}

void run_exit() {
    user::Exit(0);
}

void run_poweroff() {
    user::Put("cutting power through acpi\n");
    const long long kOff = user::Reboot();
    if (kOff < 0) {
        report_errno("poweroff", kOff);
    }
    user::Put("machine still standing; firmware ignored the sleep word\n");
}

void run_unknown(const char* word) {
    user::Put("unknown command: ");
    user::Put(word);
    user::Put("\n");
}

void dispatch(unsigned long      words,
              const char* const* argv) {  // NOLINT(misc-const-correctness) the parser hands a
                                          // mutable buffer's view
    if (str_eq(argv[0], "echo")) {
        run_echo(words, argv);
        return;
    }
    if (str_eq(argv[0], "ls")) {
        run_ls(argv[1]);
    } else if (str_eq(argv[0], "cat")) {
        run_cat(argv[1]);
    } else if (str_eq(argv[0], "touch")) {
        run_touch(argv[1]);
    } else if (str_eq(argv[0], "mkdir")) {
        run_mkdir(argv[1]);
    } else if (str_eq(argv[0], "rm")) {
        run_rm(argv[1]);
    } else if (str_eq(argv[0], "cd")) {
        run_cd(argv[1]);
    } else if (str_eq(argv[0], "pwd")) {
        run_pwd();
    } else if (str_eq(argv[0], "stat")) {
        run_stat(argv[1]);
    } else if (str_eq(argv[0], "run")) {
        run_program(argv[1]);
    } else if (str_eq(argv[0], "help")) {
        run_help();
    } else if (str_eq(argv[0], "yield")) {
        run_yield();
    } else if (str_eq(argv[0], "exit")) {
        run_exit();
    } else if (str_eq(argv[0], "poweroff")) {
        run_poweroff();
    } else {
        run_unknown(argv[0]);
    }
}

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" void UserMain() {
    user::Put("cinux shell - type 'help'\n");
    char  line[kMaxLine];
    char* words[kMaxWords + 1];  // tokenize appends a null pointer even on a full line.
    for (;;) {
        user::Put("cinux> ");
        if (read_line(line) == 0) {
            continue;
        }
        const unsigned long kCount = tokenize(line, words);
        if (kCount > 0) {
            dispatch(kCount, words);
        }
    }
}
