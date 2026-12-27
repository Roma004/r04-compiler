#include "contract/hir/optimize/algo/compact_content.hpp"

#include <limits>
#include <variant>
#include <vector>

#include "contract/hir/hir.hpp"
#include "contract/hir/optimize/detail/analysis.hpp"
#include "tools/macro_template.hpp"

namespace contract::hir::optimize {

bool CompactContent::compute_diff() {
    TranslationUnit &unit = ctx.unit;
    const size_t count = unit.content.size();
    if (count == 0) return false;

    std::vector<bool> live(count, false);
    auto mark_value = [&](Value v) {
        if (v.kind == Value::Kind::label) return;
        if (v.id < count) live[v.id] = true;
    };

    for (auto &[name, val] : unit.globals) {
        (void)name;
        mark_value(val);
    }
    for (const FunctionData &fn : unit.functions) {
        mark_value(fn.function_value);
        mark_value(fn.address);
        for (Value v : fn.params) mark_value(v);
        for (Value v : fn.locals) mark_value(v);
        for (const Operation &op : fn.get_ops())
            detail::for_each_operation_value(op, mark_value);
    }
    for (size_t i = 0; i < count; ++i) {
        if (std::holds_alternative<Function>(unit.content[i])) live[i] = true;
    }

    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < count; ++i) {
            if (!live[i]) continue;
            if (auto *cst = std::get_if<Constant>(&unit.content[i])) {
                if (auto *g = std::get_if<Constant::GlobalAddr>(&cst->value)) {
                    if (g->global.kind != Value::Kind::label
                        && g->global.id < count && !live[g->global.id]) {
                        live[g->global.id] = true;
                        changed = true;
                    }
                }
            }
        }
    }

    const unsigned dead_marker = std::numeric_limits<unsigned>::max();
    std::vector<unsigned> remap(count, dead_marker);
    std::vector<
        std::variant<Object, Constant, Temporary, Function, GlobalObject>>
        new_content;
    new_content.reserve(count);

    for (size_t i = 0; i < count; ++i) {
        if (!live[i]) continue;
        const unsigned new_id = static_cast<unsigned>(new_content.size());
        remap[i] = new_id;
        new_content.push_back(std::move(unit.content[i]));
        std::visit([&](auto &obj) { obj.id = new_id; }, new_content.back());
    }

    const bool content_changed = new_content.size() != count;

    auto remap_value = [&](Value v) {
        if (v.kind == Value::Kind::label) return v;
        DEBUG_ASSERT(v.id < count && remap[v.id] != dead_marker);
        v.id = remap[v.id];
        return v;
    };

    for (auto &c : new_content) {
        if (auto *cst = std::get_if<Constant>(&c)) {
            if (auto *g = std::get_if<Constant::GlobalAddr>(&cst->value))
                g->global = remap_value(g->global);
        }
    }

    for (FunctionData &fn : unit.functions) {
        fn.function_value = remap_value(fn.function_value);
        fn.address = remap_value(fn.address);
        for (Value &v : fn.params) v = remap_value(v);
        for (Value &v : fn.locals) v = remap_value(v);
        for (Operation &op : fn.ops)
            detail::for_each_operation_value(op, [&](Value &v) {
                v = remap_value(v);
            });
    }

    for (auto &[name, val] : unit.globals) {
        (void)name;
        val = remap_value(val);
    }

    for (auto it = unit.strings.begin(); it != unit.strings.end();) {
        Value v = it->second;
        if (v.kind == Value::Kind::label || v.id >= count || !live[v.id]) {
            it = unit.strings.erase(it);
            continue;
        }
        it->second = remap_value(v);
        ++it;
    }

    unit.content = std::move(new_content);
    return content_changed;
}

}; // namespace contract::hir::optimize
