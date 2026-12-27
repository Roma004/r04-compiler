#pragma once

/**
 * @file
 * @brief Simplifies control flow by removing redundant labels and jumps in SSA
 * HIR.
 *
 * Removes labels that are only reached by fallthrough, collapses label-only
 * blocks/aliases, and deletes jumps to the immediately following label.
 *
 * Uses:
 * - CFG — to inspect block structure and predecessor edges;
 * - optimize::generic::strip_labels — to rewrite labels/jumps and compute the
 *   diff;
 * - Diff — to apply label and jump changes.
 */

#include "contract/hir/optimize/context.hpp"

namespace contract::hir::optimize {

class StripLabels {
  public:
    static constexpr OptimizeContext::DS invalidates[] = {
        OptimizeContext::DS::CFG,
        OptimizeContext::DS::AddressTaken,
    };

    explicit StripLabels(OptimizeContext &ctx) : ctx(ctx) {}

    bool compute_diff(FunctionData &fn);

  private:
    OptimizeContext &ctx;
};

}; // namespace contract::hir::optimize
