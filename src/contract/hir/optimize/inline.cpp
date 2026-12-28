#include "contract/hir/optimize/algo/inline.hpp"

#include "contract/hir/hir.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "contract/hir/optimize/detail/analysis.hpp"
#include "tools/scc.hpp"

namespace contract::hir::optimize {

namespace {

using detail::key_of;
using detail::ssa_key;
using detail::ssa_key_hash;

struct DirectCall {
    unsigned position = 0;
    unsigned callee = 0;
};

struct InlinePlan {
    bool valid = false;
    bool is_void = false;
    std::size_t return_count = 0;
    std::size_t replacement_size = 0;
    std::size_t growth = 0;
};

std::unordered_map<unsigned, unsigned>
index_functions_by_value(const TranslationUnit &unit) {
    std::unordered_map<unsigned, unsigned> result;
    result.reserve(unit.functions.size());
    for (unsigned i = 0; i < unit.functions.size(); ++i) {
        result.emplace(unit.functions[i].function_value.id, i);
    }
    return result;
}

std::vector<DirectCall> collect_direct_calls(
    const FunctionData &fn,
    const std::unordered_map<unsigned, unsigned> &function_by_value
) {
    std::unordered_map<ssa_key, unsigned, ssa_key_hash> direct_targets;

    for (const Operation &op : fn.get_ops()) {
        if (!op.is<ops::PtrTo>()) continue;
        const auto &ptrto = op.get<ops::PtrTo>();
        if (ptrto.src.kind != Value::Kind::func) continue;
        direct_targets.emplace(key_of(ptrto.dst), ptrto.src.id);
    }

    std::vector<DirectCall> calls;
    const auto &ops = fn.get_ops();
    for (unsigned pos = 0; pos < ops.size(); ++pos) {
        if (!ops[pos].is<ops::Call>()) continue;
        const auto &call = ops[pos].get<ops::Call>();
        const auto target = direct_targets.find(key_of(call.fn));
        if (target == direct_targets.end()) continue;

        const auto callee = function_by_value.find(target->second);
        if (callee == function_by_value.end()) continue;
        calls.push_back({pos, callee->second});
    }

    return calls;
}

std::unordered_set<unsigned> collect_address_taken_functions(
    const TranslationUnit &unit,
    const std::unordered_map<unsigned, unsigned> &function_by_value
) {
    std::unordered_set<unsigned> result;

    for (const FunctionData &fn : unit.functions) {
        std::unordered_map<ssa_key, unsigned, ssa_key_hash> ptrto_targets;
        std::unordered_map<ssa_key, std::size_t, ssa_key_hash> reads;
        std::unordered_map<ssa_key, std::size_t, ssa_key_hash> call_fn_reads;

        auto record_read = [&](const Value &v, bool is_call_fn = false) {
            if (v.kind == Value::Kind::label) return;
            const ssa_key key = key_of(v);
            ++reads[key];
            if (is_call_fn) ++call_fn_reads[key];
        };

        for (const Operation &op : fn.get_ops()) {
            if (op.is<ops::PtrTo>()) {
                const auto &ptrto = op.get<ops::PtrTo>();
                if (ptrto.src.kind == Value::Kind::func) {
                    ptrto_targets.emplace(key_of(ptrto.dst), ptrto.src.id);
                } else {
                    record_read(ptrto.src);
                }
                continue;
            }

            if (op.is<ops::Call>()) {
                const auto &call = op.get<ops::Call>();
                record_read(call.fn, true);
                for (const Value &arg : call.varargs) record_read(arg);
                continue;
            }

            detail::for_each_read_value(op, [&](const Value &v) {
                record_read(v);
                if (v.kind == Value::Kind::func) {
                    if (auto it = function_by_value.find(v.id);
                        it != function_by_value.end()) {
                        result.insert(it->second);
                    }
                }
            });
        }

        for (const auto &[ptr_key, function_value_id] : ptrto_targets) {
            const auto fn_index = function_by_value.find(function_value_id);
            if (fn_index == function_by_value.end()) continue;

            const auto total_it = reads.find(ptr_key);
            const std::size_t total =
                total_it == reads.end() ? 0 : total_it->second;
            const auto call_it = call_fn_reads.find(ptr_key);
            const std::size_t as_callee =
                call_it == call_fn_reads.end() ? 0 : call_it->second;

            // A pointer that is only read as the immediate target of direct
            // calls is not escaping.  Any other read (or a call through a
            // second path) makes the function address-taken.
            if (total > as_callee) result.insert(fn_index->second);
        }
    }

    return result;
}

InlinePlan make_inline_plan(
    const TranslationUnit &unit,
    const FunctionData &callee,
    const ops::Call &call
) {
    InlinePlan plan;
    if (callee.ops.empty()) return plan;
    if (call.varargs.size() != callee.params.size()) return plan;
    if (unit.type_table == nullptr) return plan;

    plan.is_void = callee.return_type.is_void(*unit.type_table);

    for (const Operation &op : callee.ops) {
        if (!op.is<ops::Return>()) continue;
        ++plan.return_count;
        if (!plan.is_void && op.get<ops::Return>().varargs.empty()) return plan;
    }
    if (!plan.is_void && plan.return_count == 0) return plan;

    std::unordered_set<unsigned> param_ids;
    param_ids.reserve(callee.params.size());
    for (Value param : callee.params) param_ids.insert(param.id);

    std::size_t emitted = callee.params.size();
    for (const Operation &op : callee.ops) {
        if (op.is<ops::Object>()
            && param_ids.contains(op.get<ops::Object>().obj.id)) {
            continue;
        }
        if (op.is<ops::Return>()) {
            emitted += plan.is_void ? 1 : 2;
            continue;
        }
        ++emitted;
    }

    // Continuation label and, for multiple returns, the result phi.
    ++emitted;
    if (!plan.is_void && plan.return_count > 1) ++emitted;

    plan.replacement_size = emitted;
    plan.growth = emitted > 0 ? emitted - 1 : 0;
    plan.valid = true;
    return plan;
}

struct BuiltInline {
    std::vector<Operation> ops;
    Value result;
};

struct InlineBuilder {
    TranslationUnit &unit;
    FunctionData &caller;
    FunctionData &callee;
    const ops::Call &call;
    const InlinePlan &plan;

