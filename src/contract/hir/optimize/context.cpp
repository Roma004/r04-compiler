#include "contract/hir/optimize/context.hpp"

#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>

#include "contract/hir/optimize/detail/analysis.hpp"
#include "tools/to_dot.hpp"

namespace contract::hir {

OptimizeContext::OptimizeContext(
    TranslationUnit &unit, OptimizeOptions options
) : unit(unit), optimize_options(std::move(options)) {
    if (optimize_options.dump_cfg.empty()) {
        const char *value = std::getenv("R04_DUMP_OPT_CFG");
        if (value == nullptr) value = std::getenv("R04_DUMP_OPTIMIZE_CFG");
        if (value != nullptr) optimize_options.dump_cfg = value;
    }
}

OptimizeContext::~OptimizeContext() = default;

OptimizeContext::FunctionState &OptimizeContext::state_of(FunctionData &fn) {
    auto it = states.find(fn.get_id());
    if (it != states.end()) return *it->second;

    auto state = std::make_unique<FunctionState>();
    FunctionState &ref = *state;
    states.emplace(fn.get_id(), std::move(state));
    return ref;
}

void OptimizeContext::mark_invalid(FunctionState &state, DS structure) {
    switch (structure) {
    case DS::None: break;
    case DS::CFG:
        state.cfg_valid = false;
        state.dom_info_valid = false;
        state.dom_tree_valid = false;
        state.dom_frontier_valid = false;
        state.loop_tree_valid = false;
        break;
    case DS::Dominators:
        state.dom_info_valid = false;
        state.dom_tree_valid = false;
        state.dom_frontier_valid = false;
        state.loop_tree_valid = false;
        break;
    case DS::DominatorTree: state.dom_tree_valid = false; break;
    case DS::DominatorFrontier: state.dom_frontier_valid = false; break;
    case DS::LoopTree: state.loop_tree_valid = false; break;
    case DS::AddressTaken: state.address_taken_valid = false; break;
    case DS::Content:
        // Values are renumbered by content compaction; all value-keyed
        // per-function caches become stale. CFG shape and positions do not
        // change, so dominator structures stay valid.
        state.address_taken_valid = false;
        break;
    }
}

void OptimizeContext::invalidate(
    const DS *structures, std::size_t count, FunctionData *fn
) {
    if (fn != nullptr) {
        FunctionState &state = state_of(*fn);
        for (std::size_t i = 0; i < count; ++i)
            mark_invalid(state, structures[i]);
        return;
    }

    for (auto &[id, state] : states) {
        (void)id;
        for (std::size_t i = 0; i < count; ++i)
            mark_invalid(*state, structures[i]);
    }
}

CFG_Func &OptimizeContext::cfg_for(FunctionData &fn) {
    FunctionState &state = state_of(fn);
    if (!state.cfg_valid) {
        if (state.cfg_fn == nullptr) {
            state.cfg_fn = &cfg.add_function(fn);
        } else {
            state.cfg_fn->rebuild();
        }
        state.cfg_valid = true;
        // Rebuilding the CFG invalidates every dominator-based structure.
        mark_invalid(state, DS::CFG);
        state.cfg_valid = true;
    }
    return *state.cfg_fn;
}

OptimizeContext::DomInfo &OptimizeContext::dom_info(FunctionData &fn) {
    FunctionState &state = state_of(fn);
    CFG_Func &cfg_fn = cfg_for(fn);

    if (!state.dom_info_valid) {
        if (!state.dom_info)
            state.dom_info.emplace(static_cast<CFG::graph &>(cfg));
        state.dom_info->rebuild(cfg_fn.start, cfg_fn.end);
        state.dom_info_valid = true;
        state.dom_tree_valid = false;
        state.dom_frontier_valid = false;
        state.loop_tree_valid = false;
    }

    return *state.dom_info;
}

OptimizeContext::DomTree &OptimizeContext::dom_tree(FunctionData &fn) {
    FunctionState &state = state_of(fn);
    CFG_Func &cfg_fn = cfg_for(fn);
    DomInfo &info = dom_info(fn);
    (void)info;

    if (!state.dom_tree_valid) {
        if (!state.dom_tree)
            state.dom_tree.emplace(
                static_cast<CFG::graph &>(cfg), *state.dom_info
            );
        state.dom_tree->rebuild(cfg_fn.start, cfg_fn.end);
        state.dom_tree_valid = true;
    }

    return *state.dom_tree;
}

OptimizeContext::DomFrontier &OptimizeContext::dom_frontier(FunctionData &fn) {
    FunctionState &state = state_of(fn);
    CFG_Func &cfg_fn = cfg_for(fn);
    DomInfo &info = dom_info(fn);
    (void)info;

    if (!state.dom_frontier_valid) {
        if (!state.dom_frontier)
            state.dom_frontier.emplace(
                static_cast<CFG::graph &>(cfg), *state.dom_info
            );
        state.dom_frontier->rebuild(cfg_fn.start, cfg_fn.end);
        state.dom_frontier_valid = true;
    }

    return *state.dom_frontier;
}

OptimizeContext::LoopTree &OptimizeContext::loop_tree(FunctionData &fn) {
    FunctionState &state = state_of(fn);
    CFG_Func &cfg_fn = cfg_for(fn);
    DomInfo &info = dom_info(fn);
    (void)info;

    if (!state.loop_tree_valid) {
        if (!state.loop_tree)
            state.loop_tree.emplace(
                static_cast<CFG::graph &>(cfg), *state.dom_info
            );
        state.loop_tree->rebuild(cfg_fn.start, cfg_fn.end);
        state.loop_tree_valid = true;
    }

    return *state.loop_tree;
}

const std::unordered_set<unsigned> &
OptimizeContext::address_taken(FunctionData &fn) {
    FunctionState &state = state_of(fn);
    if (!state.address_taken_valid) {
        state.address_taken = optimize::detail::collect_address_taken(fn);
        state.address_taken_valid = true;
    }
    return state.address_taken;
}

void OptimizeContext::dump_diff_cfg(
    FunctionData &fn, std::string_view opt_name
) {
    if (optimize_options.dump_cfg.empty()) return;

    CFG_Func &cfg_fn = cfg_for(fn);
    helpers::DOT dot = cfg.make_dot();
    cfg_fn.make_subgraph(dot, diff);

    std::string path = optimize_options.dump_cfg;
    auto replace_all = [&](std::string_view placeholder,
                           std::string_view value) {
        std::size_t pos = 0;
        while ((pos = path.find(placeholder, pos)) != std::string::npos) {
            path.replace(pos, placeholder.size(), value);
            pos += value.size();
        }
    };
    replace_all("{step}", std::to_string(debug_step));
    replace_all("{opt}", opt_name);
    replace_all("{fn}", fn.get_name());
    ++debug_step;

    std::ofstream out(path);
    if (!out)
        throw std::runtime_error("unable to open optimize dump file: " + path);
    dot.output(out);
}

}; // namespace contract::hir
