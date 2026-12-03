// src/skills/dep_graph.cpp — directed dependency graph: DFS load order with
// three-color cycle detection, and BFS for "what depends on this?". Spec §6.2.
//
// An edge from -> to means "from requires to". The DFS is iterative (an
// explicit stack of frames), so a 5,000-skill chain cannot overflow the call
// stack.

#include "skills/dep_graph.h"

#include <algorithm>
#include <utility>

bool DepGraph::add_node(const std::string& name) {
    return requires_.emplace(name, std::vector<std::string>{}).second;
}

bool DepGraph::add_edge(const std::string& from, const std::string& to) {
    auto it = requires_.find(from);
    if (it == requires_.end()) return false;                  // `from` must be a node

    std::vector<std::string>& reqs = it->second;
    if (std::find(reqs.begin(), reqs.end(), to) != reqs.end()) return false;   // duplicate

    reqs.push_back(to);                                       // `to` need not exist yet
    required_by_[to].push_back(from);                         // reversed edge, for BFS
    return true;
}

bool DepGraph::has_node(const std::string& name) const {
    return requires_.find(name) != requires_.end();
}

std::size_t DepGraph::node_count() const noexcept { return requires_.size(); }

const std::vector<std::string>& DepGraph::requirements(const std::string& name) const {
    static const std::vector<std::string> kNone;
    auto it = requires_.find(name);
    return it == requires_.end() ? kNone : it->second;
}

bool DepGraph::order_from(const std::string& root, std::vector<std::string>* out,
                          std::string* error) const {
    if (!has_node(root)) {
        *error = "unknown: " + root;
        return false;
    }

    enum Color { kWhite = 0, kGray = 1, kBlack = 2 };          // absent from the map == white
    std::unordered_map<std::string, int> color;

    // One frame per node on the current DFS path: the node and the index of
    // the next requirement to look at. `path` mirrors the gray nodes by name
    // (needed for the cycle message).
    struct Frame {
        const std::string* node;
        std::size_t        next;
    };
    std::vector<Frame>       stack;
    std::vector<std::string> path;
    std::vector<std::string> order;

    auto enter = [&](const std::string& node) {
        color[node] = kGray;
        path.push_back(node);
        stack.push_back({&node, 0});
    };
    enter(root);

    while (!stack.empty()) {
        const std::string&              cur  = *stack.back().node;
        const std::vector<std::string>& reqs = requirements(cur);

        if (stack.back().next < reqs.size()) {
            const std::string& x = reqs[stack.back().next++];

            if (!has_node(x)) {                               // 1. missing
                *error = "missing: " + x + " (required by " + cur + ")";
                return false;
            }
            auto cit = color.find(x);
            const int c = (cit == color.end()) ? kWhite : cit->second;
            if (c == kGray) {                                 // 2. back edge: cycle
                auto start = std::find(path.begin(), path.end(), x);
                std::string msg = "cycle: ";
                for (auto p = start; p != path.end(); ++p) msg += *p + " -> ";
                msg += x;
                *error = msg;
                return false;
            }
            if (c == kWhite) enter(x);                        // 3. visit
            // 4. black: already finished, skip.
        } else {
            color[cur] = kBlack;                              // finished: post-order
            order.push_back(cur);
            path.pop_back();
            stack.pop_back();
        }
    }

    *out = std::move(order);
    return true;
}

std::vector<std::string> DepGraph::dependents(const std::string& name) const {
    std::vector<std::string> result;

    std::unordered_map<std::string, bool> seen;
    seen[name] = true;                                        // never report `name` itself

    std::vector<std::string> level{name};                     // BFS one level at a time
    while (!level.empty()) {
        std::vector<std::string> next;
        for (const std::string& node : level) {
            auto it = required_by_.find(node);
            if (it == required_by_.end()) continue;
            for (const std::string& dep : it->second) {
                if (seen.emplace(dep, true).second) next.push_back(dep);
            }
        }
        std::sort(next.begin(), next.end());                  // alphabetical within a distance
        result.insert(result.end(), next.begin(), next.end());
        level = std::move(next);
    }
    return result;
}
