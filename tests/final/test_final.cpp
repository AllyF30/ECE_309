// tests/final/test_final.cpp — YOUR TEST SUITE (spec §8).
//
// You need at least 20 tests. The 8 examples below are given and count:
//   Memory  (4): heap, lru, bst, ctx
//   Policy  (2): pol x2
//   Skills  (2): graph, index
// Write at least 12 more of your own, covering the list in spec §8.
// Name tests <area>_<what> with the areas heap, lru, bst, ctx, pol, graph,
// index, so the summary groups them.
//
//   ./build/test_final              run everything
//   ./build/test_final lru_         only tests whose names start with lru_
//   ./build/test_final =lru_evicts_least_recently_used    one test, exactly
//   ./build/test_final --list       list test names
//
// If a sanitizer error (ASan/UBSan) aborts the run, the tests after it do
// not run: rerun the failing test alone with =its_name and read the FIRST
// stack frame that is in your own file.
//
// CHECK_EQ(a, b) prints both values when it fails (vectors too), so prefer
// it over CHECK(a == b).
//
// Helpers you can use (tests/test_helpers.h): TempDir, write_text,
// write_skill, FixedPolicy, ScriptedConfirmer, LinesInput, StringOutput,
// parse_ok, args1. ManualClock is in policy/policy.h.

#include "../mini_test.h"
#include "../test_helpers.h"

#include "memory/context_builder.h"
#include "memory/memory_index.h"
#include "memory/memory_store.h"
#include "policy/policies.h"
#include "policy/policy_chain.h"
#include "skills/dep_graph.h"
#include "skills/skill_catalog.h"
#include "skills/skill_index.h"
#include "util/lru_cache.h"
#include "util/min_heap.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <random>
#include <stdexcept>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// =========================================================================
// Memory — 4 examples
// =========================================================================

// Example 1 (heap): items come back smallest first, duplicates included.
TEST(heap_pops_in_order) {
    MinHeap<int> h;
    for (int x : {5, 1, 4, 1, 3}) h.push(x);
    CHECK_EQ(h.size(), std::size_t{5});
    CHECK_EQ(h.top(), 1);
    std::vector<int> got;
    while (!h.empty()) got.push_back(h.pop());
    CHECK_EQ(got, (std::vector<int>{1, 1, 3, 4, 5}));
}

// Example 2 (lru): the least recently USED entry is evicted, and get()
// counts as a use.
TEST(lru_evicts_least_recently_used) {
    LruCache<std::string, int> c(2);
    c.put("a", 1);
    c.put("b", 2);
    REQUIRE(c.get("a") != nullptr);   // "a" is now the most recent
    c.put("c", 3);                    // full: "b" must go
    CHECK(c.contains("a"));
    CHECK(!c.contains("b"));
    CHECK_EQ(c.keys_mru_to_lru(), (std::vector<std::string>{"c", "a"}));
    CHECK_EQ(c.stats().evictions, std::size_t{1});
}

// Example 3 (bst): removing a node with two children keeps the tree sorted,
// keeps every other record, and lowers size() by exactly one.
TEST(bst_remove_two_children) {
    MemoryIndex t;
    for (std::uint64_t id : {50, 30, 70, 60, 80}) REQUIRE(t.insert(MemoryRecord{id, "m" + std::to_string(id)}));
    REQUIRE(t.remove(70));
    std::vector<std::uint64_t> ids;
    t.for_each_in_order([&](const MemoryRecord& r) { ids.push_back(r.id); });
    CHECK_EQ(ids, (std::vector<std::uint64_t>{30, 50, 60, 80}));
    CHECK(t.find(70) == nullptr);
    REQUIRE(t.find(80) != nullptr);
    CHECK_EQ(t.find(80)->text, std::string("m80"));
    CHECK_EQ(t.size(), std::size_t{4});
}

// Example 4 (ctx): the worked example in spec §4.4.
TEST(ctx_spec_example) {
    std::vector<ContextItem> items{
        {Role::System, 10, false},     // 0  protected
        {Role::User, 10, false},       // 1
        {Role::Assistant, 10, false},  // 2  dropped 3rd (oldest assistant)
        {Role::Tool, 10, false},       // 3  dropped 1st
        {Role::Assistant, 10, false},  // 4
        {Role::Tool, 10, false},       // 5  dropped 2nd
        {Role::User, 10, false},       // 6  recent: protected
        {Role::Assistant, 10, false}}; // 7  recent: protected
    ContextPlan p = select_context(items, 50, 2);
    CHECK_EQ(p.keep, (std::vector<std::size_t>{0, 1, 4, 6, 7}));
    CHECK_EQ(p.total_tokens, std::size_t{50});
    CHECK(!p.over_budget);
}

// =========================================================================
// Policy — 2 examples
// =========================================================================

