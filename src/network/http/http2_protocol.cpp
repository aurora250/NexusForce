#include <NeForce/core/algorithm/remove.hpp>
#include <NeForce/core/memory/byte_cursor.hpp>
#include <NeForce/network/http/http2_protocol.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    struct huffman_code {
        uint32_t code;
        uint8_t bits;
    };

    constexpr size_t hpack_static_table_size = 61;

    constexpr huffman_code huffman_table[256] = {
            {0x1ff8, 13},    {0x7fffd8, 23},   {0xfffffe2, 28}, {0xfffffe3, 28}, {0xfffffe4, 28},  {0xfffffe5, 28},
            {0xfffffe6, 28}, {0xfffffe7, 28},  {0xfffffe8, 28}, {0xffffea, 24},  {0x3ffffffc, 30}, {0xfffffe9, 28},
            {0xfffffea, 28}, {0x3ffffffd, 30}, {0xfffffeb, 28}, {0xfffffec, 28}, {0xfffffed, 28},  {0xfffffee, 28},
            {0xfffffef, 28}, {0xffffff0, 28},  {0xffffff1, 28}, {0xffffff2, 28}, {0x3ffffffe, 30}, {0xffffff3, 28},
            {0xffffff4, 28}, {0xffffff5, 28},  {0xffffff6, 28}, {0xffffff7, 28}, {0xffffff8, 28},  {0xffffff9, 28},
            {0xffffffa, 28}, {0xffffffb, 28},  {0x14, 6},       {0x3f8, 10},     {0x3f9, 10},      {0xffa, 12},
            {0x1ff9, 13},    {0x15, 6},        {0xf8, 8},       {0x7fa, 11},     {0x3fa, 10},      {0x3fb, 10},
            {0xf9, 8},       {0x7fb, 11},      {0xfa, 8},       {0x16, 6},       {0x17, 6},        {0x18, 6},
            {0x0, 5},        {0x1, 5},         {0x2, 5},        {0x19, 6},       {0x1a, 6},        {0x1b, 6},
            {0x1c, 6},       {0x1d, 6},        {0x1e, 6},       {0x1f, 6},       {0x5c, 7},        {0xfb, 8},
            {0x7ffc, 15},    {0x20, 6},        {0xffb, 12},     {0x3fc, 10},     {0x1ffa, 13},     {0x21, 6},
            {0x5d, 7},       {0x5e, 7},        {0x5f, 7},       {0x60, 7},       {0x61, 7},        {0x62, 7},
            {0x63, 7},       {0x64, 7},        {0x65, 7},       {0x66, 7},       {0x67, 7},        {0x68, 7},
            {0x69, 7},       {0x6a, 7},        {0x6b, 7},       {0x6c, 7},       {0x6d, 7},        {0x6e, 7},
            {0x6f, 7},       {0x70, 7},        {0x71, 7},       {0x72, 7},       {0xfc, 8},        {0x73, 7},
            {0xfd, 8},       {0x1ffb, 13},     {0x7fff0, 19},   {0x1ffc, 13},    {0x3ffc, 14},     {0x22, 6},
            {0x7ffd, 15},    {0x3, 5},         {0x23, 6},       {0x4, 5},        {0x24, 6},        {0x5, 5},
            {0x25, 6},       {0x26, 6},        {0x27, 6},       {0x6, 5},        {0x74, 7},        {0x75, 7},
            {0x28, 6},       {0x29, 6},        {0x2a, 6},       {0x7, 5},        {0x2b, 6},        {0x76, 7},
            {0x2c, 6},       {0x8, 5},         {0x9, 5},        {0x2d, 6},       {0x77, 7},        {0x78, 7},
            {0x79, 7},       {0x7a, 7},        {0x7b, 7},       {0x7ffe, 15},    {0x7fc, 11},      {0x3ffd, 14},
            {0x1ffd, 13},    {0xffffffc, 28},  {0xfffe6, 20},   {0x3fffd2, 22},  {0xfffe7, 20},    {0xfffe8, 20},
            {0x3fffd3, 22},  {0x3fffd4, 22},   {0x3fffd5, 22},  {0x7fffd9, 23},  {0x3fffd6, 22},   {0x7fffda, 23},
            {0x7fffdb, 23},  {0x7fffdc, 23},   {0x7fffdd, 23},  {0x7fffde, 23},  {0xffffeb, 24},   {0x7fffdf, 23},
            {0xffffec, 24},  {0xffffed, 24},   {0x3fffd7, 22},  {0x7fffe0, 23},  {0xffffee, 24},   {0x7fffe1, 23},
            {0x7fffe2, 23},  {0x7fffe3, 23},   {0x7fffe4, 23},  {0x1fffdc, 21},  {0x3fffd8, 22},   {0x7fffe5, 23},
            {0x3fffd9, 22},  {0x7fffe6, 23},   {0x7fffe7, 23},  {0xffffef, 24},  {0x3fffda, 22},   {0x1fffdd, 21},
            {0xfffe9, 20},   {0x3fffdb, 22},   {0x3fffdc, 22},  {0x7fffe8, 23},  {0x7fffe9, 23},   {0x1fffde, 21},
            {0x7fffea, 23},  {0x3fffdd, 22},   {0x3fffde, 22},  {0xfffff0, 24},  {0x1fffdf, 21},   {0x3fffdf, 22},
            {0x7fffeb, 23},  {0x7fffec, 23},   {0x1fffe0, 21},  {0x1fffe1, 21},  {0x3fffe0, 22},   {0x1fffe2, 21},
            {0x7fffed, 23},  {0x3fffe1, 22},   {0x7fffee, 23},  {0x7fffef, 23},  {0xfffea, 20},    {0x3fffe2, 22},
            {0x3fffe3, 22},  {0x3fffe4, 22},   {0x7ffff0, 23},  {0x3fffe5, 22},  {0x3fffe6, 22},   {0x7ffff1, 23},
            {0x3ffffe0, 26}, {0x3ffffe1, 26},  {0xfffeb, 20},   {0x7fff1, 19},   {0x3fffe7, 22},   {0x7ffff2, 23},
            {0x3fffe8, 22},  {0x1ffffec, 25},  {0x3ffffe2, 26}, {0x3ffffe3, 26}, {0x3ffffe4, 26},  {0x7ffffde, 27},
            {0x7ffffdf, 27}, {0x3ffffe5, 26},  {0xfffff1, 24},  {0x1ffffed, 25}, {0x7fff2, 19},    {0x1fffe3, 21},
            {0x3ffffe6, 26}, {0x7ffffe0, 27},  {0x7ffffe1, 27}, {0x3ffffe7, 26}, {0x7ffffe2, 27},  {0xfffff2, 24},
            {0x1fffe4, 21},  {0x1fffe5, 21},   {0x3ffffe8, 26}, {0x3ffffe9, 26}, {0xffffffd, 28},  {0x7ffffe3, 27},
            {0x7ffffe4, 27}, {0x7ffffe5, 27},  {0xfffec, 20},   {0xfffff3, 24},  {0xfffed, 20},    {0x1fffe6, 21},
            {0x3fffe9, 22},  {0x1fffe7, 21},   {0x1fffe8, 21},  {0x7ffff3, 23},  {0x3fffea, 22},   {0x3fffeb, 22},
            {0x1ffffee, 25}, {0x1ffffef, 25},  {0xfffff4, 24},  {0xfffff5, 24},  {0x3ffffea, 26},  {0x7ffff4, 23},
            {0x3ffffeb, 26}, {0x7ffffe6, 27},  {0x3ffffec, 26}, {0x3ffffed, 26}, {0x7ffffe7, 27},  {0x7ffffe8, 27},
            {0x7ffffe9, 27}, {0x7ffffea, 27},  {0x7ffffeb, 27}, {0xffffffe, 28}, {0x7ffffec, 27},  {0x7ffffed, 27},
            {0x7ffffee, 27}, {0x7ffffef, 27},  {0x7fffff0, 27}, {0x3ffffee, 26},
    };

    decltype(auto) hpack_static_table() {
        static const hpack_header_field hpack_static_table[hpack_static_table_size] = {
                {":authority", ""},
                {":method", "GET"},
                {":method", "POST"},
                {":path", "/"},
                {":path", "/index.html"},
                {":scheme", "http"},
                {":scheme", "https"},
                {":status", "200"},
                {":status", "204"},
                {":status", "206"},
                {":status", "304"},
                {":status", "400"},
                {":status", "404"},
                {":status", "500"},
                {"accept-charset", ""},
                {"accept-encoding", "gzip, deflate"},
                {"accept-language", ""},
                {"accept-ranges", ""},
                {"accept", ""},
                {"access-control-allow-origin", ""},
                {"age", ""},
                {"allow", ""},
                {"authorization", ""},
                {"cache-control", ""},
                {"content-disposition", ""},
                {"content-encoding", ""},
                {"content-language", ""},
                {"content-length", ""},
                {"content-location", ""},
                {"content-range", ""},
                {"content-type", ""},
                {"cookie", ""},
                {"date", ""},
                {"etag", ""},
                {"expect", ""},
                {"expires", ""},
                {"from", ""},
                {"host", ""},
                {"if-match", ""},
                {"if-modified-since", ""},
                {"if-none-match", ""},
                {"if-range", ""},
                {"if-unmodified-since", ""},
                {"last-modified", ""},
                {"link", ""},
                {"location", ""},
                {"max-forwards", ""},
                {"proxy-authenticate", ""},
                {"proxy-authorization", ""},
                {"range", ""},
                {"referer", ""},
                {"refresh", ""},
                {"retry-after", ""},
                {"server", ""},
                {"set-cookie", ""},
                {"strict-transport-security", ""},
                {"transfer-encoding", ""},
                {"user-agent", ""},
                {"vary", ""},
                {"via", ""},
                {"www-authenticate", ""},
        };
        return (hpack_static_table);
    }

    void encode_integer(uint32_t value, uint8_t prefix_bits, byte_vector& output) {
        const uint8_t max_prefix = (1U << prefix_bits) - 1;
        if (value < max_prefix) {
            output.back() |= static_cast<uint8_t>(value);
            return;
        }
        output.back() |= max_prefix;
        value -= max_prefix;
        while (value >= 128) {
            output.push_back(static_cast<byte_t>(value % 128 + 128));
            value /= 128;
        }
        output.push_back(static_cast<byte_t>(value));
    }

    void encode_huffman(const byte_t* data, size_t len, byte_vector& output) {
        size_t total_bits = 0;
        for (size_t i = 0; i < len; ++i) {
            total_bits += huffman_table[data[i]].bits;
        }

        const size_t hdr_pos = output.size();
        output.push_back(1);
        encode_integer(static_cast<uint32_t>(total_bits / 8 + (((total_bits % 8) != 0U) ? 1 : 0)), 7, output);

        output.resize(hdr_pos);
        const auto encoded_len = static_cast<uint32_t>((total_bits + 7) / 8);
        output.push_back(0x80);
        encode_integer(encoded_len, 7, output);

        uint64_t bit_buf = 0;
        size_t bits_in_buf = 0;
        for (size_t i = 0; i < len; ++i) {
            const auto& hc = huffman_table[data[i]];
            bit_buf = (bit_buf << hc.bits) | hc.code;
            bits_in_buf += hc.bits;

            while (bits_in_buf >= 8) {
                bits_in_buf -= 8;
                output.push_back(static_cast<byte_t>((bit_buf >> bits_in_buf) & 0xFF));
            }
        }

        if (bits_in_buf > 0) {
            const auto padding = static_cast<uint8_t>((1U << (8 - bits_in_buf)) - 1);
            output.push_back(static_cast<byte_t>(((bit_buf << (8 - bits_in_buf)) & 0xFF) | padding));
        }
    }

    void encode_string(const string& str, byte_vector& output) {
        encode_huffman(reinterpret_cast<const byte_t*>(str.data()), str.size(), output);
    }

    // Huffman decoding is done bit by bit against a (code length, code) index.
    const flat_unordered_map<uint64_t, uint16_t>& huffman_symbols() {
        static const flat_unordered_map<uint64_t, uint16_t> symbols = [] {
            flat_unordered_map<uint64_t, uint16_t> table;
            table.reserve(257);
            for (size_t c = 0; c < 256; ++c) {
                const auto& hc = huffman_table[c];
                table[(static_cast<uint64_t>(hc.bits) << 32) | static_cast<uint64_t>(hc.code)] =
                        static_cast<uint16_t>(c);
            }
            return table;
        }();
        return symbols;
    }

    bool decode_huffman(const_byte_view input, string& output, hpack_error& error) {
        constexpr uint64_t eos_code = 0x3FFFFFFFULL;
        const auto& symbols = huffman_symbols();

        output.clear();
        output.reserve(input.size() * 2);

        uint64_t code = 0;
        uint32_t bits = 0;
        for (size_t i = 0; i < input.size(); ++i) {
            const byte_t byte = input[i];
            for (int bit = 7; bit >= 0; --bit) {
                code = (code << 1) | static_cast<uint64_t>((byte >> bit) & 0x01);
                ++bits;
                if (bits == 30 && code == eos_code) {
                    error = hpack_error::huffman_eos;
                    return false;
                }
                if (bits > 30) {
                    error = hpack_error::huffman_invalid;
                    return false;
                }
                const auto it = symbols.find((static_cast<uint64_t>(bits) << 32) | code);
                if (it != symbols.end()) {
                    output.push_back(static_cast<char>(it->second));
                    code = 0;
                    bits = 0;
                }
            }
        }

        // Padding must be shorter than one octet and consist solely of EOS prefix bits (all ones).
        if (bits > 7) {
            error = hpack_error::huffman_padding;
            return false;
        }
        if (bits > 0) {
            const uint64_t mask = (1ULL << bits) - 1;
            if (code != mask) {
                error = hpack_error::huffman_padding;
                return false;
            }
        }
        return true;
    }

    bool decode_integer(byte_cursor& cur, uint8_t prefix_bits, uint32_t& value, hpack_error& error) {
        auto first_opt = cur.try_read_byte();
        if (!first_opt) {
            error = hpack_error::truncated;
            return false;
        }
        const auto max_prefix = static_cast<uint8_t>((1U << prefix_bits) - 1);
        uint64_t result = static_cast<uint64_t>(*first_opt) & max_prefix;
        if (result < max_prefix) {
            value = static_cast<uint32_t>(result);
            return true;
        }

        uint32_t shift = 0;
        for (int i = 0; i < 5; ++i) {
            auto byte_opt = cur.try_read_byte();
            if (!byte_opt) {
                error = hpack_error::truncated;
                return false;
            }
            const uint8_t byte = *byte_opt;
            result += static_cast<uint64_t>(byte & 0x7F) << shift;
            shift += 7;
            if (result > 0xFFFFFFFFULL) {
                error = hpack_error::integer_overflow;
                return false;
            }
            if ((byte & 0x80) == 0) {
                value = static_cast<uint32_t>(result);
                return true;
            }
        }
        error = hpack_error::integer_overflow;
        return false;
    }

    bool decode_string(byte_cursor& cur, string& output, hpack_error& error) {
        auto first = cur.peek_byte();
        if (!first) {
            error = hpack_error::truncated;
            return false;
        }
        const bool huffman = (*first & 0x80) != 0;

        uint32_t length = 0;
        if (!decode_integer(cur, 7, length, error)) {
            return false;
        }

        auto bytes = cur.try_read_bytes(length);
        if (!bytes) {
            error = hpack_error::truncated;
            return false;
        }

        if (huffman) {
            return decode_huffman(*bytes, output, error);
        }
        output.assign(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        return true;
    }

    bool is_lowercase_name(string_view name) {
        for (const char c: name) {
            if (c >= 'A' && c <= 'Z') {
                return false;
            }
        }
        return true;
    }

    bool is_forbidden_connection_header(string_view name) {
        return name == "connection" || name == "keep-alive" || name == "proxy-connection" ||
               name == "transfer-encoding" || name == "upgrade";
    }

    bool parse_content_length(string_view value, uint64_t& result) {
        if (value.empty()) {
            return false;
        }
        uint64_t parsed = 0;
        for (const char c: value) {
            if (c < '0' || c > '9') {
                return false;
            }
            const auto digit = static_cast<uint64_t>(c - '0');
            if (parsed > (0xFFFFFFFFFFFFFFFFULL - digit) / 10) {
                return false;
            }
            parsed = parsed * 10 + digit;
        }
        result = parsed;
        return true;
    }

    byte_vector build_frame_header(http2_frame_type type, http2_flag flags, uint32_t stream_id, size_t payload_len) {
        byte_vector hdr(9);
        hdr[0] = static_cast<byte_t>((payload_len >> 16) & 0xFF);
        hdr[1] = static_cast<byte_t>((payload_len >> 8) & 0xFF);
        hdr[2] = static_cast<byte_t>(payload_len & 0xFF);
        hdr[3] = static_cast<uint8_t>(type);
        hdr[4] = static_cast<uint8_t>(flags);
        hdr[5] = static_cast<byte_t>((stream_id >> 24) & 0x7F);
        hdr[6] = static_cast<byte_t>((stream_id >> 16) & 0xFF);
        hdr[7] = static_cast<byte_t>((stream_id >> 8) & 0xFF);
        hdr[8] = static_cast<byte_t>(stream_id & 0xFF);
        return hdr;
    }

    bool validate_frame_header_fields(uint8_t type, http2_flag flags, uint32_t stream_id, uint32_t length,
                                      http2_error& error) {
        switch (static_cast<http2_frame_type>(type)) {
            case http2_frame_type::data:
            case http2_frame_type::headers:
            case http2_frame_type::rst_stream:
            case http2_frame_type::continuation:
            case http2_frame_type::push_promise:
                if (stream_id == 0) {
                    error = http2_error::protocol_error;
                    return false;
                }
                break;
            case http2_frame_type::priority:
                if (stream_id == 0) {
                    error = http2_error::protocol_error;
                    return false;
                }
                break;
            case http2_frame_type::settings:
                if (stream_id != 0) {
                    error = http2_error::protocol_error;
                    return false;
                }
                if ((flags & http2_flag::ack) != http2_flag::none && length != 0) {
                    error = http2_error::frame_size_error;
                    return false;
                }
                if (length % 6 != 0) {
                    error = http2_error::frame_size_error;
                    return false;
                }
                break;
            case http2_frame_type::ping:
                if (stream_id != 0) {
                    error = http2_error::protocol_error;
                    return false;
                }
                if (length != 8) {
                    error = http2_error::frame_size_error;
                    return false;
                }
                break;
            case http2_frame_type::goaway:
                if (stream_id != 0) {
                    error = http2_error::protocol_error;
                    return false;
                }
                if (length < 8) {
                    error = http2_error::frame_size_error;
                    return false;
                }
                break;
            case http2_frame_type::window_update:
                if (length != 4) {
                    error = http2_error::frame_size_error;
                    return false;
                }
                break;
            default:
                break;
        }

        if (static_cast<http2_frame_type>(type) == http2_frame_type::rst_stream && length != 4) {
            error = http2_error::frame_size_error;
            return false;
        }
        return true;
    }
} // namespace


