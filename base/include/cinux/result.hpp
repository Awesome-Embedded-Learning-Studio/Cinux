/**
 * @file    result.hpp
 * @brief   Checked access to a value or an error — Result<T> and Result<void>.
 *
 * A return value or error code converts directly to a Result. KernelError
 * is the default, but callers may supply a subsystem-specific error enum.
 * Reading a missing value terminates through the assertion hook.
 *
 * @author  Charliechen114514
 * @date    2026-09-25
 * @version 0.1
 * @since   0.1.0
 * @ingroup base_result
 */

#pragma once

#include <cinux/assert.hpp>
#include <cstdint>
#include <expected>
#include <utility>

namespace cinux::base {

/**
 * @brief   Common error codes shared by the base layer.
 *
 * Eleven entries after the fs floor arrived; kCount is a sentinel used by
 * ErrorString() to keep its name table in sync at compile time.
 */
enum class KernelError : std::uint8_t {
    kOk = 0,             ///< No error.
    kTooManyOpenFiles,   ///< The descriptor resource limit was reached.
    kOutOfMemory,        ///< Allocation failed.
    kInvalidArgument,    ///< Caller passed an unusable argument.
    kNotFound,           ///< Looked-up object does not exist.
    kIOError,            ///< Device or transport failure.
    kWouldBlock,         ///< Operation would block in non-blocking mode.
    kAlreadyExists,      ///< Creation hit an existing name.
    kNotADirectory,      ///< A path component used as a directory is a file.
    kIsADirectory,       ///< A file-only operation met a directory.
    kDirectoryNotEmpty,  ///< Removal met a directory still holding entries.
    kNotSupported,       ///< The backend refuses this operation for now.
    kInterrupted,        ///< A signal arrived before any progress.
    kBrokenPipe,         ///< The connection's own direction already closed.
    kNotConnected,       ///< The operation needs a connected socket first.
    kConnectionRefused,  ///< The peer refused the open.
    kConnectionReset,    ///< The peer reset the connection.
    kTimedOut,           ///< The deadline passed before the wait ended.
    kNotExecutable,      ///< A program image whose shape cannot be seated.
    kSymlinkLoop,        ///< Path resolution exceeded its symbolic-link budget.