// Example 5 (pol): the sliding window. A request exactly `window` seconds
// after an allowed one no longer counts it.
TEST(pol_rate_limit_window_boundary) {
    ManualClock clock(100);
    RateLimitPolicy p(2, 10.0, clock);   // at most 2 per 10 s
    CommandRequest req;
    req.program = "ls";
    CHECK(p.evaluate(req).kind == Decision::Kind::Allow);   // t = 100
    clock.advance(1);
    CHECK(p.evaluate(req).kind == Decision::Kind::Allow);   // t = 101
    clock.advance(1);
    CHECK(p.evaluate(req).kind == Decision::Kind::Deny);    // t = 102: two in the window
    clock.advance(8);
    CHECK(p.evaluate(req).kind == Decision::Kind::Allow);   // t = 110: 100 has left (110 - 100 = 10)
    CHECK(p.tracked() <= 2u);
}

// Example 6 (pol): first Deny wins and later policies are not asked; with no
// Deny, the FIRST Ask is returned unchanged.
TEST(pol_chain_first_deny_stops_first_ask_wins) {
    auto ask1 = std::make_unique<FixedPolicy>(Decision::Kind::Ask, "ask1");
    auto ask2 = std::make_unique<FixedPolicy>(Decision::Kind::Ask, "ask2");
    PolicyChain chain;
    REQUIRE(chain.add(std::make_unique<FixedPolicy>(Decision::Kind::Allow, "ok")));
    REQUIRE(chain.add(std::move(ask1)));
    REQUIRE(chain.add(std::move(ask2)));
    CommandRequest req;
    req.program = "git";
    Decision d = chain.evaluate(req);
    CHECK(d.kind == Decision::Kind::Ask);
    CHECK_EQ(d.policy, std::string("ask1"));

    auto deny = std::make_unique<FixedPolicy>(Decision::Kind::Deny, "no");
    auto after = std::make_unique<FixedPolicy>(Decision::Kind::Allow, "after");
    FixedPolicy* after_ptr = after.get();   // still valid: the chain owns it now
    REQUIRE(chain.add(std::move(deny)));
    REQUIRE(chain.add(std::move(after)));
    d = chain.evaluate(req);
    CHECK(d.kind == Decision::Kind::Deny);
    CHECK_EQ(d.policy, std::string("no"));
    CHECK_EQ(after_ptr->calls, 0);     // never evaluated: the chain stopped at the Deny
}

// =========================================================================
// Skills — 2 examples
// =========================================================================

// Example 7 (graph): post-order load order, and a cycle message that lists
// only the nodes still on the DFS path (b is already finished).
TEST(graph_order_and_cycle_message) {
    DepGraph g;
    for (const char* n : {"a", "b", "c", "d"}) g.add_node(n);
    g.add_edge("a", "b");   // a requires b
    g.add_edge("a", "c");
    g.add_edge("b", "d");
    g.add_edge("c", "d");   // diamond: d is reached twice, but it is not a cycle
    std::vector<std::string> order;
    std::string error;
    REQUIRE(g.order_from("a", &order, &error));
    CHECK_EQ(order, (std::vector<std::string>{"d", "b", "c", "a"}));

    g.add_edge("c", "a");   // now a -> c -> a is a cycle
    CHECK(!g.order_from("a", &order, &error));
    CHECK_EQ(error, std::string("cycle: a -> c -> a"));
}

// Example 8 (index): rank by number of distinct query words; ties go to the
// smaller doc id.
TEST(index_ranking_and_ties) {
    SkillIndex ix;
    ix.add(0, "format numbers");
    ix.add(1, "csv report with table and numbers");
    ix.add(2, "table format");
    ix.add(3, "unrelated");
    CHECK_EQ(ix.search("csv table numbers", 10), (std::vector<std::size_t>{1, 0, 2}));
    CHECK_EQ(ix.search("format table", 1), (std::vector<std::size_t>{2}));
    REQUIRE(ix.postings("numbers") != nullptr);
    CHECK_EQ(*ix.postings("numbers"), (std::vector<std::size_t>{0, 1}));
}

// =========================================================================
// Your tests (at least 12 more). Spec §8 lists what they must cover.
// =========================================================================

// ---------------------------------------------------------------- Heap ----

namespace {
template <typename F>
bool throws_out_of_range(F f) {
    try { f(); } catch (const std::out_of_range&) { return true; } catch (...) { return false; }
    return false;
}

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
}  // namespace

TEST(heap_empty_throws_and_duplicates) {
    MinHeap<int> h;
    CHECK(throws_out_of_range([&] { (void)h.top(); }));
    CHECK(throws_out_of_range([&] { (void)h.pop(); }));
    for (int x : {2, 2, 2, 1, 1}) h.push(x);
    std::vector<int> got;
    while (!h.empty()) got.push_back(h.pop());
    CHECK_EQ(got, (std::vector<int>{1, 1, 2, 2, 2}));
    CHECK(throws_out_of_range([&] { (void)h.pop(); }));       // empty again
}

