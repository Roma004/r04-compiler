#pragma once

/**
 * optimize helper written for applying bulk updates on finstruction sequence
 */

#include "optimize/common.hpp"
#include "tools/macro_template.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

namespace optimize {

#define OP_TEMPLATE                           \
    template <typename OpT, typename... InsT> \
        requires OperationType<OpT, InsT...>
#define DIFF_TYPE Diff<OpT, InsT...>

namespace diff {

OP_TEMPLATE
struct Insert {
    unsigned pos;
    std::vector<OpT> ops;
};

OP_TEMPLATE
struct Replace {
    unsigned pos;
    std::vector<OpT> ops;
};

struct Delete {
    unsigned start;
    unsigned end;
};

OP_TEMPLATE
using diff_entry =
    std::variant<Insert<OpT, InsT...>, Replace<OpT, InsT...>, Delete>;

}; // namespace diff

// Accumulator of the updates of the instruction sequence.
//
// Every entry keeps positions in the coordinates of the original instruction
// sequence. The operations of the same type are merged as they are added:
//
// - touching or intersecting blocks of the same type are merged into one;
// - deletions are merged by taking the union of their ranges;
// - replacements are merged by taking the union of their ranges, and for
//   every line the replacement that was added later wins;
// - insertions are merged so that the newly added lines are placed into the
//   existing block at their position, pushing the earlier inserted lines
//   apart.
//
// The updates are applied by `apply` in the following order: replacements,
// deletions, insertions.
OP_TEMPLATE
class Diff {
  public:
    void delete_ops(unsigned start, unsigned end);
    void insert_ops(unsigned pos, std::ranges::input_range auto &&ops);
    void replace_ops(unsigned pos, std::ranges::input_range auto &&ops);
    void replace_op(unsigned pos, OpT &&op);
    void insert_op(unsigned pos, OpT &&op);

    constexpr bool empty() const noexcept { return diff.empty(); }

    void clear() noexcept { diff.clear(); }

    // Apply the accumulated updates to the instruction sequence of the
    // function. The function must provide a mutable `get_ops()` returning the
    // vector of operations; the updates are applied to that vector in place.
    template <typename FuncT>
        requires FuncionType<FuncT, OpT, InsT...>
    void apply(FuncT &func);

    // Entries of the diff in the order they were added.
    const std::vector<diff::diff_entry<OpT, InsT...>> &
    entries() const noexcept {
        return diff;
    }

  private:
    using insert_t = diff::Insert<OpT, InsT...>;
    using replace_t = diff::Replace<OpT, InsT...>;
    using delete_t = diff::Delete;

    void merge_delete(unsigned start, unsigned end);
    void merge_replace(unsigned pos, std::vector<OpT> ops);
    void merge_insert(unsigned pos, std::vector<OpT> ops);

