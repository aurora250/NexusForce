#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/file/path_tree.hpp>
#include <NeForce/core/string/utf.hpp>
#include <NeForce/core/system/environment.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/config/windef.hpp>
#    include <windef.h>
#    include <WinBase.h>
#    ifdef max
#        undef max
#    endif
#    ifdef min
#        undef min
#    endif
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <cstdlib>
#    include <climits>
#    include <dirent.h>
#    include <fcntl.h>
#    include <sys/stat.h>
#    include <unistd.h>
#endif
#ifdef NEFORCE_PLATFORM_FREEBSD
#    include <sys/sysctl.h>
#    include <sys/types.h>
#endif
#ifdef NEFORCE_PLATFORM_MACOS
#    include <mach-o/dyld.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

void path::split_iterator::find_next() {
    const size_t sz = path_->size();
    const size_t pos = start_;

#ifdef NEFORCE_PLATFORM_WINDOWS
    if (pos == 0 && sz > 1 && (*path_)[1] == ':') {
        current_part_ = path_->head(2);
        start_ = 2;
        while (start_ < sz && ((*path_)[start_] == '/' || (*path_)[start_] == '\\')) {
            ++start_;
        }
        end_ = start_ - 1;
        done_ = false;
        return;
    }
#endif

    const size_t sep_pos = path_->find_first_of(spliter, pos);
    if (sep_pos == string::npos) {
        current_part_ = path_->tail(pos);
        end_ = sz;
    } else {
        current_part_ = path_->substr(pos, sep_pos - pos);
        end_ = sep_pos;
    }
}

vector<string> path::components() const {
    vector<string> result;
    for (const auto& part: *this) {
        if (!part.empty()) {
            result.push_back(string{part});
        }
    }
    return result;
}

path path::parent_path() const {
    if (path_.empty()) {
        return path{};
    }

    const size_t last_sep = path_.find_last_of(spliter);
    if (last_sep == string::npos) {
        return path{};
    }
    if (last_sep == 0) {
        return path{"/"};
    }

    return path{path_.head(last_sep)};
}

string_view path::filename() const noexcept {
    if (path_.empty()) {
        return {};
    }

    const size_t last_sep = path_.find_last_of(spliter);
    if (last_sep == string::npos) {
        return path_.view();
    }
    return path_.view().tail(last_sep + 1);
}

string_view path::stem() const noexcept {
    const string_view fname = filename();
    if (fname.empty()) {
        return {};
    }

    const size_t last_dot = fname.find_last_of('.');
    if (last_dot == string::npos || last_dot == 0) {
        return fname;
    }

    return fname.head(last_dot);
}

string_view path::extension() const noexcept { return path::extension(path_.view()); }

string_view path::extension(const string_view path) noexcept {
    const size_t last_sep = path.find_last_of(spliter);
    const string_view filename = last_sep == string::npos ? path : path.tail(last_sep + 1);

    const size_t last_dot = filename.find_last_of('.');
    if (last_dot == string::npos || last_dot == 0 || last_dot == filename.size() - 1) {
        return {};
    }
    return filename.tail(last_dot + 1);
}

path path::lexically_normal() const {
    if (path_.empty()) {
        return path(".");
    }

    string result;
    string drive_prefix;
    vector<string_view> parts;

    size_t start = 0;
    const size_t length = path_.size();
    bool is_absolute = false;

#ifdef NEFORCE_PLATFORM_WINDOWS
    // Handles the "C:" drive letter or the "\\" network path prefix
    if (length >= 2 && path_[1] == ':') {
        drive_prefix = path_.view(0, 2);
        start = 2;
        // If the driver is immediately followed by a separator, the path is an absolute path
        if (length > 2 && (path_[2] == '\\' || path_[2] == '/')) {
            is_absolute = true;
            start = 3;
        }
    } else if (length >= 2 && path_[0] == '\\' && path_[1] == '\\') {
        // UNC path
        is_absolute = true;
        drive_prefix = "\\\\";
        start = 2;
    } else if (!path_.empty() && (path_[0] == '\\' || path_[0] == '/')) {
        // absolute path without driver letters
        is_absolute = true;
        start = 1;
    }

    result = drive_prefix;

#else
    // Check if it starts with '/'
    if (!path_.empty() && path_[0] == '/') {
        is_absolute = true;
        start = 1;
    }
#endif

    // Split the path into components
    size_t pos = start;
    while (pos < length) {
        size_t next_sep = pos;
        while (next_sep < length && path_[next_sep] != '/' && path_[next_sep] != '\\') {
            ++next_sep;
        }

        if (next_sep > pos) {
            string_view part = path_.view().substr(pos, next_sep - pos);
            parts.push_back(part);
        }

        pos = (next_sep < length) ? next_sep + 1 : length;
    }

    // Standardized components
    vector<string_view> normalized;
    for (const auto& part: parts) {
        if (part.empty() || part == ".") {
            continue;
        }
        if (part == "..") {
            if (!normalized.empty() && normalized.back() != "..") {
                normalized.pop_back();
            } else if (!is_absolute) {
                normalized.push_back(part);
            }
        } else {
            normalized.push_back(part);
        }
    }

    // Reconstruct the normalized path string
    if (is_absolute) {
        result += preferred_separator;
    }

    for (size_t i = 0; i < normalized.size(); ++i) {
        if (i > 0) {
            result += preferred_separator;
        }
        result += normalized[i];
    }

    if (result.empty()) {
        return path(".");
    }

    // Handles situations where all components are eliminated on the absolute path
    if (is_absolute && normalized.empty()) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return path(drive_prefix + preferred_separator);
#else
        return path("/");
#endif
    }

    return path(move(result));
}

