// Intentionally re-includable, like GCC's feature-selection header. This
// target supplies integer charconv, not the optional floating converters.
// Do not advertise the full feature or dispatch <format> to those overloads.
// The installed compiler still supplies all declarations and algorithms.
#include_next <bits/version.h>
#undef __glibcxx_to_chars
#undef __cpp_lib_to_chars
