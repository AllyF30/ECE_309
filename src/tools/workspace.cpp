// src/tools/workspace.cpp — Workspace::resolve (spec §4.4).
//
// A purely lexical check: it looks only at the TEXT of the path and never
// touches the filesystem (no exists(), canonical(), create_directories()).
// That is why it works for files that do not exist yet. Symbolic links are
// handled afterwards by the provided check_symlinks().

#include "tools/workspace.h"

#include <string>

namespace fs = std::filesystem;

bool Workspace::resolve(std::string_view user_path, fs::path* out,
                        std::string* reason) const {
    try {
        // 1. Empty path.
        if (user_path.empty()) {
            *reason = "empty path";
            return false;
        }

        // 2. NUL byte: a string_view can hold one, but the OS would silently
        //    cut the path off there, so "notes\0/../../x" could mean "notes".
        if (user_path.find('\0') != std::string_view::npos) {
            *reason = "path contains a NUL byte";
            return false;
        }

        // 3. Only workspace-relative paths, even if an absolute one happens
        //    to point inside the root.
        const fs::path p{std::string(user_path)};
        if (p.is_absolute() || p.has_root_path()) {
            *reason = "absolute paths are not allowed: " + std::string(user_path);
            return false;
        }

        // 4. Fold ".", duplicate slashes and "x/.." pairs.
        const fs::path n = p.lexically_normal();

        // 5. After normalization a leading ".." means the path climbs above
        //    the root at some point, even if it comes back inside later.
        //    (Checking the first COMPONENT, not searching the text, keeps
        //    legal names like "my..notes.txt".)
        if (!n.empty() && *n.begin() == "..") {
            *reason = "path escapes the workspace: " + std::string(user_path);
            return false;
        }

        // 6. Anchor it under the root. "." (or nothing) means the root itself.
        if (n.empty() || n == ".") {
            *out = root();
        } else {
            *out = root() / n;
        }
        return true;
    } catch (...) {
        // resolve() must not throw (e.g. out of memory): report as a rejection.
        *reason = "could not process path";
        return false;
    }
}
