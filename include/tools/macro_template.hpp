#pragma once

#ifdef NDEBUG
#define DEBUG_MODE false
#else
#define DEBUG_MODE true
#endif

#include <concepts>
#include <format>
#include <string>
#include <unordered_map>
#include <vector>

#include <cpptrace/cpptrace.hpp>

#define HAS_NOEXCEPT_COPY(T)    std::is_nothrow_copy_constructible_v<T>
#define HAS_NOEXCEPT_MOVE(T)    std::is_nothrow_move_constructible_v<T>
#define HAS_NOEXCEPT_SWAP(T)    std::is_nothrow_swappable_v<T>
#define HAS_NOEXCEPT_DESTROY(T) std::is_nothrow_move_constructible_v<T>

#define FOR_EACH_ONE(pref, suf, name) pref##name##suf

#define TYPEOF(asd) std::decay_t<decltype(asd)>

#define UNWRAP_CALL(...) __VA_ARGS__
#define UNWRAP(args)     UNWRAP_CALL args

// clang-format off
#define FE_1(P, S, x)      FOR_EACH_ONE(P, S, x)
#define FE_2(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_1 (P, S, __VA_ARGS__)
#define FE_3(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_2 (P, S, __VA_ARGS__)
#define FE_4(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_3 (P, S, __VA_ARGS__)
#define FE_5(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_4 (P, S, __VA_ARGS__)
#define FE_6(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_5 (P, S, __VA_ARGS__)
#define FE_7(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_6 (P, S, __VA_ARGS__)
#define FE_8(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_7 (P, S, __VA_ARGS__)
#define FE_9(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_8 (P, S, __VA_ARGS__)
#define FE_10(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_9 (P, S, __VA_ARGS__)
#define FE_11(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_10(P, S, __VA_ARGS__)
#define FE_12(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_11(P, S, __VA_ARGS__)
#define FE_13(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_12(P, S, __VA_ARGS__)
#define FE_14(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_13(P, S, __VA_ARGS__)
#define FE_15(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_14(P, S, __VA_ARGS__)
#define FE_16(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_15(P, S, __VA_ARGS__)
#define FE_17(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_16(P, S, __VA_ARGS__)
#define FE_18(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_17(P, S, __VA_ARGS__)
#define FE_19(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_18(P, S, __VA_ARGS__)
#define FE_20(P, S, x, ...) FOR_EACH_ONE(P, S, x), FE_19(P, S, __VA_ARGS__)

#define FC_1(fn, x)      fn(x)
#define FC_2(fn, x, ...) fn(x), FC_1 (fn, __VA_ARGS__)
#define FC_3(fn, x, ...) fn(x), FC_2 (fn, __VA_ARGS__)
#define FC_4(fn, x, ...) fn(x), FC_3 (fn, __VA_ARGS__)
#define FC_5(fn, x, ...) fn(x), FC_4 (fn, __VA_ARGS__)
#define FC_6(fn, x, ...) fn(x), FC_5 (fn, __VA_ARGS__)
#define FC_7(fn, x, ...) fn(x), FC_6 (fn, __VA_ARGS__)
#define FC_8(fn, x, ...) fn(x), FC_7 (fn, __VA_ARGS__)
#define FC_9(fn, x, ...) fn(x), FC_8 (fn, __VA_ARGS__)
#define FC_10(fn, x, ...) fn(x), FC_9 (fn, __VA_ARGS__)
#define FC_11(fn, x, ...) fn(x), FC_10(fn, __VA_ARGS__)
#define FC_12(fn, x, ...) fn(x), FC_11(fn, __VA_ARGS__)
#define FC_13(fn, x, ...) fn(x), FC_12(fn, __VA_ARGS__)
#define FC_14(fn, x, ...) fn(x), FC_13(fn, __VA_ARGS__)
#define FC_15(fn, x, ...) fn(x), FC_14(fn, __VA_ARGS__)
#define FC_16(fn, x, ...) fn(x), FC_15(fn, __VA_ARGS__)
#define FC_17(fn, x, ...) fn(x), FC_16(fn, __VA_ARGS__)
#define FC_18(fn, x, ...) fn(x), FC_17(fn, __VA_ARGS__)
#define FC_19(fn, x, ...) fn(x), FC_18(fn, __VA_ARGS__)
#define FC_20(fn, x, ...) fn(x), FC_19(fn, __VA_ARGS__)

#define FS_1(fn, x)       fn(x);
#define FS_2(fn, x, ...)  fn(x); FS_1 (fn, __VA_ARGS__)
#define FS_3(fn, x, ...)  fn(x); FS_2 (fn, __VA_ARGS__)
#define FS_4(fn, x, ...)  fn(x); FS_3 (fn, __VA_ARGS__)
#define FS_5(fn, x, ...)  fn(x); FS_4 (fn, __VA_ARGS__)
#define FS_6(fn, x, ...)  fn(x); FS_5 (fn, __VA_ARGS__)
#define FS_7(fn, x, ...)  fn(x); FS_6 (fn, __VA_ARGS__)
#define FS_8(fn, x, ...)  fn(x); FS_7 (fn, __VA_ARGS__)
#define FS_9(fn, x, ...)  fn(x); FS_8 (fn, __VA_ARGS__)
#define FS_10(fn, x, ...) fn(x); FS_9 (fn, __VA_ARGS__)
#define FS_11(fn, x, ...) fn(x); FS_10(fn, __VA_ARGS__)
#define FS_12(fn, x, ...) fn(x); FS_11(fn, __VA_ARGS__)
#define FS_13(fn, x, ...) fn(x); FS_12(fn, __VA_ARGS__)
#define FS_14(fn, x, ...) fn(x); FS_13(fn, __VA_ARGS__)
#define FS_15(fn, x, ...) fn(x); FS_14(fn, __VA_ARGS__)
#define FS_16(fn, x, ...) fn(x); FS_15(fn, __VA_ARGS__)
#define FS_17(fn, x, ...) fn(x); FS_16(fn, __VA_ARGS__)
#define FS_18(fn, x, ...) fn(x); FS_17(fn, __VA_ARGS__)
#define FS_19(fn, x, ...) fn(x); FS_18(fn, __VA_ARGS__)
#define FS_20(fn, x, ...) fn(x); FS_19(fn, __VA_ARGS__)

