#include <fstream>
#include <ios>
#include <string>
#include <string_view>
#include <utility>

#include "kernel/fs/kernel_vfs.hpp"
#include "kernel/fs/ramfs/ramfs.hpp"
#include "kernel/fs/vfs.hpp"
#include "test/kernel/lib/stdlib_cases.hpp"

namespace cinux::test::stdlib {
namespace {
constexpr auto kFile = "/streams/log";

bool write_and_seek() {
    if (std::ifstream(kFile) || std::ofstream("relative-path") || std::ifstream("/streams")) {
        return false;
    }
    {
        std::ofstream out(kFile, std::ios::binary | std::ios::noreplace);
        out.write("ab\0d", 4);
        out.close();
        if (out.fail() || std::ofstream(kFile, std::ios::noreplace)) {
            return false;
        }
    }
    std::fstream update(kFile, std::ios::in | std::ios::out | std::ios::ate);
    if (!update || update.tellg() != 4) {
        return false;
    }
    update.seekp(-3, std::ios::end);
    update.put('B');
    update.close();
    std::ofstream append(kFile, std::ios::app);
    append.seekp(0);
    append << ' ' << 17;
    append.close();
    return update.good() && append.good();
}

bool read_after_unlink(fs::RamFs& ram) {
    std::ifstream source(kFile, std::ios::binary);
    std::ifstream input(std::move(source));
    // A moved-from basic_filebuf no longer owns the file.
    // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    const bool    kStillOpen = source.is_open();
    if (!input || kStillOpen || !ram.unlink("log").ok() || std::ifstream(kFile)) {
        return false;
    }
    char buffer[8]{};
    input.read(buffer, sizeof(buffer));
    if (!input.fail() || !input.eof() || input.gcount() != 7 ||
        std::string_view(buffer, 7) != std::string_view("aB\0d 17", 7)) {
        return false;
    }
    input.clear();
    input.seekg(-1, std::ios::beg);
    if (!input.fail()) {
        return false;
    }
    input.clear();
    input.seekg(4);
    int value = 0;
    input >> value;
    return !input.fail() && value == 17;
}

bool bulk_and_truncate() {
    const std::string kPayload(16'401, 'v');
    {
        std::ofstream out(kFile);
        out << kPayload;
        out.flush();
        if (!out.good()) {
            return false;
        }
    }
    std::string   copy(kPayload.size(), ' ');
    std::ifstream input(kFile);
    input.read(copy.data(), static_cast<std::streamsize>(copy.size()));
    if (!input.good() || copy != kPayload) {
        return false;
    }
    std::ofstream(kFile, std::ios::trunc) << 'x';
    std::ifstream shortened(kFile, std::ios::ate);
    return shortened && shortened.tellg() == 1;
}
}  // namespace

bool FileCases() {
    fs::RamFs ram;
    auto&     mounts = fs::kernel_vfs();
    if (!mounts.mount("/streams", ram, "ramfs").ok()) {
        return false;
    }
    const bool kOk = write_and_seek() && read_after_unlink(ram) && bulk_and_truncate();
    return mounts.unmount("/streams").ok() && kOk;
}
}  // namespace cinux::test::stdlib