http2_priority_tree::http2_priority_tree() { nodes_[0] = node{}; }

void http2_priority_tree::ensure_stream(const uint32_t stream_id) {
    if (stream_id == 0 || nodes_.contains(stream_id)) {
        return;
    }
    node placeholder;
    placeholder.parent = 0;
    nodes_[stream_id] = move(placeholder);
    nodes_[0].children.push_back(stream_id);
}

void http2_priority_tree::detach(const uint32_t stream_id) {
    const auto it = nodes_.find(stream_id);
    if (it == nodes_.end() || stream_id == 0) {
        return;
    }
    auto parent_it = nodes_.find(it->second.parent);
    if (parent_it == nodes_.end()) {
        return;
    }
    auto& siblings = parent_it->second.children;
    siblings.erase(_NEFORCE remove(siblings.begin(), siblings.end(), stream_id), siblings.end());
}

bool http2_priority_tree::update(const uint32_t stream_id, const http2_priority& priority) {
    if (stream_id == 0) {
        return false;
    }
    const uint32_t dependency = priority.stream_dependency;
    if (dependency == stream_id) {
        return false;
    }

    ensure_stream(dependency);
    ensure_stream(stream_id);

    // RFC 7540 §5.3.3: move a descendant dependency up to the old parent before
    // attaching the reprioritized stream below it, which keeps the tree acyclic.
    if (is_descendant(dependency, stream_id)) {
        const auto old_parent_it = nodes_.find(stream_id);
        if (old_parent_it == nodes_.end()) {
            return false;
        }
        const uint32_t old_parent = old_parent_it->second.parent;
        detach(dependency);
        nodes_[dependency].parent = old_parent;
        nodes_[old_parent].children.push_back(dependency);
    }

    if (!nodes_.contains(stream_id)) {
        return false;
    }
    detach(stream_id);

    auto& stream_node = nodes_[stream_id];
    stream_node.parent = dependency;
    stream_node.weight = priority.weight;
    stream_node.exclusive = priority.exclusive;

    auto& dependency_node = nodes_[dependency];
    if (priority.exclusive) {
        vector<uint32_t> previous_children = move(dependency_node.children);
        dependency_node.children.clear();
        dependency_node.children.push_back(stream_id);
        stream_node.children.insert(stream_node.children.end(), previous_children.begin(), previous_children.end());
        for (const uint32_t child: previous_children) {
            const auto child_it = nodes_.find(child);
            if (child_it != nodes_.end()) {
                child_it->second.parent = stream_id;
            }
        }
    } else {
        dependency_node.children.push_back(stream_id);
    }
    return true;
}