TEST(heap_custom_comparator) {
    MinHeap<int, std::greater<int>> maxheap;                  // std::greater -> max-heap
    for (int x : {3, 9, 1, 7}) maxheap.push(x);
    CHECK_EQ(maxheap.pop(), 9);
    CHECK_EQ(maxheap.pop(), 7);

    struct NoLess { int v; };                                 // no operator< at all
    auto by_v = [](const NoLess& a, const NoLess& b) { return a.v < b.v; };
    MinHeap<NoLess, decltype(by_v)> h(by_v);                  // lambda comparator
    for (int x : {5, 2, 8}) h.push(NoLess{x});
    CHECK_EQ(h.pop().v, 2);
}

TEST(heap_top_k_edges) {
    std::vector<int> v{5, 1, 9, 3, 7};
    CHECK_EQ(top_k(v, 2), (std::vector<int>{9, 7}));
    CHECK(top_k(v, 0).empty());
    CHECK(top_k(std::vector<int>{}, 3).empty());
    CHECK_EQ(top_k(v, 5), (std::vector<int>{9, 7, 5, 3, 1}));
    CHECK_EQ(top_k(v, 50), (std::vector<int>{9, 7, 5, 3, 1}));   // k > n: everything, largest first
    CHECK_EQ(top_k(v, 2, std::greater<int>()), (std::vector<int>{1, 3}));  // "largest" by greater = smallest
}

TEST(heap_top_k_matches_full_sort_and_timing) {
    std::mt19937 rng(12345);
    std::vector<int> data(100000);
    for (int& x : data) x = static_cast<int>(rng() % 1000000);

    auto t0 = std::chrono::steady_clock::now();
    std::vector<int> fast = top_k(data, 10);
    const double heap_ms = ms_since(t0);

    t0 = std::chrono::steady_clock::now();
    std::vector<int> sorted = data;
    std::sort(sorted.begin(), sorted.end(), std::greater<int>());
    const double sort_ms = ms_since(t0);

    sorted.resize(10);
    CHECK_EQ(fast, sorted);
    std::printf("    [timing] n=100000 k=10: top_k %.3f ms, std::sort %.3f ms\n", heap_ms, sort_ms);
}

// ----------------------------------------------------------------- LRU ----

TEST(lru_get_refreshes_and_put_updates_in_place) {
    LruCache<int, std::string> c(3);
    c.put(1, "a"); c.put(2, "b"); c.put(3, "c");
    CHECK_EQ(c.keys_mru_to_lru(), (std::vector<int>{3, 2, 1}));
    REQUIRE(c.get(1) != nullptr);                               // 1 becomes most recent
    CHECK_EQ(c.keys_mru_to_lru(), (std::vector<int>{1, 3, 2}));
    c.put(2, "B");                                              // update: no eviction, moves to front
    CHECK_EQ(c.size(), std::size_t{3});
    CHECK_EQ(c.stats().evictions, std::size_t{0});
    CHECK_EQ(c.keys_mru_to_lru(), (std::vector<int>{2, 1, 3}));
    REQUIRE(c.get(2) != nullptr);
    CHECK_EQ(*c.get(2), std::string("B"));
    c.put(4, "d");                                              // evicts 3 (least recent)
    CHECK(!c.contains(3));
    CHECK_EQ(c.keys_mru_to_lru(), (std::vector<int>{4, 2, 1}));
}

TEST(lru_capacity_zero_and_one) {
    LruCache<int, int> zero(0);
    zero.put(1, 1);
    CHECK_EQ(zero.size(), std::size_t{0});
    CHECK(zero.get(1) == nullptr);
    CHECK(!zero.contains(1));

    LruCache<int, int> one(1);
    one.put(1, 10);
    one.put(2, 20);                                             // evicts 1
    CHECK(!one.contains(1));
    REQUIRE(one.get(2) != nullptr);
    CHECK_EQ(*one.get(2), 20);
    one.put(2, 21);                                             // update, still one entry
    CHECK_EQ(one.size(), std::size_t{1});
    CHECK_EQ(one.stats().evictions, std::size_t{1});
    CHECK(one.erase(2));
    CHECK_EQ(one.size(), std::size_t{0});
    one.put(3, 30);                                             // usable again after emptying
    CHECK_EQ(one.keys_mru_to_lru(), (std::vector<int>{3}));
}

