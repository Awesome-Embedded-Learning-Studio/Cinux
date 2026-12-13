#include <cstddef>
#include <string>

// libstdc++ leaves this overlap path as an extern template even in C++23.
// Instantiate its implementation from the target headers, not an entire
// string class (whose stream and locale overloads are not kernel services).
template void std::basic_string<char>::_M_replace_cold(char*, std::size_t, const char*, std::size_t,
                                                       std::size_t);
template void std::basic_string<wchar_t>::_M_replace_cold(wchar_t*, std::size_t, const wchar_t*,
                                                          std::size_t, std::size_t);
