#pragma once

#include <optional>
#include <utility>

namespace helpers {

template <typename T> class optional : public std::optional<T> {
  public:
    using std::optional<T>::optional;
    using std::optional<T>::operator=;

    constexpr T &value() & {
        DEBUG_ASSERT(this->has_value());
        return **this;
    }

    constexpr const T &value() const & {
        DEBUG_ASSERT(this->has_value());
        return **this;
    }

    constexpr T &&value() && {
        DEBUG_ASSERT(this->has_value());
        return *std::move(*this);
    }

    constexpr const T &&value() const && {
        DEBUG_ASSERT(this->has_value());
        return *std::move(*this);
    }
};

template <typename T, typename U>
constexpr bool operator==(const optional<T> &a, const optional<U> &b) {
    return static_cast<const std::optional<T> &>(a)
        == static_cast<const std::optional<U> &>(b);
}

template <typename T, typename U>
constexpr auto operator<=>(const optional<T> &a, const optional<U> &b) {
    return static_cast<const std::optional<T> &>(a)
       <=> static_cast<const std::optional<U> &>(b);
}

// vs произвольное значение U (не optional, не nullopt_t)
template <typename T, typename U>
    requires(
        !std::is_same_v<std::decay_t<U>, std::nullopt_t>
        && !std::is_same_v<std::decay_t<U>, optional<T>>
    )
constexpr bool operator==(const optional<T> &a, const U &b) {
    return static_cast<const std::optional<T> &>(a) == b;
}

template <typename T, typename U>
    requires(
        !std::is_same_v<std::decay_t<U>, std::nullopt_t>
        && !std::is_same_v<std::decay_t<U>, optional<T>>
    )
constexpr auto operator<=>(const optional<T> &a, const U &b) {
    return static_cast<const std::optional<T> &>(a) <=> b;
}

// vs nullopt_t
template <typename T>
constexpr bool operator==(const optional<T> &a, std::nullopt_t b) {
    return static_cast<const std::optional<T> &>(a) == b;
}

template <typename T>
constexpr auto operator<=>(const optional<T> &a, std::nullopt_t b) {
    return static_cast<const std::optional<T> &>(a) <=> b;
}

} // namespace helpers