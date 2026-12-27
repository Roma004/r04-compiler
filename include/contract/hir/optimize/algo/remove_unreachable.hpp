#pragma once

/**
 * @file
 * @brief Removes unreachable instructions from SSA HIR functions.
 *
 * Deletes operations in CFG blocks that cannot be reached from the function
 * entry; no new HIR instructions are produced.
 *
 * Uses:
 * - CFG — to traverse reachable blocks and identify dead ranges;
 * - optimize::generic::remove_unreachable — to collect deletion ranges;
 * - Diff — to delete the dead operation ranges in one update.
 */

#include "contract/hir/optimize/context.hpp"

namespace contract::hir::optimize {

class RemoveUnreachable {
  public:
    static constexpr OptimizeContext::DS invalidates[] = {
        OptimizeContext::DS::CFG,
        OptimizeContext::DS::AddressTaken,
    };

    explicit RemoveUnreachable(OptimizeContext &ctx) : ctx(ctx) {}

    bool compute_diff(FunctionData &fn);

  private:
    OptimizeContext &ctx;
};

}; // namespace contract::hir::optimize
