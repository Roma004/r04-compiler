#include "contract/builders.hpp"
#include "contract/hir/content.hpp"
#include "contract/hir/hir.hpp"
#include "optimize/generic.hpp"

namespace contract {

using namespace hir;

void optimize_hir(TranslationUnit &unit) {
    CFG cfg;
    for (auto &fn : unit.functions) {
        auto &cfg_fn = cfg.add_function(fn);
        Diff diff;

        optimize::generic::remove_unreachable(cfg_fn, diff);
        optimize::generic::strip_labels(cfg_fn, diff);

        diff.apply(fn);
    }
}

}; // namespace contract