TEST(lru_erase_head_middle_tail) {
    LruCache<int, int> c(5);
    for (int k = 1; k <= 5; ++k) c.put(k, k);                   // MRU->LRU: 5 4 3 2 1
    CHECK(c.erase(5));                                          // head
    CHECK_EQ(c.keys_mru_to_lru(), (std::vector<int>{4, 3, 2, 1}));
    CHECK(c.erase(3));                                          // middle
    CHECK_EQ(c.keys_mru_to_lru(), (std::vector<int>{4, 2, 1}));
    CHECK(c.erase(1));                                          // tail
    CHECK_EQ(c.keys_mru_to_lru(), (std::vector<int>{4, 2}));
    CHECK(!c.erase(99));                                        // absent
    CHECK_EQ(c.stats().evictions, std::size_t{0});              // erase is not an eviction
    c.put(6, 6); c.put(7, 7); c.put(8, 8); c.put(9, 9);         // fills to 5, then evicts the tail (2)
    CHECK(!c.contains(2));
    CHECK_EQ(c.keys_mru_to_lru(), (std::vector<int>{9, 8, 7, 6, 4}));
}

TEST(lru_stats_and_clear) {
    LruCache<std::string, int> c(2);
    c.put("a", 1);
    CHECK(c.get("a") != nullptr);                               // hit
    CHECK(c.get("zzz") == nullptr);                             // miss
    CHECK(c.get("yyy") == nullptr);                             // miss
    CHECK(c.contains("a"));                                     // contains changes no stats
    c.put("b", 2); c.put("c", 3);                               // one eviction
    CHECK_EQ(c.stats().hits, std::size_t{1});
    CHECK_EQ(c.stats().misses, std::size_t{2});
    CHECK_EQ(c.stats().evictions, std::size_t{1});
    c.clear();
    CHECK_EQ(c.size(), std::size_t{0});
    CHECK(c.keys_mru_to_lru().empty());
    CHECK_EQ(c.stats().hits, std::size_t{1});                   // stats survive clear()
    c.put("x", 9);                                              // still works
    CHECK_EQ(c.size(), std::size_t{1});
}

// ----------------------------------------------------------------- BST ----

namespace {
std::vector<std::uint64_t> ids_of(const MemoryIndex& t) {
    std::vector<std::uint64_t> ids;
    t.for_each_in_order([&](const MemoryRecord& r) { ids.push_back(r.id); });
    return ids;
}
MemoryRecord rec(std::uint64_t id) { return MemoryRecord{id, "m" + std::to_string(id)}; }
}  // namespace

TEST(bst_remove_leaf_one_child_two_children_and_root) {
    MemoryIndex t;
    for (std::uint64_t id : {50, 30, 70, 20, 40, 60, 80, 75}) REQUIRE(t.insert(rec(id)));
    CHECK(t.remove(20));                                        // leaf
    CHECK_EQ(ids_of(t), (std::vector<std::uint64_t>{30, 40, 50, 60, 70, 75, 80}));
    CHECK(t.remove(30));                                        // one child (40)
    CHECK_EQ(ids_of(t), (std::vector<std::uint64_t>{40, 50, 60, 70, 75, 80}));
    CHECK(t.remove(70));                                        // two children; successor 75
    CHECK_EQ(ids_of(t), (std::vector<std::uint64_t>{40, 50, 60, 75, 80}));
    CHECK(t.remove(50));                                        // the root, two children
    CHECK_EQ(ids_of(t), (std::vector<std::uint64_t>{40, 60, 75, 80}));
    CHECK_EQ(t.size(), std::size_t{4});
    CHECK(!t.remove(50));                                       // already gone: false, count unchanged
    CHECK_EQ(t.size(), std::size_t{4});
    for (std::uint64_t id : {40, 60, 75, 80}) CHECK(t.remove(id));   // empty the tree through the root
    CHECK_EQ(t.size(), std::size_t{0});
    CHECK_EQ(t.height(), std::size_t{0});
    CHECK(t.insert(rec(1)));                                    // usable again
    CHECK(t.find(1) != nullptr);
}

TEST(bst_successor_with_right_child_keeps_subtree) {
    MemoryIndex t;
    // 10's right subtree: 20 -> (left 15 -> right 17). The successor of 10 is 15,
    // which has a right child (17) that must not be lost.
    for (std::uint64_t id : {10, 5, 20, 15, 17, 30}) REQUIRE(t.insert(rec(id)));
    CHECK(t.remove(10));
    CHECK_EQ(ids_of(t), (std::vector<std::uint64_t>{5, 15, 17, 20, 30}));
    CHECK(t.find(17) != nullptr);
}