bool http2_priority_tree::remove(const uint32_t stream_id) {
    if (stream_id == 0) {
        return false;
    }
    const auto it = nodes_.find(stream_id);
    if (it == nodes_.end()) {
        return false;
    }

    const uint32_t parent_id = it->second.parent;
    vector<uint32_t> children = move(it->second.children);
    detach(stream_id);

    auto parent_it = nodes_.find(parent_id);
    if (parent_it == nodes_.end()) {
        parent_it = nodes_.find(0);
    }
    for (const uint32_t child: children) {
        auto child_it = nodes_.find(child);
        if (child_it == nodes_.end()) {
            continue;
        }
        child_it->second.parent = parent_id;
        parent_it->second.children.push_back(child);
    }
    nodes_.erase(stream_id);
    return true;
}

bool http2_priority_tree::contains(const uint32_t stream_id) const noexcept {
    return stream_id != 0 && nodes_.contains(stream_id);
}

uint32_t http2_priority_tree::parent(const uint32_t stream_id) const noexcept {
    const auto it = nodes_.find(stream_id);
    return it == nodes_.end() ? 0 : it->second.parent;
}

uint8_t http2_priority_tree::weight(const uint32_t stream_id) const noexcept {
    const auto it = nodes_.find(stream_id);
    return it == nodes_.end() ? uint8_t{15} : it->second.weight;
}