path path::absolute(const path& base) const {
    if (this->empty()) {
        return path{};
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    wchar_t buffer[MAX_PATH];
    const wstring wpath = character::to_wstring(path_.view());
    const size_t len = ::GetFullPathNameW(wpath.data(), MAX_PATH, buffer, nullptr);
    if (len == 0) {
        return *this;
    }
    return path(wcharacter::to_string({buffer, len}));

#else
    char buf[PATH_MAX];
    if (::realpath(path_.data(), buf) != nullptr) {
        return path(string(buf));
    }
    if (path_.empty()) {
        return base;
    }
    if (path_[0] == '/') {
        return *this;
    }
    const path joined = base / *this;
    return joined.lexically_normal();
#endif
}

bool path::is_absolute() const noexcept {
    if (path_.empty()) {
        return false;
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (path_.size() >= 2 && path_[1] == ':') {
        return path_.size() >= 3 && (path_[2] == '/' || path_[2] == '\\');
    }
    return !path_.empty() && (path_[0] == '/' || path_[0] == '\\');
#else
    return path_[0] == '/';
#endif
}

path path::canonical() const {
    if (path_.empty()) {
        return {};
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    const wstring wide_path = character::to_wstring(path_.view());
    const ::HANDLE handle = ::CreateFileW(wide_path.data(), FILE_READ_ATTRIBUTES,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                          OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return {};
    }
    const ::DWORD length = ::GetFinalPathNameByHandleW(handle, nullptr, 0, VOLUME_NAME_DOS);
    if (length == 0) {
        ::CloseHandle(handle);
        return {};
    }
    wstring buffer(length, L'\0');
    const ::DWORD written = ::GetFinalPathNameByHandleW(handle, buffer.data(), length, VOLUME_NAME_DOS);
    ::CloseHandle(handle);
    if (written == 0 || written >= length) {
        return {};
    }
    buffer.resize(written);
    string result = wcharacter::to_string(buffer.view());
    if (result.view().starts_with(R"(\\?\)")) {
        result = result.substr(4);
        if (result.starts_with("UNC\\")) {
            result = "\\\\" + result.substr(4);
        }
    }
    return path{move(result)};
#else
    char buffer[PATH_MAX];
    if (::realpath(path_.data(), buffer) == nullptr) {
        return {};
    }
    return path{string{buffer}};
#endif
}

path path::weakly_canonical() const {
    if (path_.empty()) {
        return {};
    }
    path direct = canonical();
    if (!direct.empty()) {
        return move(direct);
    }
    path current = absolute().lexically_normal();
    vector<string> tail;
    while (!current.empty()) {
        const path resolved = current.canonical();
        if (!resolved.empty()) {
            path result = resolved;
            for (auto it = tail.rbegin(); it != tail.rend(); ++it) {
                result /= it->view();
            }
            return result.lexically_normal();
        }
        const string name{current.filename()};
        if (!name.empty() && name != "." && name != "..") {
            tail.push_back(name);
        }
        const path parent = current.parent_path();
        if (parent == current) {
            break;
        }
        current = parent;
    }
    return absolute().lexically_normal();
}

bool path::is_within(const path& base) const {
    if (base.empty()) {
        return false;
    }
    const path target = weakly_canonical();
    const path root = base.weakly_canonical();
    if (target.empty() || root.empty()) {
        return false;
    }
    const path relative_path = target.relative(root);
    if (relative_path == path{"."}) {
        return true;
    }
    if (relative_path.is_absolute()) {
        return false;
    }
    const auto first = relative_path.begin();
    return first != relative_path.end() && *first != "..";
}

path path::relative(const path& base) const {
    const path abs_path = this->absolute();
    const path abs_base = base.absolute();

    vector<string> this_parts;
    for (auto it = abs_path.begin(); it != abs_path.end(); ++it) {
        this_parts.push_back(*it);
    }

    vector<string> base_parts;
    for (auto it = abs_base.begin(); it != abs_base.end(); ++it) {
        base_parts.push_back(*it);
    }

    size_t i = 0;
    const size_t n = min(this_parts.size(), base_parts.size());
    const auto same_component = [](const string& lhs, const string& rhs) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return lhs.compare_ignore_case(rhs) == 0;
#else
        return lhs == rhs;
#endif
    };
    while (i < n && same_component(this_parts[i], base_parts[i])) {
        ++i;
    }

    string result;
    for (size_t j = i; j < base_parts.size(); ++j) {
        if (!result.empty()) {
            result += preferred_separator;
        }
        result += "..";
    }
    for (size_t j = i; j < this_parts.size(); ++j) {
        if (!result.empty()) {
            result += preferred_separator;
        }
        result += this_parts[j];
    }
    if (result.empty()) {
        result = ".";
    }

    return path(move(result));
}


path path::current_path() { return path(environment::current_directory()); }

path path::temp_directory_path() {
    string temp(environment::temp_directory());
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (!temp.empty() && (temp.back() == '\\' || temp.back() == '/')) {
        temp.pop_back();
    }
#endif
    return path(move(temp));
}

path path::current_executable_path() {
#ifdef NEFORCE_PLATFORM_WINDOWS
    wchar_t buf[MAX_PATH];
    size_t len = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0) {
        return {};
    }
    return path{wcharacter::to_string({buf, len})};
#elif defined(NEFORCE_PLATFORM_FREEBSD)
    constexpr int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    char buf[PATH_MAX] = {};
    size_t len = sizeof(buf) - 1;
    if (::sysctl(mib, 4, buf, &len, nullptr, 0) != 0 || len == 0) {
        return {};
    }
    if (buf[len - 1] == '\0') {
        --len;
    }
    return path{string_view{buf, len}};
#elif defined(NEFORCE_PLATFORM_MACOS)
    uint32_t size = 0;
    ::_NSGetExecutablePath(nullptr, &size);
    if (size == 0) {
        return {};
    }
    vector<char> buf(static_cast<size_t>(size), '\0');
    if (::_NSGetExecutablePath(buf.data(), &size) != 0) {
        return {};
    }
    return path{string_view{buf.data()}};
#else
    char buf[PATH_MAX];
    const ssize_t len = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len == -1) {
        return {};
    }
    buf[len] = '\0';
    return path{string_view{buf, static_cast<size_t>(len)}};
#endif
}

