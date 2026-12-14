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
    enum class Kind : uint8_t { obj, cst, tmp, func, label, global };
    constexpr const static inline uint16_t no_version = -1;

    unsigned id = 0;
    uint16_t version = no_version;
    Kind kind = Kind::tmp;

    Value() = default;
    Value(unsigned i, uint16_t ver, Kind k) noexcept :
        id(i), version(ver), kind(k) {}
    Value(unsigned i, Kind k) noexcept : id(i), kind(k) {}

    static Value obj(unsigned i, uint16_t version = no_version) {
        return {i, version, Kind::obj};
    }
    static Value cst(unsigned i) { return {i, no_version, Kind::cst}; }
    static Value tmp(unsigned i, uint16_t version = no_version) {
        return {i, version, Kind::tmp};
    }
    static Value fn(unsigned i) { return {i, no_version, Kind::func}; }
    static Value label(unsigned i) { return {i, no_version, Kind::label}; }
    static Value global(unsigned i) { return {i, no_version, Kind::global}; }

    // An object is identified by the id alone: the kind is determined by the
    // content the id indexes, and `is_direct` only tells whether the same
    // object is reached through a pointer. An indirect reference therefore
    // shares the identity of the pointer it is built from.
    constexpr bool operator==(const Value &other) const noexcept {
        return id == other.id;
    }

    static std::string strkind(Kind kind) {
        switch (kind) {
        case Kind::cst: return "constant";
        case Kind::label: return "label";
        case Kind::func: return "function";
        case Kind::obj: return "object";
        case Kind::global: return "global";
        case Kind::tmp: return "temporary";
        default: return std::format("<invalid kind {}>", (uint8_t)kind);
        }
    };

    void check_is(Kind k, std::string_view top_msg) const {
        DEBUG_ASSERT_FORMAT(
            k == kind,
            "{} expexted {}-value, got {}-value",
            top_msg,
            strkind(kind),
            strkind(k)
        );
    }

    std::string repr() const {
        switch (kind) {
        case Kind::obj:
            if (version == no_version) return "o" + std::to_string(id);
            return "o" + std::to_string(id) + "_" + std::to_string(version);
        case Kind::cst: return "c" + std::to_string(id);
        case Kind::tmp:
            if (version == no_version) return "t" + std::to_string(id);
            return "t" + std::to_string(id) + "_" + std::to_string(version);
        case Kind::func: return "f" + std::to_string(id);
        case Kind::label: return "L" + std::to_string(id);
        case Kind::global: return "g" + std::to_string(id);
        }
        return "???";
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
        return std::format_to(ctx.out(), "{}", v.repr());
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