uint32_t http2_priority_tree::effective_weight(const uint32_t stream_id) const noexcept {
    return static_cast<uint32_t>(weight(stream_id)) + 1;
}

vector<uint32_t> http2_priority_tree::children(const uint32_t stream_id) const {
    const auto it = nodes_.find(stream_id);
    return it == nodes_.end() ? vector<uint32_t>{} : it->second.children;
}

bool http2_priority_tree::is_descendant(const uint32_t stream_id, const uint32_t ancestor) const noexcept {
    uint32_t current = stream_id;
    size_t guard = 0;
    while (current != 0 && guard++ <= nodes_.size()) {
        if (current == ancestor) {
            return true;
        }
        const auto it = nodes_.find(current);
        if (it == nodes_.end()) {
            return false;
        }
        current = it->second.parent;
    }
    return false;
}

vector<uint32_t> http2_priority_tree::priority_order() const {
    vector<uint32_t> order;
    vector<uint32_t> stack;

    const auto sort_children = [this](vector<uint32_t>& children) {
        sort(children.begin(), children.end(), [this](const uint32_t lhs, const uint32_t rhs) {
            const uint32_t lhs_weight = effective_weight(lhs);
            const uint32_t rhs_weight = effective_weight(rhs);
            if (lhs_weight != rhs_weight) {
                return lhs_weight > rhs_weight;
            }
            return lhs < rhs;
        });
    };

    const auto root_it = nodes_.find(0);
    if (root_it == nodes_.end()) {
        return order;
    }
    vector<uint32_t> root_children = root_it->second.children;
    sort_children(root_children);
    for (auto it = root_children.rbegin(); it != root_children.rend(); ++it) {
        stack.push_back(*it);
    }

    while (!stack.empty()) {
        const uint32_t stream_id = stack.back();
        stack.pop_back();
        order.push_back(stream_id);

        const auto node_it = nodes_.find(stream_id);
        if (node_it == nodes_.end()) {
            continue;
        }
        vector<uint32_t> children = node_it->second.children;
        sort_children(children);
        for (auto it = children.rbegin(); it != children.rend(); ++it) {
            stack.push_back(*it);
        }
    }
    return order;
}

size_t http2_priority_tree::size() const noexcept { return !nodes_.empty() ? nodes_.size() - 1 : 0; }

void http2_priority_tree::clear() {
    nodes_.clear();
    nodes_[0] = node{};
}


hpack_encoder::hpack_encoder(byte_size max_table_size) :
max_table_size_(max_table_size) {}

void hpack_encoder::set_max_table_size(byte_size size) {
    if (size == max_table_size_ && !pending_table_size_update_) {
        return;
    }
    max_table_size_ = size;
    pending_table_size_update_ = true;
    evict_for_size(byte_size{0});
}

void hpack_encoder::add_to_dynamic_table(const string& name, const string& value) {
    const byte_size entry_size{name.size() + value.size() + 32};
    evict_for_size(byte_size(min<size_t>(entry_size.bytes(), 0xFFFFFFFFUL)));

    if (entry_size > max_table_size_) {
        return;
    }

    table_entry entry;
    entry.name = name;
    entry.value = value;
    entry.name_len = name.size();
    entry.value_len = value.size();
    dynamic_table_.insert(dynamic_table_.begin(), move(entry));
    current_table_size_ += entry_size;
}

void hpack_encoder::evict_for_size(byte_size needed) {
    while (current_table_size_ + needed > max_table_size_ && !dynamic_table_.empty()) {
        const auto& last = dynamic_table_.back();
        current_table_size_ -= byte_size(last.name_len + last.value_len + 32);
        dynamic_table_.pop_back();
    }
}

int32_t hpack_encoder::find_in_tables(const string& name, const string& value) const {
    for (size_t i = 0; i < hpack_static_table_size; ++i) {
        if (hpack_static_table()[i].name == name && hpack_static_table()[i].value == value) {
            return static_cast<int32_t>(i + 1);
        }
    }
    for (size_t i = 0; i < dynamic_table_.size(); ++i) {
        if (dynamic_table_[i].name == name && dynamic_table_[i].value == value) {
            return static_cast<int32_t>(hpack_static_table_size + i + 1);
        }
    }
    return -1;
}

int32_t hpack_encoder::find_name_in_tables(const string& name) const {
    for (size_t i = 0; i < hpack_static_table_size; ++i) {
        if (hpack_static_table()[i].name == name) {
            return static_cast<int32_t>(i + 1);
        }
    }
    for (size_t i = 0; i < dynamic_table_.size(); ++i) {
        if (dynamic_table_[i].name == name) {
            return static_cast<int32_t>(hpack_static_table_size + i + 1);
        }
    }
    return -1;
}

byte_vector hpack_encoder::encode(const vector<hpack_header_field>& headers) {
    byte_vector output;
    output.reserve(256);

    // RFC 7541 §6.3: a dynamic table size update must appear at the beginning of the block.
    if (pending_table_size_update_) {
        output.push_back(0x20);
        encode_integer(max_table_size_.bytes(), 5, output);
        pending_table_size_update_ = false;
    }

    for (const auto& hdr: headers) {
        const int32_t idx = find_in_tables(hdr.name, hdr.value);
        if (idx >= 1 && idx <= static_cast<int32_t>(hpack_static_table_size)) {
            output.push_back(0x80);
            encode_integer(static_cast<uint32_t>(idx), 7, output);
            continue;
        }
        if (idx > static_cast<int32_t>(hpack_static_table_size)) {
            output.push_back(0x80);
            encode_integer(static_cast<uint32_t>(idx), 7, output);
            continue;
        }

        const int32_t name_idx = find_name_in_tables(hdr.name);
        if (name_idx >= 1) {
            output.push_back(0x40);
            encode_integer(static_cast<uint32_t>(name_idx), 6, output);
        } else {
            output.push_back(0x40);
            encode_integer(0, 6, output);
            encode_string(hdr.name, output);
        }
        encode_string(hdr.value, output);
        add_to_dynamic_table(hdr.name, hdr.value);
    }

    return output;
}

hpack_decoder::hpack_decoder(byte_size max_table_size) :
max_table_size_(max_table_size),
max_allowed_table_size_(max_table_size) {}

void hpack_decoder::set_max_table_size(byte_size size) {
    max_allowed_table_size_ = size;
    max_table_size_ = size;
    evict_for_size(byte_size{0});
}

byte_size hpack_decoder::max_table_size() const noexcept { return max_allowed_table_size_; }

size_t hpack_decoder::table_size() const noexcept { return dynamic_table_.size(); }

byte_size hpack_decoder::current_table_size() const noexcept { return current_table_size_; }

bool hpack_decoder::has_error() const noexcept { return error_ != hpack_error::none; }

hpack_error hpack_decoder::error() const noexcept { return error_; }

void hpack_decoder::reset_error() noexcept { error_ = hpack_error::none; }

void hpack_decoder::add_to_dynamic_table(const string& name, const string& value) {
    const byte_size entry_size{name.size() + value.size() + 32};
    evict_for_size(byte_size(min<size_t>(entry_size.bytes(), 0xFFFFFFFFUL)));
    if (entry_size > max_table_size_) {
        return;
    }
    table_entry entry;
    entry.name = name;
    entry.value = value;
    entry.name_len = name.size();
    entry.value_len = value.size();
    dynamic_table_.insert(dynamic_table_.begin(), move(entry));
    current_table_size_ += entry_size;
}