TEST(bst_duplicate_rejected_and_inorder_sorted) {
    MemoryIndex t;
    for (std::uint64_t id : {5, 3, 8, 1, 4, 9, 7}) REQUIRE(t.insert(rec(id)));
    CHECK(!t.insert(MemoryRecord{4, "different text"}));
    CHECK_EQ(t.size(), std::size_t{7});
    REQUIRE(t.find(4) != nullptr);
    CHECK_EQ(t.find(4)->text, std::string("m4"));               // original kept
    CHECK_EQ(ids_of(t), (std::vector<std::uint64_t>{1, 3, 4, 5, 7, 8, 9}));
    CHECK(t.find(6) == nullptr);
}

TEST(bst_height_by_hand_and_printed) {
    MemoryIndex empty;
    CHECK_EQ(empty.height(), std::size_t{0});
    MemoryIndex t;
    t.insert(rec(2));
    CHECK_EQ(t.height(), std::size_t{1});
    t.insert(rec(1)); t.insert(rec(3));
    CHECK_EQ(t.height(), std::size_t{2});                       // balanced: 2 -> {1, 3}
    t.insert(rec(4));
    CHECK_EQ(t.height(), std::size_t{3});                       // 2 -> 3 -> 4 on the right

    MemoryIndex seq, shuf;
    for (std::uint64_t i = 1; i <= 1000; ++i) seq.insert(rec(i));
    std::vector<std::uint64_t> ids(1000);
    for (std::uint64_t i = 0; i < 1000; ++i) ids[i] = i + 1;
    std::mt19937 rng(7);
    std::shuffle(ids.begin(), ids.end(), rng);
    for (std::uint64_t id : ids) shuf.insert(rec(id));
    CHECK_EQ(seq.height(), std::size_t{1000});                  // degenerate: a linked list
    CHECK(shuf.height() < 40);
    std::printf("    [height] ids 1..1000 in order: %zu, shuffled: %zu\n", seq.height(), shuf.height());
}

TEST(bst_many_sequential_ids_and_store) {
    MemoryIndex t;
    for (std::uint64_t i = 1; i <= 5000; ++i) REQUIRE(t.insert(rec(i)));
    CHECK_EQ(t.size(), std::size_t{5000});
    CHECK_EQ(t.height(), std::size_t{5000});
    CHECK(t.find(4999) != nullptr);
    for (std::uint64_t i = 1; i <= 5000; i += 2) CHECK(t.remove(i));   // remove every odd id
    CHECK_EQ(t.size(), std::size_t{2500});
    CHECK(t.find(2) != nullptr);
    CHECK(t.find(3) == nullptr);
}

// ------------------------------------------------------------- Context ----

TEST(ctx_protected_items_survive) {
    std::vector<ContextItem> items{
        {Role::System, 100, false},   // 0 protected (system)
        {Role::Tool, 100, true},      // 1 protected (pinned), even though it is a tool result
        {Role::Tool, 100, false},     // 2 droppable
        {Role::User, 100, false},     // 3 droppable
        {Role::Tool, 100, false},     // 4 recent
        {Role::User, 100, false}};    // 5 recent
    // Total is 600. Dropping tool 2, then user 3 reaches 400, which fits.
    ContextPlan p = select_context(items, 400, 2);
    CHECK_EQ(p.keep, (std::vector<std::size_t>{0, 1, 4, 5}));
    CHECK_EQ(p.total_tokens, std::size_t{400});
    CHECK(!p.over_budget);

    // Budget 300: everything droppable is gone, but the system, pinned and
    // recent items stay anyway, so the plan reports over_budget.
    ContextPlan q = select_context(items, 300, 2);
    CHECK_EQ(q.keep, (std::vector<std::size_t>{0, 1, 4, 5}));
    CHECK_EQ(q.total_tokens, std::size_t{400});
    CHECK(q.over_budget);
}

TEST(ctx_drop_order_tools_then_oldest) {
    std::vector<ContextItem> items{
        {Role::User, 10, false},       // 0
        {Role::Assistant, 10, false},  // 1
        {Role::Tool, 10, false},       // 2
        {Role::User, 10, false},       // 3
        {Role::Assistant, 10, false},  // 4
        {Role::Tool, 10, false},       // 5
        {Role::User, 10, false}};      // 6 recent
    ContextPlan p = select_context(items, 50, 1);              // total 70: drop two items
    CHECK_EQ(p.keep, (std::vector<std::size_t>{0, 1, 3, 4, 6}));   // tools 2 and 5 go
    ContextPlan q = select_context(items, 30, 1);              // total 70: drop four items
    CHECK_EQ(q.keep, (std::vector<std::size_t>{0, 3, 6}));     // then assistants 1 and 4
    CHECK_EQ(q.total_tokens, std::size_t{30});
    CHECK(!q.over_budget);
}

