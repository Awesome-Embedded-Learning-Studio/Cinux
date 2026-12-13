#include "test/kernel/lib/stdlib_cases.hpp"

#include <cxxabi.h>

#include <algorithm>
#include <any>
#include <array>
#include <bit>
#include <bitset>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <format>
#include <forward_list>
#include <functional>
#include <iomanip>
#include <iostream>
#include <list>
#include <locale>
#include <map>
#include <memory>
#include <memory_resource>
#include <optional>
#include <queue>
#include <ranges>
#include <set>
#include <sstream>
#include <stack>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "kernel/time/clock.hpp"

namespace cinux::test::stdlib {
namespace {

// A real pre-main initializer that requires the heap and destructor registration.
const std::vector<unsigned> kInitialized{2, 3, 5, 7};

bool lifetime() {
    if (kInitialized.size() != 4 || kInitialized.back() != 7) {
        return false;
    }
    // Exercise per-image reverse order without tearing down the running kernel.
    unsigned   first       = 0;
    unsigned   other       = 0;
    const auto kOne        = +[](void* state) { ++*static_cast<unsigned*>(state); };
    const auto kTen        = +[](void* state) { *static_cast<unsigned*>(state) *= 10; };
    const bool kRegistered = __cxxabiv1::__cxa_atexit(kTen, &first, &first) == 0 &&
                             __cxxabiv1::__cxa_atexit(kOne, &other, &other) == 0 &&
                             __cxxabiv1::__cxa_atexit(kOne, &first, &first) == 0;
    __cxxabiv1::__cxa_finalize(&first);
    __cxxabiv1::__cxa_finalize(&first);
    const bool kIsolated = first == 10 && other == 0;
    __cxxabiv1::__cxa_finalize(&other);
    return kRegistered && kIsolated && other == 1;
}

static_assert(std::formattable<int, char> && !std::formattable<double, char>);

bool formatting() {
    char       buf[5] = {'?', '?', '?', '?', '!'};
    const auto kPart  = std::format_to_n(buf, 4, "{:08X}", 0xabcdef01U);
    if (kPart.size != 8 || kPart.out != buf + 4 || std::string_view(buf, 5) != "ABCD!") {
        return false;
    }
#ifdef __SIZEOF_INT128__
    if (std::format("{}", ~__uint128_t{0}) != "340282366920938463463374607431768211455") {
        return false;
    }
#endif
    return std::format("{{{1:0{2}x}}} {0} {3:L} {4}", "pid", 0x123, 6, -314, true) ==
           "{000123} pid -314 true";
}

bool streams() {
    std::stringstream stream;
    stream << std::hex << std::setw(4) << std::setfill('0') << 42 << ' ' << std::boolalpha << true;
    unsigned value  = 0;
    bool     answer = false;
    stream >> std::hex >> value >> std::boolalpha >> answer;
    if (stream.fail() || value != 42 || !answer || stream.str() != "002a true") {
        return false;
    }
    std::istringstream text("  kernel  -37");
    std::string        word;
    int                number = 0;
    text >> word >> number;
    if (text.fail() || word != "kernel" || number != -37 || std::locale().name() != "C") {
        return false;
    }
    text >> number;
    if (!text.fail() || !text.eof()) {
        return false;
    }
    const auto& chars = std::use_facet<std::ctype<char>>(std::locale::classic());
    if (!chars.is(std::ctype_base::digit, '9') || !chars.is(std::ctype_base::xdigit, 'f') ||
        chars.is(std::ctype_base::xdigit, 'g') || chars.is(std::ctype_base::graph, ' ') ||
        !chars.is(std::ctype_base::punct, '?') || chars.toupper('a') != 'A') {
        return false;
    }
    std::ostringstream unsupported;
    unsupported << 2.5;
    std::istringstream numeric("1.0");
    double             unused = 0;
    numeric >> unused;
    if (!unsupported.fail() || !numeric.fail() || !unsupported.str().empty()) {
        return false;
    }
    std::cout << "[streams] standard console " << value << '\n' << std::flush;
    return std::cout.good() && std::cin.tie() == &std::cout && std::cerr.tie() == &std::cout;
}

bool sequences() {
    std::vector<int> values;
    for (int i = 63; i >= 0; --i) {
        values.push_back(i);
    }
    std::ranges::sort(values);
    std::erase_if(values, [](int value) { return value % 2 == 0; });
    std::deque<int> queue(values.begin(), values.end());
    queue.push_front(0);
    queue.push_back(64);
    queue.pop_front();
    std::stack<int>          stack;
    std::queue<int>          fifo;
    std::priority_queue<int> priorities;
    for (const auto kValue : queue) {
        stack.push(kValue);
        fifo.push(kValue);
        priorities.push(kValue);
    }
    priorities.pop();
    return values.size() == 32 && values.at(5) == 11 && queue.back() == 64 && stack.top() == 64 &&
           fifo.front() == 1 && priorities.top() == 63;
}

bool linked_nodes() {
    std::list<int>   nodes{7, 3, 7, 2};
    std::list<int>   other{9, 1};
    const int* const kFirst = &other.front();
    nodes.splice(nodes.end(), other);
    nodes.sort();
    nodes.unique();
    nodes.reverse();
    std::forward_list<int> forward(nodes.begin(), nodes.end());
    forward.sort();
    return other.empty() && nodes.size() == 5 && &nodes.front() == kFirst &&
           std::ranges::equal(forward, std::array{1, 2, 3, 7, 9});
}

bool ordered_nodes() {
    std::map<int, std::string> names;
    std::set<int>              keys;
    for (int i = 0; i < 40; ++i) {
        const int kKey = (i * 17) % 40;
        names.try_emplace(kKey, std::to_string(kKey));
        keys.insert(kKey);
    }
    for (int i = 0; i < 40; i += 2) {
        names.erase(i);
        keys.erase(i);
    }
    auto node  = names.extract(3);
    node.key() = 42;
    names.insert(std::move(node));
    keys.erase(3);
    keys.insert(42);
    return names.at(42) == "3" && names.rbegin()->first == 42 && names.lower_bound(2)->first == 5 &&
           std::ranges::equal(names | std::views::keys, keys);
}

bool hash_tables() {
    std::unordered_map<std::string, int> table;
    std::unordered_set<std::string_view> views;
    table.max_load_factor(0.75F);
    table.reserve(11);
    for (int i = 0; i < 64; ++i) {
        auto [item, inserted] = table.emplace(std::to_string(i), i);
        if (!inserted || !views.insert(item->first).second) {
            return false;
        }
    }
    // Rehash invalidates iterators, not references to the strings in the nodes.
    table.rehash(137);
    views.erase("12");
    table.erase("12");
    return table.size() == 63 && !table.contains("12") && views.contains("37") &&
           table.at("37") == 37 && table.bucket_count() >= 137;
}

bool text_and_numbers() {
    std::string text = "0123456789abcdefghij";
    text.reserve(128);
    // Exercise the overlap branch at runtime, not GCC's speculative memcpy fast path.
    const volatile std::size_t kStart = 1;
    text.replace(2, 3, text, kStart, 7);
    if (text != "01123456756789abcdefghij") {
        return false;
    }
    std::wstring wide = L"Cinux";
    wide.append(30, L'!');
    wide.insert(0, wide.data() + 1, 4);
    if (!wide.starts_with(L"inuxCinux") || wide.find(L'!') != 9) {
        return false;
    }
    std::array<char, 20> bytes{};
    const auto           kOut  = std::to_chars(bytes.begin(), bytes.end(), UINT64_MAX);
    std::uint64_t        value = 0;
    const auto           kRead = std::from_chars(bytes.begin(), kOut.ptr, value);
    return kOut.ec == std::errc{} && kOut.ptr == bytes.end() && kRead.ec == std::errc{} &&
           kRead.ptr == kOut.ptr && value == UINT64_MAX;
}

bool ownership() {
    struct Item {
        unsigned* destroyed;
        ~Item() { ++*destroyed; }
    };
    unsigned            destroyed = 0;
    std::weak_ptr<Item> weak;
    {
        auto shared      = std::make_shared<Item>(&destroyed);
        weak             = shared;
        const auto kHeld = weak.lock();
        shared.reset();
        if (!kHeld || kHeld.use_count() != 1 || weak.expired() || destroyed != 0) {
            return false;
        }
    }
    std::move_only_function<int(int)> add = [base = std::make_unique<int>(7)](int delta) {
        return *base + delta;
    };
    const std::function<int(int)> kTwice = [](int value) { return 2 * value; };
    return destroyed == 1 && weak.expired() && !weak.lock() && kTwice(add(4)) == 22;
}

bool vocabulary() {
    const std::any    kPayload = std::string("kernel owned payload");
    const auto* const kName    = std::any_cast<std::string>(&kPayload);
    if (kName == nullptr || std::any_cast<int>(&kPayload) != nullptr) {
        return false;
    }
    const std::variant<unsigned, std::string> kField = *kName;
    const std::optional<std::size_t>          kSize  = std::get<std::string>(kField).size();
    const std::expected<std::size_t, int>     kCount = kSize.value();
    std::bitset<131>                          flags;
    flags.set(130).set(64).set(0).flip(64);
    return kCount.value() == 20 && flags.test(130) && flags.count() == 2 &&
           std::popcount(static_cast<unsigned long>(kCount.value())) == 2;
}

bool clocks() {
    using namespace std::chrono;
    const nanoseconds kBegin{time::MonotonicNanoseconds()};
    const auto        kElapsed = steady_clock::now().time_since_epoch();
    const nanoseconds kEnd{time::MonotonicNanoseconds()};
    const nanoseconds kBefore{time::RealtimeNanoseconds()};
    const auto        kWall = system_clock::now().time_since_epoch();
    const nanoseconds kAfter{time::RealtimeNanoseconds()};
    return kBegin <= kElapsed && kElapsed <= kEnd && kBefore <= kWall && kWall <= kAfter;
}

bool resources() {
    struct alignas(64) Line {
        unsigned value;
    };
    alignas(64) std::byte               local[128];
    std::pmr::monotonic_buffer_resource arena(local, sizeof(local));
    auto* const                         kPrevious = std::pmr::set_default_resource(&arena);
    std::pmr::vector<Line>              lines;
    const auto* const                   kActive = std::pmr::set_default_resource(kPrevious);
    if (kActive != &arena || kPrevious != std::pmr::new_delete_resource() ||
        lines.get_allocator().resource() != &arena) {
        return false;
    }
    lines.push_back({.value = 11});
    if (static_cast<void*>(lines.data()) != local) {
        return false;
    }
    lines.reserve(30);
    lines.push_back({.value = 42});
    const std::pmr::string kText(72, 'x');
    const volatile auto    kAddress = reinterpret_cast<std::uintptr_t>(lines.data());
    return kAddress % alignof(Line) == 0 && lines.front().value == 11 && lines.back().value == 42 &&
           kText.size() == 72 && kText.get_allocator().resource() == kPrevious;
}

}  // namespace

constinit const std::array<Case, 12> kCases{
    Case{.name = "std::format and bounded format_to_n", .run = formatting},
    Case{.name = "iostream and bidirectional string streams", .run = streams},
    Case{.name = "after-heap constructors and image-local LIFO destruction", .run = lifetime},
    Case{.name = "steady_clock/system_clock agree with kernel time", .run = clocks},
    Case{.name = "vector/deque/queue/stack and ranges", .run = sequences},
    Case{.name = "list/forward_list splice, sort and reverse", .run = linked_nodes},
    Case{.name = "map/set insert, extract, erase and iterate", .run = ordered_nodes},
    Case{.name = "unordered_map/set string hash and rehash", .run = hash_tables},
    Case{.name = "string/wstring overlap and integer charconv", .run = text_and_numbers},
    Case{.name = "shared/weak/unique ownership and callables", .run = ownership},
    Case{.name = "any/variant/optional/expected and bitset", .run = vocabulary},
    Case{.name = "pmr default resource, arena spill and aligned storage", .run = resources},
};

}  // namespace cinux::test::stdlib
