#pragma once

#include <cassert>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "contract/hir/content.hpp"
#include "contract/type_info.hpp"
#include "tools/macro_template.hpp"
#include "tools/optional.hpp"

namespace contract::hir {

struct GlobalObject {
    object_type type;
    unsigned id = 0;

    // Constant bytes a global object is initialized with. Empty when the
    // object has no initializer and is zero-initialized.
    std::vector<uint8_t> initializer;

    constexpr static const Value::Kind obj_kind = Value::Kind::global;
};

struct Function {
    object_type type;
    unsigned id = 0;

    // refers to FunctionsData id
    unsigned function_id;

    constexpr static const Value::Kind obj_kind = Value::Kind::func;
};

struct Object {
    object_type type;
    unsigned id = 0;

    constexpr static const Value::Kind obj_kind = Value::Kind::obj;
};

struct Temporary {
    object_type type;
    unsigned id = 0;

    constexpr static const Value::Kind obj_kind = Value::Kind::tmp;
};

struct Constant {
    struct GlobalAddr {
        Value global;
    };

    object_type type;
    std::variant<uint64_t, std::string, GlobalAddr> value;
    unsigned id = 0;

    constexpr static const Value::Kind obj_kind = Value::Kind::cst;
};

class TranslationUnit {
  public:
    // stores Values to every allocated objects exists in Unit
    std::vector<
        std::variant<Object, Constant, Temporary, Function, GlobalObject>>
        content;

    // stores FunctionData for the functions.
    std::vector<FunctionData> functions;

    // map string names of global-resident objects to a Values
    // Value-type options:
    // - function:  associate name with function object
    // - object:    associate name with global variable
    helpers::string_map<Value> globals;

    // map string literals into a Values
    helpers::string_map<Value> strings;

    const TypeTable *type_table = nullptr;

    std::unique_ptr<CFG> make_cfg() const {
        auto cfg = std::make_unique<CFG>();
        for (auto &fn : functions) { cfg->add_function(fn); }
        return std::move(cfg);
    }

    template <typename ObjT> ObjT &get(Value id);
    template <typename ObjT> const ObjT &get(Value id) const;

    FunctionData &get_function(Value id);
    const FunctionData &get_function(Value id) const;

    const object_type &value_type(Value id) const;

    // same as value_type for direct Values;
    // value_type.pointee_type for indirect oves
    object_type denoted_type(Value id) const;

    template <typename ObjT> bool value_is(Value id) const;
    template <typename ObjT> Value add(ObjT &&o);

    void add_global(std::string_view name, Value val);
    bool is_global(std::string_view name) const;
    helpers::optional<Value> find_global(std::string_view name) const;
};

template <typename ObjT> ObjT &TranslationUnit::get(Value id) {
    id.check_is(ObjT::obj_kind, "unit::get: ");
    return std::get<ObjT>(content[id.id]);
}

template <typename ObjT> const ObjT &TranslationUnit::get(Value id) const {
    return const_cast<TranslationUnit &>(*this).get<ObjT>(id);
}

inline FunctionData &TranslationUnit::get_function(Value id) {
    id.check_is(Value::Kind::func, "unit::get_function: ");
    return functions[get<Function>(id).function_id];
}

inline const FunctionData &TranslationUnit::get_function(Value id) const {
    id.check_is(Value::Kind::func, "unit::get_function: ");
    return functions[get<Function>(id).function_id];
}

inline const object_type &TranslationUnit::value_type(Value id) const {
    return std::visit(
        [](const auto &ct) -> const object_type & { return ct.type; },
        content[id.id]
    );
}

inline object_type TranslationUnit::denoted_type(Value id) const {
    return value_type(id);
}

template <typename ObjT> bool TranslationUnit::value_is(Value id) const {
    return id.kind == ObjT::obj_kind && id.id < content.size()
        && std::holds_alternative<ObjT>(content[id.id]);
}

template <typename ObjT> Value TranslationUnit::add(ObjT &&o) {
    // if the object is function, new FunctionData entry must be created
    // also, add special constant address object for every function
    if constexpr (std::is_same_v<ObjT, Function>) {
        const unsigned function_id = functions.size();
        o.function_id = function_id;

        Value res(o.id = content.size(), ObjT::obj_kind);
        content.push_back(std::move(o));

        functions.emplace_back(
            FunctionData{
                .function_value = res,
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
        if (std::holds_alternative<std::string>(o.value)) {
            const std::string &val = std::get<std::string>(o.value);
            if (auto it = strings.find(val); it != strings.end())
                return it->second;
            strings.emplace(val, res);
        }
    }
    content.push_back(std::move(o));
    return res;
}

inline void TranslationUnit::add_global(std::string_view name, Value val) {
    DEBUG_ASSERT(globals.find(name) == globals.end());
    globals.emplace(name, val);
}

inline bool TranslationUnit::is_global(std::string_view name) const {
    return globals.find(name) != globals.end();
}

inline helpers::optional<Value>
TranslationUnit::find_global(std::string_view name) const {
    auto it = globals.find(name);
    if (it == globals.end()) return std::nullopt;
    return it->second;
}

}; // namespace contract::hir