#pragma once

/**
 * @file
 * @brief Generic drivers for function- and unit-level HIR optimizations.
 *
 * Checks that an optimization declares which analyses it invalidates, runs
 * `compute_diff`, and either applies its diff immediately
 * (`run_function_optimization`) or only records pending changes and
 * invalidations (`collect_function_optimization`) so a driver can batch several
 * local optimizations into one diff apply. Unit passes only run `compute_diff`
 * and invalidate caches.
 *
 * Uses:
 * - concepts HasInvalidates/UnitOptimization/FunctionOptimization — enforce the
 *   optimization interface at compile time;
 * - OptimizeContext — supplies the unit, diff, dump service and invalidation;
 * - optimization::invalidates arrays — tell the context which cached analyses
 *   become stale after each pass.
 */

#include <concepts>
#include <string_view>
#include <type_traits>
#include <vector>

#include "contract/hir/optimize/context.hpp"

namespace contract::hir::optimize {

template <typename T>
concept HasInvalidates = requires {
    requires std::is_array_v<std::remove_cvref_t<decltype(T::invalidates)>>;
    requires std::same_as<
        std::remove_cvref_t<decltype(T::invalidates[0])>,
        OptimizeContext::DS>;
};

template <typename T>
concept UnitOptimization =
    HasInvalidates<T> && std::constructible_from<T, OptimizeContext &>
    && requires(T &opt) {
           { opt.compute_diff() } -> std::same_as<bool>;
       };

template <typename T>
concept FunctionOptimization =
    HasInvalidates<T> && std::constructible_from<T, OptimizeContext &>
    && requires(T &opt, FunctionData &fn) {
           { opt.compute_diff(fn) } -> std::same_as<bool>;
       };

template <typename Opt>
    requires FunctionOptimization<Opt>
bool run_function_optimization(
    OptimizeContext &ctx, FunctionData &fn, std::string_view name
) {
    Opt opt(ctx);
    if (!opt.compute_diff(fn)) return false;

    if (!ctx.diff.empty()) {
        ctx.dump_diff_cfg(fn, name);
        ctx.diff.apply(fn);
        ctx.diff.clear();
    }
    ctx.invalidate<Opt>(fn);
    return true;
}

template <typename Opt>
    requires FunctionOptimization<Opt>
bool collect_function_optimization(
    OptimizeContext &ctx,
    FunctionData &fn,
    std::string_view name,
    std::vector<OptimizeContext::DS> &invalidated
) {
    Opt opt(ctx);
    if (!opt.compute_diff(fn)) return false;

    if (!ctx.diff.empty()) ctx.dump_diff_cfg(fn, name);
    for (OptimizeContext::DS ds : Opt::invalidates) invalidated.push_back(ds);
    return true;
}

template <typename Opt>
    requires UnitOptimization<Opt>
bool run_unit_optimization(OptimizeContext &ctx, std::string_view) {
    Opt opt(ctx);
    if (!opt.compute_diff()) return false;
    ctx.invalidate<Opt>();
    return true;
}

}; // namespace contract::hir::optimize
