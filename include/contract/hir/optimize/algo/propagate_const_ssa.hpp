#pragma once

/**
 * @file
 * @brief Propagates known integer constants through SSA HIR.
 *
 * Replaces results of integer operations (assign, cast, unary/binary,
 * comparison, phi) with known constants when all operands are constant. For a
 * temporary destination the operation becomes a Const materialization; for an
 * object destination it becomes an Assign from a constant. Uses of the
 * replaced value are rewritten accordingly.
 *
 * Uses:
 * - AddressTaken — to avoid propagating address-taken values;
 * - const_eval/TypeTable — to evaluate operations with the destination type;
 * - constant cache keyed by (type, constness, value) and per-function
 *   ssa_key-to-constant map — to reuse constants and propagate transitively;
 * - Diff — to replace operations and operands.
 */

#include "contract/hir/optimize/context.hpp"

namespace contract::hir::optimize {

class PropagateConstSsa {
  public:
    static constexpr OptimizeContext::DS invalidates[] = {
        OptimizeContext::DS::AddressTaken,
    };

    explicit PropagateConstSsa(OptimizeContext &ctx) : ctx(ctx) {}

    bool compute_diff(FunctionData &fn);

  private:
    OptimizeContext &ctx;
};

}; // namespace contract::hir::optimize
