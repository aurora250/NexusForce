#include <NeForce/core/async/coroutine/cancellation.hpp>
NEFORCE_BEGIN_NAMESPACE__

struct cancellation_slot::cancellation_node {
    mutex m_;
    function<void()> handler_;
    atomic<size_t> slot_refs_{1};
    bool armed_{false};
    bool running_{false};
    thread::id runner_;
    condition_variable done_;

    void add_slot() noexcept { slot_refs_.fetch_add(1, memory_order_relaxed); }

    void release_slot() noexcept {
        if (slot_refs_.fetch_sub(1, memory_order_acq_rel) == 1) {
            disarm();
        }
    }

    void invoke() noexcept {
        function<void()> handler;
        {
            unique_lock<mutex> guard(m_);
            if (!armed_) {
                return;
            }
            handler = move(handler_);
            handler_ = nullptr;
            armed_ = false;
            running_ = true;
            runner_ = this_thread::id();
        }
        try {
            handler();
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
        }

        {
            unique_lock<mutex> guard(m_);
            running_ = false;
        }

        done_.notify_all();
    }

    void disarm() noexcept {
        unique_lock<mutex> guard(m_);
        armed_ = false;
        handler_ = nullptr;
        if (running_ && runner_ != this_thread::id()) {
            done_.wait(guard, [this] { return !running_; });
        }
    }
};

struct cancellation_slot::cancellation_core {
    mutex m_;
    vector<weak_ptr<cancellation_node>> nodes_;
    atomic<bool> cancelled_{false};
    error_code reason_;

    NEFORCE_NODISCARD bool is_cancelled() const noexcept { return cancelled_.load(memory_order_acquire); }

    NEFORCE_NODISCARD error_code reason() {
        unique_lock<mutex> guard(m_);
        return reason_;
    }

    void register_node(const shared_ptr<cancellation_node>& node) {
        unique_lock<mutex> guard(m_);
        if (nodes_.size() >= 8) {
            size_t live = 0;
            for (size_t i = 0; i < nodes_.size(); ++i) {
                if (!nodes_[i].expired()) {
                    nodes_[live++] = move(nodes_[i]);
                }
            }
            nodes_.resize(live);
        }
        nodes_.push_back(node);
    }

    bool emit(error_code reason) {
        bool expected = false;
        if (!cancelled_.compare_exchange_strong(expected, true, memory_order_acq_rel)) {
            return false;
        }

        vector<shared_ptr<cancellation_node>> nodes;
        {
            unique_lock<mutex> guard(m_);
            reason_ = reason;
            nodes.reserve(nodes_.size());
            for (auto& slot: nodes_) {
                if (auto node = slot.lock()) {
                    nodes.push_back(move(node));
                }
            }
            nodes_.clear();
        }
        for (auto& node: nodes) {
            node->invoke();
        }
        return true;
    }
};

cancellation_slot::cancellation_slot(shared_ptr<cancellation_core> core, shared_ptr<cancellation_node> node) :
core_(move(core)),
node_(move(node)) {}

void cancellation_slot::detach() noexcept {
    if (node_ != nullptr) {
        auto node = move(node_);
        node->release_slot();
    }
    core_.reset();
}

cancellation_slot::cancellation_slot() = default;

cancellation_slot::cancellation_slot(const cancellation_slot& other) :
core_(other.core_),
node_(other.node_) {
    if (node_ != nullptr) {
        node_->add_slot();
    }
}

cancellation_slot::cancellation_slot(cancellation_slot&& other) noexcept :
core_(move(other.core_)),
node_(move(other.node_)) {}

cancellation_slot& cancellation_slot::operator=(const cancellation_slot& other) {
    if (this != &other) {
        detach();
        core_ = other.core_;
        node_ = other.node_;
        if (node_ != nullptr) {
            node_->add_slot();
        }
    }
    return *this;
}

cancellation_slot& cancellation_slot::operator=(cancellation_slot&& other) noexcept {
    if (this != &other) {
        detach();
        core_ = _NEFORCE move(other.core_);
        node_ = _NEFORCE move(other.node_);
    }
    return *this;
}

cancellation_slot::~cancellation_slot() { detach(); }

cancellation_slot::cancellation_slot(const cancellation_signal& signal) :
cancellation_slot(signal.slot()) {}

bool cancellation_slot::is_cancelled() const noexcept { return core_ != nullptr && core_->is_cancelled(); }

error_code cancellation_slot::reason() const { return core_ != nullptr ? core_->reason() : error_code{}; }

bool cancellation_slot::assign(function<void()>&& handler) {
    if (node_ == nullptr || core_ == nullptr) {
        return false;
    }
    if (core_->is_cancelled()) {
        handler();
        return false;
    }
    {
        unique_lock<mutex> guard(node_->m_);
        node_->handler_ = move(handler);
        node_->armed_ = true;
    }
    if (core_->is_cancelled()) {
        node_->invoke();
        return false;
    }
    return true;
}

void cancellation_slot::clear() noexcept {
    if (node_ != nullptr) {
        node_->disarm();
    }
}

bool cancellation_slot::has_slot() const noexcept { return node_ != nullptr; }

bool cancellation_slot::operator==(const cancellation_slot& other) const noexcept {
    return node_ == other.node_ && core_ == other.core_;
}

NEFORCE_NODISCARD bool cancellation_slot::operator!=(const cancellation_slot& other) const noexcept {
    return !(*this == other);
}

cancellation_signal::cancellation_signal(shared_ptr<cancellation_core> core) :
core_(move(core)) {}

cancellation_signal::cancellation_signal() = default;

cancellation_slot cancellation_signal::slot() const {
    if (core_ == nullptr) {
        return cancellation_slot{};
    }
    auto node = make_shared<cancellation_node>();
    core_->register_node(node);
    return cancellation_slot(core_, move(node));
}

void cancellation_signal::emit(error_code reason) const {
    if (core_ != nullptr) {
        static_cast<void>(core_->emit(reason));
    }
}

bool cancellation_signal::is_cancelled() const noexcept { return core_ != nullptr && core_->is_cancelled(); }

error_code cancellation_signal::reason() const { return core_ != nullptr ? core_->reason() : error_code{}; }

cancellation_signal::operator bool() const noexcept { return core_ != nullptr; }

cancellation_source::cancellation_source() :
core_(make_shared<cancellation_core>()) {}

cancellation_source::cancellation_source(none_t /*none*/) noexcept {}

cancellation_signal cancellation_source::signal() const { return cancellation_signal(core_); }

void cancellation_source::cancel(error_code reason) const {
    if (core_ != nullptr) {
        static_cast<void>(core_->emit(reason));
    }
}

bool cancellation_source::is_cancelled() const noexcept { return core_ != nullptr && core_->is_cancelled(); }

bool cancellation_source::stop_possible() const noexcept { return core_ != nullptr; }

error_code cancellation_source::reason() const { return core_ != nullptr ? core_->reason() : error_code{}; }

cancellation_source::operator bool() const noexcept { return core_ != nullptr; }

void cancellation_state::bind(cancellation_slot slot) {
    parent_ = move(slot);
    if (!parent_.has_slot()) {
        return;
    }
    if (parent_.is_cancelled()) {
        source_.cancel(parent_.reason());
        return;
    }
    auto parent_core = parent_.core_;
    auto own_core = source_.core_;
    parent_.assign([parent_core, own_core] { own_core->emit(parent_core->reason()); });
}

NEFORCE_END_NAMESPACE__
