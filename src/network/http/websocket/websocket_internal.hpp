#ifndef NEFORCE_SRC_NETWORK_HTTP_WEBSOCKET_INTERNAL_HPP__
#define NEFORCE_SRC_NETWORK_HTTP_WEBSOCKET_INTERNAL_HPP__
#include <NeForce/network/http/websocket/websocket.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__
NEFORCE_BEGIN_INNER__

enum class ws_frame_error : uint8_t {
    none = 0,
    need_more_data = 1,
    protocol_error = 2,
    invalid_utf8 = 3,
    message_too_big = 4,
    invalid_payload = 5
};

struct NEFORCE_API ws_frame_header_info {
    bool fin = true;
    bool rsv1 = false;
    bool masked = false;
    websocket_opcode opcode = websocket_opcode::text;
    uint64_t payload_length = 0;
    size_t header_length = 0;
};

struct NEFORCE_API ws_close_info {
    ws_frame_error error = ws_frame_error::none;
    bool has_status = false;
    websocket_status status = websocket_status::no_status_rcvd;
    string reason;
};

NEFORCE_API bool is_valid_utf8(string_view data) noexcept;
NEFORCE_API bool is_valid_close_status(uint16_t code) noexcept;
NEFORCE_API bool is_sendable_close_status(uint16_t code) noexcept;

NEFORCE_API ws_frame_error parse_frame_header(const byte_t* data, size_t size, bool expect_masked,
                                              bool permessage_deflate, byte_size max_message_size,
                                              ws_frame_header_info& header);
NEFORCE_API ws_close_info parse_close_payload(string_view payload);
NEFORCE_API string encode_close_payload(websocket_status status, string_view reason);
NEFORCE_API void apply_mask(byte_t* data, size_t size, const byte_t key[4]) noexcept;
NEFORCE_API byte_vector encode_frame(websocket_opcode opcode, string_view payload, bool fin = true, bool rsv1 = false);

class NEFORCE_API message_assembler {
public:
    struct result {
        ws_frame_error error = ws_frame_error::none;
        bool complete = false;
        string data;
        websocket_opcode opcode = websocket_opcode::text;
    };

    explicit message_assembler(byte_size max_message_size = 16_MB);

    void set_max_message_size(byte_size max_message_size) noexcept;
    void set_decompressor(websocket_deflate* decompressor) noexcept;

    result push(const ws_frame_header_info& header, string payload);
    void reset() noexcept;

    NEFORCE_NODISCARD bool in_progress() const noexcept { return in_fragment_; }
    NEFORCE_NODISCARD size_t buffered_size() const noexcept { return fragment_buffer_.size(); }

private:
    byte_size max_message_size_;
    websocket_deflate* decompressor_{nullptr};
    string fragment_buffer_;
    websocket_opcode fragment_opcode_{websocket_opcode::text};
    bool in_fragment_{false};
    bool compressed_{false};

    NEFORCE_NODISCARD byte_size accumulation_limit() const;
    result finalize(websocket_opcode opcode, bool compressed, string data);
};

NEFORCE_END_INNER__
NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
