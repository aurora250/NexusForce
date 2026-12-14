#include <NeForce/network/http/http3/http3_transport.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    struct http3_memory_message {
        uint64_t stream_id = 0;
        bool unidirectional = false;
        byte_vector data;
        bool fin = false;
    };
} // namespace


struct http3_memory_pair::endpoint final : http3_transport {
    http3_memory_pair* owner = nullptr;
    bool is_client = false;
    uint64_t next_bidi = 0;
    uint64_t next_uni = 0;
    receive_handler handler;
    stream_error_handler error_handler;
    vector<http3_memory_message> pending;
    recursive_mutex mutex_;
    atomic<bool> connected_{true};
    bool manual_credit_{false};
    flat_unordered_map<uint64_t, size_t> unconsumed_;
    flat_unordered_map<uint64_t, bool> cancelled_;

    endpoint& client_state() { return *owner->client_; }

    endpoint& peer_state() { return is_client ? *owner->server_ : *owner->client_; }

    bool connected() const noexcept override { return connected_; }

    void set_manual_receive_credit(const bool enabled) override {
        lock<recursive_mutex> guard(client_state().mutex_);
        manual_credit_ = enabled;
    }

    void consume_stream_data(const uint64_t id, const size_t len) override {
        lock<recursive_mutex> guard(client_state().mutex_);
        const auto it = unconsumed_.find(id);
        if (it != unconsumed_.end()) {
            if (len >= it->second) {
                unconsumed_.erase(it);
            } else {
                it->second -= len;
            }
        }
    }

    void close_connection(http3_error /*unused*/) override {
        lock<recursive_mutex> guard(client_state().mutex_);
        connected_ = false;
        peer_state().connected_ = false;
    }

    void cancel_stream(const uint64_t id, const http3_error error) override {
        lock<recursive_mutex> guard(client_state().mutex_);
        if (!connected_ || client_state().cancelled_.contains(id)) {
            return;
        }
        client_state().cancelled_[id] = true;
        auto& peer = peer_state();
        unconsumed_.erase(id);
        peer.unconsumed_.erase(id);
        if (peer.error_handler) {
            peer.error_handler(id, static_cast<uint64_t>(error));
        }
    }

    void set_stream_error_handler(stream_error_handler value) override {
        lock<recursive_mutex> guard(client_state().mutex_);
        error_handler = move(value);
    }

    void set_receive_handler(receive_handler value) override {
        lock<recursive_mutex> guard(client_state().mutex_);
        handler = move(value);
        if (handler) {
            for (auto& message: pending) {
                if (!connected_ || client_state().cancelled_.contains(message.stream_id)) {
                    continue;
                }
                handler(message.stream_id, message.unidirectional, message.data.data(), message.data.size(),
                        message.fin);
            }
            pending.clear();
        }
    }

    uint64_t open_bidirectional() override {
        lock<recursive_mutex> guard(client_state().mutex_);
        if (!connected_) {
            return numeric_traits<uint64_t>::max();
        }
        const uint64_t id = next_bidi;
        next_bidi += 4;
        return id;
    }

    uint64_t open_unidirectional() override {
        lock<recursive_mutex> guard(client_state().mutex_);
        if (!connected_) {
            return numeric_traits<uint64_t>::max();
        }
        const uint64_t id = next_uni;
        next_uni += 4;
        return id;
    }

    http3_send_result send_stream(const uint64_t stream_id, const bool unidirectional, const byte_t* data,
                                  const size_t len, const bool fin) override {
        lock<recursive_mutex> guard(client_state().mutex_);
        if (!connected_ || client_state().cancelled_.contains(stream_id) || (data == nullptr && len != 0)) {
            return http3_send_result::failed;
        }
        auto& peer = peer_state();
        constexpr auto credit_limit = 256_KB;
        if (peer.manual_credit_ && len != 0) {
            auto& used = peer.unconsumed_[stream_id];
            if (len > credit_limit) {
                return http3_send_result::failed;
            }
            if (len > credit_limit - used) {
                return http3_send_result::would_block;
            }
            used += len;
        }
        if (peer.handler) {
            peer.handler(stream_id, unidirectional, data, len, fin);
        } else {
            http3_memory_message message;
            message.stream_id = stream_id;
            message.unidirectional = unidirectional;
            message.fin = fin;
            if (data != nullptr && len > 0) {
                message.data.assign(data, data + len);
            }
            peer.pending.push_back(move(message));
        }
        return http3_send_result::accepted;
    }
};

http3_memory_pair::http3_memory_pair() {
    client_ = new endpoint;
    server_ = new endpoint;
    client_->owner = this;
    client_->is_client = true;
    client_->next_bidi = 0;
    client_->next_uni = 2;
    server_->owner = this;
    server_->is_client = false;
    server_->next_bidi = 1;
    server_->next_uni = 3;
}

http3_memory_pair::~http3_memory_pair() {
    delete client_;
    delete server_;
}

http3_transport& http3_memory_pair::client() { return *client_; }

http3_transport& http3_memory_pair::server() { return *server_; }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
