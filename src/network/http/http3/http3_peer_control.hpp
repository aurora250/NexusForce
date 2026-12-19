#ifndef NEFORCE_NETWORK_HTTP_HTTP3_PEER_CONTROL_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP3_PEER_CONTROL_HPP__
#include <NeForce/network/http/http3/http3_protocol.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__
NEFORCE_BEGIN_INNER__

class NEFORCE_API http3_peer_control {
private:
    struct stream_prefix {
        byte_t bytes_[8]{};
        size_t size_{0};
    };

    bool local_is_server_;
    bool settings_received_{false};
    optional<uint64_t> control_id_;
    optional<uint64_t> encoder_id_;
    optional<uint64_t> decoder_id_;
    optional<uint64_t> goaway_id_;
    optional<uint64_t> max_push_id_;
    http3_settings peer_settings_;
    http3_stream_assembler control_;
    qpack_encoder static_encoder_{0_B, 0};
    byte_vector encoder_pending_;
    flat_unordered_map<uint64_t, stream_prefix> prefixes_;
    flat_unordered_map<uint64_t, bool> ignored_;

    bool parse_control_frame(const http3_frame& frame, http3_error& error);

public:
    explicit http3_peer_control(bool local_is_server);

    bool feed(uint64_t stream_id, const byte_t* data, size_t len, bool fin, http3_error& error,
              const http3_session::control_handler* on_control = nullptr);

    bool reset_stream(uint64_t stream_id, http3_error& error);

    NEFORCE_NODISCARD bool settings_received() const noexcept { return settings_received_; }
    NEFORCE_NODISCARD optional<uint64_t> goaway_id() const noexcept { return goaway_id_; }
    NEFORCE_NODISCARD const http3_settings& settings() const noexcept { return peer_settings_; }
};

NEFORCE_END_INNER__
NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
