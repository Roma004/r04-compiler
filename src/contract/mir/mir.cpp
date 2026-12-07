#include "contract/mir/mir.hpp"
#include "contract/mir/operations.hpp"

#include <algorithm>
#include <format>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

namespace contract::mir {

template <typename T> std::string repr_arg(const T &place) {
    if constexpr (std::is_same_v<T, Reg>) {
        switch (place.id) {
        case Reg::SP: return "sp";
        case Reg::BP: return "bp";
        default: return std::format("v{}", place.id);
        }
    } else if constexpr (std::is_same_v<T, SymbolAddr>) {
        return std::format("sym{}", place.id);
    } else if constexpr (std::is_same_v<T, Mem>) {
        std::string addr;
        if (place.offset == 0) {
            addr = std::format("[{}]", repr_arg(place.base_ptr));
        } else if (place.offset < 0) {
            addr =
                std::format("[{}-{}]", repr_arg(place.base_ptr), -place.offset);
        } else {
            addr =
                std::format("[{}+{}]", repr_arg(place.base_ptr), place.offset);
        }
        if (place.size == 0) return addr;
        return std::format("{}:{}", addr, place.size);
    } else if constexpr (std::is_same_v<T, Imm>) {
        return std::visit(
            [](const auto &value) -> std::string {
                using V = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<V, int64_t>)
                    return std::format("{}", value);
                else return std::format("sym{}", value.id);
            },
            place.value
        );
    } else {
        return std::visit(
            [](const auto &v) -> std::string { return repr_arg(v); }, place
        );
    }
}

template <typename T> std::string args_repr(const std::vector<T> &args) {
    std::string result;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i) result += ", ";
        result += repr_arg(args[i]);
    }
    return result;
}

template <typename T> constexpr bool is_binary() {
    return std::is_same_v<T, ops::Add> || std::is_same_v<T, ops::Sub>
        || std::is_same_v<T, ops::Mul> || std::is_same_v<T, ops::Div>
        || std::is_same_v<T, ops::Mod> || std::is_same_v<T, ops::And>
        || std::is_same_v<T, ops::Or> || std::is_same_v<T, ops::Xor>
        || std::is_same_v<T, ops::Shl> || std::is_same_v<T, ops::Shr>;
}

template <typename T> constexpr bool is_unary() {
    return std::is_same_v<T, ops::Neg> || std::is_same_v<T, ops::Not>
        || std::is_same_v<T, ops::Inv>;
}

template <typename T> constexpr std::string_view alu_op_repr() {
    if constexpr (std::is_same_v<T, ops::Add>) return "add";
    else if constexpr (std::is_same_v<T, ops::Sub>) return "sub";
    else if constexpr (std::is_same_v<T, ops::Mul>) return "mul";
    else if constexpr (std::is_same_v<T, ops::Div>) return "div";
    else if constexpr (std::is_same_v<T, ops::Mod>) return "mod";
    else if constexpr (std::is_same_v<T, ops::And>) return "and";
    else if constexpr (std::is_same_v<T, ops::Or>) return "or";
    else if constexpr (std::is_same_v<T, ops::Xor>) return "xor";
    else if constexpr (std::is_same_v<T, ops::Shl>) return "shl";
    else if constexpr (std::is_same_v<T, ops::Shr>) return "shr";
    else if constexpr (std::is_same_v<T, ops::Neg>) return "neg";
    else if constexpr (std::is_same_v<T, ops::Not>) return "not";
    else if constexpr (std::is_same_v<T, ops::Inv>) return "inv";
    else return "???";
}

