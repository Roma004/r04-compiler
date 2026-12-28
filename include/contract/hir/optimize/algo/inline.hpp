#pragma once

/**
 * @file
 * @brief Inlines small functions in SSA HIR.
 *
 * Direct calls are collected into a call graph.  Its strongly connected
 * components are processed in reverse topological order, so callees are
 * inlined before their callers.  For every caller the eligible callees are
 * queued in ascending order of `call_count * callee_size`; a callee larger
 * than `N` is never queued.  A callee is inlined when it is called only once
 * or when the caller remains within the `M` instruction limit, and the total
 * growth of a caller is bounded by `M` as well.
 *
 * Functions whose address is used other than as the immediate target of a
 * direct call and calls of a function into itself are never inlined.
 *
 * The pass clones callee locals, temporaries and labels, copies arguments
 * into fresh parameter objects and funnels all callee returns through fresh
 * result values.  Every caller body update is emitted through
 * `OptimizeContext::diff` (delete the Call, insert the inlined sequence and
 * replace operations consuming the call result), applied and then cleared;
 * fresh values themselves are added to the translation-unit content.
 */

#include "contract/hir/optimize/context.hpp"

namespace contract::hir::optimize {

class InlineFunctions {
  public:
    static constexpr OptimizeContext::DS invalidates[] = {
        OptimizeContext::DS::CFG,
        OptimizeContext::DS::AddressTaken,
    };

    explicit InlineFunctions(OptimizeContext &ctx) : ctx(ctx) {}

    bool compute_diff();

  private:
    OptimizeContext &ctx;
};

}; // namespace contract::hir::optimize
