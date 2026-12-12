/**
 * @file    print.hpp
 * @brief   Format-and-emit sugar over the base format engine.
 *
 * Print and Println are the C++-variadic face of FormatToBuf: they build
 * the type-erased argument array at compile time, which keeps the plain
 * struct calling convention that survives -m16. Only C variadic slots are
 * banned in that world — templates are not.
 *
 * @author  Charliechen114514
 * @date    2026-10-01
 * @version 0.2
 * @since   0.1.0
 * @ingroup kernel_boot
 * @copyright Copyright (c) 2026
 */

#pragma once

#include "cinux/format.hpp"

namespace cinux::print {

namespace detail {

/**
 * @brief         Wraps an integer argument for the format engine.
 *
 * @param[in]     value   Integer to carry.
 * @return        The wrapped argument.
 * @note          Every integral type funnels here; unsigned long long is
 *                the single viable numeric overload.
 * @warning       None
 * @throws        None
 * @since         0.1.0
 * @ingroup       kernel_boot
 */
constexpr base::format::Arg Argify(unsigned long long value) {
    return base::format::NumU(value);
}

/**
 * @brief         Wraps a string argument for the format engine.
 *
 * @param[in]     value   String to carry.
 * @return        The wrapped argument.
 * @note          None
 * @warning       None
 * @throws        None
 * @since         0.1.0
 * @ingroup       kernel_boot
 */
constexpr base::format::Arg Argify(const char* value) {
    return base::format::Str(value);
}

/**
 * @brief         Wraps a pointer argument for the format engine.
 *
 * @param[in]     value   Pointer to carry.
 * @return        The wrapped argument.
 * @note          None
 * @warning       None
 * @throws        None
 * @since         0.1.0
 * @ingroup       kernel_boot
 */
constexpr base::format::Arg Argify(const void* value) {
    return base::format::Ptr(value);
}

/// The target links its own console sink; only argument packing needs the template.
void EmitArgs(bool newline, const char* fmt, base::format::ArgsView args);

/**
 * @brief         Emits a formatted line through the base format engine.
 *
 * @param[in]     newline   Append a trailing newline when true.
 * @param[in]     fmt       printf-style format string.
 * @param[in]     args      Arguments to interpolate, one per specifier.
 * @note          None
 * @warning       None
 * @throws        None
 * @since         0.1.0
 * @ingroup       kernel_boot
 */
template <typename... Args>
void Emit(bool newline, const char* fmt, Args... args) {
    if constexpr (sizeof...(args) == 0) {
        EmitArgs(newline, fmt, {.data = nullptr, .count = 0});
    } else {
        const base::format::Arg kArgs[] = {Argify(args)...};
        EmitArgs(newline, fmt, base::format::ArgsView::of(kArgs));
    }
}

}  // namespace detail

/**
 * @brief         Writes a formatted string to the debug console.
 *
 * @param[in]     fmt     printf-style format string.
 * @param[in]     args    Arguments to interpolate.
 * @note          Output is truncated to fit the fixed stack buffer.
 * @warning       None
 * @throws        None
 * @since         0.1.0
 * @ingroup       kernel_boot
 */
template <typename... Args>
void Print(const char* fmt, Args... args) {
    detail::Emit(false, fmt, args...);
}

/**
 * @brief         Writes a formatted string plus a newline.
 *
 * @param[in]     fmt     printf-style format string.
 * @param[in]     args    Arguments to interpolate.
 * @note          Output is truncated to fit the fixed stack buffer.
 * @warning       None
 * @throws        None
 * @since         0.1.0
 * @ingroup       kernel_boot
 */
template <typename... Args>
void Println(const char* fmt, Args... args) {
    detail::Emit(true, fmt, args...);
}

}  // namespace cinux::print
