#include <NeForce/core/system/daemon.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/utility/packages.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/config/windef.hpp>
#    include <fileapi.h>
#    include <windef.h>
#    include <WinBase.h>
#else
#    include <cerrno>
#    include <cstdio>
#    include <cstdlib>
#    include <fcntl.h>
#    include <sys/file.h>
#    include <sys/socket.h>
#    include <sys/stat.h>
#    include <sys/un.h>
#    include <unistd.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

NEFORCE_BEGIN_INNER__
void signal_subscribe_owned(system_signal::signal sig, system_signal::notification_handler handler, const void* owner);
void signal_subscribe_owned(system_signal::event ev, system_signal::notification_handler handler, const void* owner);
void signal_unsubscribe_owned(const void* owner);
NEFORCE_END_INNER__

namespace {
#ifdef NEFORCE_PLATFORM_LINUX
    bool sd_notify_impl(const string& state) {
        // NOLINTNEXTLINE(concurrency-mt-unsafe)
        const char* socket_path = ::getenv("NOTIFY_SOCKET");
        if (socket_path == nullptr || socket_path[0] == '\0') {
            return false;
        }

        const int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (fd < 0) {
            return false;
        }

        ::sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        string_copy(addr.sun_path, socket_path, sizeof(addr.sun_path) - 1);

        const ssize_t sent = ::sendto(fd, state.data(), state.size(), MSG_NOSIGNAL,
                                      reinterpret_cast<struct ::sockaddr*>(&addr), sizeof(addr));
        ::close(fd);
        return sent >= 0;
    }
#endif

    struct signal_callback_state {
        mutex mutex_;
        daemon* owner_{nullptr};
    };

    struct callback_binding {
        daemon* owner{nullptr};
        shared_ptr<signal_callback_state> state;
    };

    mutex& callback_mutex() {
        static auto* const m = new mutex();
        return *m;
    }

    vector<callback_binding>& callback_bindings() {
        static auto* const bindings = new vector<callback_binding>();
        return *bindings;
    }

    void register_callback_state(daemon* owner, const shared_ptr<signal_callback_state>& state) {
        lock<mutex> guard(callback_mutex());
        callback_bindings().push_back(callback_binding{owner, state});
    }

    shared_ptr<signal_callback_state> lookup_callback_state(daemon* owner) {
        lock<mutex> guard(callback_mutex());
        for (const auto& binding: callback_bindings()) {
            if (binding.owner == owner) {
                return binding.state;
            }
        }
        return {};
    }

    void unregister_callback_state(const daemon* owner) {
        lock<mutex> guard(callback_mutex());
        for (auto it = callback_bindings().begin(); it != callback_bindings().end(); ++it) {
            if (it->owner == owner) {
                callback_bindings().erase(it);
                break;
            }
        }
    }

    void deactivate_callback_state(const shared_ptr<signal_callback_state>& state) {
        if (!state) {
            return;
        }
        lock<mutex> guard(state->mutex_);
        state->owner_ = nullptr;
    }

    class run_teardown_guard {
    public:
        run_teardown_guard(daemon* owner, unique_ptr<signal_guard>& guard,
                           const shared_ptr<signal_callback_state>& state) :
        owner_(owner),
        guard_(&guard),
        state_(state) {}

        ~run_teardown_guard() {
            if (guard_ != nullptr) {
                guard_->reset();
            }
            deactivate_callback_state(state_);
            if (owner_ != nullptr) {
                inner::signal_unsubscribe_owned(owner_);
                unregister_callback_state(owner_);
            }
        }

        run_teardown_guard(const run_teardown_guard&) = delete;
        run_teardown_guard& operator=(const run_teardown_guard&) = delete;

    private:
        daemon* owner_{nullptr};
        unique_ptr<signal_guard>* guard_{nullptr};
        shared_ptr<signal_callback_state> state_;
    };
} // namespace


daemon::daemon() :
#ifdef NEFORCE_PLATFORM_WINDOWS
pid_handle_(nullptr)
#else
pid_handle_(-1)
#endif
{
}

