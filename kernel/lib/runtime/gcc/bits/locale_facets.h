#pragma once

#include_next <bits/locale_facets.h>

// The target provides the narrow numeric facets but no libc floating-point
// conversions. Declare the specializations in every stream TU, not only at
// their definitions in classic.cpp: devirtualization can otherwise inline
// the hosted bodies and call vsnprintf/strtod behind the kernel's back.
namespace std {
template <>
num_put<char>::iter_type num_put<char>::do_put(iter_type, ios_base&, char, double) const;
template <>
num_put<char>::iter_type num_put<char>::do_put(iter_type, ios_base&, char, long double) const;
template <>
num_get<char>::iter_type num_get<char>::do_get(iter_type, iter_type, ios_base&, ios_base::iostate&,
                                               float&) const;
template <>
num_get<char>::iter_type num_get<char>::do_get(iter_type, iter_type, ios_base&, ios_base::iostate&,
                                               double&) const;
template <>
num_get<char>::iter_type num_get<char>::do_get(iter_type, iter_type, ios_base&, ios_base::iostate&,
                                               long double&) const;
}  // namespace std
