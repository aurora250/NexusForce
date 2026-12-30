#include <NeForce/core/container/queue.hpp>
#include <NeForce/core/file/path_tree.hpp>
#include <NeForce/core/string/utf.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/config/windef.hpp>
#    include <windef.h>
#    include <WinBase.h>
#    include <fileapi.h>
#    ifdef max
#        undef max
#    endif
#    ifdef min
#        undef min
#    endif
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <dirent.h>
#    include <sys/stat.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    bool resolved_dir_id(const path& p, pair<uint64_t, uint64_t>& out) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        const wstring wp = character::to_wstring(p.view());
        const ::HANDLE h =
                ::CreateFileW(wp.data(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            return false;
        }
        ::BY_HANDLE_FILE_INFORMATION info{};
        const bool ok = ::GetFileInformationByHandle(h, &info) != FALSE;
        ::CloseHandle(h);
        if (!ok) {
            return false;
        }
        out.first = (static_cast<uint64_t>(info.dwVolumeSerialNumber) << 32) | info.nFileIndexHigh;
        out.second = info.nFileIndexLow;
        return true;
#else
        struct ::stat st{};
        if (::stat(p.data(), &st) == -1) {
            return false;
        }
        out.first = static_cast<uint64_t>(st.st_dev);
        out.second = static_cast<uint64_t>(st.st_ino);
        return true;
#endif
    }
} // namespace


path_tree::node::ptr path_tree::node::find_child(const string_view name) const noexcept {
    for (const auto& child: children_) {
        if (child->get_path().filename() == name) {
            return child;
        }
    }
    return nullptr;
}

void path_tree::node::add_child(ptr child) {
    child->parent_ = shared_from_this();
    children_.push_back(move(child));
}

bool path_tree::node::remove_child(const string_view name) noexcept {
    for (auto it = children_.begin(); it != children_.end(); ++it) {
        if ((*it)->get_path().filename() == name) {
            children_.erase(it);
            return true;
        }
    }
    return false;
}

path_tree path_tree::scan(const path& root, const scan_options& options) {
    path_tree tree;

    if (!root.exists()) {
        return tree;
    }

    const node_type root_type = root.is_directory() ? node_type::directory : node_type::file;

    tree.root_ = make_shared<node>(root.absolute(), root_type, 0);

    if (root_type == node_type::directory) {
        vector<pair<uint64_t, uint64_t>> chain;
        if (options.follow_symlinks) {
            pair<uint64_t, uint64_t> root_id;
            if (resolved_dir_id(tree.root_->get_path(), root_id)) {
                chain.push_back({root_id.first, root_id.second});
            }
        }
        scan_impl(tree.root_, options, 1, &chain);
    }

    return tree;
}