std::string Instruction::repr() const {
    return std::visit(
        [](const auto &o) -> std::string {
            using T = std::decay_t<decltype(o)>;
            if constexpr (is_binary<T>()) {
                return std::format(
                    "{}\t{}, {}, {}",
                    alu_op_repr<T>(),
                    repr_arg(o.dst),
                    repr_arg(o.lhs),
                    repr_arg(o.rhs)
                );
            } else if constexpr (is_unary<T>()) {
                return std::format(
                    "{} {}, {}",
                    alu_op_repr<T>(),
                    repr_arg(o.dst),
                    repr_arg(o.src)
                );
            } else if constexpr (std::is_same_v<T, ops::Cmp>) {
                const char *pred = "??";
                switch (o.pred) {
                case ops::Cmp::Pred::eq: pred = "eq"; break;
                case ops::Cmp::Pred::ne: pred = "ne"; break;
                case ops::Cmp::Pred::lt: pred = "lt"; break;
                case ops::Cmp::Pred::le: pred = "le"; break;
                case ops::Cmp::Pred::gt: pred = "gt"; break;
                case ops::Cmp::Pred::ge: pred = "ge"; break;
                }
                return std::format(
                    "cmp.{}\t{}, {}, {}",
                    pred,
                    repr_arg(o.dst),
                    repr_arg(o.lhs),
                    repr_arg(o.rhs)
                );
            } else if constexpr (std::is_same_v<T, ops::Assign>) {
                return std::format(
                    "assign\t{}, {}", repr_arg(o.dst), repr_arg(o.src)
                );
            } else if constexpr (std::is_same_v<T, ops::MemCpy>) {
                return std::format(
                    "memcpy\t{}, {}, {}",
                    repr_arg(o.dst),
                    repr_arg(o.src),
                    repr_arg(o.size)
                );
            } else if constexpr (std::is_same_v<T, ops::MemMove>) {
                return std::format(
                    "memmove\t{}, {}, {}",
                    repr_arg(o.dst),
                    repr_arg(o.src),
                    repr_arg(o.size)
                );
            } else if constexpr (std::is_same_v<T, ops::MemSet>) {
                return std::format(
                    "memset\t{}, {}, {}",
                    repr_arg(o.dst),
                    repr_arg(o.value),
                    repr_arg(o.size)
                );
            } else if constexpr (std::is_same_v<T, ops::Label>) {
                return std::format("L{}:", o.id);
            } else if constexpr (std::is_same_v<T, ops::Jmp>) {
                return std::format("jmp\tL{}", o.label);
            } else if constexpr (std::is_same_v<T, ops::Branch>) {
                return std::format("br\t{}, L{}", repr_arg(o.cond), o.label);
            } else if constexpr (std::is_same_v<T, ops::Call>) {
                if (o.result)
                    return std::format(
                        "call\t{}({}) -> {}",
                        repr_arg(o.callee),
                        args_repr(o.args),
                        repr_arg(*o.result)
                    );
                return std::format(
                    "call\t{}({})", repr_arg(o.callee), args_repr(o.args)
                );
            } else if constexpr (std::is_same_v<T, ops::Ret>) {
                if (o.value) return std::format("ret\t{}", repr_arg(*o.value));
                return std::string("ret");
            } else if constexpr (std::is_same_v<T, ops::Syscall>) {
                return std::format(
                    "syscall\t{} -> {}", args_repr(o.args), repr_arg(o.dst)
                );
            } else {
                return std::string("<?>");
            }
        },
        val
    );
}

std::vector<Reg> Function::collect_used_registers() const {
    std::vector<Reg> res;
    auto visit = [&res](Reg reg, role) {
        if (reg.is_virtual()) {
            auto it = std::lower_bound(res.begin(), res.end(), reg);
            if (it != res.end() && *it == reg) return;
            res.insert(it, reg);
        }
    };

    for (const mir::Param &param : params)
        mir::visit_field<mir::access::lvalue>(param.value, visit);
    for (const mir::Instruction &instr : ops) instr.visit_operands(visit);

    return res;
}

std::string Function::repr() const {
    std::string param_list;
    for (std::size_t i = 0; i < params.size(); ++i) {
        if (i) param_list += ", ";
        param_list +=
            std::format("{}:{}", repr_arg(params[i].value), params[i].size);
    }

    std::string result = std::format(
        "<{}>: locals={} ret={} params=[{}]",
        name,
        locals_size,
        ret_size,
        param_list
    );
    for (const Instruction &op : ops) result += "\n  " + op.repr();

    return result;
}

}; // namespace contract::mir
