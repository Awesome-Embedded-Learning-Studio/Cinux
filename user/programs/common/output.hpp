/**
 * @file    output.hpp
 * @brief   Output helpers private to the freestanding demo programs.
 * @author  Charliechen114514
 * @date    2026-12-12
 * @version 0.1
 * @since   0.1.0
 * @copyright Copyright (c) 2026
 */

#pragma once

namespace user {

/**
 * @brief     Write a NUL-terminated string without its terminator.
 * @param[in] text        String to write.
 * @param[in] descriptor  Output descriptor, defaulting to standard output.
 */
void Put(const char* text, unsigned long long descriptor = 1);

/**
 * @brief     Write an unsigned decimal integer to standard output.
 * @param[in] value  Integer to print.
 */
void PutUnsigned(unsigned long long value);

/**
 * @brief     Write a signed decimal integer to standard output.
 * @param[in] value  Integer to print.
 */
void PutSigned(long long value);

}  // namespace user
