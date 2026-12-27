#pragma once

/**
 * @file
 * @brief Tears down SSA and removes dead definitions in SSA HIR.
 *
 * Marks side-effecting/control-flow operations and address-taken assignments as
 * live, then keeps definitions needed by live uses (including assignments that
 * feed live phi variables). Dead operations are deleted and `fn.locals` is
 * cleaned of references to dead SSA values.
 *
 * Uses:
 * - AddressTaken — to treat assignments to address-taken objects as roots;
 * - ssa_key sets — for def-use liveness over operation destinations and reads;
 * - live mask and phi-variable set — to retain definitions required by phi
 *   nodes and to know which ranges to delete;
 * - Diff — to delete dead operation ranges;
 * - recompute_locals — to drop dead values from `fn.locals`.
 */

#include "contract/hir/optimize/context.hpp"

namespace contract::hir::optimize {

class StripConstObjSsa {
  public:
    static constexpr OptimizeContext::DS invalidates[] = {
        OptimizeContext::DS::CFG,
        OptimizeContext::DS::AddressTaken,
    };

    explicit StripConstObjSsa(OptimizeContext &ctx) : ctx(ctx) {}

    bool compute_diff(FunctionData &fn);

  private:
    OptimizeContext &ctx;
};

}; // namespace contract::hir::optimize
