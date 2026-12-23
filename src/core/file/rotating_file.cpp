#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/rotating_file.hpp>
#include <NeForce/core/string/format.hpp>
#include <NeForce/core/thread/thread.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    bool is_date_suffix(const string& name, const size_t pos) {
        if (name.size() - pos < 10) {
            return false;
        }
        for (size_t i = 0; i < 10; ++i) {
            const char c = name[pos + i];
            if (i == 4 || i == 7) {
                if (c != '-') {
                    return false;
                }
            } else if (c < '0' || c > '9') {
                return false;
            }
        }
        return true;
    }

    bool parse_rotation_name(const string& name, const string& base, string& date, uint64_t& index) {
        if (name.size() < base.size() || !name.starts_with(base)) {
            return false;
        }
        date.clear();
        index = 0;
        size_t pos = base.size();
        if (pos == name.size()) {
            return true;
        }
        if (name[pos] != '.') {
            return false;
        }
        ++pos;
        if (is_date_suffix(name, pos)) {
            date = name.substr(pos, 10);
            pos += 10;
            if (pos == name.size()) {
                return true;
            }
            if (name[pos] != '.') {
                return false;
            }
            ++pos;
        }
        if (pos >= name.size()) {
            return false;
        }
        for (; pos < name.size(); ++pos) {
            const char c = name[pos];
            if (c < '0' || c > '9') {
                return false;
            }
            index = index * 10 + static_cast<uint64_t>(c - '0');
        }
        return true;
    }

    struct rotation_entry {
        string date;
        uint64_t index;
        string name;
        path file;
    };
} // namespace


path rotating_file::path_for(const size_t index) const {
    if (options_.naming == rotating_file::naming::dated) {
        if (current_date_.empty()) {
            if (index == 0) {
                return base_path_;
            }
            return path(format("{}.{}", base_path_.str(), index));
        }
        if (index == 0) {
            return path(format("{}.{}", base_path_.str(), current_date_));
        }
        return path(format("{}.{}.{}", base_path_.str(), current_date_, index));
    }
    if (index == 0) {
        return base_path_;
    }
    return path(format("{}.{}", base_path_.str(), index));
}

vector<size_t> rotating_file::rotated_indices() const {
    vector<size_t> indices;
    const path parent = base_path_.parent_path().empty() ? path(".") : base_path_.parent_path();
    if (!parent.is_directory()) {
        return indices;
    }

    const string_view base_name = base_path_.filename();
    for (const auto& entry: parent.children()) {
        const string_view name = entry.filename();
        if (name.size() <= base_name.size() + 1 || !name.starts_with(base_name)) {
            continue;
        }
        if (name[base_name.size()] != '.') {
            continue;
        }

        const string_view suffix = name.substr(base_name.size() + 1);
        uint64_t value = 0;
        bool valid = !suffix.empty();
        for (const char c: suffix) {
            if (c < '0' || c > '9') {
                valid = false;
                break;
            }
            if (value > 1'000'000'000ULL) {
                valid = false;
                break;
            }
            value = value * 10 + static_cast<uint64_t>(c - '0');
        }
        if (valid && value > 0) {
            indices.push_back(static_cast<size_t>(value));
        }
    }

    sort(indices.begin(), indices.end());
    return indices;
}

vector<path> rotating_file::history_paths() const {
    vector<path> history;
    if (current_index_ != 0 && base_path_.exists()) {
        history.push_back(base_path_);
    }
    for (const size_t index: rotated_indices()) {
        if (index != current_index_) {
            history.push_back(path_for(index));
        }
    }
    return history;
}

bool rotating_file::open_at(const size_t index, const bool truncate) {
    const path target = path_for(index);
    const path parent = target.parent_path();
    if (!parent.empty() && !filesystem::create_directories(parent)) {
        return false;
    }

    const bool append = !truncate && (index == 0 ? options_.append : options_.append_rotated);
    if (!file_.open(target, append, file_access::write, file_shared::share_read_write | file_shared::share_delete,
                    truncate ? file_creation::create_force : file_creation::open_force)) {
        return false;
    }

    current_path_ = target;
    current_index_ = index;
    size_ = truncate ? 0 : file_.size64();
    return true;
}

