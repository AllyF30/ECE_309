// src/tools/tool_registry.cpp — hand-written hash table (spec §4.3).
//
// Design: separate chaining, FNV-1a hash, power-of-two bucket count,
// resize (double + re-insert everything) when size/buckets would exceed 0.75.

#include "tools/tool_registry.h"

#include <cstdint>
#include <utility>

ToolRegistry::ToolRegistry() : buckets_(kInitialBuckets) {}
ToolRegistry::~ToolRegistry() = default;   // unique_ptrs in the buckets free the tools

// FNV-1a, 64-bit (spec Appendix A). Uses every byte, is order-sensitive,
// and returns the full-width value; reduction to an index happens elsewhere.
std::size_t ToolRegistry::hash(std::string_view key) noexcept {
    std::uint64_t h = 1469598103934665603ULL;          // offset basis
    for (unsigned char c : key) {
        h ^= c;
        h *= 1099511628211ULL;                         // FNV prime
    }
    return static_cast<std::size_t>(h);
}

// Bucket count is always a power of two, so mask == modulo, but cheaper.
std::size_t ToolRegistry::index_for(std::size_t h) const noexcept {
    return h & (buckets_.size() - 1);
}

bool ToolRegistry::add(std::unique_ptr<Tool> tool) {
    if (tool == nullptr) return false;

    const std::string name = tool->name();
    if (find(name) != nullptr) return false;           // duplicate: `tool` is destroyed on return

    // Check BEFORE inserting so load_factor() never exceeds the threshold.
    if (static_cast<double>(count_ + 1) >
        kMaxLoad * static_cast<double>(buckets_.size())) {
        rehash(buckets_.size() * 2);
    }

    const std::size_t h = hash(name);
    buckets_[index_for(h)].push_back(Entry{h, std::move(tool)});
    ++count_;
    return true;
}

Tool* ToolRegistry::find(std::string_view name) const {
    const std::size_t h = hash(name);
    for (const Entry& e : buckets_[index_for(h)]) {
        if (e.hash == h && e.tool->name() == name) return e.tool.get();
    }
    return nullptr;
}

// Every entry's index depends on the bucket count, so all of them move.
// Only the unique_ptrs move; the Tool objects stay where they are, which is
// why pointers returned earlier by find() remain valid.
void ToolRegistry::rehash(std::size_t new_bucket_count) {
    std::vector<std::vector<Entry>> fresh(new_bucket_count);
    for (auto& bucket : buckets_) {
        for (Entry& e : bucket) {
            fresh[e.hash & (new_bucket_count - 1)].push_back(std::move(e));
        }
    }
    buckets_ = std::move(fresh);
}

std::size_t ToolRegistry::size() const noexcept { return count_; }

void ToolRegistry::for_each(const std::function<void(const Tool&)>& fn) const {
    for (const auto& bucket : buckets_)
        for (const Entry& e : bucket) fn(*e.tool);
}

std::size_t ToolRegistry::bucket_count() const noexcept { return buckets_.size(); }

double ToolRegistry::load_factor() const noexcept {
    return static_cast<double>(count_) / static_cast<double>(buckets_.size());
}

// Chaining: the length of the longest chain.
std::size_t ToolRegistry::max_probe_length() const {
    std::size_t longest = 0;
    for (const auto& bucket : buckets_)
        if (bucket.size() > longest) longest = bucket.size();
    return longest;
}