TEST(ctx_over_budget_and_edge_cases) {
    std::vector<ContextItem> items{
        {Role::System, 50, false}, {Role::User, 50, false}, {Role::Assistant, 50, false}};
    ContextPlan fits = select_context(items, 150, 1);          // exactly fits: keep everything
    CHECK_EQ(fits.keep, (std::vector<std::size_t>{0, 1, 2}));
    CHECK(!fits.over_budget);

    ContextPlan tight = select_context(items, 60, 1);          // system + last stay: 100 > 60
    CHECK_EQ(tight.keep, (std::vector<std::size_t>{0, 2}));
    CHECK_EQ(tight.total_tokens, std::size_t{100});
    CHECK(tight.over_budget);

    ContextPlan big_keep = select_context(items, 10, 100);     // keep_recent > size: all protected
    CHECK_EQ(big_keep.keep.size(), std::size_t{3});
    CHECK(big_keep.over_budget);

    ContextPlan none = select_context({}, 10, 4);              // no items at all
    CHECK(none.keep.empty());
    CHECK(!none.over_budget);
}

// -------------------------------------------------------------- Policy ----

TEST(pol_each_policy_allow_deny_ask) {
    CommandRequest ls;  ls.program = "ls";
    CommandRequest rm;  rm.program = "rm"; rm.args = {"-rf", "/"};
    CommandRequest cat; cat.program = "cat"; cat.args = {"a;", "rm", "b"};

    AllowlistPolicy allow({"ls", "cat"});
    CHECK(allow.evaluate(ls).kind == Decision::Kind::Allow);
    CHECK(allow.evaluate(rm).kind == Decision::Kind::Deny);
    CHECK_EQ(allow.evaluate(rm).policy, std::string("allowlist"));
    CHECK(!allow.evaluate(rm).reason.empty());

    ArgumentPatternPolicy pat({";", "rm -rf", ""});             // empty pattern must be ignored
    CHECK(pat.evaluate(ls).kind == Decision::Kind::Allow);
    CHECK(pat.evaluate(rm).kind == Decision::Kind::Deny);      // "rm -rf /" contains "rm -rf"
    CHECK(pat.evaluate(cat).kind == Decision::Kind::Deny);     // contains ";"
    CHECK_EQ(pat.evaluate(cat).policy, std::string("patterns"));

    ConfirmPolicy confirm({"git", "make"});
    CommandRequest git; git.program = "git"; git.args = {"status"};
    CHECK(confirm.evaluate(git).kind == Decision::Kind::Ask);
    CHECK(confirm.evaluate(ls).kind == Decision::Kind::Allow);
    CHECK_EQ(confirm.evaluate(git).policy, std::string("confirm"));
}

TEST(pol_rate_limit_edges) {
    ManualClock clock(0);
    CommandRequest req; req.program = "ls";

    RateLimitPolicy none(0, 10.0, clock);                      // max 0 denies everything
    CHECK(none.evaluate(req).kind == Decision::Kind::Deny);
    CHECK_EQ(none.tracked(), std::size_t{0});

    RateLimitPolicy p(3, 10.0, clock);
    for (int i = 0; i < 3; ++i) CHECK(p.evaluate(req).kind == Decision::Kind::Allow);
    CHECK(p.evaluate(req).kind == Decision::Kind::Deny);       // denied requests are not recorded
    CHECK_EQ(p.tracked(), std::size_t{3});
    clock.advance(9);
    CHECK(p.evaluate(req).kind == Decision::Kind::Deny);       // still inside the window (9 < 10)
    clock.advance(1);                                          // exactly 10 s later: all three expire
    CHECK(p.evaluate(req).kind == Decision::Kind::Allow);
    CHECK_EQ(p.tracked(), std::size_t{1});

    for (int i = 0; i < 1000; ++i) { clock.advance(11); p.evaluate(req); }   // memory stays bounded
    CHECK(p.tracked() <= 3u);
}

TEST(pol_chain_empty_null_short_circuit_and_nesting) {
    CommandRequest req; req.program = "ls";

    PolicyChain empty;
    Decision d = empty.evaluate(req);
    CHECK(d.kind == Decision::Kind::Deny);                     // deny by default
    CHECK_EQ(d.policy, std::string("chain"));
    CHECK(!empty.add(nullptr));
    CHECK_EQ(empty.size(), std::size_t{0});

    PolicyChain all_allow;
    all_allow.add(std::make_unique<FixedPolicy>(Decision::Kind::Allow, "x"));
    all_allow.add(std::make_unique<FixedPolicy>(Decision::Kind::Allow, "y"));
    d = all_allow.evaluate(req);
    CHECK(d.kind == Decision::Kind::Allow);
    CHECK_EQ(d.policy, std::string("chain"));
    CHECK(!d.reason.empty());

    // Nested: the inner chain's Deny comes from the LEAF policy, unchanged,
    // and the policy after the inner chain is never asked.
    auto inner = std::make_unique<PolicyChain>();
    inner->add(std::make_unique<FixedPolicy>(Decision::Kind::Allow, "inner_ok"));
    inner->add(std::make_unique<FixedPolicy>(Decision::Kind::Deny, "leaf_deny"));
    auto after = std::make_unique<FixedPolicy>(Decision::Kind::Allow, "after");
    FixedPolicy* after_ptr = after.get();
    PolicyChain outer;
    outer.add(std::make_unique<FixedPolicy>(Decision::Kind::Ask, "first_ask"));
    outer.add(std::move(inner));
    outer.add(std::move(after));
    d = outer.evaluate(req);
    CHECK(d.kind == Decision::Kind::Deny);                     // Deny beats the earlier Ask
    CHECK_EQ(d.policy, std::string("leaf_deny"));
    CHECK_EQ(after_ptr->calls, 0);
}

