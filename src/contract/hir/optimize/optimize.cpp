#include "contract/builders.hpp"

#include "contract/hir/optimize/algo/compact_content.hpp"
#include "contract/hir/optimize/algo/fold_const_branch_ssa.hpp"
#include "contract/hir/optimize/algo/hoist_loop_invariants.hpp"
#include "contract/hir/optimize/algo/inline.hpp"
#include "contract/hir/optimize/algo/propagate_const_ssa.hpp"
#include "contract/hir/optimize/algo/remove_unreachable.hpp"
#include "contract/hir/optimize/algo/strip_const_obj_ssa.hpp"
#include "contract/hir/optimize/algo/strip_labels.hpp"
#include "contract/hir/optimize/optimization.hpp"

namespace contract {

using namespace hir;
using namespace hir::optimize;

void optimize_hir(TranslationUnit &unit, const hir::OptimizeOptions &options) {
    hir::OptimizeContext ctx(unit, options);

    for (auto &fn : unit.functions) {
        run_function_optimization<RemoveUnreachable>(
            ctx, fn, "remove_unreachable"
        );
        run_function_optimization<StripLabels>(ctx, fn, "strip_labels");
    }
}

void hoist_loop_invariants(
    TranslationUnit &unit, const hir::OptimizeOptions &options
) {
    hir::OptimizeContext ctx(unit, options);

    for (auto &fn : unit.functions) {
        while (run_function_optimization<HoistLoopInvariants>(
            ctx, fn, "hoist_loop_invariants"
        )) {}
    }
}

void propagate_const_ssa(
    TranslationUnit &unit, const hir::OptimizeOptions &options
) {
    hir::OptimizeContext ctx(unit, options);

    for (auto &fn : unit.functions) {
        run_function_optimization<PropagateConstSsa>(
            ctx, fn, "propagate_const_ssa"
        );
    }
}

void fold_const_branch_ssa(
    TranslationUnit &unit, const hir::OptimizeOptions &options
) {
    hir::OptimizeContext ctx(unit, options);

    for (auto &fn : unit.functions) {
        run_function_optimization<FoldConstBranchSsa>(
            ctx, fn, "fold_const_branch_ssa"
        );
    }
}

void remove_unreachable_ssa(
    TranslationUnit &unit, const hir::OptimizeOptions &options
) {
    hir::OptimizeContext ctx(unit, options);

    for (auto &fn : unit.functions) {
        run_function_optimization<RemoveUnreachable>(
            ctx, fn, "remove_unreachable"
        );
    }
}

void strip_const_obj_ssa(
    TranslationUnit &unit, const hir::OptimizeOptions &options
) {
    hir::OptimizeContext ctx(unit, options);

    for (auto &fn : unit.functions) {
        run_function_optimization<StripConstObjSsa>(
            ctx, fn, "strip_const_obj_ssa"
        );
    }
    run_unit_optimization<CompactContent>(ctx, "compact_content");
}

void optimize_hir_ssa(
    TranslationUnit &unit, const hir::OptimizeOptions &options
) {
    hir::OptimizeContext ctx(unit, options);

    bool keep_running = true;
    while (keep_running) {
        bool changed = false;

        changed |=
            run_unit_optimization<InlineFunctions>(ctx, "inline_functions");

        for (auto &fn : unit.functions) {
            while (true) {
                std::vector<OptimizeContext::DS> invalidated;
                bool local_changed = false;

                local_changed |=
                    collect_function_optimization<HoistLoopInvariants>(
                        ctx, fn, "hoist_loop_invariants", invalidated
                    );
                local_changed |=
                    collect_function_optimization<PropagateConstSsa>(
                        ctx, fn, "propagate_const_ssa", invalidated
                    );
                local_changed |=
                    collect_function_optimization<FoldConstBranchSsa>(
                        ctx, fn, "fold_const_branch_ssa", invalidated
                    );
                local_changed |=
                    collect_function_optimization<RemoveUnreachable>(
                        ctx, fn, "remove_unreachable", invalidated
                    );
                local_changed |=
                    collect_function_optimization<StripConstObjSsa>(
                        ctx, fn, "strip_const_obj_ssa", invalidated
                    );

                if (!local_changed) break;
                changed = true;

                if (!ctx.diff.empty()) {
                    ctx.diff.apply(fn);
                    ctx.diff.clear();
                }
                if (!invalidated.empty())
                    ctx.invalidate(invalidated.data(), invalidated.size(), &fn);
            }
        }

        if (changed) {
            changed |=
                run_unit_optimization<CompactContent>(ctx, "compact_content");
        }
        keep_running = changed;
    }
}

}; // namespace contract
