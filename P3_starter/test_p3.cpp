// tests/p3/test_p3.cpp — YOUR P3 TEST SUITE.
//
// The five tests below are worked examples. Keep them, and add your own
// until you have AT LEAST 15 (spec §6 lists what must be covered).
// Name every test <area>_<what>: reg_ for the registry, ws_ for the
// workspace, calc_ for the calculator.
//
// Build & run:   cmake --build build && ./build/test_p3
// One area:      ./build/test_p3 reg_        (names starting with "reg_")
// One test:      ./build/test_p3 =reg_add_and_find

#include "../mini_test.h"
#include "../test_helpers.h"     // TempDir, write_text, args1, ...

#include "tools/calculator.h"
#include "tools/tool_registry.h"
#include "tools/workspace.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

// A tool whose name you choose — use it to fill the registry in tests.
class NamedTool : public Tool {
public:
    explicit NamedTool(std::string n) : n_(std::move(n)), schema_(JsonValue::object()) {}
    std::string name() const override { return n_; }
    std::string description() const override { return "test tool"; }
    const JsonValue& schema() const override { return schema_; }
    ToolResult invoke(const JsonValue&, ToolContext&) override { return ToolResult::success(n_); }
private:
    std::string n_;
    JsonValue   schema_;   // an empty JSON object: {}
};

// Tokenize with the provided tokenizer, then run YOUR calc_evaluate.
bool eval(const std::string& expr, double* value, std::string* error) {
    std::vector<CalcToken> tokens;
    if (!calc_tokenize(expr, &tokens, error)) return false;
    return calc_evaluate(tokens, value, error);
}

}  // namespace

// ---------------------------------------------------------------- examples

TEST(reg_add_and_find) {
    ToolRegistry r;
    auto t = std::make_unique<NamedTool>("alpha");
    Tool* raw = t.get();                        // remember the address before moving
    REQUIRE(r.add(std::move(t)));
    CHECK(r.size() == 1);
    CHECK(r.find("alpha") == raw);              // same object, not a copy
    CHECK(r.find("beta") == nullptr);
}

TEST(reg_duplicate_keeps_original) {
    ToolRegistry r;
    auto first = std::make_unique<NamedTool>("alpha");
    Tool* original = first.get();
    REQUIRE(r.add(std::move(first)));
    CHECK(!r.add(std::make_unique<NamedTool>("alpha")));
    CHECK(r.find("alpha") == original);
    CHECK(r.size() == 1);
}

TEST(ws_rejects_parent_escape) {
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string reason;
    REQUIRE(ws.resolve("notes/todo.txt", &out, &reason));   // sanity: accepts *something*
    CHECK(out == ws.root() / "notes" / "todo.txt");
    CHECK(!ws.resolve("../etc/passwd", &out, &reason));
    CHECK(!reason.empty());
}

TEST(calc_precedence) {
    double v = 0;
    std::string err;
    REQUIRE(eval("2 + 3 * 4", &v, &err));
    CHECK(v == 14);
}

TEST(calc_division_by_zero) {
    double v = 0;
    std::string err;
    CHECK(!eval("1 / 0", &v, &err));
    CHECK(err == "division by zero");
}

// ------------------------------------------------------------- registry tests

TEST(reg_empty_table) {
    ToolRegistry r;
    CHECK(r.size() == 0);
    CHECK(r.bucket_count() >= 1 && r.bucket_count() <= 64);
    CHECK(r.load_factor() == 0.0);
    CHECK(r.max_probe_length() == 0);
    CHECK(r.find("anything") == nullptr);
}

TEST(reg_null_rejected) {
    ToolRegistry r;
    CHECK(!r.add(nullptr));
    CHECK(r.size() == 0);
}

TEST(reg_find_absent_after_adds) {
    ToolRegistry r;
    REQUIRE(r.add(std::make_unique<NamedTool>("alpha")));
    REQUIRE(r.add(std::make_unique<NamedTool>("beta")));
    CHECK(r.find("gamma") == nullptr);
    CHECK(r.find("") == nullptr);
    CHECK(r.size() == 2);
}

TEST(reg_for_each_visits_each_once) {
    ToolRegistry r;
    const std::vector<std::string> names = {"a", "b", "c", "d", "e"};
    for (const auto& n : names) REQUIRE(r.add(std::make_unique<NamedTool>(n)));
    std::vector<std::string> seen;
    r.for_each([&](const Tool& t) { seen.push_back(t.name()); });
    CHECK(seen.size() == names.size());
    for (const auto& n : names) {
        int count = 0;
        for (const auto& s : seen) if (s == n) ++count;
        CHECK_EQ(count, 1);
    }
}

TEST(reg_hash_is_order_sensitive) {
    CHECK(ToolRegistry::hash("ab") != ToolRegistry::hash("ba"));
    CHECK(ToolRegistry::hash("tool_1234") != ToolRegistry::hash("tool_1243"));
    CHECK(ToolRegistry::hash("abc") != ToolRegistry::hash("abd"));   // last char matters
}