path& path::operator/=(const path& other) {
    if (other.empty()) {
        return *this;
    }

    if (path_.empty()) {
        path_ = other.path_;
        return *this;
    }

    const char back = path_.back();
    const bool left_has_sep = (back == '/' || back == '\\');
    const char front = other.path_.front();
    const bool right_has_sep = (front == '/' || front == '\\');

    if (left_has_sep && right_has_sep) {
        path_ += other.path_.tail(1);
    } else if (!left_has_sep && !right_has_sep) {
        path_ += preferred_separator;
        path_ += other.path_;
    } else {
        path_ += other.path_;
    }

    return *this;
}

path& path::operator+=(const string_view text) {
    path_ += text;
    return *this;
}

path& path::operator+=(const char ch) {
    path_ += ch;
    return *this;
}

path& path::operator/=(const string_view other) {
    if (other.empty()) {
        return *this;
    }

    if (path_.empty()) {
        path_ = other;
        return *this;
    }

    const char back = path_.back();
    const bool left_has_sep = (back == '/' || back == '\\');
    const bool right_has_sep = (!other.empty() && (other.front() == '/' || other.front() == '\\'));

    if (left_has_sep && right_has_sep) {
        path_ += other.tail(1);
    } else if (!left_has_sep && !right_has_sep) {
        path_ += preferred_separator;
        path_ += other;
    } else {
        path_ += other;
    }

    return *this;
}

