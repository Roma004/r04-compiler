#pragma once

#include <cassert>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

#include "contract/hir/operations.hpp"
#include "contract/type_info.hpp"
#include "tools/macro_template.hpp"
#include "tools/optional.hpp"

namespace contract::hir {

struct Object {
    object_type type;
    unsigned id = 0;

    constexpr static const Value::Kind obj_kind = Value::Kind::object;
};

struct Constant {
    struct GlobalAddr {
        Value global;
    };

    object_type type;
    std::variant<uint64_t, std::string, GlobalAddr> value;
    unsigned id = 0;

    constexpr static const Value::Kind obj_kind = Value::Kind::constant;
};

struct Function {
    object_type type;
    unsigned id = 0;
    unsigned function_id;

    constexpr static const Value::Kind obj_kind = Value::Kind::function;
};

// clang-format off
using OpVariant = std::variant<
    ops::Add, ops::Sub, ops::Mul, ops::Div, ops::Mod,
    ops::And, ops::Or, ops::Xor, ops::Shl, ops::Shr,

    ops::Neg, ops::Not, ops::Inv,

    ops::Eq, ops::Ne, ops::Lt, ops::Le, ops::Gt, ops::Ge,

    ops::Const,
    ops::Assign,
    ops::AddrOf,
    ops::ElemPtr,
    ops::FieldPtr,
    ops::Cast,
    ops::Label,
    ops::Jump,
    ops::Branch,
    ops::Call,
    ops::Return,
    ops::Syscall>;
// clang-format on

struct Operation {
    OpVariant op;

    void check(std::string_view top, const TranslationUnit &unit);

    std::string repr() const {
        return std::visit([](const auto &o) { return o.repr(); }, op);
    }
};

struct FunctionData {
    std::string name;
    object_type return_type;
    std::vector<Value> params;
    std::vector<Value> locals;
    std::vector<Operation> ops;
    Value address; // constant
    unsigned id = 0;

    std::string repr() const {
        std::string result = '<' + name + ">:\n";
        for (std::size_t i = 0; i < ops.size(); ++i) {
            if (i) result += '\n';
            result += "  " + ops[i].repr();
        }
        return result;
    }
};

class TranslationUnit {
  public:
    std::vector<std::variant<Object, Constant, Function>> content;
    std::vector<FunctionData> functions;

    helpers::string_map<Value> globals;
    std::unordered_map<uint64_t, Value> constants;
    const TypeTable *type_table = nullptr;

    template <typename ObjT> ObjT &get(Value id) {
        id.check_is(ObjT::obj_kind, "unit::get: ");
        return std::get<ObjT>(content[id.id]);
    }

    template <typename ObjT> const ObjT &get(Value id) const {
        return const_cast<TranslationUnit &>(*this).get<ObjT>(id);
    }

    FunctionData &get_function(Value id) {
        id.check_is(Value::Kind::function, "unit::get_function: ");
        return functions[get<Function>(id).function_id];
    }

    const object_type &value_type(Value id) const {
        return std::visit(
            [](const auto &ct) -> const object_type & { return ct.type; },
            content[id.id]
        );
    }

    // same as value_type for direct Values;
    // value_type.pointee_type for indirect oves
    object_type denoted_type(Value id) const {
        const object_type &type = value_type(id);
        return id.is_direct ? type : type.pointee_type(*type_table);
    }

    template <typename ObjT> bool value_is(Value id) const {
        return id.kind == ObjT::obj_kind;
    }

    template <typename ObjT> Value add(ObjT &&o) {
        // if the object is function, new FunctionData entry must be created
        // also, add special constant address object for every function
        if constexpr (std::is_same_v<ObjT, Function>) {
            const unsigned function_id = functions.size();
            o.function_id = function_id;

            Value res(o.id = content.size(), ObjT::obj_kind);
            content.push_back(std::move(o));

            functions.emplace_back(
                FunctionData{
                    .address = add<Constant>({
                        .type = type_table->get("uint64_t").make_type(),
                        .value = Constant::GlobalAddr{.global = res},
                    }),
                    .id = function_id,
                }
            );
            return res;
        }

        Value res(o.id = content.size(), ObjT::obj_kind);

        // for a constnt objects some caching implemented. Value of constant is
        // caches, if it has the same value and type (const is ignored)
        if constexpr (std::is_same_v<ObjT, Constant>) {
            if (std::holds_alternative<uint64_t>(o.value)) {
                uint64_t val = std::get<uint64_t>(o.value);
                auto it = constants.find(val);
                if (it != constants.end()
                    && check::types_equal(
                        get<Constant>(it->second).type, o.type
                    ))
                    return it->second;
                constants.emplace(val, res);
            }
        }
        content.push_back(std::move(o));
        return res;
    }

    void add_global(std::string_view name, Value val) {
        DEBUG_ASSERT(globals.find(name) == globals.end());
        globals.emplace(name, val);
    }

    bool is_global(std::string_view name) const {
        return globals.find(name) != globals.end();
    }

    helpers::optional<Value> find_global(std::string_view name) const {
        auto it = globals.find(name);
        if (it == globals.end()) return std::nullopt;
        return it->second;
    }
};

}; // namespace contract::hir