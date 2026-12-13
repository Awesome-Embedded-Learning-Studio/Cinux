// A single immutable C locale. There is no userspace locale archive, getenv,
// setlocale, or thread-local C locale in the kernel. The target headers supply
// the standard parsers, integer formatters and stream buffers.
#include <algorithm>
#include <array>
#include <atomic>
#include <bits/c++locale.h>
#include <cctype>
#include <cstddef>
#include <cwchar>
#include <ios>
#include <locale>
#include <string>

#include "cinux/assert.hpp"

namespace {
using Ctype  = std::ctype<char>;
using Codec  = std::codecvt<char, char, std::mbstate_t>;
using Punct  = std::numpunct<char>;
using Reader = std::num_get<char>;
using Writer = std::num_put<char>;

constexpr std::array<const std::locale::id*, 5> kIds{
    &Ctype::id, &Codec::id, &Punct::id, &Reader::id, &Writer::id,
};

// glibc and newlib encode composite character classes differently. Add only
// the independent bits: on newlib alpha already means upper | lower.
consteval Ctype::mask ascii_mask(unsigned code) {
    constexpr unsigned kLetters = static_cast<unsigned>(Ctype::upper) | Ctype::lower;
    constexpr unsigned kDigits  = Ctype::digit;
    constexpr unsigned kGraph   = Ctype::graph;
    unsigned           mask     = 0;
    if (code < 32 || code == 127) {
        mask |= Ctype::cntrl;
    }
    if (code == ' ' || (code >= '\t' && code <= '\r')) {
        mask |= Ctype::space;
    }
    if (code == ' ' || code == '\t') {
        mask |= Ctype::blank;
    }
    if (code >= 'A' && code <= 'Z') {
        mask |= Ctype::upper;
    }
    if (code >= 'a' && code <= 'z') {
        mask |= Ctype::lower;
    }
    if ((mask & kLetters) != 0) {
        mask |= Ctype::alpha & ~kLetters;
    }
    if (code >= '0' && code <= '9') {
        mask |= kDigits;
    }
    if (code > ' ' && code < 127 && (mask & Ctype::alnum) == 0) {
        mask |= Ctype::punct;
    }
    if (code >= ' ' && code < 127 && (mask & Ctype::print) == 0) {
        mask |= Ctype::print & ~kGraph;
    }
    if ((code >= 'A' && code <= 'F') || (code >= 'a' && code <= 'f') || (mask & kDigits) != 0) {
        mask |= Ctype::xdigit & ~kDigits;
    }
    return static_cast<Ctype::mask>(mask);
}

consteval auto character_classes() {
    std::array<Ctype::mask, Ctype::table_size> table{};
    for (unsigned code = 0; code < 128; ++code) {
        table[code] = ascii_mask(code);
    }
    return table;
}
constexpr auto kClasses = character_classes();

// Facets have protected destructors. These are normal static objects, not
// separately allocated for each stream or reinitialized during a task switch.
template <typename Facet>
struct PermanentFacet final : Facet {};
struct Punctuation final : Punct {
    const std::locale::facet* cache() const { return _M_data; }
};
}  // namespace

