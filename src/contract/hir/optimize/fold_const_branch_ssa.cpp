#include "contract/hir/optimize/algo/fold_const_branch_ssa.hpp"

#include "contract/hir/operations.hpp"
#include "contract/hir/optimize/detail/const_eval.hpp"

namespace contract::hir::optimize {

bool FoldConstBranchSsa::compute_diff(FunctionData &fn) {
    const auto &ops = fn.get_ops();
    for (unsigned pos = 0; pos < ops.size(); ++pos) {
        if (!ops[pos].is<ops::Branch>()) continue;
        const auto &branch = ops[pos].get<ops::Branch>();
        auto c = detail::constant_value_of(ctx.unit, branch.cond);
        if (!c) continue;

        const Value target =
            c->value != 0 ? branch.true_label : branch.false_label;
        ctx.diff.replace_op(pos, Operation{ops::Jump{.label = target}});
    }
    return !ctx.diff.empty();
}

}; // namespace contract::hir::optimize