daemon::~daemon() {
    try {
        const auto state = lookup_callback_state(this);
        deactivate_callback_state(state);
        unregister_callback_state(this);
        inner::signal_unsubscribe_owned(this);
        signal_guard_.reset();
        if (state_ != state::stopped) {
            request_shutdown();
        }
        remove_pid_file();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
}

bool daemon::daemonize(const string& work_dir) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    ignore = work_dir;
    return true;
#else
    work_dir_ = work_dir;

    const ::pid_t pid = ::fork();
    if (pid < 0) {
        return false;
    }
    if (pid > 0) {
        ::_exit(0);
    }

    if (::setsid() < 0) {
        return false;
    }

    const ::pid_t pid2 = ::fork();
    if (pid2 < 0) {
        return false;
    }
    if (pid2 > 0) {
        ::_exit(0);
    }

    if (::chdir(work_dir_.data()) < 0) {
        // best-effort: ignore chdir failure
    }

    ::umask(0);

    const int dev_null = ::open("/dev/null", O_RDWR);
    if (dev_null >= 0) {
        ::dup2(dev_null, STDIN_FILENO);
        ::dup2(dev_null, STDOUT_FILENO);
        ::dup2(dev_null, STDERR_FILENO);
        if (dev_null > STDERR_FILENO) {
            ::close(dev_null);
        }
    }

    return true;
#endif
}

