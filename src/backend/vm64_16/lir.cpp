#include <array>
#include <cstdlib>
#include <format>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "backend/vm64_16/lir.hpp"

namespace backend::vm64_16::lir {

namespace {

using Labels = std::unordered_map<std::string, long>;

constexpr std::array<std::string_view, 16> REGISTER_NAMES = {
    "zero",
    "a1",
    "a2",
    "a3",
    "a4",
    "a5",
    "sp",
    "bp",
    "ra",
    "r9",
    "r10",
    "r11",
    "r12",
    "r13",
    "r14",
    "r15",
};

std::string register_name(const Reg &reg) {
    if (reg.id < REGISTER_NAMES.size())
        return std::string(REGISTER_NAMES[reg.id]);
    return std::format("v{}", reg.id);
}

std::string symbol_operand(const Symbol &symbol) {
    switch (symbol.part) {
    case Symbol::Part::Full: return symbol.name;
    case Symbol::Part::Hi: return std::format("symbol_ptr_hi({})", symbol.name);
    case Symbol::Part::Lo: return std::format("symbol_ptr_lo({})", symbol.name);
    }
    return symbol.name;
}

std::string immediate_repr(const Imm &imm) {
    if (const auto *integer = std::get_if<int64_t>(&imm.value))
        return std::format("{}", *integer);
    return symbol_operand(std::get<Symbol>(imm.value));
}

std::string field_repr(const Reg &reg) { return register_name(reg); }

std::string field_repr(const Mem &mem) {
    if (mem.offset == 0) return std::format("[{}]", register_name(mem.base));
    return std::format(
        "[{}{}{}]",
        register_name(mem.base),
        mem.offset < 0 ? "-" : "+",
        std::abs(mem.offset)
    );
}

std::string field_repr(const Imm &imm) { return immediate_repr(imm); }

std::string field_repr(const Label &label) { return label.name; }

std::string field_repr(const std::string &name) { return name; }

template <typename T> constexpr bool is_store_operation() {
    return std::is_same_v<T, ops::Sb> || std::is_same_v<T, ops::Sh>
        || std::is_same_v<T, ops::Sw> || std::is_same_v<T, ops::Sd>;
}

template <typename Op> std::string operation_repr(const Op &op) {
    std::string result(op.mnemonic);
    bool first = true;
    op.visit_fields([&](const auto &field) {
        result += first ? "\t" : ", ";
        result += field_repr(field);
        first = false;
    });
    return result;
}

template <typename Op>
void write_regular(
    std::ostream &out, const Op &op, const Labels &labels, long position
) {
    std::vector<std::string> args;
    op.visit_fields([&](const auto &field) {
        using U = std::decay_t<decltype(field)>;
        if constexpr (std::is_same_v<U, Reg>) {
            args.push_back(register_name(field));
        } else if constexpr (std::is_same_v<U, Mem>) {
            args.push_back(register_name(field.base));
            args.push_back(std::to_string(field.offset));
        } else if constexpr (std::is_same_v<U, Imm>) {
            args.push_back(immediate_repr(field));
        } else if constexpr (std::is_same_v<U, Label>) {
            const long target = labels.at(field.name);
            args.push_back(std::to_string((target - position) * 8));
        } else {
            args.push_back(field);
        }
    });

    out << "    ins(" << Op::mnemonic;
    for (const std::string &arg : args) out << ", " << arg;
    out << ")\n";
}

} // namespace

std::string Instruction::repr() const {
    return std::visit(
        [](const auto &op) -> std::string {
            using T = std::decay_t<decltype(op)>;
            if constexpr (std::is_same_v<T, ops::Label>)
                return std::format("L{}:", op.name);
            else return operation_repr(op);
        },
        val
    );
}

std::string Function::repr() const {
    std::string result = std::format("<{}>: frame={}", name, frame_size);
    for (const Instruction &instruction : ops)
        result += "\n  " + instruction.repr();
    return result;
}

void write_function(std::ostream &out, const Function &function) {
    Labels labels;
    long position = 0;
    for (const Instruction &instruction : function.ops) {
        if (const auto *label = std::get_if<ops::Label>(&instruction.val)) {
            labels.emplace(label->name, position);
            continue;
        }
        ++position;
    }

    position = 0;
    out << "\nFUNCTION(" << function.name << ") {\n";
    for (const Instruction &instruction : function.ops) {
        if (const auto *label = std::get_if<ops::Label>(&instruction.val)) {
            out << "    // label " << label->name << "\n";
            continue;
        }

        if (!instruction.note.empty())
            out << "    // " << instruction.note << "\n";

        std::visit(
            [&](const auto &op) {
                using T = std::decay_t<decltype(op)>;
                if constexpr (std::is_same_v<T, ops::Jump>) {
                    const long target = labels.at(op.target.name);
                    out << "    ins(jal, zero, " << (target - position) * 8
                        << ")\n";
                } else if constexpr (std::is_same_v<T, ops::Call>) {
                    out << "    ins(jalr, ra, " << register_name(op.target)
                        << ", 0)\n";
                } else if constexpr (std::is_same_v<T, ops::Ret>) {
                    out << "    ins(jalr, zero, ra, 0)\n";
                } else if constexpr (std::is_same_v<T, ops::Label>) {
                    // labels are handled above
                } else if constexpr (is_store_operation<T>()) {
                    out << "    ins(" << T::mnemonic << ", "
                        << register_name(op.dst.base) << ", "
                        << register_name(op.src) << ", " << op.dst.offset
                        << ")\n";
                } else {
                    write_regular(out, op, labels, position);
                }
            },
            instruction.val
        );
        ++position;
    }
    out << "};\n";
}

} // namespace backend::vm64_16::lir
