#pragma once

#include <cstdint>
#include <optional>
#include <type_traits>
#include <variant>
#include <vector>

#include "tools/macro_template.hpp"

namespace contract::mir {

// Reference to any virtual register.
// SP and BP are identifiers of the special registers.
struct Reg {
    enum { SP, BP, VIRTUAL0 };
    unsigned id;

    // identifiers of the special registers occupy the range below this one,
    // so virtual registers are allocated after them
    static constexpr Reg virt(unsigned id = 0) noexcept {
        return {Reg::VIRTUAL0 + id};
    }

    // register storing stack top
    static constexpr Reg sp() { return {SP}; }

    // register storing base of current stack frame
    static constexpr Reg bp() { return {BP}; }

    constexpr bool is_virtual() const { return id >= VIRTUAL0; }

    constexpr bool operator==(Reg other) const { return id == other.id; }
    constexpr auto operator<=>(Reg other) const { return id <=> other.id; }
};

// Address of globally-resident symbol (linkage-time constant value)
struct SymbolAddr {
    unsigned id;
};

// Immediate value: a literal or the address of a symbol.
struct Imm {
    // a value the MIR computes with
    static Imm of(int64_t value) noexcept { return Imm{{value}}; }

    // the address of the symbol of the translation unit
    static Imm of_symbol(SymbolAddr symbol) noexcept { return Imm{{symbol}}; }

    template <typename T> T get() const {
        DEBUG_ASSERT(std::holds_alternative<T>(value));
        return std::get<T>(value);
    }
    template <typename T> T &get() {
        DEBUG_ASSERT(std::holds_alternative<T>(value));
        return std::get<T>(value);
    }
    template <typename T> bool is() const {
        return std::holds_alternative<T>(value);
    }

    std::variant<int64_t, SymbolAddr> value;
};

// A location in memory relative to a base address in a register.
// A zero-sized Mem cannot be dereferenced.
struct Mem {
    Reg base_ptr;
    int32_t offset;
    uint32_t size = 0;
};

// A destination: a register or a memory object.
using LVal = std::variant<Reg, Mem>;

// A source: a register, a memory object or an immediate.
using RVal = std::variant<Reg, Mem, Imm>;

// Size of a machine word, in bytes.
constexpr uint32_t word_size = 8;

// The category of an operand. It determines both the type of the field and the
// treatment the instruction gives the operand, so the operation definitions
// name only the category.
enum class access : uint8_t {
    value,           // a source: a register, an object or an immediate
    lvalue,          // a destination: a register or an object
    values,          // a sequence of sources
    optional_value,  // a source that may be absent
    optional_lvalue, // a destination that may be absent
    none,            // not an operand
};

template <access A> struct access_traits;

template <> struct access_traits<access::value> {
    using type = RVal;
};
template <> struct access_traits<access::lvalue> {
    using type = LVal;
};
template <> struct access_traits<access::values> {
    using type = std::vector<RVal>;
};
template <> struct access_traits<access::optional_value> {
    using type = std::optional<RVal>;
};
template <> struct access_traits<access::optional_lvalue> {
    using type = std::optional<LVal>;
};

// Role of a register the operand description walks over.
enum class role : uint8_t { use, def };

// reflect structure for passing the category of an operand to for_each_operand
template <access A> struct access_tag {
    static constexpr access value = A;
};

template <typename T> inline constexpr bool is_place_variant_v = false;
template <typename... Ts>
inline constexpr bool is_place_variant_v<std::variant<Ts...>> = true;

template <typename T> inline constexpr bool is_sequence_v = false;
template <typename T, typename A>
inline constexpr bool is_sequence_v<std::vector<T, A>> = true;

template <typename T> inline constexpr bool is_optional_v = false;
template <typename T>
inline constexpr bool is_optional_v<std::optional<T>> = true;

// Calls `fn(reg, role)` for every register operand `field` refers to.
template <access Acc, typename T, typename F>
void visit_field(const T &field, F &&fn) {
    if constexpr (Acc == access::none) {
        (void)field;
        (void)fn;
    } else if constexpr (std::is_same_v<T, Reg>) {
        fn(field, Acc == access::lvalue ? role::def : role::use);
    } else if constexpr (std::is_same_v<T, Mem>) {
        // the base is read; the offset and the size are not registers
        fn(field.base_ptr, role::use);
    } else if constexpr (is_place_variant_v<T>) {
        std::visit([&](const auto &v) { visit_field<Acc>(v, fn); }, field);
    } else if constexpr (is_sequence_v<T>) {
        for (const auto &v : field) visit_field<Acc>(v, fn);
    } else if constexpr (is_optional_v<T>) {
        if (field) visit_field<Acc>(*field, fn);
    } else {
        // not a register (unsigned, an enum, an immediate, ...)
        (void)field;
        (void)fn;
    }
}

// Describes an operand of an operation as a (type, name, category) triple.
// A category names the field type implicitly; a non-operand field carries its
// type explicitly and is not walked.
#define MIR_VALUE(name) \
    (mir::access_traits<mir::access::value>::type, name, access::value)
#define MIR_LVALUE(name) \
    (mir::access_traits<mir::access::lvalue>::type, name, access::lvalue)
#define MIR_VALUES(name) \
    (mir::access_traits<mir::access::values>::type, name, access::values)
#define MIR_OPTIONAL_VALUE(name)                            \
    (mir::access_traits<mir::access::optional_value>::type, \
     name,                                                  \
     access::optional_value)
#define MIR_OPTIONAL_LVALUE(name)                            \
    (mir::access_traits<mir::access::optional_lvalue>::type, \
     name,                                                   \
     access::optional_lvalue)
#define MIR_PLAIN(type, name) (type, name, access::none)

#define MIR_DECL(x)                    MIR_DECL_IMPL x
#define MIR_DECL_IMPL(type, name, ...) type name

#define MIR_VISIT(x)                    MIR_VISIT_IMPL x
#define MIR_VISIT_IMPL(type, name, acc) mir::visit_field<mir::acc>(name, fn)

#define MIR_OPERAND(x) MIR_OPERAND_IMPL x
#define MIR_OPERAND_IMPL(type, name, acc)            \
    do {                                             \
        if constexpr (mir::acc != mir::access::none) \
            fn(name, mir::access_tag<mir::acc>{});   \
    } while (false)

#define MIR_FIELDS(...)                                       \
    FOR_EACH_STMT(MIR_DECL, __VA_ARGS__)                      \
    template <typename F> void visit_operands(F &&fn) const { \
        (void)(FOR_EACH_CALL(MIR_VISIT, __VA_ARGS__));        \
    }                                                         \
    template <typename F> void for_each_operand(F &&fn) {     \
        FOR_EACH_STMT(MIR_OPERAND, __VA_ARGS__)               \
    }

#define MIR_OPERATION(name, ...) \
    struct name {                \
        MIR_FIELDS(__VA_ARGS__)  \
    };

}; // namespace contract::mir