void hpack_decoder::evict_for_size(byte_size needed) {
    while (current_table_size_ + needed > max_table_size_ && !dynamic_table_.empty()) {
        const auto& last = dynamic_table_.back();
        current_table_size_ -= byte_size(last.name_len + last.value_len + 32);
        dynamic_table_.pop_back();
    }
}

bool hpack_decoder::resolve_index(uint32_t index, string& name, string& value) {
    if (index == 0) {
        return false;
    }
    if (index <= hpack_static_table_size) {
        name = hpack_static_table()[index - 1].name;
        value = hpack_static_table()[index - 1].value;
        return true;
    }
    const size_t dynamic_index = index - hpack_static_table_size - 1;
    if (dynamic_index >= dynamic_table_.size()) {
        return false;
    }
    name = dynamic_table_[dynamic_index].name;
    value = dynamic_table_[dynamic_index].value;
    return true;
}

bool hpack_decoder::decode_impl(byte_cursor& cur, vector<hpack_header_field>* fields, const header_callback* cb) {
    uint32_t field_count = 0;

    const auto emit = [fields, cb](const string& name, const string& value) {
        if (fields != nullptr) {
            fields->push_back({name, value});
        }
        if (cb != nullptr) {
            (*cb)(name, value);
        }
    };

    while (!cur.exhausted()) {
        auto first_opt = cur.peek_byte();
        if (!first_opt) {
            error_ = hpack_error::truncated;
            return false;
        }
        const uint8_t first = *first_opt;

        if ((first & 0x80) != 0) {
            uint32_t index = 0;
            if (!decode_integer(cur, 7, index, error_)) {
                return false;
            }
            string name;
            string value;
            if (!resolve_index(index, name, value)) {
                error_ = hpack_error::invalid_index;
                return false;
            }
            emit(name, value);
        } else if ((first & 0x40) != 0) {
            uint32_t name_index = 0;
            if (!decode_integer(cur, 6, name_index, error_)) {
                return false;
            }
            string name;
            if (name_index == 0) {
                if (!decode_string(cur, name, error_)) {
                    return false;
                }
            } else {
                string unused_value;
                if (!resolve_index(name_index, name, unused_value)) {
                    error_ = hpack_error::invalid_index;
                    return false;
                }
            }
            string value;
            if (!decode_string(cur, value, error_)) {
                return false;
            }
            add_to_dynamic_table(name, value);
            emit(name, value);
        } else if ((first & 0x20) != 0) {
            uint32_t new_size = 0;
            if (!decode_integer(cur, 5, new_size, error_)) {
                return false;
            }
            // RFC 7541 §6.3: the update only makes sense before any header field of the block.
            if (field_count > 0) {
                error_ = hpack_error::invalid_table_size_update;
                return false;
            }
            if (new_size > max_allowed_table_size_.bytes()) {
                error_ = hpack_error::table_size_exceeded;
                return false;
            }
            max_table_size_ = byte_size{new_size};
            evict_for_size(byte_size{0});
            continue;
        } else if ((first & 0xF0) == 0x10 || (first & 0xF0) == 0x00) {
            uint32_t name_index = 0;
            if (!decode_integer(cur, 4, name_index, error_)) {
                return false;
            }
            string name;
            if (name_index == 0) {
                if (!decode_string(cur, name, error_)) {
                    return false;
                }
            } else {
                string unused_value;
                if (!resolve_index(name_index, name, unused_value)) {
                    error_ = hpack_error::invalid_index;
                    return false;
                }
            }
            string value;
            if (!decode_string(cur, value, error_)) {
                return false;
            }
            emit(name, value);
        } else {
            error_ = hpack_error::invalid_index;
            return false;
        }

        ++field_count;
    }

    return true;
}

vector<hpack_header_field> hpack_decoder::decode(const byte_t* data, size_t len) {
    vector<hpack_header_field> result;
    auto ignored = hpack_error::none;
    decode(data, len, result, ignored);
    return result;
}

bool hpack_decoder::decode(const byte_t* data, size_t len, vector<hpack_header_field>& out, hpack_error& error) {
    out.clear();
    error_ = hpack_error::none;

    byte_cursor cur(data, len);
    const bool ok = decode_impl(cur, &out, nullptr);

    error = error_;
    return ok;
}

byte_vector http2_framer::encode_data_frame(const http2_data_frame& frame) {
    size_t payload_len = frame.data.size();
    auto flags = http2_flag::none;
    if (frame.end_stream) {
        flags = flags | http2_flag::end_stream;
    }
    if (frame.pad_length > 0) {
        flags = flags | http2_flag::padded;
        payload_len += 1 + frame.pad_length;
    }

    byte_vector result = build_frame_header(http2_frame_type::data, flags, frame.stream_id, payload_len);
    if (frame.pad_length > 0) {
        result.push_back(frame.pad_length);
    }
    result.insert(result.end(), frame.data.begin(), frame.data.end());
    if (frame.pad_length > 0) {
        result.resize(result.size() + frame.pad_length, 0);
    }
    return result;
}

byte_vector http2_framer::encode_headers_frame(const http2_headers_frame& frame) {
    size_t payload_len = frame.header_block.size();
    auto flags = http2_flag::none;
    if (frame.end_stream) {
        flags = flags | http2_flag::end_stream;
    }
    if (frame.end_headers) {
        flags = flags | http2_flag::end_headers;
    }
    if (frame.has_priority) {
        flags = flags | http2_flag::priority;
        payload_len += 5;
    }
    if (frame.pad_length > 0) {
        flags = flags | http2_flag::padded;
        payload_len += 1 + frame.pad_length;
    }

    byte_vector result = build_frame_header(http2_frame_type::headers, flags, frame.stream_id, payload_len);
    if (frame.pad_length > 0) {
        result.push_back(frame.pad_length);
    }
    if (frame.has_priority) {
        const uint32_t dependency = frame.priority.stream_dependency & 0x7FFFFFFF;
        result.push_back(static_cast<byte_t>(((dependency >> 24) & 0x7F) | (frame.priority.exclusive ? 0x80 : 0)));
        result.push_back(static_cast<byte_t>((dependency >> 16) & 0xFF));
        result.push_back(static_cast<byte_t>((dependency >> 8) & 0xFF));
        result.push_back(static_cast<byte_t>(dependency & 0xFF));
        result.push_back(frame.priority.weight);
    }
    result.insert(result.end(), frame.header_block.begin(), frame.header_block.end());
    if (frame.pad_length > 0) {
        result.resize(result.size() + frame.pad_length, 0);
    }
    return result;
}

byte_vector http2_framer::encode_priority_frame(const uint32_t stream_id, const http2_priority& priority) {
    if (stream_id == 0) {
        return {};
    }
    byte_vector result = build_frame_header(http2_frame_type::priority, http2_flag::none, stream_id, 5);
    const uint32_t dependency = priority.stream_dependency & 0x7FFFFFFF;
    result.push_back(static_cast<byte_t>(((dependency >> 24) & 0x7F) | (priority.exclusive ? 0x80 : 0)));
    result.push_back(static_cast<byte_t>((dependency >> 16) & 0xFF));
    result.push_back(static_cast<byte_t>((dependency >> 8) & 0xFF));
    result.push_back(static_cast<byte_t>(dependency & 0xFF));
    result.push_back(priority.weight);
    return result;
}

