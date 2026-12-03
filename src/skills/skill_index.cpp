// src/skills/skill_index.cpp — inverted index (word -> posting list). Spec §6.3.

#include "skills/skill_index.h"
#include "util/min_heap.h"
#include "util/text.h"

#include <utility>

void SkillIndex::add(std::size_t doc_id, std::string_view text) {
    // unique_tokens, so a repeated word posts doc_id only once.
    for (const std::string& word : unique_tokens(text)) {
        postings_[word].push_back(doc_id);
    }
}

const std::vector<std::size_t>* SkillIndex::postings(std::string_view word) const {
    auto it = postings_.find(std::string(word));
    return it == postings_.end() ? nullptr : &it->second;
}

std::size_t SkillIndex::word_count() const noexcept { return postings_.size(); }

std::vector<std::size_t> SkillIndex::search(std::string_view query, std::size_t k) const {
    if (k == 0) return {};

    // Score = number of distinct query words each document contains. Only the
    // posting lists of the query's words are touched.
    std::unordered_map<std::size_t, std::size_t> score;
    for (const std::string& word : unique_tokens(query)) {
        auto it = postings_.find(word);
        if (it == postings_.end()) continue;
        for (std::size_t doc : it->second) ++score[doc];
    }
    if (score.empty()) return {};

    std::vector<std::pair<std::size_t, std::size_t>> scored;   // (score, doc_id)
    scored.reserve(score.size());
    for (const auto& kv : score) scored.emplace_back(kv.second, kv.first);

    // "a is WORSE than b": lower score, or equal score and the larger doc_id.
    auto worse = [](const std::pair<std::size_t, std::size_t>& a,
                    const std::pair<std::size_t, std::size_t>& b) {
        if (a.first != b.first) return a.first < b.first;
        return a.second > b.second;
    };

    std::vector<std::size_t> result;
    for (const auto& sd : top_k(scored, k, worse)) result.push_back(sd.second);
    return result;
}