TEST(reg_10000_tools) {
    ToolRegistry r;
    Tool* first = nullptr;
    const int N = 10000;
    for (int i = 0; i < N; ++i) {
        auto t = std::make_unique<NamedTool>("tool_" + std::to_string(i));
        if (i == 0) first = t.get();
        REQUIRE(r.add(std::move(t)));
        REQUIRE(r.load_factor() <= 1.0);
    }
    CHECK(r.size() == static_cast<std::size_t>(N));
    CHECK(r.find("tool_0") == first);                 // pointer survived every resize
    for (int i = 0; i < N; ++i) {
        const std::string n = "tool_" + std::to_string(i);
        Tool* t = r.find(n);
        REQUIRE(t != nullptr);
        CHECK(t->name() == n);
    }
    CHECK(r.find("tool_10000") == nullptr);
    CHECK(r.max_probe_length() <= 64);
    std::printf("[reg_10000_tools] bucket_count=%zu load_factor=%.3f max_probe_length=%zu\n",
                r.bucket_count(), r.load_factor(), r.max_probe_length());
}

TEST(reg_alternative_hash) {
    // Same 10,000 names, same final bucket count, but the weak hash
    // s[0] + s.size(). Count how many names land in each bucket.
    ToolRegistry r;
    const int N = 10000;
    for (int i = 0; i < N; ++i)
        REQUIRE(r.add(std::make_unique<NamedTool>("tool_" + std::to_string(i))));
    const std::size_t buckets = r.bucket_count();

    std::vector<int> weak(buckets, 0), real(buckets, 0);
    for (int i = 0; i < N; ++i) {
        const std::string n = "tool_" + std::to_string(i);
        std::size_t weak_hash = static_cast<unsigned char>(n[0]) + n.size();
        ++weak[weak_hash % buckets];
        ++real[ToolRegistry::hash(n) % buckets];
    }
    int weak_longest = 0, real_longest = 0;
    for (int c : weak) if (c > weak_longest) weak_longest = c;
    for (int c : real) if (c > real_longest) real_longest = c;
    std::printf("[reg_alternative_hash] buckets=%zu  FNV-1a longest chain=%d  weak-hash longest chain=%d\n",
                buckets, real_longest, weak_longest);
    CHECK(static_cast<std::size_t>(real_longest) == r.max_probe_length());
    CHECK(weak_longest > 64);   // the weak hash blows the probe bound
}

// ---------------------------------------------------------- workspace tests

namespace {
// Runs resolve() and returns whether it accepted. `out`/`why` are filled in.
bool res(const Workspace& ws, std::string_view p, fs::path* out, std::string* why) {
    out->clear();
    why->clear();
    return ws.resolve(p, out, why);
}
}  // namespace

TEST(ws_accepts_relative_paths) {
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string why;
    REQUIRE(res(ws, "notes/todo.txt", &out, &why));
    CHECK(out == ws.root() / "notes" / "todo.txt");
    REQUIRE(res(ws, "new/dir/file.txt", &out, &why));      // does not exist yet
    CHECK(out == ws.root() / "new" / "dir" / "file.txt");
}

TEST(ws_normalizes_dots_and_slashes) {
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string why;
    REQUIRE(res(ws, "./notes//todo.txt", &out, &why));
    CHECK(out == ws.root() / "notes" / "todo.txt");
}

TEST(ws_dot_is_root) {
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string why;
    REQUIRE(res(ws, ".", &out, &why));
    CHECK(out == ws.root());
    REQUIRE(res(ws, "a/..", &out, &why));
    CHECK(out == ws.root());
}

TEST(ws_dotdot_that_stays_inside_is_ok) {
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string why;
    REQUIRE(res(ws, "a/../b", &out, &why));
    CHECK(out == ws.root() / "b");
}

TEST(ws_double_dot_inside_a_name_is_ok) {
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string why;
    REQUIRE(res(ws, "my..notes.txt", &out, &why));
    CHECK(out == ws.root() / "my..notes.txt");
}

TEST(ws_rejects_empty_and_nul) {
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string why;
    CHECK(!res(ws, "", &out, &why));
    CHECK(!why.empty());
    const std::string with_nul = std::string("notes") + '\0' + "/x";
    CHECK(with_nul.size() == 8);                           // the NUL really is in there
    CHECK(!res(ws, with_nul, &out, &why));
    CHECK(!why.empty());
}

TEST(ws_rejects_absolute) {
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string why;
    CHECK(!res(ws, "/etc/passwd", &out, &why));
    CHECK(!why.empty());
    // Even an absolute path that points INSIDE the root is refused.
    CHECK(!res(ws, (ws.root() / "notes").string(), &out, &why));
    CHECK(!why.empty());
}

