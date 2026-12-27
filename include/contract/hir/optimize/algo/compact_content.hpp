#pragma once

/**
 * @file
 * @brief Compacts TranslationUnit::content by dropping unreferenced values.
 *
 * Removes content entries that are no longer referenced by globals, functions,
 * operations, or strings, and renumbers surviving values densely. HIR
 * instructions are not otherwise changed, but all value ids in them and in
 * function metadata are rewritten to the new numbering.
 *
 * Uses:
 * - TranslationUnit::content, globals, strings and FunctionData metadata —
 *   to find every still-referenced value before renumbering;
 * - live/remap arrays — to mark reachable entries and map old ids to new ones.
 */

#include "contract/hir/optimize/context.hpp"

namespace contract::hir::optimize {

class CompactContent {
  public:
    static constexpr OptimizeContext::DS invalidates[] = {
        OptimizeContext::DS::Content,
    };

    explicit CompactContent(OptimizeContext &ctx) : ctx(ctx) {}

    bool compute_diff();

  private:
    OptimizeContext &ctx;
};

}; // namespace contract::hir::optimize
