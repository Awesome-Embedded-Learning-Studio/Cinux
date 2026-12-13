#include <algorithm>
#include <cstddef>
#include <cstring>

// <string> uses these C entry points through char_traits<wchar_t>. Keep the
// platform's wchar_t signedness and compare code units, not storage bytes.
// NOLINTBEGIN(readability-identifier-naming,misc-include-cleaner) C library ABI
extern "C" {

std::size_t wcslen(const wchar_t* text) noexcept {
    std::size_t length = 0;
    while (text[length] != L'\0') {
        ++length;
    }
    return length;
}

wchar_t* wmemcpy(wchar_t* dest, const wchar_t* source, std::size_t count) noexcept {
    std::memcpy(dest, source, count * sizeof(wchar_t));
    return dest;
}

wchar_t* wmemmove(wchar_t* dest, const wchar_t* source, std::size_t count) noexcept {
    std::memmove(dest, source, count * sizeof(wchar_t));
    return dest;
}

wchar_t* wmemset(wchar_t* dest, wchar_t value, std::size_t count) noexcept {
    std::fill_n(dest, count, value);
    return dest;
}

wchar_t* wmemchr(const wchar_t* text, wchar_t value, std::size_t count) noexcept {
    const auto* const kMatch = std::find(text, text + count, value);
    // C returns a mutable pointer even for a const input, like memchr.
    return kMatch == text + count ? nullptr : const_cast<wchar_t*>(kMatch);
}

int wmemcmp(const wchar_t* left, const wchar_t* right, std::size_t count) noexcept {
    const auto [first, second] = std::mismatch(left, left + count, right);
    if (first == left + count) {
        return 0;
    }
    return *first < *second ? -1 : 1;
}

}  // extern "C"
// NOLINTEND(readability-identifier-naming,misc-include-cleaner)
