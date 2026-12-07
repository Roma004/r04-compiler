#pragma once

#include "tools/macro_template.hpp"

#include <cstdint>
#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace contract::hir {

// typed reference to the HIR object
struct Value {
    enum class Kind : uint8_t { object, constant, label, function };
    unsigned id = 0;
    Kind kind = Kind::object;
    bool is_direct = true;

    static Value obj(unsigned i, bool is_direct) {
        return {i, Kind::object, is_direct};
    }
    static Value cst(unsigned i) { return {i, Kind::constant}; }
    static Value lbl(unsigned i) { return {i, Kind::label}; }
    static Value fn(unsigned i) { return {i, Kind::function}; }

    // An object is identified by the id alone: the kind is determined by the
    // content the id indexes, and `is_direct` only tells whether the same
    // object is reached through a pointer. An indirect reference therefore
    // shares the identity of the pointer it is built from.
    constexpr bool operator==(const Value &other) const noexcept {
        return id == other.id;
    }

    void check_is(Kind k, std::string_view top_msg) const {
        static auto strkind = [](Kind kind) -> std::string {
            switch (kind) {
            case Kind::constant: return "constant";
            case Kind::label: return "label";
            case Kind::function: return "function";
            case Kind::object: return "object";
            default: return std::format("<invalid kind {}>", (uint8_t)kind);
            }
        };
        DEBUG_ASSERT_FORMAT(
            k == kind,
            "{} expexted {}-value, got {}-value",
            top_msg,
            strkind(kind),
            strkind(k)
        );
    }
};

} // namespace contract::hir

template <> struct std::hash<contract::hir::Value> {
    size_t operator()(const contract::hir::Value &p) const {
        return hash<unsigned>{}(p.id);
    }
};

template <> struct std::formatter<contract::hir::Value, char> {
    constexpr auto parse(std::format_parse_context &ctx) { return ctx.begin(); }

    template <typename Ctx>
    auto format(const contract::hir::Value &v, Ctx &ctx) const {
        const char *prefix = "o";
        const char *dir_prefix = "*";
        switch (v.kind) {
        case contract::hir::Value::Kind::object: prefix = "o"; break;
        case contract::hir::Value::Kind::constant: prefix = "c"; break;
        case contract::hir::Value::Kind::label: prefix = "L"; break;
        case contract::hir::Value::Kind::function: prefix = "f"; break;
        }
        if (v.is_direct) dir_prefix = "";
        return std::format_to(ctx.out(), "{}{}{}", dir_prefix, prefix, v.id);
    }
};

namespace contract::hir {

inline std::string join_values(const std::vector<Value> &vals) {
    std::string s;
    for (std::size_t i = 0; i < vals.size(); ++i) {
        if (i) s += ", ";
        s += std::format("{}", vals[i]);
    }
    return s;
}

} // namespace contract::hir