    std::unordered_map<unsigned, Value> value_map;
    std::unordered_map<unsigned, unsigned> label_map;
    unsigned next_label = 0;

    Value fresh_value(Value original) {
        if (original.kind == Value::Kind::obj) {
            Value fresh = unit.add<hir::Object>({
                .type = unit.value_type(original),
            });
            caller.locals.push_back(fresh);
            return fresh;
        }
        if (original.kind == Value::Kind::tmp) {
            Value fresh = unit.add<hir::Temporary>({
                .type = unit.value_type(original),
            });
            caller.locals.push_back(fresh);
            return fresh;
        }
        return original;
    }

    Value map_value(Value v) {
        switch (v.kind) {
        case Value::Kind::obj:
        case Value::Kind::tmp: {
            auto it = value_map.find(v.id);
            if (it == value_map.end()) {
                Value base = fresh_value(v);
                it = value_map.emplace(v.id, base).first;
            }
            return Value{it->second.id, v.version, v.kind};
        }
        case Value::Kind::label: {
            auto [it, inserted] = label_map.emplace(v.id, next_label);
            if (inserted) ++next_label;
            return Value::label(it->second);
        }
        default: return v;
        }
    }

    unsigned find_next_label(const FunctionData &fn) const {
        unsigned result = 0;
        for (const Operation &op : fn.get_ops()) {
            detail::for_each_operation_value(op, [&](const Value &v) {
                if (v.kind == Value::Kind::label && v.id >= result)
                    result = v.id + 1;
            });
        }
        return result;
    }