byte_vector http2_framer::encode_push_promise_frame(const http2_push_promise_frame& frame) {
    size_t payload_len = 4 + frame.header_block.size(); // Promised Stream ID + header block
    auto flags = http2_flag::none;
    if (frame.end_headers) {
        flags = flags | http2_flag::end_headers;
    }
    if (frame.pad_length > 0) {
        flags = flags | http2_flag::padded;
        payload_len += 1 + frame.pad_length;
    }

    byte_vector result = build_frame_header(http2_frame_type::push_promise, flags, frame.stream_id, payload_len);
    if (frame.pad_length > 0) {
        result.push_back(frame.pad_length);
    }
    // Promised Stream ID (31-bit)
    const uint32_t psid = frame.promised_stream_id & 0x7FFFFFFF;
    result.push_back(static_cast<byte_t>((psid >> 24) & 0xFF));
    result.push_back(static_cast<byte_t>((psid >> 16) & 0xFF));
    result.push_back(static_cast<byte_t>((psid >> 8) & 0xFF));
    result.push_back(static_cast<byte_t>(psid & 0xFF));
    // Header block fragment
    result.insert(result.end(), frame.header_block.begin(), frame.header_block.end());
    if (frame.pad_length > 0) {
        result.resize(result.size() + frame.pad_length, 0);
    }
    return result;
}

byte_vector http2_framer::encode_rst_stream_frame(const http2_rst_stream_frame& frame) {
    byte_vector result = build_frame_header(http2_frame_type::rst_stream, http2_flag::none, frame.stream_id, 4);
    const auto code = static_cast<uint32_t>(frame.error_code);
    result.push_back(static_cast<byte_t>((code >> 24) & 0xFF));
    result.push_back(static_cast<byte_t>((code >> 16) & 0xFF));
    result.push_back(static_cast<byte_t>((code >> 8) & 0xFF));
    result.push_back(static_cast<byte_t>(code & 0xFF));
    return result;
}

byte_vector http2_framer::encode_settings_frame(const http2_settings_frame& frame) {
    const http2_flag flags{static_cast<uint8_t>(frame.ack)};
    const size_t payload_len = frame.entries.size() * 6;

    byte_vector result = build_frame_header(http2_frame_type::settings, flags, 0, payload_len);
    for (const auto& entry: frame.entries) {
        const auto id = static_cast<uint16_t>(entry.id);
        result.push_back(static_cast<byte_t>((id >> 8) & 0xFF));
        result.push_back(static_cast<byte_t>(id & 0xFF));
        result.push_back(static_cast<byte_t>((entry.value >> 24) & 0xFF));
        result.push_back(static_cast<byte_t>((entry.value >> 16) & 0xFF));
        result.push_back(static_cast<byte_t>((entry.value >> 8) & 0xFF));
        result.push_back(static_cast<byte_t>(entry.value & 0xFF));
    }
    return result;
}

byte_vector http2_framer::encode_ping_frame(const http2_ping_frame& frame) {
    const http2_flag flags{static_cast<uint8_t>(frame.ack)};
    byte_vector result = build_frame_header(http2_frame_type::ping, flags, 0, 8);
    const uint64_t data = frame.opaque_data;
    for (int i = 7; i >= 0; --i) {
        result.push_back(static_cast<byte_t>((data >> (i * 8)) & 0xFF));
    }
    return result;
}

byte_vector http2_framer::encode_goaway_frame(const http2_goaway_frame& frame) {
    const size_t payload_len = 8 + frame.debug_data.size();
    byte_vector result = build_frame_header(http2_frame_type::goaway, http2_flag::none, 0, payload_len);

    const uint32_t id = frame.last_stream_id;
    result.push_back(static_cast<byte_t>((id >> 24) & 0x7F));
    result.push_back(static_cast<byte_t>((id >> 16) & 0xFF));
    result.push_back(static_cast<byte_t>((id >> 8) & 0xFF));
    result.push_back(static_cast<byte_t>(id & 0xFF));

    const auto code = static_cast<uint32_t>(frame.error_code);
    result.push_back(static_cast<byte_t>((code >> 24) & 0xFF));
    result.push_back(static_cast<byte_t>((code >> 16) & 0xFF));
    result.push_back(static_cast<byte_t>((code >> 8) & 0xFF));
    result.push_back(static_cast<byte_t>(code & 0xFF));

    result.insert(result.end(), frame.debug_data.begin(), frame.debug_data.end());
    return result;
}

byte_vector http2_framer::encode_window_update_frame(const http2_window_update_frame& frame) {
    byte_vector result = build_frame_header(http2_frame_type::window_update, http2_flag::none, frame.stream_id, 4);
    const uint32_t inc = frame.window_size_increment.bytes() & 0x7FFFFFFF;
    result.push_back(static_cast<byte_t>((inc >> 24) & 0xFF));
    result.push_back(static_cast<byte_t>((inc >> 16) & 0xFF));
    result.push_back(static_cast<byte_t>((inc >> 8) & 0xFF));
    result.push_back(static_cast<byte_t>(inc & 0xFF));
    return result;
}

byte_vector http2_framer::encode_continuation_frame(const http2_continuation_frame& frame) {
    const http2_flag flags = frame.end_headers ? http2_flag::end_headers : http2_flag::none;
    byte_vector result =
            build_frame_header(http2_frame_type::continuation, flags, frame.stream_id, frame.header_block.size());
    result.insert(result.end(), frame.header_block.begin(), frame.header_block.end());
    return result;
}

void http2_framer::set_max_frame_size(byte_size size) noexcept {
    if (size < http2_min_max_frame_size) {
        max_frame_size_ = http2_min_max_frame_size;
    } else if (size > http2_max_max_frame_size) {
        max_frame_size_ = http2_max_max_frame_size;
    } else {
        max_frame_size_ = size;
    }
}

byte_size http2_framer::max_frame_size() const noexcept { return max_frame_size_; }

bool http2_framer::has_error() const noexcept { return error_ != http2_error::no_error; }

http2_error http2_framer::error() const noexcept { return error_; }

void http2_framer::reset_error() noexcept { error_ = http2_error::no_error; }

bool http2_framer::parse_headers_payload(http2_flag flags, const byte_t* payload, size_t len,
                                         http2_headers_payload& out, http2_error& error) {
    out = http2_headers_payload{};
    size_t offset = 0;

    if ((flags & http2_flag::padded) != http2_flag::none) {
        if (len < 1) {
            error = http2_error::frame_size_error;
            return false;
        }
        out.pad_length = payload[0];
        if (static_cast<size_t>(out.pad_length) >= len) {
            error = http2_error::protocol_error;
            return false;
        }
        offset = 1;
    }

    if ((flags & http2_flag::priority) != http2_flag::none) {
        if (len - offset < 5) {
            error = http2_error::frame_size_error;
            return false;
        }
        const uint32_t raw = endian::read_be32(payload + offset);
        out.priority.exclusive = (payload[offset] & 0x80) != 0;
        out.priority.stream_dependency = raw & 0x7FFFFFFF;
        out.priority.weight = payload[offset + 4];
        out.has_priority = true;
        offset += 5;
    }

    if (len - offset < out.pad_length) {
        error = http2_error::protocol_error;
        return false;
    }

    const size_t block_length = len - offset - out.pad_length;
    out.header_block.assign(payload + offset, payload + offset + block_length);
    error = http2_error::no_error;
    return true;
}

bool http2_framer::parse_data_payload(http2_flag flags, const byte_t* payload, size_t len, byte_vector& data,
                                      uint8_t& pad_length, http2_error& error) {
    data.clear();
    pad_length = 0;
    size_t offset = 0;

    if ((flags & http2_flag::padded) != http2_flag::none) {
        if (len < 1) {
            error = http2_error::protocol_error;
            return false;
        }
        pad_length = payload[0];
        if (static_cast<size_t>(pad_length) >= len) {
            error = http2_error::protocol_error;
            return false;
        }
        offset = 1;
    }

    const size_t data_length = len - offset - pad_length;
    data.assign(payload + offset, payload + offset + data_length);
    error = http2_error::no_error;
    return true;
}

