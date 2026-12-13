/**
 * @file    test_result.cpp
 * @brief   Behaviour tests for Result<T>, Result<void>, ErrorString() and Own.
 *
 * @author  Charliechen114514
 * @date    2026-09-25
 * @version 0.1
 * @since   0.1.0
 * @ingroup base_result
 */

#include <cinux/own.hpp>
#include <cinux/result.hpp>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "framework.hpp"
#include "test_assert.hpp"

using cinux::base::ErrorString;
using cinux::base::KernelError;
using cinux::base::MakeOwn;
using cinux::base::MakeOwnArray;
using cinux::base::Own;
using cinux::base::Result;
using cinux::test::RunAll;

namespace {

struct Tracked {
    int* destroyed = nullptr;

    ~Tracked() {
        if (destroyed != nullptr) {
            ++*destroyed;
        }
    }
};

static_assert(std::string_view(ErrorString(KernelError::kOk)) == "Ok");
static_assert(!std::is_copy_constructible_v<Own<int>>);
static_assert(!std::is_copy_assignable_v<Own<int[]>>);
static_assert(!std::is_copy_constructible_v<Result<Own<int>>>);
static_assert(!std::is_copy_assignable_v<Result<Own<int>>>);
static_assert(std::is_nothrow_move_constructible_v<Result<Own<int>>>);
static_assert(std::is_nothrow_move_assignable_v<Result<Own<int>>>);

TEST("result: error_string covers all entries") {
    ASSERT_STREQ(ErrorString(KernelError::kOk), "Ok");
    ASSERT_STREQ(ErrorString(KernelError::kOutOfMemory), "OutOfMemory");
    ASSERT_STREQ(ErrorString(KernelError::kInvalidArgument), "InvalidArgument");
    ASSERT_STREQ(ErrorString(KernelError::kNotFound), "NotFound");
    ASSERT_STREQ(ErrorString(KernelError::kIOError), "IOError");
    ASSERT_STREQ(ErrorString(KernelError::kWouldBlock), "WouldBlock");
}

TEST("result: success path") {
    const Result<int> kProbe = 42;
    ASSERT_TRUE(kProbe.ok());
    ASSERT_TRUE(static_cast<bool>(kProbe));
    ASSERT_EQ(kProbe.value(), 42);
    ASSERT_EQ(*kProbe, 42);
    ASSERT_EQ(kProbe.error(), KernelError::kOk);
}

TEST("result: error path") {
    const Result<int> kProbe = KernelError::kNotFound;
    ASSERT_FALSE(kProbe.ok());
    ASSERT_FALSE(static_cast<bool>(kProbe));
    ASSERT_EQ(kProbe.error(), KernelError::kNotFound);
}

TEST("result: void specialization success") {
    const Result<void> kProbe{};
    ASSERT_TRUE(kProbe.ok());
    ASSERT_EQ(kProbe.error(), KernelError::kOk);
}

TEST("result: void specialization error") {
    const Result<void> kProbe = KernelError::kInvalidArgument;
    ASSERT_FALSE(kProbe.ok());
    ASSERT_EQ(kProbe.error(), KernelError::kInvalidArgument);
}

TEST("result: copy preserves both paths") {
    const Result<std::string> kSource = std::string("hello");
    const Result<std::string> kCopy   =  // NOLINT(performance-unnecessary-copy-initialization)
        kSource;
    ASSERT_TRUE(kCopy.ok());
    ASSERT_TRUE(*kCopy == "hello");

    const Result<std::string> kErrorCase = KernelError::kIOError;
    const Result<std::string> kErrorCopy =  // NOLINT(performance-unnecessary-copy-initialization)
        kErrorCase;
    ASSERT_FALSE(kErrorCopy.ok());
    ASSERT_EQ(kErrorCopy.error(), kErrorCase.error());
}

TEST("result: move transfers ownership") {
    Result<std::string>       source = std::string("payload");
    const Result<std::string> kMoved = std::move(source);
    ASSERT_TRUE(kMoved.ok());
    ASSERT_TRUE(*kMoved == "payload");
}

TEST("result: assignment switches between values and errors") {
    Result<std::string> probe = std::string("first");
    probe                     = std::string("second");
    ASSERT_TRUE(probe.ok());
    ASSERT_TRUE(*probe == "second");

    probe = KernelError::kIOError;
    ASSERT_FALSE(probe.ok());
    ASSERT_EQ(probe.error(), KernelError::kIOError);

    const Result<std::string> kSource = std::string("third");
    probe                             = kSource;
    static_assert(std::is_same_v<decltype(kSource.value()), const std::string&>);
    static_assert(std::is_same_v<decltype(probe.value()), std::string&>);
    probe->clear();
    ASSERT_TRUE((*probe).empty());
    ASSERT_TRUE(kSource.value() == "third");
    ASSERT_EQ(probe.error(), KernelError::kOk);
}

TEST("result: a move-only payload is destroyed exactly once") {
    int destroyed = 0;
    {
        Result<Own<Tracked>> source = MakeOwn<Tracked>(&destroyed);
        auto                 moved  = std::move(source);
        Result<Own<Tracked>> target = KernelError::kNotFound;
        target                      = std::move(moved);
        ASSERT_TRUE(target->holds());
        ASSERT_EQ(target.value()->destroyed, &destroyed);
        ASSERT_EQ(destroyed, 0);

        target = KernelError::kIOError;
        ASSERT_EQ(destroyed, 1);
        target = MakeOwn<Tracked>(&destroyed);
        ASSERT_EQ(destroyed, 1);
    }
    ASSERT_EQ(destroyed, 2);
}

TEST("result: arrow reaches members") {
    struct Point {
        int x;
        int y;
    };
    const Result<Point> kPoint = Point{.x = 3, .y = 4};
    ASSERT_EQ(kPoint->x, 3);
    ASSERT_EQ(kPoint->y, 4);
}

TEST("result: custom error enum") {
    enum class ProbeError : std::uint8_t {
        kNope = 0,
        kOk   = 7,
    };
    const Result<int, ProbeError> kProbe = ProbeError::kNope;
    ASSERT_FALSE(kProbe.ok());
    ASSERT_EQ(kProbe.error(), ProbeError::kNope);

    const Result<int, ProbeError> kValue = 0;
    ASSERT_EQ(kValue.error(), ProbeError::kOk);
    static_assert(Result<void, ProbeError>{}.error() == ProbeError::kOk);
}

TEST("result: a failure-only enum does not need kOk") {
    enum class ParseError : std::uint8_t {
        kTooShort,
    };
    const Result<int, ParseError> kValue = 3;
    ASSERT_EQ(*kValue, 3);
    const Result<int, ParseError> kFailure = ParseError::kTooShort;
    ASSERT_FALSE(kFailure.ok());
    ASSERT_EQ(kFailure.error(), ParseError::kTooShort);

    constexpr Result<void, ParseError> kSuccess{};
    constexpr Result<void, ParseError> kError = ParseError::kTooShort;
    static_assert(kSuccess.ok());
    static_assert(!kError && kError.error() == ParseError::kTooShort);
}

TEST("own: move replaces the previous object and release transfers it without deletion") {
    int destroyed = 0;
    {
        auto source = MakeOwn<Tracked>(&destroyed);
        auto target = MakeOwn<Tracked>(&destroyed);
        target      = std::move(source);
        // NOLINTNEXTLINE(bugprone-use-after-move, clang-analyzer-cplusplus.Move) must be empty
        ASSERT_FALSE(source.holds());
        ASSERT_EQ(destroyed, 1);

        const Own kOwner(target.release());
        ASSERT_NULL(target.get());
        ASSERT_EQ(kOwner->destroyed, &destroyed);
        ASSERT_EQ(&*kOwner, kOwner.get());
        ASSERT_EQ(destroyed, 1);
    }
    ASSERT_EQ(destroyed, 2);
}

TEST("own: array reset destroys every element and const owners can index") {
    int  destroyed     = 0;
    auto array         = MakeOwnArray<Tracked>(2);
    array[0].destroyed = &destroyed;
    array[1].destroyed = &destroyed;
    Own<Tracked[]> moved(std::move(array));
    // NOLINTNEXTLINE(bugprone-use-after-move, clang-analyzer-cplusplus.Move) must be empty
    ASSERT_FALSE(array.holds());
    ASSERT_EQ(destroyed, 0);
    moved.reset();
    ASSERT_FALSE(moved.holds());
    ASSERT_EQ(destroyed, 2);

    const auto kNumbers = MakeOwnArray<int>(2);
    ASSERT_EQ(kNumbers[0], 0);
    kNumbers[1] = 42;
    ASSERT_EQ(kNumbers.get()[1], 42);
}

}  // namespace

int main() {
    return RunAll();
}