TEST(pol_chain_all_three_child_combinations) {
    const Decision::Kind kinds[] = {Decision::Kind::Allow, Decision::Kind::Ask, Decision::Kind::Deny};
    CommandRequest req; req.program = "ls";
    for (Decision::Kind a : kinds) for (Decision::Kind b : kinds) for (Decision::Kind c : kinds) {
        PolicyChain chain;
        chain.add(std::make_unique<FixedPolicy>(a, "a"));
        chain.add(std::make_unique<FixedPolicy>(b, "b"));
        chain.add(std::make_unique<FixedPolicy>(c, "c"));
        Decision d = chain.evaluate(req);
        const Decision::Kind ks[3] = {a, b, c};
        const char* names[3] = {"a", "b", "c"};
        std::string want_policy = "chain";
        Decision::Kind want = Decision::Kind::Allow;
        for (int i = 0; i < 3; ++i) if (ks[i] == Decision::Kind::Deny) { want = Decision::Kind::Deny; want_policy = names[i]; break; }
        if (want != Decision::Kind::Deny)
            for (int i = 0; i < 3; ++i) if (ks[i] == Decision::Kind::Ask) { want = Decision::Kind::Ask; want_policy = names[i]; break; }
        CHECK(d.kind == want);
        CHECK_EQ(d.policy, want_policy);
    }
}

// --------------------------------------------------------------- Graph ----

TEST(graph_chain_self_loop_cycle_and_missing) {
    std::vector<std::string> order;
    std::string err;

    DepGraph chain;                                            // a>b, b>c
    for (const char* n : {"a", "b", "c"}) chain.add_node(n);
    chain.add_edge("a", "b"); chain.add_edge("b", "c");
    REQUIRE(chain.order_from("a", &order, &err));
    CHECK_EQ(order, (std::vector<std::string>{"c", "b", "a"}));

    DepGraph self; self.add_node("a"); self.add_edge("a", "a");
    CHECK(!self.order_from("a", &order, &err));
    CHECK_EQ(err, std::string("cycle: a -> a"));

    DepGraph tri;                                              // a>b, b>c, c>a
    for (const char* n : {"a", "b", "c"}) tri.add_node(n);
    tri.add_edge("a", "b"); tri.add_edge("b", "c"); tri.add_edge("c", "a");
    CHECK(!tri.order_from("a", &order, &err));
    CHECK_EQ(err, std::string("cycle: a -> b -> c -> a"));

    DepGraph off;                                              // a>b, b>c, c>b: cycle not through the root
    for (const char* n : {"a", "b", "c"}) off.add_node(n);
    off.add_edge("a", "b"); off.add_edge("b", "c"); off.add_edge("c", "b");
    CHECK(!off.order_from("a", &order, &err));
    CHECK_EQ(err, std::string("cycle: b -> c -> b"));

    DepGraph miss;                                             // a>b, b>gone
    miss.add_node("a"); miss.add_node("b");
    miss.add_edge("a", "b"); miss.add_edge("b", "gone");
    CHECK(!miss.order_from("a", &order, &err));
    CHECK_EQ(err, std::string("missing: gone (required by b)"));

    CHECK(!miss.order_from("nope", &order, &err));
    CHECK_EQ(err, std::string("unknown: nope"));
}

TEST(graph_diamond_once_and_api_rules) {
    DepGraph g;
    CHECK(g.add_node("a"));
    CHECK(!g.add_node("a"));                                   // duplicate node
    for (const char* n : {"b", "c", "d"}) g.add_node(n);
    CHECK(g.add_edge("a", "b"));
    CHECK(!g.add_edge("a", "b"));                              // duplicate edge
    CHECK(!g.add_edge("zzz", "b"));                            // `from` must exist
    CHECK(g.add_edge("a", "later"));                           // `to` may not exist yet
    CHECK_EQ(g.node_count(), std::size_t{4});
    CHECK_EQ(g.requirements("a"), (std::vector<std::string>{"b", "later"}));
    CHECK(g.requirements("unknown").empty());

    DepGraph dia;
    for (const char* n : {"a", "b", "c", "d"}) dia.add_node(n);
    dia.add_edge("a", "b"); dia.add_edge("a", "c"); dia.add_edge("b", "d"); dia.add_edge("c", "d");
    std::vector<std::string> order; std::string err;
    REQUIRE(dia.order_from("a", &order, &err));
    CHECK_EQ(order, (std::vector<std::string>{"d", "b", "c", "a"}));   // d appears exactly once
}