void http2_framer::decode_frames(const byte_t* data, size_t len, frame_callback cb) {
    error_ = http2_error::no_error;
    if (data != nullptr && len > 0) {
        partial_buffer_.insert(partial_buffer_.end(), data, data + len);
    }

    size_t consumed = 0;
    while (partial_buffer_.size() - consumed >= 9) {
        const byte_t* header = partial_buffer_.data() + consumed;
        const uint32_t length = (static_cast<uint32_t>(header[0]) << 16) | (static_cast<uint32_t>(header[1]) << 8) |
                                static_cast<uint32_t>(header[2]);
        const uint8_t type = header[3];
        const http2_flag flags{header[4]};
        const uint32_t stream_id = (static_cast<uint32_t>(header[5] & 0x7F) << 24) |
                                   (static_cast<uint32_t>(header[6]) << 16) | (static_cast<uint32_t>(header[7]) << 8) |
                                   static_cast<uint32_t>(header[8]);

        if (length > max_frame_size_.bytes()) {
            error_ = http2_error::frame_size_error;
            partial_buffer_.clear();
            return;
        }
        if (!validate_frame_header_fields(type, flags, stream_id, length, error_)) {
            partial_buffer_.clear();
            return;
        }
        if (partial_buffer_.size() - consumed - 9 < length) {
            break;
        }

        cb(static_cast<http2_frame_type>(type), flags, stream_id, header + 9, length);
        consumed += 9 + length;
    }

    if (consumed > 0) {
        partial_buffer_.erase(partial_buffer_.begin(), partial_buffer_.begin() + static_cast<ptrdiff_t>(consumed));
    }
}

http2_stream::http2_stream(uint32_t stream_id) noexcept :
stream_id_(stream_id) {}

uint32_t http2_stream::id() const noexcept { return stream_id_; }

http2_stream_state http2_stream::state() const noexcept { return state_; }

bool http2_stream::can_send_headers() const noexcept {
    return state_ == http2_stream_state::idle || state_ == http2_stream_state::reserved_local ||
           state_ == http2_stream_state::open;
}

bool http2_stream::can_send_data() const noexcept { return state_ == http2_stream_state::open; }

bool http2_stream::can_receive() const noexcept {
    return state_ == http2_stream_state::open || state_ == http2_stream_state::half_closed_local;
}

bool http2_stream::is_closed() const noexcept { return state_ == http2_stream_state::closed; }

void http2_stream::on_send_headers(bool end_stream) noexcept {
    switch (state_) {
        case http2_stream_state::idle:
            state_ = end_stream ? http2_stream_state::half_closed_local : http2_stream_state::open;
            break;
        case http2_stream_state::reserved_local:
            state_ = end_stream ? http2_stream_state::closed : http2_stream_state::half_closed_remote;
            break;
        case http2_stream_state::open:
            if (end_stream) {
                state_ = http2_stream_state::half_closed_local;
            }
            break;
        case http2_stream_state::half_closed_remote:
            if (end_stream) {
                state_ = http2_stream_state::closed;
            }
            break;
        default:
            break;
    }
}

void http2_stream::on_send_push_promise() noexcept {
    if (state_ == http2_stream_state::idle) {
        state_ = http2_stream_state::reserved_local;
    }
}

void http2_stream::on_send_data(bool end_stream) noexcept {
    if (!end_stream) {
        return;
    }
    if (state_ == http2_stream_state::open) {
        state_ = http2_stream_state::half_closed_local;
    } else if (state_ == http2_stream_state::half_closed_remote) {
        state_ = http2_stream_state::closed;
    }
}

void http2_stream::on_receive_headers(bool end_stream) noexcept {
    switch (state_) {
        case http2_stream_state::idle:
            state_ = end_stream ? http2_stream_state::half_closed_remote : http2_stream_state::open;
            break;
        case http2_stream_state::reserved_remote:
            state_ = end_stream ? http2_stream_state::closed : http2_stream_state::half_closed_local;
            break;
        case http2_stream_state::open:
            if (end_stream) {
                state_ = http2_stream_state::half_closed_remote;
            }
            break;
        case http2_stream_state::half_closed_local:
            if (end_stream) {
                state_ = http2_stream_state::closed;
            }
            break;
        default:
            break;
    }
}

void http2_stream::on_receive_data(bool end_stream) noexcept {
    if (!end_stream) {
        return;
    }
    if (state_ == http2_stream_state::open) {
        state_ = http2_stream_state::half_closed_remote;
    } else if (state_ == http2_stream_state::half_closed_local) {
        state_ = http2_stream_state::closed;
    }
}

void http2_stream::on_send_rst_stream() noexcept { state_ = http2_stream_state::closed; }

void http2_stream::on_receive_rst_stream() noexcept { state_ = http2_stream_state::closed; }

void http2_stream::close() noexcept { state_ = http2_stream_state::closed; }

byte_size http2_stream::local_window() const noexcept { return local_window_; }

byte_size http2_stream::remote_window() const noexcept { return remote_window_; }

void http2_stream::consume_local_window(byte_size amount) noexcept {
    if (amount.bytes() <= local_window_.bytes()) {
        local_window_ = byte_size(local_window_.bytes() - amount.bytes());
    }
}

void http2_stream::consume_remote_window(byte_size amount) noexcept {
    if (amount.bytes() <= remote_window_.bytes()) {
        remote_window_ = byte_size(remote_window_.bytes() - amount.bytes());
    }
}

void http2_stream::add_local_window(byte_size amount) noexcept {
    if (amount > http2_max_window_size) {
        return;
    }
    const uint64_t updated = local_window_.bytes() + amount.bytes();
    if (updated <= http2_max_window_size.bytes()) {
        local_window_ = byte_size(updated);
    }
}

void http2_stream::add_remote_window(byte_size amount) noexcept {
    if (amount > http2_max_window_size) {
        return;
    }
    const uint64_t updated = remote_window_.bytes() + amount.bytes();
    if (updated <= http2_max_window_size.bytes()) {
        remote_window_ = byte_size(updated);
    }
}

http2_flow_control::http2_flow_control(byte_size initial_window) :
initial_window_(initial_window),
connection_window_(initial_window) {}

bool http2_flow_control::set_initial_window(byte_size size) noexcept {
    if (size > http2_max_window_size) {
        return false;
    }
    if (size == initial_window_) {
        return true;
    }

    const auto delta = static_cast<int64_t>(size.bytes()) - static_cast<int64_t>(initial_window_.bytes());
    constexpr auto max_window = static_cast<int64_t>(http2_max_window_size.bytes());
    for (const auto& entry: stream_windows_) {
        if (entry.second + delta > max_window) {
            return false;
        }
    }
    for (auto& entry: stream_windows_) {
        entry.second += delta;
    }
    initial_window_ = size;
    return true;
}

bool http2_flow_control::can_send(uint32_t stream_id, byte_size amount) const {
    if (amount > connection_window_) {
        return false;
    }
    if (stream_id == 0) {
        return true;
    }
    const auto it = stream_windows_.find(stream_id);
    const int64_t stream_window =
            (it != stream_windows_.end()) ? it->second : static_cast<int64_t>(initial_window_.bytes());
    return stream_window >= static_cast<int64_t>(amount.bytes());
}

bool http2_flow_control::consume(uint32_t stream_id, byte_size amount) {
    if (amount > connection_window_) {
        return false;
    }
    if (stream_id == 0) {
        connection_window_ -= amount;
        return true;
    }
    const auto it = stream_windows_.find(stream_id);
    const int64_t stream_window =
            (it != stream_windows_.end()) ? it->second : static_cast<int64_t>(initial_window_.bytes());
    if (stream_window < static_cast<int64_t>(amount.bytes())) {
        return false;
    }
    connection_window_ -= amount;
    stream_windows_[stream_id] = stream_window - static_cast<int64_t>(amount.bytes());
    return true;
}