namespace contract::mir::ops {

#define BINOP_FIELDS MIR_LVALUE(dst), MIR_VALUE(lhs), MIR_VALUE(rhs)
#define UNOP_FIELDS  MIR_LVALUE(dst), MIR_VALUE(src)

// clang-format off

MIR_OPERATION(Assign, MIR_LVALUE(dst), MIR_VALUE(src))

MIR_OPERATION(Add, BINOP_FIELDS)
MIR_OPERATION(Sub, BINOP_FIELDS)
MIR_OPERATION(Mul, BINOP_FIELDS)
MIR_OPERATION(Div, BINOP_FIELDS)
MIR_OPERATION(Mod, BINOP_FIELDS)
MIR_OPERATION(And, BINOP_FIELDS)
MIR_OPERATION(Or,  BINOP_FIELDS)
MIR_OPERATION(Xor, BINOP_FIELDS)
MIR_OPERATION(Shl, BINOP_FIELDS)
MIR_OPERATION(Shr, BINOP_FIELDS)

MIR_OPERATION(Neg, UNOP_FIELDS)
MIR_OPERATION(Not, UNOP_FIELDS)
MIR_OPERATION(Inv, UNOP_FIELDS)

struct Cmp {
    enum class Pred : uint8_t { eq, ne, lt, le, gt, ge };
    MIR_FIELDS(
        MIR_PLAIN(Pred, pred),
        MIR_LVALUE(dst),
        MIR_VALUE(lhs),
        MIR_VALUE(rhs)
    )
};

MIR_OPERATION(Label,  MIR_PLAIN(unsigned, id))
MIR_OPERATION(Jmp,    MIR_PLAIN(unsigned, label))
MIR_OPERATION(Branch, MIR_VALUE(cond), MIR_PLAIN(unsigned, label))

MIR_OPERATION(
    Call,
    MIR_VALUE(callee),
    MIR_VALUES(args),
    MIR_OPTIONAL_LVALUE(result)
)
MIR_OPERATION(Syscall, MIR_LVALUE(dst), MIR_VALUES(args))
MIR_OPERATION(Ret, MIR_OPTIONAL_VALUE(value))

MIR_OPERATION(MemCpy,  MIR_LVALUE(dst), MIR_LVALUE(src), MIR_VALUE(size))
MIR_OPERATION(MemMove, MIR_LVALUE(dst), MIR_LVALUE(src), MIR_VALUE(size))
MIR_OPERATION(MemSet,  MIR_LVALUE(dst), MIR_VALUE(value), MIR_VALUE(size))

// clang-format on

}; // namespace contract::mir::ops

#undef BINOP_FIELDS
#undef UNOP_FIELDS

#undef MIR_OPERATION
#undef MIR_FIELDS
#undef MIR_VISIT
#undef MIR_VISIT_IMPL
#undef MIR_OPERAND
#undef MIR_OPERAND_IMPL
#undef MIR_DECL
#undef MIR_DECL_IMPL
#undef MIR_PLAIN
#undef MIR_OPTIONAL_LVALUE
#undef MIR_OPTIONAL_VALUE
#undef MIR_VALUES
#undef MIR_LVALUE
#undef MIR_VALUE