bool daemon::write_pid_file(const string& path) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const wstring wpath = character::to_wstring(path.view());
    const ::HANDLE hFile = ::CreateFileW(wpath.data(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                         FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        NEFORCE_THROW_EXCEPTION(daemon_exception("Failed to create PID file"));
    }

    ::OVERLAPPED ov{};
    if (::LockFileEx(hFile, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &ov) == FALSE) {
        ::CloseHandle(hFile);
        return false;
    }

    const string id = to_string(::GetCurrentProcessId());
    ::DWORD written = 0;
    ::WriteFile(hFile, id.data(), static_cast<::DWORD>(id.size()), &written, nullptr);

    pid_handle_ = hFile;
    pid_path_ = path;
    return true;
#else
    const int fd = ::open(path.data(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
    if (fd < 0) {
        NEFORCE_THROW_EXCEPTION(daemon_exception("Failed to create PID file"));
    }

    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        return false;
    }

    ::ftruncate(fd, 0);
    const string len = to_string(process::current_id());
    ignore = ::write(fd, len.data(), len.size());

    pid_handle_ = fd;
    pid_path_ = path;
    return true;
#endif
}

void daemon::remove_pid_file() {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (pid_handle_ != nullptr) {
        ::CloseHandle(pid_handle_);
        pid_handle_ = nullptr;
    }
    if (!pid_path_.empty()) {
        const wstring wpid_path = character::to_wstring(pid_path_.view());
        ::DeleteFileW(wpid_path.data());
        pid_path_.clear();
    }
#else
    if (pid_handle_ >= 0) {
        ::flock(pid_handle_, LOCK_UN);
        ::close(pid_handle_);
        pid_handle_ = -1;
        ::unlink(pid_path_.data());
        pid_path_.clear();
    }
#endif
}

bool daemon::is_pid_file_locked(const string& path) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const wstring wpath = character::to_wstring(path.view());
    const ::HANDLE hFile = ::CreateFileW(wpath.data(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                         FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }
    ::OVERLAPPED ov{};
    const bool locked =
            (::LockFileEx(hFile, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &ov) == FALSE);
    if (!locked) {
        ::UnlockFileEx(hFile, 0, 1, 0, &ov);
    }
    ::CloseHandle(hFile);
    return locked;
#else
    const int fd = ::open(path.data(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    const bool locked = (::flock(fd, LOCK_EX | LOCK_NB) != 0);
    if (!locked) {
        ::flock(fd, LOCK_UN);
    }
    ::close(fd);
    return locked;
#endif
}

bool daemon::add_child(const child_config& cfg) {
    if (cfg.name.empty()) {
        return false;
    }

    unique_lock<mutex> lock(children_mutex_);

    if (children_.contains(cfg.name)) {
        return false;
    }

    child_entry entry;
    entry.config = cfg;
    children_[cfg.name] = move(entry);
    return true;
}

void daemon::remove_child(const string& name) {
    unique_lock<mutex> lock(children_mutex_);

    const auto it = children_.find(name);
    if (it == children_.end()) {
        return;
    }

    if (it->second.proc != nullptr && it->second.running) {
        it->second.proc->terminate();
    }

    children_.erase(it);
}

daemon::child_status daemon::get_child_status(const string& name) const {
    unique_lock<mutex> lock(children_mutex_);

    const auto it = children_.find(name);
    if (it == children_.end()) {
        return {};
    }

    child_status st;
    st.name = it->second.config.name;
    st.running = it->second.running;
    st.exit_code = it->second.exit_code;
    st.restart_count = it->second.restart_count;
    if (it->second.proc != nullptr) {
        st.pid = it->second.proc->id();
    }
    return st;
}

vector<daemon::child_status> daemon::all_child_statuses() const {
    unique_lock<mutex> lock(children_mutex_);

    vector<child_status> result;
    for (const auto& kv: children_) {
        child_status st;
        st.name = kv.second.config.name;
        st.running = kv.second.running;
        st.exit_code = kv.second.exit_code;
        st.restart_count = kv.second.restart_count;
        if (kv.second.proc != nullptr) {
            st.pid = kv.second.proc->id();
        }
        result.push_back(st);
    }
    return result;
}

void daemon::start_child(child_entry& entry) {
    auto proc = make_unique<process>();

    if (entry.config.capture_output) {
        proc->set_capture_stdout(true);
        proc->set_capture_stderr(true);
    }
    if (!entry.config.work_dir.empty()) {
        proc->set_work_dir(entry.config.work_dir);
    }
    for (const auto& env: entry.config.envs) {
        proc->set_env(env.first, env.second);
    }

    proc->start(entry.config.executable, entry.config.args);

    entry.proc = move(proc);
    entry.running = true;
    entry.exit_code = 0;
}

void daemon::start_all_children() {
    unique_lock<mutex> lock(children_mutex_);

    for (auto& kv: children_) {
        if (!kv.second.running) {
            start_child(kv.second);
        }
    }
}

void daemon::stop_all_children() {
    unique_lock<mutex> lock(children_mutex_);

    for (auto& kv: children_) {
        if (kv.second.running && kv.second.proc != nullptr) {
            kv.second.proc->terminate();
            const int ec = kv.second.proc->wait(kv.second.config.graceful_timeout_ms);
            kv.second.exit_code = ec;
            kv.second.running = false;
            kv.second.proc.reset();
        }
    }
}

void daemon::check_and_restart_children() {
    vector<string> names;
    {
        lock<mutex> guard(children_mutex_);
        names.reserve(children_.size());
        for (const auto& kv: children_) {
            names.push_back(kv.first);
        }
    }

    for (const auto& name: names) {
        string exited_name;
        int exit_code = 0;
        bool should_restart = false;
        int restart_delay_ms = 0;
        child_exit_callback callback;
        {
            lock<mutex> guard(children_mutex_);
            const auto it = children_.find(name);
            if (it == children_.end()) {
                continue;
            }
            child_entry& entry = it->second;
            if (!entry.running || entry.proc == nullptr) {
                continue;
            }

            if (entry.config.health_check_interval_ms > 0 && entry.proc->is_running()) {
                const int64_t now = steady_clock::now().since_epoch().to_milli().count();
                if (now - entry.last_health_check_ms >= entry.config.health_check_interval_ms) {
                    entry.last_health_check_ms = now;
                    const bool healthy = entry.proc->is_running();
                    if (!healthy) {
                        entry.running = false;
                        entry.exit_code = -1;
                    }
                }
            }

            if (entry.proc->is_running()) {
                continue;
            }

            entry.exit_code = entry.proc->exit_code();
            entry.running = false;
            entry.proc.reset();
            exited_name = entry.config.name;
            exit_code = entry.exit_code;
            restart_delay_ms = entry.config.restart_delay_ms;
            should_restart = entry.config.max_restarts > 0 && entry.restart_count < entry.config.max_restarts;
            callback = on_child_exit_;
        }

        if (callback) {
            callback(exited_name, exit_code);
        }
        if (!should_restart) {
            continue;
        }

        {
            lock<mutex> guard(children_mutex_);
            const auto it = children_.find(name);
            if (it == children_.end() || it->second.running) {
                continue;
            }
            const child_entry& entry = it->second;
            if (entry.config.max_restarts <= 0 || entry.restart_count >= entry.config.max_restarts) {
                continue;
            }
        }

        this_thread::sleep_for(milliseconds(restart_delay_ms));

        lock<mutex> guard(children_mutex_);
        const auto it = children_.find(name);
        if (it == children_.end() || it->second.running) {
            continue;
        }
        child_entry& entry = it->second;
        if (entry.config.max_restarts > 0 && entry.restart_count < entry.config.max_restarts) {
            try {
                start_child(entry);
                entry.restart_count++;
            } catch (...) {
                entry.proc.reset();
            }
        } else {
            entry.proc.reset();
        }
    }
}

void daemon::setup_signal_handlers() {
    const auto state = lookup_callback_state(this);
    if (!state) {
        return;
    }

    const auto shutdown_handler = [state](system_signal::notification, void*) -> bool {
        lock<mutex> guard(state->mutex_);
        if (state->owner_ != nullptr) {
            state->owner_->request_shutdown();
        }
        return false;
    };
    inner::signal_subscribe_owned(system_signal::signal::terminate, shutdown_handler, this);
    inner::signal_subscribe_owned(system_signal::signal::interrupt, shutdown_handler, this);

    inner::signal_subscribe_owned(
            system_signal::signal::hangup,
            [state](system_signal::notification, void*) -> bool {
                lock<mutex> guard(state->mutex_);
                if (state->owner_ != nullptr) {
                    state->owner_->request_reload();
                }
                return true;
            },
            this);

#ifdef NEFORCE_PLATFORM_WINDOWS
    inner::signal_subscribe_owned(system_signal::event::close, shutdown_handler, this);
    inner::signal_subscribe_owned(system_signal::event::shutdown, shutdown_handler, this);
    inner::signal_subscribe_owned(system_signal::event::logoff, shutdown_handler, this);
#endif
}

int daemon::run() {
    if (state_ != state::stopped) {
        NEFORCE_THROW_EXCEPTION(daemon_exception("Daemon is already running"));
    }

    const auto callback_state = make_shared<signal_callback_state>();
    callback_state->owner_ = this;
    register_callback_state(this, callback_state);
    run_teardown_guard teardown(this, signal_guard_, callback_state);

    state_ = state::starting;

    setup_signal_handlers();

    signal_guard_ = make_unique<signal_guard>();

    if (watchdog_timeout_ms_.load() > 0) {
        watchdog_enabled_ = true;
        watchdog_ping();
        watchdog_thread_ = thread(&daemon::watchdog_loop, this);
    }

    if (on_start_) {
        on_start_();
    }

    start_all_children();

    state_ = state::running;

    constexpr uint32_t check_interval_ms = 500;
    while (state_ == state::running || state_ == state::reloading) {
        if (state_ == state::reloading) {
            state_ = state::running;
            if (on_reload_) {
                if (!on_reload_()) {
                    state_ = state::stopping;
                    break;
                }
            }
        }

        const bool should_stop = shutdown_event_.wait(check_interval_ms);

        if (should_stop) {
            state_ = state::stopping;
            break;
        }

        check_and_restart_children();
    }

    stop_all_children();

    if (on_stop_) {
        on_stop_();
    }

    if (watchdog_enabled_) {
        watchdog_enabled_ = false;
        if (watchdog_thread_.joinable()) {
            watchdog_thread_.join();
        }
    }

    remove_pid_file();

    signal_guard_.reset();

    state_ = state::stopped;
    return 0;
}

void daemon::request_shutdown() { shutdown_event_.set(); }

void daemon::request_reload() {
    if (state_ == state::running) {
        state_ = state::reloading;
    }
    reload_event_.set();
}

void daemon::watchdog_ping() { last_ping_.store(steady_clock::now().since_epoch().to_milli().count()); }

void daemon::set_watchdog_timeout(const int timeout_ms) { watchdog_timeout_ms_ = timeout_ms; }

void daemon::watchdog_loop() {
    while (watchdog_enabled_) {
        this_thread::sleep_for(milliseconds(500));

        if (!watchdog_enabled_) {
            break;
        }

        const int timeout_ms = watchdog_timeout_ms_.load();
        if (timeout_ms <= 0) {
            continue;
        }

        const int64_t last = last_ping_.load();
        const int64_t now = steady_clock::now().since_epoch().to_milli().count();

        if (now - last > static_cast<int64_t>(timeout_ms)) {
            request_shutdown();
            break;
        }
    }
}

void daemon::notify_ready() {
#ifdef NEFORCE_PLATFORM_LINUX
    sd_notify_impl("READY=1");
#endif
}

void daemon::notify_status(const string& status) {
#ifdef NEFORCE_PLATFORM_LINUX
    sd_notify_impl("STATUS=" + status);
#endif
}

void daemon::notify_watchdog() {
#ifdef NEFORCE_PLATFORM_LINUX
    sd_notify_impl("WATCHDOG=1");
#endif
}

NEFORCE_END_NAMESPACE__