void rotating_file::report_cleanup_failure(const path& target, const bool async) {
    if (options_.cleanup_error_handler) {
        try {
            options_.cleanup_error_handler(target, async);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            if (!async) {
                throw;
            }
        }
        return;
    }

    if (!async) {
        NEFORCE_THROW_EXCEPTION(file_exception("Failed to remove old file"));
    }
    try {
        NEFORCE_REPORT_EXCEPTION(file_exception("Failed to remove old file"));
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // Cleanup must not terminate a background thread.
    }
}

void rotating_file::remove_stale_files(vector<path> files, const bool async) {
    if (files.empty()) {
        return;
    }

    if (!async) {
        for (const auto& target: files) {
            if (filesystem::remove(target) || !target.exists()) {
                continue;
            }
            report_cleanup_failure(target, false);
        }
        return;
    }

    auto handler = options_.cleanup_error_handler;
    thread([files = move(files), handler = move(handler)]() mutable {
        for (const auto& target: files) {
            if (filesystem::remove(target) || !target.exists()) {
                continue;
            }
            if (handler) {
                try {
                    handler(target, true);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // Asynchronous cleanup must not terminate the process.
                }
            } else {
                try {
                    NEFORCE_REPORT_EXCEPTION(file_exception("Failed to remove old file"));
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // Asynchronous cleanup must not terminate the process.
                }
            }
        }
    }).detach();
}

void rotating_file::cleanup_dated_files(const bool async) {
    const path parent = base_path_.parent_path().empty() ? path(".") : base_path_.parent_path();
    if (!parent.is_directory()) {
        return;
    }

    const string base(base_path_.filename());
    const string active(current_path_.filename());
    vector<rotation_entry> entries;
    for (const auto& candidate: parent.child_files(true)) {
        const string name(candidate.filename());
        rotation_entry entry;
        if (!parse_rotation_name(name, base, entry.date, entry.index)) {
            continue;
        }
        entry.name = name;
        entry.file = candidate;
        entries.push_back(move(entry));
    }

    sort(entries.begin(), entries.end(), [](const rotation_entry& lhs, const rotation_entry& rhs) {
        if (lhs.date != rhs.date) {
            return lhs.date < rhs.date;
        }
        return lhs.index < rhs.index;
    });

    const size_t allowed = options_.max_files + (options_.max_files_includes_current ? 0U : 1U);
    vector<path> stale;
    while (entries.size() > allowed) {
        bool removed = false;
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].name == active) {
                continue;
            }
            stale.push_back(move(entries[i].file));
            entries.erase(entries.begin() + static_cast<ptrdiff_t>(i));
            removed = true;
            break;
        }
        if (!removed) {
            break;
        }
    }
    remove_stale_files(move(stale), async);
}

void rotating_file::cleanup_legacy_files(const bool async) {
    const auto history = history_paths();
    if (history.size() <= options_.max_files) {
        return;
    }

    vector<path> stale;
    for (size_t index = 0; index + options_.max_files < history.size(); ++index) {
        stale.push_back(history[index]);
    }
    remove_stale_files(move(stale), async);
}

void rotating_file::cleanup_old_files(const bool async) {
    if (options_.max_files == 0) {
        return;
    }
    if (options_.naming == rotating_file::naming::dated || options_.max_files_includes_current) {
        cleanup_dated_files(async);
        return;
    }
    cleanup_legacy_files(async);
}

rotating_file::rotating_file(path file, rotating_file::options opts) :
base_path_(move(file)),
current_path_(base_path_),
options_(move(opts)) {
    if (options_.naming == rotating_file::naming::dated && options_.date_provider) {
        current_date_ = options_.date_provider();
    }
    if (!open_at(0, !options_.append)) {
        NEFORCE_THROW_EXCEPTION(file_exception("Failed to open rotating file"));
    }
    cleanup_old_files(false);
}