// NOLINTNEXTLINE(readability-identifier-length) names match the target ctype declarations
extern "C" int toupper(int c) noexcept {
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}
// NOLINTNEXTLINE(readability-identifier-length) names match the target ctype declarations
extern "C" int tolower(int c) noexcept {
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

// NOLINTBEGIN(bugprone-std-namespace-modification) GCC classic locale ABI
namespace std {

const ctype<char>::mask* ctype<char>::classic_table() noexcept {
    return kClasses.data();
}

ctype<char>::ctype(const mask* table, bool del, size_t refs)
    : locale::facet(refs),
      _M_c_locale_ctype{},
      _M_del(table != nullptr && del),
      _M_toupper{},
      _M_tolower{},
      _M_table(table != nullptr ? table : classic_table()),
      _M_widen_ok{},
      _M_widen{},
      _M_narrow{},
      _M_narrow_ok{} {
    _M_widen_init();
    _M_narrow_init();
}

// NOLINTNEXTLINE(readability-identifier-length) names match the target ctype declarations
char ctype<char>::do_toupper(char c) const {
    return static_cast<char>(::toupper(c));
}
// NOLINTNEXTLINE(readability-identifier-length) names match the target ctype declarations
char ctype<char>::do_tolower(char c) const {
    return static_cast<char>(::tolower(c));
}
// NOLINTNEXTLINE(readability-identifier-length) names match the target ctype declarations
const char* ctype<char>::do_toupper(char* lo, const char* hi) const {
    while (lo != hi) {
        *lo = do_toupper(*lo);
        ++lo;
    }
    return hi;
}
// NOLINTNEXTLINE(readability-identifier-length) names match the target ctype declarations
const char* ctype<char>::do_tolower(char* lo, const char* hi) const {
    while (lo != hi) {
        *lo = do_tolower(*lo);
        ++lo;
    }
    return hi;
}

locale::facet::~facet() = default;
__c_locale locale::facet::_S_get_c_locale() {
    return nullptr;
}
__c_locale locale::facet::_S_clone_c_locale(__c_locale& cloc) noexcept {
    cinux::base::safety::Check(cloc == nullptr, "non-classic C locale");
    return cloc;
}
void locale::facet::_S_destroy_c_locale(__c_locale& cloc) {
    cinux::base::safety::Check(cloc == nullptr, "non-classic C locale");
}

size_t locale::id::_M_id() const noexcept {
    const auto* const kFound = ranges::find(kIds, this);
    if (kFound != kIds.end()) {
        return static_cast<size_t>(kFound - kIds.begin());
    }
    // Unknown facet IDs still have distinct identities, outside the table.
    static atomic<size_t> next{kIds.size()};
    const atomic_ref      kIndex(_M_index);
    auto                  value = kIndex.load(memory_order_relaxed);
    if (value == 0) {
        const auto kCandidate = next.fetch_add(1, memory_order_relaxed);
        if (kIndex.compare_exchange_strong(value, kCandidate, memory_order_relaxed)) {
            return kCandidate;
        }
    }
    return value;
}

// A fixed locale has no floating conversion backend. Reject those stream
// operations with stream state, rather than formatting a placeholder, calling
// libc printf, or unwinding. Integer, bool and pointer paths are GCC's own.
template <>
Writer::iter_type Writer::do_put(iter_type /*out*/, ios_base& /*stream*/, char /*fill*/,
                                 double /*value*/) const {
    return {};
}
template <>
Writer::iter_type Writer::do_put(iter_type /*out*/, ios_base& /*stream*/, char /*fill*/,
                                 long double /*value*/) const {
    return {};
}
template <>
// NOLINTNEXTLINE(readability-function-size) signature fixed by std::num_get
Reader::iter_type Reader::do_get(iter_type          first, iter_type /*end*/, ios_base& /*stream*/,
                                 ios_base::iostate& state, float& /*value*/) const {
    state |= ios_base::failbit;
    return first;
}
template <>
// NOLINTNEXTLINE(readability-function-size) signature fixed by std::num_get
Reader::iter_type Reader::do_get(iter_type          first, iter_type /*end*/, ios_base& /*stream*/,
                                 ios_base::iostate& state, double& /*value*/) const {
    state |= ios_base::failbit;
    return first;
}
template <>
// NOLINTNEXTLINE(readability-function-size) signature fixed by std::num_get
Reader::iter_type Reader::do_get(iter_type          first, iter_type /*end*/, ios_base& /*stream*/,
                                 ios_base::iostate& state, long double& /*value*/) const {
    state |= ios_base::failbit;
    return first;
}

locale::_Impl::_Impl(size_t refs) noexcept
    : _M_refcount(static_cast<decltype(_M_refcount)>(refs)),
      _M_facets_size(kIds.size()),
      _M_names{} {
    static PermanentFacet<Ctype>  characters;
    static PermanentFacet<Codec>  bytes;
    static Punctuation            numbers;
    static PermanentFacet<Reader> input;
    static PermanentFacet<Writer> output;
    static const facet*           facets[]{&characters, &bytes, &numbers, &input, &output};
    static const facet*           caches[kIds.size()]{};
    static_assert(size(facets) == kIds.size());
    _M_facets                    = facets;
    _M_caches                    = caches;
    _M_caches[Punct::id._M_id()] = numbers.cache();
}
// The target ABI requires out-of-line destructors, even for the permanent C locale.
// NOLINTNEXTLINE(performance-trivially-destructible)
locale::_Impl::~_Impl() noexcept = default;

void locale::_Impl::_M_install_cache(const facet* cache, size_t index) {
    cinux::base::safety::Check(index < _M_facets_size, "unsupported locale cache");
    const atomic_ref kSlot(_M_caches[index]);
    const facet*     empty = nullptr;
    if (!kSlot.compare_exchange_strong(empty, cache)) {
        delete cache;
    }
}

const locale& locale::classic() {
    static _Impl        implementation(1);
    static const locale kClassic(&implementation);
    return kClassic;
}
locale::locale(_Impl* implementation) noexcept : _M_impl(implementation) {}
locale::locale() noexcept : locale(classic()) {}
locale::locale(const locale&) noexcept = default;
// NOLINTNEXTLINE(misc-unconventional-assign-operator) std::locale returns const locale&
const locale& locale::operator=(const locale& other) noexcept {
    if (this != &other) {
        _M_impl = other._M_impl;
    }
    return *this;
}
// NOLINTNEXTLINE(performance-trivially-destructible) destructor declared by <locale>
locale::~locale() noexcept = default;
bool locale::operator==(const locale& other) const noexcept {
    return _M_impl == other._M_impl;
}
// NOLINTNEXTLINE(modernize-use-string-view) std::locale::name returns an owning string
string locale::name() const {
    return "C";
}

}  // namespace std
// NOLINTEND(bugprone-std-namespace-modification)
