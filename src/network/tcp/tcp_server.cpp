#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/network/tcp/tcp_server.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <WinSock2.h>
#else
#    include <poll.h>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    const auto processors = sysinfo::instance().get_cpu_info().logical_processors;

    struct handshake_slot {
        shared_ptr<atomic<size_t>> count_;
        explicit handshake_slot(shared_ptr<atomic<size_t>> count) :
        count_(move(count)) {}
        ~handshake_slot() { --*count_; }
    };

    struct active_connection_guard {
        atomic<size_t>* counter;
        ~active_connection_guard() noexcept { counter->fetch_sub(1); }
    };
} // namespace


void tcp_server_base::accept_loop() {
    if (!acceptor_->set_nonblocking(false)) {
        running_ = false;
        return;
    }

    const auto acceptor_fd = acceptor_->native_handle();
    const auto handshake_limit = pending_handshake_limit();
    const auto handshakes = make_shared<atomic<size_t>>(0);

    while (running_.load() && accepting_.load()) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::WSAPOLLFD pfd{};
        pfd.fd = static_cast<::SOCKET>(acceptor_fd);
        pfd.events = POLLIN;
        const int ready = ::WSAPoll(&pfd, 1, 100);
#else
        ::pollfd pfd{};
        pfd.fd = acceptor_fd;
        pfd.events = POLLIN;
        const int ready = ::poll(&pfd, 1, 100);
#endif
        if (ready <= 0) {
            continue;
        }
        if (!running_) {
            break;
        }
        try {
            auto client_opt = accept_one();
            if (!client_opt) {
                continue;
            }

            const size_t limit = max_connections_.load();
            if (limit != 0 && active_connections_.load() >= limit) {
                // Admission control: dropping the socket here keeps reactor worker threads free for admitted clients.
                continue;
            }

            client_handler handler;
            {
                shared_lock<shared_mutex> lock(handler_mutex_);
                handler = client_handler_;
            }
            if (!handler) {
                continue;
            }

            shared_ptr<handshake_slot> admission;
            if (handshake_limit != 0) {
                size_t current = handshakes->load();
                do {
                    if (current >= handshake_limit) {
                        break;
                    }
                } while (!handshakes->compare_exchange_weak(current, current + 1));
                if (current >= handshake_limit) {
                    continue;
                }
                try {
                    admission = make_shared<handshake_slot>(handshakes);
                } catch (...) {
                    --*handshakes;
                    throw;
                }
            }
            auto holder = make_shared<unique_ptr<tcp_socket>>(move(*client_opt));
            active_connections_.fetch_add(1);
            ctx_.post([this, handler = move(handler), holder = move(holder), admission = move(admission)]() mutable {
                active_connection_guard active_guard{&active_connections_};
                try {
                    const bool prepared = running_ && prepare_client(**holder);
                    admission.reset();
                    if (!prepared) {
                        return;
                    }
                    handler(move(*holder));
                } catch (const exception& e) {
                    if (!running_) {
                        return;
                    }
                    shared_lock<shared_mutex> lock(handler_mutex_);
                    if (exception_handler_) {
                        exception_handler_(e);
                    }
                }
            });
        } catch (const exception& e) {
            if (!running_) {
                break;
            }
            shared_lock<shared_mutex> lock(handler_mutex_);
            if (exception_handler_) {
                exception_handler_(e);
            }
        }
    }
}

void tcp_server_base::handle_client(unique_ptr<tcp_socket> client) {
    if (likely(static_cast<bool>(client_handler_))) {
        client_handler_(move(client));
    }
}

bool tcp_server_base::prepare_client(tcp_socket& client) {
    static_cast<void>(client);
    return true;
}

tcp_server_base::tcp_server_base(const ports port, reactor& ctx, const size_t worker_count) :
ctx_(ctx),
port_(port),
worker_count_(worker_count == 0 ? processors : worker_count) {
    if (worker_count_ == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("Worker count must be greater than 0"));
    }
}

tcp_server_base::~tcp_server_base() { stop(); }

bool tcp_server_base::set_client_handler(client_handler handler) {
    unique_lock<shared_mutex> lock(handler_mutex_);
    if (running_) {
        return false;
    }
    client_handler_ = move(handler);
    return true;
}

bool tcp_server_base::set_exception_handler(exception_handler handler) {
    unique_lock<shared_mutex> lock(handler_mutex_);
    if (running_) {
        return false;
    }
    exception_handler_ = move(handler);
    return true;
}

bool tcp_server_base::start(const int backlog) noexcept {
    if (running_) {
        return true;
    }
    if (backlog <= 0) {
        return false;
    }

    {
        shared_lock<shared_mutex> lock(handler_mutex_);
        if (!client_handler_) {
            return false;
        }
    }

    try {
        const auto endpoint = ip_address::any(port_);
        create_acceptor(endpoint, backlog);

        if (port_.value() == 0) {
            if (const auto local = acceptor_->local_endpoint()) {
                port_ = local->port();
            }
        }

        running_ = true;
        accepting_ = true;
        active_connections_.store(0);
        worker_threads_.emplace_back([this] {
            try {
                accept_loop();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
            }
        });

        ctx_work_ = make_unique<reactor::work>(ctx_);
        ctx_.run_pool(worker_count_);
        return true;
    } catch (...) {
        running_ = false;
        accepting_ = false;
        ctx_work_.reset();
        acceptor_.reset();
        return false;
    }
}

