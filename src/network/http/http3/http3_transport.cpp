#include <NeForce/network/http/http3/http3_transport.hpp>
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
    vector<http3_memory_message> pending;

    void set_receive_handler(receive_handler value) override {
        handler = move(value);
        if (handler) {
            for (auto& message: pending) {
                handler(message.stream_id, message.unidirectional, message.data.data(), message.data.size(),
                        message.fin);
            }
            pending.clear();
        }
    }

    uint64_t open_bidirectional() override {
        const uint64_t id = next_bidi;
        next_bidi += 4;
        return id;
    }

    uint64_t open_unidirectional() override {
        const uint64_t id = next_uni;
        next_uni += 4;
        return id;
    }

    void send_stream(const uint64_t stream_id, const bool unidirectional, const byte_t* data, const size_t len,
                     const bool fin) override {
        if (owner == nullptr) {
            return;
        }
        endpoint& peer = is_client ? *owner->server_ : *owner->client_;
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
