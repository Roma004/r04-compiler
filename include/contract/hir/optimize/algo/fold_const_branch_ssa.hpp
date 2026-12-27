#pragma once

/**
 * @file
 * @brief Folds branches with constant conditions in SSA HIR.
 *
 * Replaces a conditional Branch whose condition is a known constant with an
 * unconditional Jump to the selected successor. The unreachable branch itself
 * is left for RemoveUnreachable.
 *
 * Uses:
 * - const_eval helpers (int_const, constant_value_of) — to determine the
 *   branch condition value;
 * - Diff — to replace the Branch operation;
 * - OptimizeContext — to invalidate the cached CFG after control-flow changes.
 */

#include "contract/hir/optimize/context.hpp"

namespace contract::hir::optimize {

class FoldConstBranchSsa {
  public:
    static constexpr OptimizeContext::DS invalidates[] = {
        OptimizeContext::DS::CFG,
    };

    explicit FoldConstBranchSsa(OptimizeContext &ctx) : ctx(ctx) {}

    bool compute_diff(FunctionData &fn);

  private:
    OptimizeContext &ctx;
};

}; // namespace contract::hir::optimize