bool http2_flow_control::add_window(uint32_t stream_id, byte_size amount) {
    if (amount.is_zero() || amount > http2_max_window_size) {
        return false;
    }
    const auto increment = static_cast<int64_t>(amount.bytes());
    if (stream_id == 0) {
        if (connection_window_ + amount > http2_max_window_size) {
            return false;
        }
        connection_window_ += amount;
        return true;
    }
    const auto it = stream_windows_.find(stream_id);
    const int64_t current = (it != stream_windows_.end()) ? it->second : static_cast<int64_t>(initial_window_.bytes());
    if (current + increment > static_cast<int64_t>(http2_max_window_size.bytes())) {
        return false;
    }
    stream_windows_[stream_id] = current + increment;
    return true;
}

byte_size http2_flow_control::window(uint32_t stream_id) const {
    const auto it = stream_windows_.find(stream_id);
    const int64_t current = (it != stream_windows_.end()) ? it->second : static_cast<int64_t>(initial_window_.bytes());
    return current > 0 ? byte_size(static_cast<uint64_t>(current)) : byte_size{};
}

byte_size http2_flow_control::connection_window() const noexcept { return connection_window_; }

http2_settings::http2_settings() {
    constexpr uint32_t http2_default_max_concurrent_streams = 100;
    constexpr uint32_t http2_default_max_header_list_size = 0xFFFFFFFF;

    set(http2_settings_id::header_table_size, http2_default_header_table_size.bytes());
    set(http2_settings_id::enable_push, 0);
    set(http2_settings_id::max_concurrent_streams, http2_default_max_concurrent_streams);
    set(http2_settings_id::initial_window_size, http2_default_initial_window_size.bytes());
    set(http2_settings_id::max_frame_size, http2_max_frame_size.bytes());
    set(http2_settings_id::max_header_list_size, http2_default_max_header_list_size);
}

void http2_settings::set(http2_settings_id id, uint32_t value) { params_[static_cast<uint16_t>(id)] = value; }

uint32_t http2_settings::get(http2_settings_id id) const {
    const auto it = params_.find(static_cast<uint16_t>(id));
    return (it != params_.end()) ? it->second : 0;
}

byte_size http2_settings::header_table_size() const { return byte_size{get(http2_settings_id::header_table_size)}; }

bool http2_settings::enable_push() const { return get(http2_settings_id::enable_push) != 0; }

uint32_t http2_settings::max_concurrent_streams() const { return get(http2_settings_id::max_concurrent_streams); }

byte_size http2_settings::initial_window_size() const { return byte_size{get(http2_settings_id::initial_window_size)}; }

byte_size http2_settings::max_frame_size() const { return byte_size{get(http2_settings_id::max_frame_size)}; }

uint32_t http2_settings::max_header_list_size() const { return get(http2_settings_id::max_header_list_size); }

void http2_settings::apply_remote_settings(const http2_settings_frame& frame) {
    for (const auto& entry: frame.entries) {
        const uint32_t value = entry.value;
        switch (entry.id) {
            case http2_settings_id::max_frame_size:
                if (value < http2_min_max_frame_size.bytes() || value > http2_max_max_frame_size.bytes()) {
                    continue;
                }
                break;
            case http2_settings_id::enable_push:
                if (value > 1) {
                    continue;
                }
                break;
            case http2_settings_id::initial_window_size:
                if (value > http2_max_window_size.bytes()) {
                    continue;
                }
                break;
            default:
                break;
        }
        params_[static_cast<uint16_t>(entry.id)] = value;
    }
}

http2_settings http2_settings::defaults() { return http2_settings{}; }

http2_error http2_validate_settings(const vector<http2_settings_entry>& entries) {
    for (const auto& entry: entries) {
        switch (entry.id) {
            case http2_settings_id::header_table_size:
            case http2_settings_id::max_concurrent_streams:
            case http2_settings_id::max_header_list_size:
                break;
            case http2_settings_id::enable_push:
                if (entry.value > 1) {
                    return http2_error::protocol_error;
                }
                break;
            case http2_settings_id::initial_window_size:
                if (entry.value > http2_max_window_size.bytes()) {
                    return http2_error::flow_control_error;
                }
                break;
            case http2_settings_id::max_frame_size:
                if (entry.value < http2_min_max_frame_size.bytes() || entry.value > http2_max_max_frame_size.bytes()) {
                    return http2_error::protocol_error;
                }
                break;
            default:
                break;
        }
    }
    return http2_error::no_error;
}

http2_header_validation http2_validate_request_headers(const vector<hpack_header_field>& headers,
                                                       http2_request_head_info& info) {
    info = http2_request_head_info{};

    bool seen_regular = false;
    bool has_method = false;
    bool has_scheme = false;
    bool has_path = false;
    bool has_authority = false;
    bool has_content_length = false;
    string method;
    string path;
    uint64_t content_length = 0;

    for (const auto& field: headers) {
        const string& name = field.name;
        if (name.empty()) {
            return http2_header_validation::invalid_pseudo_header;
        }

        if (name[0] == ':') {
            if (seen_regular) {
                return http2_header_validation::pseudo_header_after_regular;
            }
            if (!is_lowercase_name(name.view())) {
                return http2_header_validation::uppercase_header_name;
            }
            if (name == ":method") {
                if (has_method) {
                    return http2_header_validation::duplicate_pseudo_header;
                }
                has_method = true;
                method = field.value;
                if (method.empty()) {
                    return http2_header_validation::missing_method;
                }
            } else if (name == ":scheme") {
                if (has_scheme) {
                    return http2_header_validation::duplicate_pseudo_header;
                }
                has_scheme = true;
            } else if (name == ":path") {
                if (has_path) {
                    return http2_header_validation::duplicate_pseudo_header;
                }
                has_path = true;
                path = field.value;
            } else if (name == ":authority") {
                if (has_authority) {
                    return http2_header_validation::duplicate_pseudo_header;
                }
                has_authority = true;
            } else {
                return http2_header_validation::invalid_pseudo_header;
            }
            continue;
        }

        seen_regular = true;
        if (!is_lowercase_name(name.view())) {
            return http2_header_validation::uppercase_header_name;
        }
        if (is_forbidden_connection_header(name.view())) {
            return http2_header_validation::forbidden_connection_header;
        }
        if (name == "te" && field.value != "trailers") {
            return http2_header_validation::invalid_te;
        }
        if (name == "content-length") {
            uint64_t parsed = 0;
            if (!parse_content_length(field.value.view(), parsed)) {
                return http2_header_validation::invalid_content_length;
            }
            if (has_content_length && content_length != parsed) {
                return http2_header_validation::invalid_content_length;
            }
            has_content_length = true;
            content_length = parsed;
        }
    }

    if (!has_method) {
        return http2_header_validation::missing_method;
    }

    if (method == "CONNECT") {
        if (!has_authority) {
            return http2_header_validation::missing_authority;
        }
        // RFC 7540 §8.3: CONNECT requests omit :scheme and :path.
        if (has_scheme || has_path) {
            return http2_header_validation::invalid_pseudo_header;
        }
    } else {
        if (!has_scheme) {
            return http2_header_validation::missing_scheme;
        }
        if (!has_path || path.empty()) {
            return http2_header_validation::missing_path;
        }
    }

    info.has_content_length = has_content_length;
    info.content_length = content_length;
    return http2_header_validation::ok;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
