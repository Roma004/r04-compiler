#include "contract/hir/optimize/algo/strip_labels.hpp"

#include "optimize/generic.hpp"

namespace contract::hir::optimize {

bool StripLabels::compute_diff(FunctionData &fn) {
    ::optimize::generic::strip_labels(ctx.cfg_for(fn), ctx.diff);
    return !ctx.diff.empty();
}

}; // namespace contract::hir::optimize