#define NARG(...)                               \
    NARG_(                                      \
        __VA_ARGS__,                            \
        20, 19, 18, 17, 16, 15, 14, 13, 12, 11, \
        10,  9,  8,  7,  6,  5,  4,  3,  2,  1  \
    )

#define NARG_(                                        \
    _1,   _2,  _3,  _4,  _5,  _6,  _7,  _8,  _9, _10, \
    _11, _12, _13, _14, _15, _16, _17, _18, _19, _20, \
    N, ...                                            \
) N
// clang-format on

#define CAT(a, b)  CAT_(a, b)
#define CAT_(a, b) a##b

#define FOR_EACH(pref, suf, ...) \
    CAT(FE_, NARG(__VA_ARGS__))(pref, suf, __VA_ARGS__)

#define FOR_EACH_CALL(fn, ...) CAT(FC_, NARG(__VA_ARGS__))(fn, __VA_ARGS__)
#define FOR_EACH_STMT(fn, ...) CAT(FS_, NARG(__VA_ARGS__))(fn, __VA_ARGS__)

#ifdef NDEBUG
#define DEBUG_ASSERT(cond)          ((void)0)
#define DEBUG_ASSERT_MSG(cond, msg) ((void)0)
#else
#define DEBUG_ASSERT(cond)                                \
    do {                                                  \
        if (!(cond)) {                                    \
            throw helpers::assertion_error(               \
                std::string("Assertion failed: ") + #cond \
            );                                            \
        }                                                 \
    } while (false)
#define DEBUG_ASSERT_FORMAT(cond, msg, ...)                         \
    do {                                                            \
        if (!(cond)) {                                              \
            throw helpers::assertion_error(                         \
                std::string("Assertion failed: ") + #cond           \
                + " with message: " + std::format(msg, __VA_ARGS__) \
            );                                                      \
        }                                                           \
    } while (false)
#endif

namespace helpers {

class assertion_error : public cpptrace::logic_error {
  public:
    explicit assertion_error(const std::string &msg) :
        cpptrace::logic_error(const_cast<std::string &&>(msg)) {}
};

using std::to_string;

template <typename T>
concept Repersentable = requires(const T &obj) {
    { obj.repr() } -> std::convertible_to<std::string>;
};

template <typename T>
concept Stringifiable = requires(const T &obj) {
    { to_string(obj) } -> std::convertible_to<std::string>;
};

using DOTList = std::vector<std::pair<std::string, std::string>>;

template <typename T, typename Conv>
concept DOTConverter = requires(const Conv &c, const T &val) {
    { c(val) } -> std::convertible_to<DOTList>;
};

inline std::string dot_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + s.size() / 8);
    for (char c : s) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '<': out += "\\<"; break;
        case '>': out += "\\>"; break;
        default: out += c; break;
        }
    }
    return out;
}

// Escape a string for an HTML-like DOT label (see the "html" key in
// `helpers::dot_attrs`).
inline std::string dot_html_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c; break;
        }
    }
    return out;
}

struct StringHash {
    using is_transparent = void;

    size_t operator()(std::string_view sv) const noexcept {
        return std::hash<std::string_view>{}(sv);
    }
};

template <typename ValueT>
using string_map =
    std::unordered_map<std::string, ValueT, StringHash, std::equal_to<>>;

inline std::string to_lower_str(std::string_view sv) {
    std::string out(sv);
    for (auto &c : out) c = std::tolower(c);
    return out;
}

/**
 * @brief Range over the objects the stored iterators point to
 *
 * `to_dot` requires a view of nodes and edges themselves (it takes their
 * addresses and calls `source()`/`target()` on edges), while the CFG keeps
 * vectors of iterators, so the iterators are dereferenced by this adaptor.
 */
template <typename Container> struct indirect_range {
    Container container;

    struct iterator {
        typename Container::const_iterator it;

        auto &operator*() const { return **it; }
        auto *operator->() const { return &**it; }

        iterator &operator++() {
            ++it;
            return *this;
        }

        iterator operator++(int) {
            iterator copy = *this;
            ++it;
            return copy;
        }

        bool operator==(const iterator &other) const { return it == other.it; }
        bool operator!=(const iterator &other) const { return it != other.it; }
    };

    iterator begin() const { return {container.begin()}; }
    iterator end() const { return {container.end()}; }
};

} // namespace helpers

namespace std {

template <helpers::Repersentable T>
struct formatter<T, char> : formatter<string, char> {
    template <typename Ctx> auto format(const T &v, Ctx &ctx) const {
        return formatter<string, char>::format(std::string(v.repr()), ctx);
    }
};

} // namespace std
