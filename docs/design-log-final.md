# Final Project Design Log
**Author:** [YOUR NAME] · **P2 code used:** my own · **P3 code used:** my own
**Tools used:** Claude (Anthropic's AI assistant), with my instructor's permission, to write the first versions of the seven graded structures (`MinHeap`/`top_k`, `LruCache`, `MemoryIndex`, `select_context`, the policies and `PolicyChain`, `DepGraph`, `SkillIndex`), my test suite and a draft of this log. I read, compiled and ran everything, and I can explain it. The sandbox had no CMake, so Claude built with `g++ -Wall -Wextra -Wpedantic -Werror` plus ASan/UBSan. Timings below come from that unoptimized sanitizer build, so absolute numbers are inflated, but the ratios are what matter.

## 1. LRU cache: why get and put are O(1)
**(a) `get` hit on a middle node X** (neighbors P and N). `unlink(X)`: `P->next = N`, `N->prev = P`, then X's own links are cleared. `push_front(X)`: `X->prev = nullptr`, `X->next = head_`, `head_->prev = X`, `head_ = X`. `tail_` is untouched because X was in the middle.
**(b) `put` of a new key into a full cache.** `victim = tail_`; `unlink(victim)` sets `victim->prev->next = nullptr` and `tail_ = victim->prev`; the key is erased from the map, *then* the victim is deleted; a new node is created and linked in with `node->next = head_`, `head_->prev = node`, `head_ = node`; finally the map entry is inserted.
Each operation does one hash lookup (expected O(1)) plus a fixed number of pointer writes that never depend on the list length. No step walks the list, so both are O(1). A 300,000-operation workload ran in about 260 ms under ASan.

## 2. Heap and top_k
`top_k` keeps a heap of at most k items, so each of the n items costs at most one push and one pop of O(log k): O(n log k) in total, with O(k) space. A full sort is O(n log n). Measured on 100,000 random ints with k = 10: `top_k` 11.4 ms vs `std::sort` 97.0 ms. Counting comparator calls shows why: about 100,000 for `top_k` (most items fail the single check against the heap's top) versus roughly 1.7 million for a sort.

## 3. BST height
Inserting ids 1…1000 in order gave height **1000**; the same ids shuffled gave height **19**. Every new id is larger than all existing ones, so it becomes the right child of the previous node, and the tree is a linked list. `find` then walks up to n nodes, O(n) instead of O(log n). Memory ids are assigned 1, 2, 3, …, so the real store always hits the bad case. An AVL tree fixes it by rotating after inserts and removes to keep the height under about 1.44 log₂ n. My code is iterative (loops and an explicit stack), so a 5,000-deep tree causes no stack overflow.

## 4. Three colors in DFS
A node on the current path (gray) and a finished node (black) must be told apart. Take the diamond `a>b, a>c, b>d, c>d`. The DFS finishes `d` under `b`. When it later reaches `d` through `c`, a two-color version only knows "visited" and would report a cycle, but there is none: `d` is finished and was reached by a second route. Only an edge to a *gray* node means we came back to an ancestor. The current path also gives the exact message, e.g. `cycle: a -> c -> a`, because finished nodes are popped off it.

## 5. Inverted index vs. linear scan
Two-word queries, top 5, 12 words per document:

| documents | index (ms/query) | linear (ms/query) |
|---|---|---|
| 100 | 0.036 | 2.90 |
| 1,000 | 0.100 | 29.2 |
| 5,000 | 0.495 | 146.9 |

The linear scan grows in proportion to the collection (50× the documents, about 50× the time). The index only walks the posting lists of the query's words, so it stays roughly 80–300× faster, and the gap widens as the collection grows. Both methods returned identical rankings.

## 6. Threat model
The default chain blocks shell metacharacters (`;`, `|`, `&`, backticks, `$(`, redirects), `rm -rf` and `sudo`, only allows a short list of programs, asks before running programs that can do more, and caps the rate at 5 per minute. It does **not** stop arbitrary code execution through allowed programs: `python3 -c "..."` contains none of the blocked patterns, and `make`, `g++` and `git` can run code from a Makefile, a build or a git config. The confirm prompt is the only barrier there, and it depends on the user reading carefully. It does not restrict paths either, so `cat /etc/passwd` is allowed, and the substring checks can be dodged by building a command inside a script. The rate limit is global, not per program. (All commands are simulated in this project, so none of this can actually happen here.)

## 7. What I would design differently
I would make `MemoryIndex` an AVL tree from the start, since sequential ids make the unbalanced version perform like a list. I would also move the allowlist and patterns to a parsed argument model (checking the program and each argument separately) instead of substring matching on a joined string.
