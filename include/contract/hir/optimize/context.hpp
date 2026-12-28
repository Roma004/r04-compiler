#pragma once

/**
 * @file
 * @brief Per-pass optimization context with cached HIR analyses.
 *
 * Owns the pending Diff and caches CFG/dominator/loop/address-taken data per
 * function; passes request analyses through it and invalidate only affected
 * structures after applying changes. Optionally dumps CFG snapshots with the
 * pending diff to a DOT file template.
 *
 * Uses:
 * - OptimizeOptions — dump file template (`{step}`, `{opt}`, `{fn}`) and
 *   runtime configuration;
 * - FunctionState and unordered_map function-id to state — per-function cache
 *   validity flags and cached analyses;
 * - CFG, Diff — working graph and pending operation changes;
 * - DomInfo, DomTree, DomFrontier, LoopTree — cached structural analyses;
 * - unordered_set of ids — cached address-taken values;
 * - DOT writer — optional visualization of the CFG plus pending diff.
 */

#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include "contract/hir/content.hpp"
#include "tools/dominators.hpp"
#include "tools/loop_tree.hpp"

namespace contract::hir {

struct OptimizeOptions {
    // DOT file for CFG snapshots with pending diff modifications. Supports
    // `{step}`, `{opt}` and `{fn}` placeholders in the file name.
    std::string dump_cfg;

    // Inlining heuristic parameters:
    // - inline_max_growth (M) bounds both the resulting caller size for
    //   multi-call callees and the total growth of one caller;
    // - inline_max_size (N) is the largest callee that may be inlined.
    std::size_t inline_max_growth = 256;
    std::size_t inline_max_size = 64;
};

class OptimizeContext {
  public:
    enum class DS {
        None,
        CFG,
        Dominators,
        DominatorTree,
        DominatorFrontier,
        LoopTree,
        AddressTaken,
        Content,
    };

    using ndata = CFG::ndata;
    using edata = CFG::edata;
    using DomInfo = tools::DomInfo<ndata, edata>;
    using DomTree = tools::DomTree<ndata, edata>;
    using DomFrontier = tools::DomFrontier<ndata, edata>;
    using LoopTree = tools::LoopTree<ndata, edata>;

    explicit OptimizeContext(
        TranslationUnit &unit, OptimizeOptions options = {}
    );
    ~OptimizeContext();

    OptimizeContext(const OptimizeContext &) = delete;
    OptimizeContext &operator=(const OptimizeContext &) = delete;

    TranslationUnit &unit;
    Diff diff;
    CFG cfg;

    CFG_Func &cfg_for(FunctionData &fn);

    DomInfo &dom_info(FunctionData &fn);
    DomTree &dom_tree(FunctionData &fn);
    DomFrontier &dom_frontier(FunctionData &fn);
    LoopTree &loop_tree(FunctionData &fn);

    const std::unordered_set<unsigned> &address_taken(FunctionData &fn);

    void invalidate(
        const DS *structures, std::size_t count, FunctionData *fn = nullptr
    );

    template <typename Opt> void invalidate(FunctionData &fn) {
        invalidate(Opt::invalidates, std::size(Opt::invalidates), &fn);
    }

    template <typename Opt> void invalidate() {
        invalidate(Opt::invalidates, std::size(Opt::invalidates), nullptr);
    }

    void dump_diff_cfg(FunctionData &fn, std::string_view opt_name);

    const OptimizeOptions &options() const noexcept { return optimize_options; }

  private:
    struct FunctionState {
        CFG_Func *cfg_fn = nullptr;
        bool cfg_valid = false;

        // `dom_tree`, `dom_frontier` and `loop_tree` refer to `dom_info`, so
        // `dom_info` is declared first and destroyed after its dependents.
        std::optional<DomInfo> dom_info;
        std::optional<DomTree> dom_tree;
        std::optional<DomFrontier> dom_frontier;
        std::optional<LoopTree> loop_tree;
        bool dom_info_valid = false;
        bool dom_tree_valid = false;
        bool dom_frontier_valid = false;
        bool loop_tree_valid = false;

        std::unordered_set<unsigned> address_taken;
        bool address_taken_valid = false;
    };

    FunctionState &state_of(FunctionData &fn);
    void mark_invalid(FunctionState &state, DS structure);

    OptimizeOptions optimize_options;
    std::unordered_map<unsigned, std::unique_ptr<FunctionState>> states;
    unsigned debug_step = 0;
};

}; // namespace contract::hir

namespace contract::hir::optimize {

using OptimizeOptions = ::contract::hir::OptimizeOptions;
using OptimizeContext = ::contract::hir::OptimizeContext;

}; // namespace contract::hir::optimize