    BuiltInline build() {
        next_label = find_next_label(caller);
        const Value continuation = Value::label(next_label++);

        std::vector<Operation> out;
        out.reserve(plan.replacement_size);

        // Parameters are by-value locals of the inlined body.  Copy every
        // actual argument into a fresh object so taking its address or
        // assigning to it inside the callee cannot touch the caller's input.
        std::unordered_set<unsigned> param_ids;
        param_ids.reserve(callee.params.size());
        for (std::size_t i = 0; i < callee.params.size(); ++i) {
            Value param = callee.params[i];
            param_ids.insert(param.id);
            Value dst = map_value(param);
            out.push_back(
                Operation{
                    ops::Assign{.dst = dst, .src = call.varargs[i]},
                }
            );
        }

        Value result_base;
        if (!plan.is_void) { result_base = fresh_value(call.dst); }

        std::vector<Value> returned;
        unsigned return_version = 0;
        for (const Operation &source : callee.ops) {
            if (source.is<ops::Object>()
                && param_ids.contains(source.get<ops::Object>().obj.id)) {
                continue;
            }

            if (source.is<ops::Return>()) {
                const auto &ret = source.get<ops::Return>();
                if (!plan.is_void) {
                    Value ret_value = ret.varargs.empty()
                                        ? Value::tmp(0)
                                        : map_value(ret.varargs[0]);
                    ++return_version;
                    Value dst{
                        result_base.id,
                        static_cast<uint16_t>(return_version),
                        result_base.kind,
                    };
                    out.push_back(
                        Operation{
                            ops::Assign{.dst = dst, .src = ret_value},
                        }
                    );
                    returned.push_back(dst);
                }
                out.push_back(
                    Operation{
                        ops::Jump{.label = continuation},
                    }
                );
                continue;
            }

            Operation copy = source;
            detail::for_each_operation_value(copy, [&](Value &v) {
                v = map_value(v);
            });
            out.push_back(std::move(copy));
        }

        out.push_back(Operation{ops::Label{.label = continuation}});

        BuiltInline result;
        if (!plan.is_void) {
            if (returned.size() == 1) {
                result.result = returned.front();
            } else {
                Value phi_dst{
                    result_base.id,
                    static_cast<uint16_t>(returned.size() + 1),
                    result_base.kind,
                };
                ops::Phi phi;
                phi.dst = phi_dst;
                phi.varargs = returned;
                out.push_back(Operation{std::move(phi)});
                result.result = phi_dst;
            }
        }
        result.ops = std::move(out);
        return result;
    }
};

bool inline_at(
    OptimizeContext &ctx,
    FunctionData &caller,
    FunctionData &callee,
    unsigned position
) {
    TranslationUnit &unit = ctx.unit;
    const ops::Call &call = caller.ops[position].get<ops::Call>();
    InlinePlan plan = make_inline_plan(unit, callee, call);
    if (!plan.valid) return false;

    InlineBuilder builder{
        .unit = unit,
        .caller = caller,
        .callee = callee,
        .call = call,
        .plan = plan,
    };
    BuiltInline built = builder.build();

    const Value call_dst = call.dst;

    // The call itself is deleted and the inlined sequence is inserted in its
    // place.  Operations that consume the call result are rewritten through
    // replacements in the same diff.
    ctx.diff.delete_ops(position, position + 1);
    ctx.diff.insert_ops(position, built.ops);
    if (!plan.is_void) {
        const ssa_key wanted = key_of(call_dst);
        for (unsigned i = 0; i < caller.ops.size(); ++i) {
            if (i == position) continue;
            Operation updated = caller.ops[i];
            bool uses_result = false;
            detail::for_each_operation_value(updated, [&](Value &v) {
                if (key_of(v) == wanted) {
                    v = built.result;
                    uses_result = true;
                }
            });
            if (uses_result) ctx.diff.replace_op(i, std::move(updated));
        }
    }

    ctx.diff.apply(caller);
    ctx.diff.clear();
    ctx.invalidate<InlineFunctions>(caller);
    detail::recompute_locals(unit, caller);
    return true;
}

} // namespace

bool InlineFunctions::compute_diff() {
    TranslationUnit &unit = ctx.unit;
    const OptimizeOptions &options = ctx.options();
    const std::size_t max_growth = options.inline_max_growth;
    const std::size_t max_callee_size = options.inline_max_size;

    const std::size_t function_count = unit.functions.size();
    if (function_count == 0) return false;

    const auto function_by_value = index_functions_by_value(unit);
    const auto address_taken =
        collect_address_taken_functions(unit, function_by_value);

    using graph_t = tools::orgraph_t<unsigned, unsigned>;
    using node_iter = graph_t::node_iter;

    constexpr unsigned start_marker = std::numeric_limits<unsigned>::max();
    constexpr unsigned end_marker = std::numeric_limits<unsigned>::max() - 1;

    graph_t graph;
    std::vector<node_iter> function_nodes;
    function_nodes.reserve(function_count);
    for (unsigned i = 0; i < function_count; ++i)
        function_nodes.push_back(graph.emplace_node(i));
    node_iter start = graph.emplace_node(start_marker);
    node_iter end = graph.emplace_node(end_marker);

    auto add_edge =
        [&graph](node_iter source, node_iter target, unsigned weight) {
            auto existing = source->get_edge_target(target);
            if (existing != source->forward_edges().end()) {
                (*existing)->get_data() += weight;
                return;
            }
            graph.emplace_edge(source, target, weight);
        };

    for (unsigned i = 0; i < function_count; ++i) {
        add_edge(start, function_nodes[i], 0);
        add_edge(function_nodes[i], end, 0);
    }

    std::vector<std::size_t> global_call_counts(function_count, 0);
    for (unsigned caller = 0; caller < function_count; ++caller) {
        const auto calls =
            collect_direct_calls(unit.functions[caller], function_by_value);
        for (const DirectCall &call : calls) {
            ++global_call_counts[call.callee];
            add_edge(function_nodes[caller], function_nodes[call.callee], 1);
        }
    }

    tools::SccSet<unsigned, unsigned> sccs(graph);
    sccs.rebuild(start, end);

    // Recursive functions (self-recursive or mutually recursive) stay in
    // place.  Inlining a recursive callee would copy the back-edge into the
    // caller, and the next pass could inline it again indefinitely.
    std::vector<bool> recursive_function(function_count, false);
    for (const auto &component : sccs.components()) {
        std::vector<unsigned> functions_in_component;
        bool has_self_loop = false;
        for (node_iter node : component) {
            const unsigned index = node->get_data();
            if (index >= function_count) continue;
            functions_in_component.push_back(index);
            for (auto edge : node->forward_edges()) {
                if (edge->target() == node) {
                    has_self_loop = true;
                    break;
                }
            }
        }
        if (functions_in_component.size() > 1
            || (functions_in_component.size() == 1 && has_self_loop)) {
            for (unsigned index : functions_in_component)
                recursive_function[index] = true;
        }
    }

    bool changed = false;

    struct QueueItem {
        std::size_t priority = 0;
        unsigned callee = 0;
    };

    for (const auto &component : sccs.components()) {
        for (node_iter node : component) {
            const unsigned caller_index = node->get_data();
            if (caller_index >= function_count) continue;

            FunctionData &caller = unit.functions[caller_index];

            auto calls = collect_direct_calls(caller, function_by_value);
            if (calls.empty()) continue;

            std::unordered_map<unsigned, std::size_t> local_calls;
            for (const DirectCall &call : calls) ++local_calls[call.callee];

            // The queue is kept sorted by priority using binary insertion via
            // std::upper_bound, as required by the inlining heuristic.
            std::vector<QueueItem> queue;
            auto enqueue = [&queue](QueueItem item) {
                auto pos = std::upper_bound(
                    queue.begin(),
                    queue.end(),
                    item,
                    [](const QueueItem &value, const QueueItem &element) {
                        return value.priority < element.priority;
                    }
                );
                queue.insert(pos, item);
            };

            for (const auto &[callee_index, call_count] : local_calls) {
                if (callee_index == caller_index) continue;
                if (recursive_function[callee_index]) continue;
                if (address_taken.contains(callee_index)) continue;

                const FunctionData &callee = unit.functions[callee_index];
                if (callee.ops.empty()) continue;
                const std::size_t callee_size = callee.ops.size();
                if (callee_size > max_callee_size) continue;

                enqueue({
                    .priority = call_count * callee_size,
                    .callee = callee_index,
                });
            }

            std::size_t multi_call_growth = 0;

            for (const QueueItem &item : queue) {
                while (true) {
                    if (item.callee == caller_index) break;
                    if (recursive_function[item.callee]) break;
                    if (address_taken.contains(item.callee)) break;

                    FunctionData &callee = unit.functions[item.callee];
                    if (callee.ops.empty()
                        || callee.ops.size() > max_callee_size) {
                        break;
                    }

                    const auto current_calls =
                        collect_direct_calls(caller, function_by_value);
                    std::optional<DirectCall> site;
                    for (const DirectCall &call : current_calls) {
                        if (call.callee == item.callee) {
                            site = call;
                            break;
                        }
                    }
                    if (!site) break;

                    const ops::Call &call =
                        caller.ops[site->position].get<ops::Call>();
                    const InlinePlan plan =
                        make_inline_plan(unit, callee, call);
                    if (!plan.valid) break;

                    const bool called_once =
                        global_call_counts[item.callee] == 1;
                    if (!called_once) {
                        const bool total_growth_ok =
                            multi_call_growth + plan.growth <= max_growth;
                        const bool caller_size_ok =
                            caller.ops.size() + plan.growth <= max_growth;
                        if (!total_growth_ok || !caller_size_ok) break;
                    }

                    if (!inline_at(ctx, caller, callee, site->position)) {
                        break;
                    }

                    if (!called_once) multi_call_growth += plan.growth;
                    changed = true;
                }
            }
        }
    }

    return changed;
}

} // namespace contract::hir::optimize