void tcp_server_base::stop() {
    bool expected = true;
    if (!running_.compare_exchange_strong(expected, false)) {
        return;
    }

    accepting_.store(false);

    ctx_work_.reset();
    ctx_.stop();

    for (auto& t: worker_threads_) {
        if (t.joinable()) {
            t.join();
        }
    }
    worker_threads_.clear();

    ctx_.restart();

    {
        lock<mutex> lock(acceptor_mutex_);
        if (acceptor_) {
            acceptor_->close();
            acceptor_.reset();
        }
    }
}

void tcp_server_base::set_max_connections(const size_t limit) noexcept { max_connections_.store(limit); }

size_t tcp_server_base::active_connection_count() const noexcept { return active_connections_.load(); }

void tcp_server_base::begin_shutdown() noexcept { accepting_.store(false); }

bool tcp_server_base::is_running() const noexcept { return running_; }

ports tcp_server_base::port() const noexcept { return port_; }

void tcp_server::create_acceptor(const ip_address& endpoint, int backlog) {
    auto acc = make_unique<tcp_acceptor>();
    acc->open(endpoint, backlog);
    acceptor_ = move(acc);
}

optional<unique_ptr<tcp_socket>> tcp_server::accept_one() {
    auto* acc = static_cast<tcp_acceptor*>(acceptor_.get());
    if (acc == nullptr) {
        return none;
    }
    auto client = acc->accept_nonblock();
    if (!client) {
        return none;
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    ::WSAEventSelect(client->native_handle(), nullptr, 0);
#endif
    client->set_nonblocking(false);
    return make_unique<tcp_socket>(move(*client));
}

ssl_server::ssl_server(const ports port, reactor& ctx, const size_t worker_count) :
tcp_server_base(port, ctx, worker_count),
ssl_ctx_(ssl_method::tls_server) {}

bool ssl_server::load_certificate(const path& cert_file, const path& key_file) {
    if (is_running()) {
        return false;
    }
    if (cert_file.empty() || key_file.empty()) {
        return false;
    }
    return ssl_ctx_.load_certificate(cert_file, key_file);
}

void ssl_server::set_ssl_context(ssl_context ctx) {
    if (is_running()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Cannot set SSL context while server is running"));
    }
    if (!ctx.is_valid() || !ctx.has_certificate()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("Invalid SSL context"));
    }
    ssl_ctx_ = move(ctx);
}

ssl_context& ssl_server::get_ssl_context() noexcept { return ssl_ctx_; }

const ssl_context& ssl_server::get_ssl_context() const noexcept { return ssl_ctx_; }

void ssl_server::set_handshake_observer(handshake_observer observer) { handshake_observer_ = move(observer); }

bool ssl_server::start(const int backlog) noexcept {
    if (!ssl_ctx_.is_valid() || !ssl_ctx_.has_certificate()) {
        return false;
    }
    return tcp_server_base::start(backlog);
}

void ssl_server::create_acceptor(const ip_address& endpoint, int backlog) {
    if (!ssl_ctx_.is_valid()) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("SSL context is invalid"));
    }
    auto acc = make_unique<ssl_acceptor>();
    acc->set_ssl_context(ssl_ctx_.clone());
    acc->open(endpoint, backlog);
    acceptor_ = move(acc);
}

optional<unique_ptr<tcp_socket>> ssl_server::accept_one() {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto* acc = static_cast<ssl_acceptor*>(acceptor_.get());
    if (acc == nullptr) {
        return none;
    }
    try {
        auto client = acc->tcp_acceptor::accept();
        if (!client.is_open()) {
            return none;
        }
        return make_unique<ssl_socket>(move(client));
    } catch (const exception& e) {
        if (running_) {
            shared_lock<shared_mutex> hl(handler_mutex_);
            if (exception_handler_) {
                exception_handler_(e);
            }
        }
        return none;
    }
}

bool ssl_server::prepare_client(tcp_socket& client) {
    auto* ssl_client = dynamic_cast<ssl_socket*>(&client);
    if (ssl_client == nullptr) {
        return false;
    }
    try {
        client.set_tcp_nodelay(true);
        const auto handshake_start = steady_clock::now();
        ssl_client->init_server_ssl(ssl_ctx_, milliseconds(5000), sni_manager_, &running_);
        if (handshake_observer_) {
            try {
                handshake_observer_(time_cast<milliseconds>(steady_clock::now() - handshake_start));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // Observers must never break connection setup.
            }
        }
        return true;
    } catch (const exception& e) {
        if (running_) {
            shared_lock<shared_mutex> hl(handler_mutex_);
            if (exception_handler_) {
                exception_handler_(e);
            }
        }
        return false;
    }
}

size_t ssl_server::pending_handshake_limit() const noexcept {
    const size_t scaled = worker_count_ * 32;
    return scaled < 256 ? 256 : scaled;
}

void ssl_server::set_sni_manager(const sni_manager* manager) noexcept {
    if (!is_running()) {
        sni_manager_ = manager;
    }
}

NEFORCE_END_NAMESPACE__