void path_tree::scan_impl(const node::ptr& parent, const scan_options& options, const size_t current_depth,
                          vector<pair<uint64_t, uint64_t>>* const chain) {
    if (options.max_depth > 0 && current_depth > options.max_depth) {
        return;
    }

    const path& dir = parent->get_path();

#ifdef NEFORCE_PLATFORM_WINDOWS

    ::WIN32_FIND_DATAW fdata;
    const path search_path = dir / "*";
    const wstring wsearch_path = character::to_wstring(search_path.view());
    const ::HANDLE hFind = ::FindFirstFileW(wsearch_path.data(), &fdata);
    if (hFind == INVALID_HANDLE_VALUE) {
        return;
    }

    do {
        const string name = wcharacter::to_string(fdata.cFileName);
        if (name == "." || name == "..") {
            continue;
        }

        if (!options.include_hidden && !name.empty() && name.front() == '.') {
            continue;
        }

        const path child_path = dir / name.view();
        const bool attr_dir = (fdata.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U;
        const bool attr_reparse = (fdata.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0U;

        // Junction / symbolic-link directories are represented as symlink nodes
        // and are only followed (with cycle detection) when follow_symlinks is requested.
        const bool is_dir = attr_dir && (!attr_reparse || options.follow_symlinks);
        const node_type type = is_dir ? node_type::directory : (attr_reparse ? node_type::symlink : node_type::file);

        bool type_ok = true;
        if (options.files_only && options.dirs_only) {
            type_ok = true;
        } else if (options.files_only) {
            type_ok = !is_dir;
        } else if (options.dirs_only) {
            type_ok = is_dir;
        }

        bool ext_ok = true;
        if (!is_dir && !options.extensions.empty()) {
            const string_view ext = child_path.extension();
            ext_ok = false;
            for (const auto& e: options.extensions) {
                if (ext == e.view()) {
                    ext_ok = true;
                    break;
                }
            }
        }

        auto child_node = make_shared<node>(child_path, type, current_depth);
        child_node->parent_ = parent;

        const bool custom_ok = !options.custom_filter || options.custom_filter(*child_node);

        const bool selected = type_ok && ext_ok && custom_ok;
        if (is_dir && !selected && options.files_only) {
            // files_only does not expose directories,
            // but their descendants must still be reachable from the scanned tree.
            scan_impl(child_node, options, current_depth + 1, chain);
            for (auto& descendant: child_node->children_) {
                descendant->parent_ = parent;
                parent->children_.push_back(descendant);
            }
            continue;
        }
        if (selected) {
            parent->children_.push_back(child_node);
        }

        if (is_dir) {
            node::ptr& recurse_node = selected ? parent->children_.back() : child_node;
            if (options.follow_symlinks && chain != nullptr) {
                pair<uint64_t, uint64_t> id_pair;
                if (resolved_dir_id(child_path, id_pair)) {
                    const pair<uint64_t, uint64_t> id{id_pair.first, id_pair.second};
                    bool seen = false;
                    for (const auto& ancestor: *chain) {
                        if (ancestor == id) {
                            seen = true;
                            break;
                        }
                    }
                    if (seen) {
                        continue; // symlink loop: do not descend again
                    }
                    chain->push_back(id);
                    scan_impl(recurse_node, options, current_depth + 1, chain);
                    chain->pop_back();
                } else {
                    scan_impl(recurse_node, options, current_depth + 1, chain);
                }
            } else {
                scan_impl(recurse_node, options, current_depth + 1, chain);
            }
        }

    } while (::FindNextFileW(hFind, &fdata) == TRUE);

    ::FindClose(hFind);

#else
    ::DIR* dp = ::opendir(dir.data());
    if (dp == nullptr) {
        return;
    }

    const ::dirent* entry = nullptr;

    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    while ((entry = ::readdir(dp)) != nullptr) {
        const string_view name(entry->d_name);
        if (name == "." || name == "..") {
            continue;
        }

        if (!options.include_hidden && !name.empty() && name.front() == '.') {
            continue;
        }

        const path child_path = dir / name;

        auto type = node_type::unknown;
        bool is_dir = false;

#    ifdef _DIRENT_HAVE_D_TYPE
        if (entry->d_type == DT_DIR) {
            type = node_type::directory;
            is_dir = true;
        } else if (entry->d_type == DT_LNK) {
            type = node_type::symlink;
            if (options.follow_symlinks) {
                is_dir = child_path.is_directory();
                if (is_dir) {
                    type = node_type::directory;
                }
            }
        } else if (entry->d_type == DT_REG) {
            type = node_type::file;
        } else {
            struct ::stat st{};
            if (::lstat(child_path.data(), &st) == 0) {
                if (S_ISLNK(st.st_mode)) {
                    type = node_type::symlink;
                    if (options.follow_symlinks) {
                        is_dir = child_path.is_directory();
                        if (is_dir) {
                            type = node_type::directory;
                        }
                    }
                } else if (S_ISDIR(st.st_mode)) {
                    type = node_type::directory;
                    is_dir = true;
                } else if (S_ISREG(st.st_mode)) {
                    type = node_type::file;
                }
            }
        }
#    else
        struct ::stat st{};
        if (::lstat(child_path.data(), &st) == 0) {
            if (S_ISLNK(st.st_mode)) {
                type = node_type::symlink;
                if (options.follow_symlinks) {
                    is_dir = child_path.is_directory();
                    if (is_dir) {
                        type = node_type::directory;
                    }
                }
            } else if (S_ISDIR(st.st_mode)) {
                type = node_type::directory;
                is_dir = true;
            } else if (S_ISREG(st.st_mode)) {
                type = node_type::file;
            }
        }
#    endif

        bool type_ok = true;
        if (options.files_only && options.dirs_only) {
            type_ok = true;
        } else if (options.files_only) {
            type_ok = !is_dir;
        } else if (options.dirs_only) {
            type_ok = is_dir;
        }

        bool ext_ok = true;
        if (!is_dir && !options.extensions.empty()) {
            const string_view ext = child_path.extension();
            ext_ok = false;
            for (const auto& e: options.extensions) {
                if (ext == e) {
                    ext_ok = true;
                    break;
                }
            }
        }

        auto child_node = make_shared<node>(child_path, type, current_depth);
        child_node->parent_ = parent;

        const bool custom_ok = !options.custom_filter || options.custom_filter(*child_node);

        const bool selected = type_ok && ext_ok && custom_ok;
        if (is_dir && !selected && options.files_only) {
            // files_only does not expose directories,
            // but their descendants must still be reachable from the scanned tree.
            scan_impl(child_node, options, current_depth + 1, chain);
            for (auto& descendant: child_node->children_) {
                descendant->parent_ = parent;
                parent->children_.push_back(descendant);
            }
            continue;
        }
        if (selected) {
            parent->children_.push_back(child_node);
        }

        if (is_dir) {
            node::ptr& recurse_node = selected ? parent->children_.back() : child_node;
            if (options.follow_symlinks && chain != nullptr) {
                pair<uint64_t, uint64_t> id_pair;
                if (resolved_dir_id(child_path, id_pair)) {
                    const pair<uint64_t, uint64_t> id{id_pair.first, id_pair.second};
                    bool seen = false;
                    for (const auto& ancestor: *chain) {
                        if (ancestor == id) {
                            seen = true;
                            break;
                        }
                    }
                    if (!seen) {
                        chain->push_back(id);
                        scan_impl(recurse_node, options, current_depth + 1, chain);
                        chain->pop_back();
                    }
                } else {
                    scan_impl(recurse_node, options, current_depth + 1, chain);
                }
            } else {
                scan_impl(recurse_node, options, current_depth + 1, chain);
            }
        }
    }

    ::closedir(dp);
#endif
}

size_t path_tree::size() const {
    if (!root_) {
        return 0;
    }
    size_t count = 0;
    traverse_dfs([&count](const node& /*n*/) -> visit_result {
        ++count;
        return visit_result::proceed;
    });
    return count;
}

size_t path_tree::max_depth() const {
    if (!root_) {
        return 0;
    }
    size_t max_d = 0;
    traverse_dfs([&max_d](const node& n) -> visit_result {
        max_d = max(max_d, n.depth());
        return visit_result::proceed;
    });
    return max_d;
}

path_tree::node::ptr path_tree::find(const path& p) const {
    if (!root_) {
        return nullptr;
    }

    const path target = p.absolute();

    node::ptr result;
    traverse_dfs([&result, &target](const node& n) -> visit_result {
        if (n.get_path() == target) {
            result = const_cast<node&>(n).shared_from_this();
            return visit_result::stop;
        }
        return visit_result::proceed;
    });
    return result;
}

vector<path_tree::node::ptr> path_tree::find_all(const string_view name) const {
    return find_if([name](const node& n) { return n.get_path().filename() == name; });
}

vector<path_tree::node::ptr> path_tree::find_if(const filter& f) const {
    vector<node::ptr> result;
    collect_impl(root_, f, result);
    return result;
}

vector<path_tree::node::ptr> path_tree::find_by_extension(const string_view ext) const {
    return find_if([ext](const node& n) { return n.is_file() && n.get_path().extension() == ext; });
}

void path_tree::collect_impl(const node::ptr& current, const filter& f, vector<node::ptr>& result) {
    if (!current) {
        return;
    }
    if (f(*current)) {
        result.push_back(current);
    }
    for (const auto& child: current->children_) {
        collect_impl(child, f, result);
    }
}

void path_tree::traverse_dfs(const visitor& visitor) const {
    if (!root_) {
        return;
    }
    bool stopped = false;
    traverse_dfs_impl(root_, visitor, stopped);
}

void path_tree::traverse_dfs_impl(const node::ptr& current, const visitor& v, bool& stopped) {
    if (!current || stopped) {
        return;
    }

    const visit_result res = v(*current);

    switch (res) {
        case visit_result::stop: {
            stopped = true;
            return;
        }
        case visit_result::skip: {
            return;
        }
        default: {
            break;
        }
    }

    for (const auto& child: current->children_) {
        if (stopped) {
            break;
        }
        traverse_dfs_impl(child, v, stopped);
    }
}

void path_tree::traverse_bfs(const visitor& visitor) const {
    if (!root_) {
        return;
    }

    queue<node::ptr> q;
    q.push(root_);

    while (!q.empty()) {
        node::ptr current = q.front();
        q.pop();

        const visit_result res = visitor(*current);
        if (res == visit_result::stop) {
            return;
        }
        if (res == visit_result::skip) {
            continue;
        }

        for (const auto& child: current->children_) {
            q.push(child);
        }
    }
}

void path_tree::traverse_files(const visitor& visitor) const {
    traverse_dfs([&visitor](const node& n) -> visit_result {
        if (n.is_file()) {
            return visitor(n);
        }
        return visit_result::proceed;
    });
}

void path_tree::traverse_dirs(const visitor& visitor) const {
    traverse_dfs([&visitor](const node& n) -> visit_result {
        if (n.is_directory()) {
            return visitor(n);
        }
        return visit_result::proceed;
    });
}

path_tree::node::ptr path_tree::insert(const path& p, const node_type type) {
    if (!root_) {
        return nullptr;
    }

    path rel;
    if (p.empty()) {
        return root_;
    }

    if (!p.view().empty() && (p.view()[0] == '/' || p.view()[0] == '\\'
#ifdef NEFORCE_PLATFORM_WINDOWS
                              || (p.view().size() >= 2 && p.view()[1] == ':')
#endif
                                      )) {
        const string_view root_str = root_->get_path().view();
        const string_view p_str = p.view();
        if (p_str.size() >= root_str.size() && p_str.starts_with(root_str)) {
            size_t offset = root_str.size();
            while (offset < p_str.size() && (p_str[offset] == '/' || p_str[offset] == '\\')) {
                ++offset;
            }
            rel = path(p_str.substr(offset));
        } else {
            rel = p;
        }
    } else {
        rel = p;
    }

    node::ptr current = root_;

    for (auto it = rel.begin(); it != rel.end(); ++it) {
        const string_view part = *it;
        if (part.empty() || part == ".") {
            continue;
        }

        node::ptr child = current->find_child(part);
        if (!child) {
            auto next_it = it;
            ++next_it;
            const bool is_last = (next_it == rel.end());
            const node_type child_type = is_last ? type : node_type::directory;

            child = make_shared<node>(current->get_path() / part, child_type, current->depth_ + 1);
            current->add_child(child);
        }
        current = child;
    }

    return current;
}

bool path_tree::remove(const path& p) {
    if (!root_) {
        return false;
    }

    const node::ptr target = find(p);
    if (!target) {
        return false;
    }
    if (target->is_root()) {
        root_ = nullptr;
        return true;
    }

    const node::ptr parent = target->parent();
    if (!parent) {
        return false;
    }

    return parent->remove_child(target->get_path().filename());
}

void path_tree::merge(const path_tree& other) {
    if (!other.root_) {
        return;
    }

    if (!root_) {
        root_ = make_shared<node>(other.root_->get_path(), other.root_->type(), 0);
    }

    other.traverse_dfs([this](const node& n) -> visit_result {
        if (!n.is_root()) {
            this->insert(n.get_path(), n.type());
        }
        return visit_result::proceed;
    });
}

path_tree path_tree::subtree(const path& p) const {
    const node::ptr target = find(p);
    if (!target) {
        return {};
    }

    path_tree result;
    result.root_ = clone_node(target, nullptr, 0);
    return result;
}

path_tree::node::ptr path_tree::clone_node(const node::ptr& src, const node::ptr& new_parent, const size_t depth) {
    if (!src) {
        return nullptr;
    }

    auto cloned = make_shared<node>(src->get_path(), src->type(), depth);
    if (new_parent) {
        cloned->parent_ = new_parent;
    }

    for (const auto& child: src->children_) {
        auto cloned_child = clone_node(child, cloned, depth + 1);
        cloned->children_.push_back(cloned_child);
    }
    return cloned;
}

path_tree path_tree::prune(const filter& f) const {
    if (!root_) {
        return {};
    }

    path_tree result;
    result.root_ = prune_impl(root_, f, nullptr, 0);
    return result;
}

path_tree::node::ptr path_tree::prune_impl(const node::ptr& src, const filter& f, const node::ptr& new_parent,
                                           const size_t depth) {
    if (!src) {
        return nullptr;
    }

    shared_ptr<node> cloned = make_shared<node>(src->get_path(), src->type(), depth);
    if (new_parent) {
        cloned->parent_ = new_parent;
    }

    for (const auto& child: src->children_) {
        auto pruned_child = prune_impl(child, f, cloned, depth + 1);
        if (pruned_child) {
            cloned->children_.push_back(pruned_child);
        }
    }

    if (src->is_directory()) {
        if (!cloned->children_.empty() || f(*src)) {
            return cloned;
        }
        return nullptr;
    }

    return f(*src) ? cloned : nullptr;
}

vector<path> path_tree::all_paths() const {
    vector<path> result;
    traverse_dfs([&result](const node& n) -> visit_result {
        result.push_back(n.get_path());
        return visit_result::proceed;
    });
    return result;
}

vector<path> path_tree::all_file_paths() const {
    vector<path> result;
    traverse_files([&result](const node& n) -> visit_result {
        result.push_back(n.get_path());
        return visit_result::proceed;
    });
    return result;
}

vector<path> path_tree::all_dir_paths() const {
    vector<path> result;
    traverse_dirs([&result](const node& n) -> visit_result {
        result.push_back(n.get_path());
        return visit_result::proceed;
    });
    return result;
}

string path_tree::to_string() const {
    if (!root_) {
        return {};
    }
    return to_string_impl(root_, "  ", 0);
}

string path_tree::to_string(const string_view indent) const {
    if (!root_) {
        return {};
    }
    return to_string_impl(root_, indent, 0);
}

string path_tree::to_string_impl(const node::ptr& n, const string_view indent, const size_t depth) {
    if (!n) {
        return {};
    }

    string result;
    for (size_t i = 0; i < depth; ++i) {
        result += indent;
    }

    const string_view fname = n->is_root() ? n->get_path().view() : n->get_path().filename();

    result += fname;
    if (n->is_directory()) {
        result += '/';
    }
    result += '\n';

    for (const auto& child: n->children_) {
        result += to_string_impl(child, indent, depth + 1);
    }
    return result;
}

NEFORCE_END_NAMESPACE__