TEST(graph_dependents_distance_then_name) {
    DepGraph g;                                                // x is required by b and a; b by d; d by c
    for (const char* n : {"x", "a", "b", "c", "d"}) g.add_node(n);
    g.add_edge("b", "x"); g.add_edge("a", "x");
    g.add_edge("d", "b"); g.add_edge("c", "d");
    CHECK_EQ(g.dependents("x"), (std::vector<std::string>{"a", "b", "d", "c"}));
    CHECK(g.dependents("c").empty());                          // nothing depends on c

    g.add_edge("x", "c");                                      // cycle x > c > d > b > x
    CHECK_EQ(g.dependents("x"), (std::vector<std::string>{"a", "b", "d", "c"}));   // terminates, no x

    DepGraph m;                                                // dependents of a missing node
    m.add_node("a"); m.add_edge("a", "ghost");
    CHECK_EQ(m.dependents("ghost"), (std::vector<std::string>{"a"}));
}

TEST(graph_long_chain_does_not_overflow) {
    DepGraph g;
    const int n = 5000;
    for (int i = 0; i < n; ++i) g.add_node("s" + std::to_string(i));
    for (int i = 0; i + 1 < n; ++i) g.add_edge("s" + std::to_string(i), "s" + std::to_string(i + 1));
    std::vector<std::string> order; std::string err;
    REQUIRE(g.order_from("s0", &order, &err));
    CHECK_EQ(order.size(), static_cast<std::size_t>(n));
    CHECK_EQ(order.front(), std::string("s4999"));
    CHECK_EQ(order.back(), std::string("s0"));
    CHECK_EQ(g.dependents("s4999").size(), static_cast<std::size_t>(n - 1));
}

// --------------------------------------------------------------- Index ----

TEST(index_postings_once_per_document_and_empty_cases) {
    SkillIndex ix;
    ix.add(0, "Format format FORMAT numbers");                 // repeats and case: one posting
    ix.add(1, "numbers");
    REQUIRE(ix.postings("format") != nullptr);
    CHECK_EQ(*ix.postings("format"), (std::vector<std::size_t>{0}));
    CHECK_EQ(*ix.postings("numbers"), (std::vector<std::size_t>{0, 1}));
    CHECK(ix.postings("absent") == nullptr);
    CHECK_EQ(ix.word_count(), std::size_t{2});
    CHECK(ix.search("", 5).empty());
    CHECK(ix.search("absent words", 5).empty());
    CHECK(ix.search("numbers", 0).empty());
    CHECK_EQ(ix.search("numbers numbers numbers", 5), (std::vector<std::size_t>{0, 1}));  // repeats count once
    CHECK_EQ(ix.search("format numbers", 1), (std::vector<std::size_t>{0}));
}

TEST(index_agrees_with_linear_search_and_timing) {
    std::mt19937 rng(99);
    std::vector<std::string> vocab;
    for (int i = 0; i < 300; ++i) vocab.push_back("w" + std::to_string(i));

    for (std::size_t n : {100u, 1000u, 5000u}) {
        std::vector<std::string> docs;
        SkillIndex ix;
        for (std::size_t d = 0; d < n; ++d) {
            std::string text;
            for (int w = 0; w < 12; ++w) text += vocab[rng() % vocab.size()] + " ";
            ix.add(d, text);
            docs.push_back(text);
        }
        const std::string query = vocab[rng() % 300] + " " + vocab[rng() % 300];
        CHECK_EQ(ix.search(query, 5), linear_search(docs, query, 5));

        const int reps = n >= 5000 ? 20 : 100;
        std::size_t sink = 0;
        auto t0 = std::chrono::steady_clock::now();
        for (int r = 0; r < reps; ++r) sink += ix.search(query, 5).size();
        const double idx_ms = ms_since(t0) / reps;
        t0 = std::chrono::steady_clock::now();
        for (int r = 0; r < reps; ++r) sink += linear_search(docs, query, 5).size();
        const double lin_ms = ms_since(t0) / reps;
        std::printf("    [timing] %5zu docs: index %.4f ms/query, linear %.4f ms/query (sink %zu)\n",
                    n, idx_ms, lin_ms, sink > 0 ? std::size_t{1} : std::size_t{0});
    }
}

int main(int argc, char** argv) { return mt::run_all(argc, argv); }
