#include "contract/hir/optimize/algo/strip_const_obj_ssa.hpp"

#include <unordered_set>
#include <vector>

#include "contract/hir/operations.hpp"
#include "contract/hir/optimize/detail/analysis.hpp"

namespace contract::hir::optimize {

bool StripConstObjSsa::compute_diff(FunctionData &fn) {
    using namespace detail;

    const auto &ops = fn.get_ops();
    const auto &address_taken = ctx.address_taken(fn);

    std::vector<bool> live(ops.size(), false);
    for (size_t i = 0; i < ops.size(); ++i)
        if (is_root_operation(ops[i], address_taken)) live[i] = true;

    bool changed = true;
    while (changed) {
        changed = false;

        // destroy_ssa removes phi nodes without materializing their operands:
        // assignments feeding a live merging variable are what actually update
        // the object at run time.
        std::unordered_set<unsigned> phi_vars;
        for (size_t i = 0; i < ops.size(); ++i) {
            if (!live[i] || !ops[i].is<ops::Phi>()) continue;
            const auto &phi = ops[i].get<ops::Phi>();
            if (is_propagated_kind(phi.dst.kind)) phi_vars.insert(phi.dst.id);
        }

        std::unordered_set<ssa_key, ssa_key_hash> used;
        for (size_t i = 0; i < ops.size(); ++i) {
            if (live[i]) collect_uses(ops[i], used);
        }
        for (size_t i = 0; i < ops.size(); ++i) {
            if (live[i]) continue;
            auto dst = operation_def(ops[i]);
            if (!dst) continue;
            bool needed = used.contains(*dst);
            if (ops[i].is<ops::Assign>()) {
                const auto &assign = ops[i].get<ops::Assign>();
                needed = needed
                      || (is_propagated_kind(assign.dst.kind)
                          && phi_vars.contains(assign.dst.id));
            }
            if (needed) {
                live[i] = true;
                changed = true;
            }
        }
    }

    size_t i = 0;
    while (i < ops.size()) {
        if (live[i]) {
            ++i;
            continue;
        }
        const size_t start = i;
        while (i < ops.size() && !live[i]) ++i;
        ctx.diff.delete_ops(
            static_cast<unsigned>(start), static_cast<unsigned>(i)
        );
    }

    // The locals are metadata outside the operation diff. Update them using
    // the live mask, which is equivalent to scanning the sequence after the
    // dead operations are removed.
    const std::vector<Value> old_locals = fn.locals;
    recompute_locals(ctx.unit, fn, &live);

    return !ctx.diff.empty() || fn.locals != old_locals;
}

}; // namespace contract::hir::optimize