    kPermissionDenied,       ///< DAC or directory search permission denied.
    kOperationNotPermitted,  ///< Caller does not own the metadata being changed.
    kCount,  ///< Sentinel: number of real entries. Never returned.
};

/**
 * @brief         Maps an error code to its name.
 *
 * @param[in]     error   Error code to name.
 * @return        NUL-terminated name of the entry, "Unknown" for values
 *                outside the enum range.
 * @note          Table lookup by underlying value; a static_assert pins the
 *                table length to kCount so adding an enum entry without a
 *                table row fails to compile.
 * @warning       None
 * @throws        None
 * @since         0.1.0
 * @ingroup       base_result
 */
constexpr const char* ErrorString(KernelError error) {
    constexpr const char* kNames[] = {
        "Ok",
        "TooManyOpenFiles",
        "OutOfMemory",
        "InvalidArgument",
        "NotFound",
        "IOError",
        "WouldBlock",
        "AlreadyExists",
        "NotADirectory",
        "IsADirectory",
        "DirectoryNotEmpty",
        "NotSupported",
        "Interrupted",
        "BrokenPipe",
        "NotConnected",
        "ConnectionRefused",
        "ConnectionReset",
        "TimedOut",
        "NotExecutable",
        "SymlinkLoop",
        "PermissionDenied",
        "OperationNotPermitted",
    };
    static_assert(sizeof(kNames) / sizeof(kNames[0]) == std::to_underlying(KernelError::kCount));

    const auto kIndex = std::to_underlying(error);
    return kIndex < std::to_underlying(KernelError::kCount) ? kNames[kIndex] : "Unknown";
}

namespace detail {

/// A failure-only enum has no code to return for a successful operation.
template <typename RawResult, typename ErrorType>
constexpr ErrorType ResultError(const std::expected<RawResult, ErrorType>& stored) {
    if (!stored.has_value()) {
        return stored.error();
    }
    if constexpr (requires { ErrorType::kOk; }) {
        return ErrorType::kOk;
    } else {
        safety::AssertionFailed("Result::error() called on success without a kOk code");
    }
}

}  // namespace detail

/**
 * @brief   Holds either a value or an error without allocating storage.
 *
 * std::expected manages the active member and follows the value type's
 * copy and move support. Access goes through the Cinux assertion hook.
 *
 * @tparam  RawResult   Value type stored on success.
 * @tparam  ErrorType   Error enum, defaults to KernelError.
 */
template <typename RawResult, typename ErrorType = KernelError>
class [[nodiscard("Dont throw away the Result, check it!")]] Result {
public:
    /**
     * @brief         Success path — construct with a value.
     *
     * @param[in]     value   Value to store.
     * @note          None
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    // NOLINTNEXTLINE(google-explicit-constructor, misc-explicit-constructor)
    Result(RawResult value) : stored_(std::in_place, std::move(value)) {}

    /**
     * @brief         Error path — construct with an error code.
     *
     * @param[in]     error   Error code to store.
     * @note          None
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    // NOLINTNEXTLINE(google-explicit-constructor, misc-explicit-constructor)
    constexpr Result(ErrorType error) : stored_(std::unexpect, error) {}

    /**
     * @brief         Reports whether this object holds a value.
     *
     * @return        true when a value is stored.
     * @note          None
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    [[nodiscard]] constexpr bool ok() const { return stored_.has_value(); }

    /**
     * @brief         Explicit bool conversion — true when ok().
     *
     * @return        true when a value is stored.
     * @note          None
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    constexpr explicit operator bool() const { return ok(); }

    /**
     * @brief         Accesses the stored value.
     *
     * @return        Reference to the stored value.
     * @note          Terminates through the assertion hook when !ok():
     *                taking a value without checking fails loudly instead
     *                of propagating garbage deeper into the call chain.
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    RawResult& value() {
        safety::Check(ok(), "Result::value() called on error");
        return *stored_;
    }

    /**
     * @brief         Accesses the stored value (const overload).
     *
     * @return        Const reference to the stored value.
     * @note          Terminates through the assertion hook when !ok().
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    [[nodiscard]] const RawResult& value() const {
        safety::Check(ok(), "Result::value() called on error");
        return *stored_;
    }

    /**
     * @brief         Dereferences to the stored value.
     *
     * @return        Reference to the stored value.
     * @note          Same failure semantics as value().
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    RawResult& operator*() { return value(); }

    /**
     * @brief         Dereferences to the stored value (const overload).
     *
     * @return        Const reference to the stored value.
     * @note          Same failure semantics as value().
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    const RawResult& operator*() const { return value(); }

    /**
     * @brief         Member access into the stored value.
     *
     * @return        Pointer to the stored value.
     * @note          Same failure semantics as value().
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    RawResult* operator->() { return &value(); }

    /**
     * @brief         Member access into the stored value (const overload).
     *
     * @return        Const pointer to the stored value.
     * @note          Same failure semantics as value().
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    const RawResult* operator->() const { return &value(); }

    /**
     * @brief         Reads the stored error code.
     *
     * @return        The stored error, or ErrorType::kOk on success.
     * @note          If ErrorType has no kOk, calling error() on success
     *                terminates through the assertion hook.
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    [[nodiscard]] constexpr ErrorType error() const { return detail::ResultError(stored_); }

private:
    std::expected<RawResult, ErrorType> stored_;
};

/**
 * @brief   Specialization for operations that can fail but return nothing.
 *
 * @tparam  ErrorType   Error enum; defaults to KernelError.
 */
template <typename ErrorType>
class [[nodiscard("Dont throw away the Result, check it!")]] Result<void, ErrorType> {
public:
    /**
     * @brief         Success path.
     * @note          None
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    constexpr Result() = default;

    /**
     * @brief         Error path — construct with an error code.
     *
     * @param[in]     error   Error code to store.
     * @note          None
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    // NOLINTNEXTLINE(google-explicit-constructor, misc-explicit-constructor)
    constexpr Result(ErrorType error) : stored_(std::unexpect, error) {}

    /**
     * @brief         Reports whether this object represents success.
     *
     * @return        true on success.
     * @note          None
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    [[nodiscard]] constexpr bool ok() const { return stored_.has_value(); }

    /**
     * @brief         Explicit bool conversion — true on success.
     *
     * @return        true on success.
     * @note          None
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    constexpr explicit operator bool() const { return ok(); }

    /**
     * @brief         Reads the stored error code.
     *
     * @return        The stored error, or ErrorType::kOk on success.
     * @note          If ErrorType has no kOk, calling error() on success
     *                terminates through the assertion hook.
     * @warning       None
     * @throws        None
     * @since         0.1.0
     * @ingroup       base_result
     */
    [[nodiscard]] constexpr ErrorType error() const { return detail::ResultError(stored_); }

private:
    std::expected<void, ErrorType> stored_;
};

}  // namespace cinux::base