TEST(ws_rejects_dotdot) {
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string why;
    for (const char* bad : {"..", "../etc/passwd", "a/../../b", "../"}) {
        CHECK(!res(ws, bad, &out, &why));
        CHECK(!why.empty());
    }
}

TEST(ws_rejects_climb_and_return) {
    // Climbs above the root and comes back into it. Still refused.
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string why;
    const std::string sneaky =
        "notes/../../" + ws.root().filename().string() + "/notes/todo.txt";
    CHECK(!res(ws, sneaky, &out, &why));
    CHECK(!why.empty());
}

TEST(ws_resolve_does_not_touch_filesystem) {
    TempDir d;
    Workspace ws(d.path());
    fs::path out;
    std::string why;
    REQUIRE(res(ws, "made/up/dirs/file.txt", &out, &why));
    CHECK(!fs::exists(ws.root() / "made"));                // nothing was created
    CHECK(fs::is_empty(ws.root()));
}

// --------------------------------------------------------- calculator tests

namespace {
// Evaluates expr and expects success; returns the value.
double ev(const std::string& expr) {
    double v = 0;
    std::string err;
    const bool ok = eval(expr, &v, &err);
    if (!ok) std::printf("  (eval of \"%s\" failed: %s)\n", expr.c_str(), err.c_str());
    return ok ? v : -999999.0;
}
}  // namespace

TEST(calc_left_to_right) {
    CHECK(ev("10 - 4 - 3") == 3);        // not 10 - (4 - 3) = 9
    CHECK(ev("100 / 10 / 5") == 2);      // not 100 / (10 / 5) = 50
    CHECK(ev("2 * 6 / 4") == 3);
}

TEST(calc_parentheses) {
    CHECK(ev("(2 + 3) * 4") == 20);
    CHECK(ev("2 * (3 + 4) - 5") == 9);   // the Appendix C trace
    CHECK(ev("((1 + 2) * (3 + 4)) / 7") == 3);
    CHECK(ev("(((5)))") == 5);
}

TEST(calc_negative_numbers) {
    CHECK(ev("-3 * -3") == 9);
    CHECK(ev("2 * -3") == -6);
    CHECK(ev("(-1) + 4") == 3);
    CHECK(ev("5 - -2") == 7);
}

TEST(calc_decimals) {
    CHECK(ev("7 / 2") == 3.5);
    CHECK(ev("1.5 * 4") == 6);
    CHECK(ev("0.25 + 0.5") == 0.75);
}

TEST(calc_division_by_zero_in_parens) {
    double v = 0;
    std::string err;
    CHECK(!eval("1 / (2 - 2)", &v, &err));
    CHECK(err == "division by zero");
    err.clear();
    CHECK(!eval("5 + 3 / (4 - 4) * 2", &v, &err));
    CHECK(err == "division by zero");
}

TEST(calc_single_number) {
    CHECK(ev("42") == 42);
    CHECK(ev("-7") == -7);
}

TEST(calc_very_long_expression) {
    // 20,000 '+' terms: 1 + 1 + ... + 1 = 20001. A recursive evaluator would die here.
    std::string expr = "1";
    for (int i = 0; i < 20000; ++i) expr += "+1";
    CHECK(ev(expr) == 20001);
}

TEST(calc_deeply_nested_parentheses) {
    std::string expr(5000, '(');
    expr += "1";
    expr += std::string(5000, ')');
    CHECK(ev(expr) == 1);
}

TEST(calc_malformed_tokens_do_not_crash) {
    // calc_tokenize never produces these, but calc_evaluate must return
    // false instead of crashing if it ever receives them.
    using K = CalcToken::Kind;
    double v = 0;
    std::string err;
    CHECK(!calc_evaluate({}, &v, &err));                           // empty
    err.clear();
    CHECK(!calc_evaluate({{K::RParen, 0}}, &v, &err));             // lone ')'
    CHECK(!err.empty());
    err.clear();
    CHECK(!calc_evaluate({{K::Plus, 0}}, &v, &err));               // lone operator
    CHECK(!err.empty());
    err.clear();
    CHECK(!calc_evaluate({{K::LParen, 0}, {K::Number, 1}}, &v, &err));   // unclosed '('
    CHECK(!err.empty());
}

// ------------------------------------------------------------- your tests
//
// Still to write (spec §6 has the full list). Suggested names:
//   reg_null_rejected, reg_for_each_visits_each_once
//   reg_10000_tools               REQUIRED: print bucket_count / load_factor /
//                                 max_probe_length, check the bound
//   reg_alternative_hash          REQUIRED: longest chain of a weak hash
//   ws_<case>                     REQUIRED: every row of the table in spec §4.4
//   calc_<case>                   left-to-right, parentheses, negatives

int main(int argc, char** argv) { return mt::run_all(argc, argv); }