    std::vector<diff::diff_entry<OpT, InsT...>> diff;
};

OP_TEMPLATE
void DIFF_TYPE::delete_ops(unsigned start, unsigned end) {
    merge_delete(start, end);
}

OP_TEMPLATE
void DIFF_TYPE::insert_ops(unsigned pos, std::ranges::input_range auto &&ops) {
    std::vector<OpT> vec;
    for (auto &&op : ops) vec.emplace_back(std::forward<decltype(op)>(op));
    merge_insert(pos, std::move(vec));
}

OP_TEMPLATE
void DIFF_TYPE::replace_ops(unsigned pos, std::ranges::input_range auto &&ops) {
    std::vector<OpT> vec;
    for (auto &&op : ops) vec.emplace_back(std::forward<decltype(op)>(op));
    merge_replace(pos, std::move(vec));
}

OP_TEMPLATE
void DIFF_TYPE::insert_op(unsigned pos, OpT &&op) {
    std::vector<OpT> vec;
    vec.emplace_back(std::move(op));
    merge_insert(pos, std::move(vec));
}

OP_TEMPLATE
void DIFF_TYPE::replace_op(unsigned pos, OpT &&op) {
    std::vector<OpT> vec;
    vec.emplace_back(std::move(op));
    merge_replace(pos, std::move(vec));
}

OP_TEMPLATE
void DIFF_TYPE::merge_delete(unsigned start, unsigned end) {
    if (start >= end) return;

    // every stored range is kept disjoint and non-touching, therefore
    // expanding the range in a single pass is enough
    unsigned lo = start;
    unsigned hi = end;
    for (auto it = diff.begin(); it != diff.end();) {
        auto *d = std::get_if<delete_t>(&*it);
        if (d != nullptr && d->start <= hi && lo <= d->end) {
            lo = std::min(lo, d->start);
            hi = std::max(hi, d->end);
            it = diff.erase(it);
            continue;
        }
        ++it;
    }
    diff.emplace_back(delete_t{lo, hi});
}

OP_TEMPLATE
void DIFF_TYPE::merge_replace(unsigned pos, std::vector<OpT> ops) {
    if (ops.empty()) return;

    unsigned lo = pos;
    unsigned hi = pos + static_cast<unsigned>(ops.size());
    std::vector<replace_t> parts;
    for (auto it = diff.begin(); it != diff.end();) {
        auto *r = std::get_if<replace_t>(&*it);
        if (r != nullptr && r->pos <= hi
            && lo <= r->pos + static_cast<unsigned>(r->ops.size())) {
            lo = std::min(lo, r->pos);
            hi = std::max(hi, r->pos + static_cast<unsigned>(r->ops.size()));
            parts.push_back(std::move(*r));
            it = diff.erase(it);
            continue;
        }
        ++it;
    }

    // the merged range is contiguous: the stored replacements are disjoint,
    // and the new one intersects the chain of the touchable ones
    std::vector<std::optional<OpT>> slots(hi - lo);
    auto place = [&slots, lo](const std::vector<OpT> &src, unsigned at) {
        for (std::size_t i = 0; i < src.size(); ++i)
            slots[at - lo + i] = src[i];
    };

    for (const replace_t &part : parts) place(part.ops, part.pos);
    // the replacement added later wins on the overlapping positions
    place(ops, pos);

    std::vector<OpT> merged;
    merged.reserve(slots.size());
    for (auto &slot : slots) {
        DEBUG_ASSERT(slot.has_value());
        merged.push_back(std::move(*slot));
    }
    diff.emplace_back(replace_t{lo, std::move(merged)});
}

OP_TEMPLATE
void DIFF_TYPE::merge_insert(unsigned pos, std::vector<OpT> ops) {
    if (ops.empty()) return;

    DEBUG_ASSERT(pos <= std::numeric_limits<unsigned>::max() - ops.size());
    const unsigned new_end = pos + static_cast<unsigned>(ops.size());

    // split the lines of the merging blocks into the ones placed before the
    // new insertion and the ones pushed after it; the new insertion pushes
    // the earlier inserted lines apart. When both blocks start at the same
    // position, the earlier inserted lines go first: the old insertion
    // pushes the lines of the new one apart.
    std::vector<std::pair<unsigned, OpT>> before;
    std::vector<std::pair<unsigned, OpT>> after;
    std::size_t moved = 0;
    for (auto it = diff.begin(); it != diff.end();) {
        auto *e = std::get_if<insert_t>(&*it);
        if (e != nullptr) {
            const unsigned old_len = static_cast<unsigned>(e->ops.size());
            const unsigned old_end = e->pos + old_len;
            if (e->pos <= new_end && pos <= old_end) {
                moved += old_len;
                const bool old_first = e->pos == pos;
                for (unsigned i = 0; i < old_len; ++i) {
                    const unsigned line = e->pos + i;
                    if (old_first || line < pos)
                        before.emplace_back(line, std::move(e->ops[i]));
                    else after.emplace_back(line, std::move(e->ops[i]));
                }
                it = diff.erase(it);
                continue;
            }
        }
        ++it;
    }
    DEBUG_ASSERT(moved == before.size() + after.size());

    auto by_line = [](const auto &a, const auto &b) {
        return a.first < b.first;
    };
    std::sort(before.begin(), before.end(), by_line);
    std::sort(after.begin(), after.end(), by_line);

    // the lines of the new insertion stay between the two groups
    DEBUG_ASSERT(before.empty() || before.front().first <= pos);
    DEBUG_ASSERT(after.empty() || after.front().first >= pos);

    const unsigned base = before.empty() ? pos : before.front().first;
    DEBUG_ASSERT(base <= pos);
    std::vector<OpT> merged;
    merged.reserve(before.size() + ops.size() + after.size());
    for (auto &[line, op] : before) merged.push_back(std::move(op));
    for (OpT &op : ops) merged.push_back(std::move(op));
    for (auto &[line, op] : after) merged.push_back(std::move(op));
    DEBUG_ASSERT(base + merged.size() >= pos + ops.size());

    diff.emplace_back(insert_t{base, std::move(merged)});
}

OP_TEMPLATE
template <typename FuncT>
    requires FuncionType<FuncT, OpT, InsT...>
void DIFF_TYPE::apply(FuncT &func) {
    std::vector<OpT> &ops = func.get_ops();

    // replacements keep the number of instructions intact, so the positions
    // of the following updates do not change and the replacements are
    // applied first
    for (auto &entry : diff) {
        auto *r = std::get_if<replace_t>(&entry);
        if (r == nullptr) continue;
        DEBUG_ASSERT(
            r->pos <= ops.size() && r->ops.size() <= ops.size() - r->pos
        );
        std::copy(r->ops.begin(), r->ops.end(), ops.begin() + r->pos);
    }

    // express the insertion positions in the coordinates of the sequence
    // after the deletions
    std::vector<std::pair<unsigned, const insert_t *>> inserts;
    for (auto &entry : diff) {
        auto *ins = std::get_if<insert_t>(&entry);
        if (ins == nullptr) continue;

        unsigned shift = 0;
        for (auto &other : diff) {
            auto *d = std::get_if<delete_t>(&other);
            if (d == nullptr) continue;
            if (ins->pos >= d->end) shift += d->end - d->start;
            else if (ins->pos >= d->start) shift += ins->pos - d->start;
        }
        inserts.emplace_back(ins->pos - shift, ins);
    }

    // deletions are applied from the end so that the positions of the ranges
    // that are still to be removed remain valid
    std::vector<delete_t> deletes;
    for (auto &entry : diff) {
        auto *d = std::get_if<delete_t>(&entry);
        if (d != nullptr) deletes.push_back(*d);
    }
    std::sort(
        deletes.begin(),
        deletes.end(),
        [](const delete_t &a, const delete_t &b) { return a.start > b.start; }
    );
    for (const delete_t &d : deletes) {
        DEBUG_ASSERT(d.end <= ops.size());
        ops.erase(ops.begin() + d.start, ops.begin() + d.end);
    }

    // insertions are applied from the end as well, otherwise an earlier
    // insertion would shift the positions of the later ones
    std::sort(inserts.begin(), inserts.end(), [](const auto &a, const auto &b) {
        return a.first > b.first;
    });
    for (auto &[pos, ins] : inserts) {
        DEBUG_ASSERT(pos <= ops.size());
        ops.insert(ops.begin() + pos, ins->ops.begin(), ins->ops.end());
    }
}

}; // namespace optimize

#undef OP_TEMPLATE
#undef DIFF_TYPE