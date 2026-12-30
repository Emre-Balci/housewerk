/// @file expected.hpp
/// @brief Expected<T>: a value or a Status, for values that own heap data.
///
/// takt::Result<T> requires a T that copies without throwing, which std::string and std::vector do not. Expected<T>
/// moves its value instead: it needs a T that default-constructs and moves without throwing (strings, vectors and
/// maps of them do). Use takt::Result for plain values and Expected for owning ones.

#ifndef HOUSE_PLATFORM_EXPECTED_HPP
#define HOUSE_PLATFORM_EXPECTED_HPP

#include <type_traits>
#include <utility>

#include "takt/core/assert.hpp"
#include "takt/core/status.hpp"

namespace house {

template <typename T>
class [[nodiscard]] Expected final {
    static_assert(std::is_nothrow_default_constructible_v<T>, "T must be nothrow default-constructible");
    static_assert(std::is_nothrow_move_constructible_v<T>, "T must be nothrow move-constructible");
    static_assert(std::is_nothrow_move_assignable_v<T>, "T must be nothrow move-assignable");

public:
    [[nodiscard]] static Expected success(T value) noexcept {
        return Expected{std::move(value), takt::Status::kOk};
    }

    /// @pre status != Status::kOk
    [[nodiscard]] static Expected failure(const takt::Status status) noexcept {
        TAKT_ASSERT(status != takt::Status::kOk);
        return Expected{T{}, status};
    }

    [[nodiscard]] bool has_value() const noexcept {
        return status_ == takt::Status::kOk;
    }

    [[nodiscard]] takt::Status status() const noexcept {
        return status_;
    }

    /// @pre has_value()
    [[nodiscard]] const T& value() const noexcept {
        TAKT_ASSERT(has_value());
        return value_;
    }

    /// Moves the value out; the Expected keeps an empty T. @pre has_value()
    [[nodiscard]] T take() noexcept {
        TAKT_ASSERT(has_value());
        return std::move(value_);
    }

private:
    Expected(T value, const takt::Status status) noexcept : value_{std::move(value)}, status_{status} {}

    T value_;
    takt::Status status_;
};

}  // namespace house

#endif  // HOUSE_PLATFORM_EXPECTED_HPP
