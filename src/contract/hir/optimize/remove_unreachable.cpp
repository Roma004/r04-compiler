#include "contract/hir/optimize/algo/remove_unreachable.hpp"

#include "optimize/generic.hpp"

namespace contract::hir::optimize {

bool RemoveUnreachable::compute_diff(FunctionData &fn) {
    ::optimize::generic::remove_unreachable(ctx.cfg_for(fn), ctx.diff);
    return !ctx.diff.empty();
}

}; // namespace contract::hir::optimize