bool rotating_file::write(const string_view data) {
    if (data.empty()) {
        return true;
    }
    if (!file_.is_opened() && !open_at(current_index_, false)) {
        return false;
    }

    if (options_.rotation_policy) {
        bool should_rotate = false;
        try {
            should_rotate = options_.rotation_policy(size_, static_cast<uint64_t>(data.size()));
        } catch (...) {
            return false;
        }
        if (should_rotate && !rotate()) {
            return false;
        }
    }

    if (options_.reopen_if_missing && !current_path_.exists() && !open_at(current_index_, false)) {
        return false;
    }

    if (options_.max_bytes != 0 && size_ != 0 &&
        (size_ >= options_.max_bytes || data.size() > options_.max_bytes - size_)) {
        if (!rotate()) {
            return false;
        }
    }

    if (!file_.is_opened() && !open_at(current_index_, false)) {
        return false;
    }

    const auto written = file_.write(data.data(), static_cast<file::size_type>(data.size()));
    if (written != data.size()) {
        return false;
    }
    size_ += written;
    return true;
}

bool rotating_file::flush() { return file_.is_opened() && file_.flush(); }

bool rotating_file::rotate() {
    try {
        switch (options_.naming) {
            case rotating_file::naming::indexed:
                return rotate_indexed();
            case rotating_file::naming::dated:
                return rotate_dated();
            case rotating_file::naming::rollover:
            default:
                return rotate_rollover();
        }
    } catch (...) {
        return false;
    }
}

bool rotating_file::rotate_rollover() {
    file_.close();
    const auto indices = rotated_indices();

    if (options_.max_files != 0) {
        for (const size_t index: indices) {
            if (index >= options_.max_files) {
                static_cast<void>(filesystem::remove(path_for(index)));
            }
        }
        for (size_t index = options_.max_files; index > 1; --index) {
            const path from = path_for(index - 1);
            const path to = path_for(index);
            if (!from.exists()) {
                continue;
            }
            if (to.exists()) {
                static_cast<void>(filesystem::remove(to));
            }
            if (!filesystem::rename(from, to)) {
                return false;
            }
        }
    } else {
        for (auto it = indices.rbegin(); it != indices.rend(); ++it) {
            const path from = path_for(*it);
            const path to = path_for(*it + 1);
            if (!from.exists()) {
                continue;
            }
            if (to.exists()) {
                static_cast<void>(filesystem::remove(to));
            }
            if (!filesystem::rename(from, to)) {
                return false;
            }
        }
    }

    if (base_path_.exists()) {
        const path first = path_for(1);
        if (first.exists()) {
            static_cast<void>(filesystem::remove(first));
        }
        if (!filesystem::rename(base_path_, first)) {
            return false;
        }
    }

    if (!open_at(0, true)) {
        return false;
    }
    cleanup_old_files(options_.async_cleanup);
    return true;
}

bool rotating_file::rotate_indexed() {
    file_.close();
    const auto indices = rotated_indices();
    size_t next = 1;
    for (const size_t index: indices) {
        next = max(next, index + 1);
    }
    if (!open_at(next, true)) {
        return false;
    }
    cleanup_old_files(options_.async_cleanup);
    return true;
}

bool rotating_file::rotate_dated() {
    file_.close();
    string next_date = current_date_;
    if (options_.date_provider) {
        next_date = options_.date_provider();
    }
    const bool date_changed = next_date != current_date_;
    const size_t next_index = date_changed ? 0 : current_index_ + 1;
    current_date_ = move(next_date);
    if (!open_at(next_index, !options_.append_rotated)) {
        return false;
    }
    cleanup_old_files(options_.async_cleanup);
    return true;
}

uint64_t rotating_file::size() const noexcept { return size_; }

const path& rotating_file::current_path() const noexcept { return current_path_; }

NEFORCE_END_NAMESPACE__
