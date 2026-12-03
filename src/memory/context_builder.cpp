// src/memory/context_builder.cpp — select_context. Spec §4.4.

#include "memory/context_builder.h"
#include "util/min_heap.h"

#include <utility>

ContextPlan select_context(const std::vector<ContextItem>& items,
                           std::size_t budget, std::size_t keep_recent) {
    const std::size_t n = items.size();

    std::size_t total = 0;
    for (const ContextItem& it : items) total += it.tokens;

    std::vector<bool> keep(n, true);

    if (total > budget) {
        // The last keep_recent items start here (guard against unsigned wrap).
        const std::size_t first_recent = (keep_recent >= n) ? 0 : n - keep_recent;

        // Candidates to drop: every unprotected item, keyed on
        // (drop_rank, index) so the heap's top is the next one to drop.
        MinHeap<std::pair<int, std::size_t>> heap;
        for (std::size_t i = 0; i < n; ++i) {
            const bool protected_item = items[i].role == Role::System ||
                                        items[i].pinned ||
                                        i >= first_recent;
            if (!protected_item) heap.push({drop_rank(items[i].role), i});
        }

        while (total > budget && !heap.empty()) {
            const std::size_t idx = heap.pop().second;
            keep[idx] = false;
            total -= items[idx].tokens;
        }
    }

    ContextPlan plan;
    for (std::size_t i = 0; i < n; ++i) {
        if (keep[i]) plan.keep.push_back(i);
    }
    plan.total_tokens = total;
    plan.over_budget = total > budget;
    return plan;
}
