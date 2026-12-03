// src/memory/memory_index.cpp — unbalanced binary search tree keyed by id.
// Spec §4.3.
//
// Every traversal is iterative (a loop, or an explicit std::vector stack), so
// even a degenerate tree with tens of thousands of nodes cannot overflow the
// call stack. The tree is deliberately not balanced: ids arrive in increasing
// order, so it becomes a right spine (height == size).

#include "memory/memory_index.h"

#include <utility>
#include <vector>

MemoryIndex::~MemoryIndex() { destroy(root_); }

// Free a subtree without recursion: keep a stack of nodes still to delete.
void MemoryIndex::destroy(Node* n) {
    if (n == nullptr) return;
    std::vector<Node*> stack;
    stack.push_back(n);
    while (!stack.empty()) {
        Node* cur = stack.back();
        stack.pop_back();
        if (cur->left)  stack.push_back(cur->left);
        if (cur->right) stack.push_back(cur->right);
        delete cur;
    }
}

bool MemoryIndex::insert(MemoryRecord rec) {
    // `link` points at the pointer we will overwrite: root_ or some node's
    // left/right. Walk until it points at nullptr (a free spot).
    Node** link = &root_;
    while (*link != nullptr) {
        if (rec.id == (*link)->rec.id) return false;       // duplicate id
        link = (rec.id < (*link)->rec.id) ? &(*link)->left : &(*link)->right;
    }
    *link = new Node{std::move(rec), nullptr, nullptr};
    ++count_;
    return true;
}

const MemoryRecord* MemoryIndex::find(std::uint64_t id) const {
    const Node* cur = root_;
    while (cur != nullptr) {
        if (id == cur->rec.id) return &cur->rec;
        cur = (id < cur->rec.id) ? cur->left : cur->right;
    }
    return nullptr;
}

bool MemoryIndex::remove(std::uint64_t id) {
    // Find the link (root_ or a parent's child pointer) that points at the node.
    Node** link = &root_;
    while (*link != nullptr && (*link)->rec.id != id) {
        link = (id < (*link)->rec.id) ? &(*link)->left : &(*link)->right;
    }
    if (*link == nullptr) return false;                    // not present

    Node* victim = *link;
    if (victim->left == nullptr) {
        // Leaf or only a right child: splice the right child (maybe null) in.
        *link = victim->right;
        delete victim;
    } else if (victim->right == nullptr) {
        // Only a left child: splice it in.
        *link = victim->left;
        delete victim;
    } else {
        // Two children: the in-order successor is the leftmost node of the
        // right subtree. It has no left child, but may have a right child,
        // which takes the successor's place.
        Node** succ_link = &victim->right;
        while ((*succ_link)->left != nullptr) succ_link = &(*succ_link)->left;
        Node* succ = *succ_link;
        *succ_link = succ->right;
        victim->rec = std::move(succ->rec);                // copy successor's record up
        delete succ;
    }
    --count_;                                              // exactly once per success
    return true;
}

std::size_t MemoryIndex::size() const noexcept { return count_; }

// Longest root-to-leaf path in nodes. Iterative: carry each node's depth.
std::size_t MemoryIndex::height_of(const Node* n) {
    if (n == nullptr) return 0;
    std::size_t best = 0;
    std::vector<std::pair<const Node*, std::size_t>> stack;
    stack.emplace_back(n, 1);
    while (!stack.empty()) {
        auto [cur, depth] = stack.back();
        stack.pop_back();
        if (depth > best) best = depth;
        if (cur->left)  stack.emplace_back(cur->left, depth + 1);
        if (cur->right) stack.emplace_back(cur->right, depth + 1);
    }
    return best;
}

std::size_t MemoryIndex::height() const { return height_of(root_); }

// Iterative in-order traversal: go left as far as possible, visit, go right.
void MemoryIndex::for_each_in_order(const std::function<void(const MemoryRecord&)>& fn) const {
    std::vector<const Node*> stack;
    const Node* cur = root_;
    while (cur != nullptr || !stack.empty()) {
        while (cur != nullptr) {
            stack.push_back(cur);
            cur = cur->left;
        }
        cur = stack.back();
        stack.pop_back();
        fn(cur->rec);
        cur = cur->right;
    }
}

void MemoryIndex::clear() {
    destroy(root_);
    root_ = nullptr;
    count_ = 0;
}
