#pragma once

/**
 * @file
 * @brief Hoists loop-invariant computations in SSA HIR.
 *
 * Moves side-effect-free operations whose operands do not change in a loop into
 * the loop preheader (existing or newly created). The hoisted operations are
 * removed from the loop body, and the preheader receives their copies; when
 * needed, a new label is emitted and incoming jumps are retargeted to it.
 *
 * Uses:
 * - CFG, DomInfo and LoopTree — to find loops, headers, and dominating
 *   definitions;
 * - AddressTaken — to reject values whose address may expose loop updates;
 * - definition map keyed by ssa_key — to check operand invariance;
 * - TypeTable — to skip aggregates and operation kinds unsafe to speculate;
 * - Diff — to delete hoisted operations, insert them into the preheader, and
 *   rewrite jump targets.
 */

#include "contract/hir/optimize/context.hpp"

namespace contract::hir::optimize {

class HoistLoopInvariants {
  public:
    static constexpr OptimizeContext::DS invalidates[] = {
        OptimizeContext::DS::CFG,
        OptimizeContext::DS::AddressTaken,
    };

    explicit HoistLoopInvariants(OptimizeContext &ctx) : ctx(ctx) {}

    bool compute_diff(FunctionData &fn);

  private:
    OptimizeContext &ctx;
};

}; // namespace contract::hir::optimize