path path::operator/(const path& other) const {
    path result = *this;
    result /= other;
    return result;
}

path path::operator/(const string_view pth) const {
    path result = *this;
    result /= pth;
    return result;
}

path_tree path::to_tree() const { return path_tree::scan(*this, path_tree::scan_options{}); }

vector<path> path::children(const bool include_hidden) const {
    path_tree::scan_options opts;
    opts.max_depth = 1;
    opts.include_hidden = include_hidden;
    const path_tree tree = path_tree::scan(*this, opts);

    vector<path> result;
    if (!tree.empty() && tree.root()) {
        for (const auto& child: tree.root()->children()) {
            result.push_back(child->get_path());
        }
    }
    return result;
}

vector<path> path::child_files(const bool include_hidden) const {
    path_tree::scan_options opts;
    opts.max_depth = 1;
    opts.include_hidden = include_hidden;
    opts.files_only = true;
    const path_tree tree = path_tree::scan(*this, opts);

    vector<path> result;
    if (!tree.empty() && tree.root()) {
        for (const auto& child: tree.root()->children()) {
            result.push_back(child->get_path());
        }
    }
    return result;
}

vector<path> path::child_dirs(const bool include_hidden) const {
    path_tree::scan_options opts;
    opts.max_depth = 1;
    opts.include_hidden = include_hidden;
    opts.dirs_only = true;
    const path_tree tree = path_tree::scan(*this, opts);

    vector<path> result;
    if (!tree.empty() && tree.root()) {
        for (const auto& child: tree.root()->children()) {
            result.push_back(child->get_path());
        }
    }
    return result;
}

bool path::exists() const { return path::exists(path_); }

bool path::exists(const string& path) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const wstring wpath = character::to_wstring(path.view());
    return ::GetFileAttributesW(wpath.data()) != INVALID_FILE_ATTRIBUTES;
#else
    struct ::stat st{};
    return ::stat(path.data(), &st) != -1;
#endif
}

bool path::is_directory() const { return path::is_directory(path_); }

bool path::is_directory(const string& path) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const wstring wpath = character::to_wstring(path.view());
    const ::DWORD attrib = ::GetFileAttributesW(wpath.data());
    return attrib != INVALID_FILE_ATTRIBUTES && (attrib & FILE_ATTRIBUTE_DIRECTORY) != 0U;
#else
    struct ::stat st{};
    if (::stat(path.data(), &st) == -1) {
        return false;
    }
    return S_ISDIR(st.st_mode);
#endif
}

bool path::is_file() const { return path::is_file(path_); }

bool path::is_file(const string& path) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const wstring wpath = character::to_wstring(path.view());
    const ::DWORD attrib = ::GetFileAttributesW(wpath.data());
    return attrib != INVALID_FILE_ATTRIBUTES && (attrib & FILE_ATTRIBUTE_DIRECTORY) == 0U;
#else
    struct ::stat st{};
    if (::stat(path.data(), &st) == -1) {
        return false;
    }
    return S_ISREG(st.st_mode) || S_ISLNK(st.st_mode);
#endif
}

bool path::equal_to(const path& rhs) const {
    const path lhs_norm = this->lexically_normal();
    const path rhs_norm = rhs.lexically_normal();

#ifdef NEFORCE_PLATFORM_WINDOWS
    return lhs_norm.str().compare_ignore_case(rhs_norm.str()) == 0;
#else
    return lhs_norm.str() == rhs_norm.str();
#endif
}

bool path::less_than(const path& rhs) const {
    const path lhs_norm = lexically_normal();
    const path rhs_norm = rhs.lexically_normal();

#ifdef NEFORCE_PLATFORM_WINDOWS
    return lhs_norm.str().compare_ignore_case(rhs_norm.str()) < 0;
#else
    return lhs_norm.str() < rhs_norm.str();
#endif
}

size_t path::to_hash() const {
    const path norm_path = lexically_normal();

    if (norm_path.empty()) {
        return hash<const char*>()("");
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    return hash<string>()(norm_path.str().lowercase());
#else
    return hash<string>()(norm_path.str());
#endif
}

#ifndef NEFORCE_STANDARD_17
constexpr size_t path::buffer_size;
constexpr string_view path::spliter;
#endif

NEFORCE_END_NAMESPACE__
