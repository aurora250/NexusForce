#include <NeForce/core/container/flat_unordered_map.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/network/http/http3/qpack.hpp>
#include "../huffman.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr uint64_t qpack_max_integer = (1ULL << 62) - 1;

    bool decode_huffman(const_byte_view input, string& output, qpack_error& error) {
        auto huffman_error_value = huffman_error::none;
        if (!huffman_decode(input, output, huffman_error_value)) {
            switch (huffman_error_value) {
                case huffman_error::eos:
                    error = qpack_error::huffman_eos;
                    break;
                case huffman_error::padding:
                    error = qpack_error::huffman_padding;
                    break;
                default:
                    error = qpack_error::huffman_invalid;
                    break;
            }
            return false;
        }
        return true;
    }

    bool decode_string(byte_reader& cursor, uint8_t prefix_bits, string& output, qpack_error& error) {
        if (prefix_bits < 2 || prefix_bits > 8) {
            error = qpack_error::invalid_encoder_instruction;
            return false;
        }
        auto first = cursor.peek_byte();
        if (!first) {
            error = qpack_error::truncated;
            return false;
        }
        const bool huffman = ((*first) & (1U << (prefix_bits - 1))) != 0;
        uint64_t length = 0;
        if (!qpack_decode_integer(cursor, static_cast<uint8_t>(prefix_bits - 1), length, error)) {
            return false;
        }
        auto bytes = cursor.read_bytes(static_cast<size_t>(length));
        if (!bytes) {
            error = qpack_error::truncated;
            return false;
        }
        if (huffman) {
            return decode_huffman(*bytes, output, error);
        }
        output.assign(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        return true;
    }

    void encode_string(string_view value, uint8_t prefix_bits, byte_vector& output, bool huffman_enabled) {
        if (!huffman_enabled) {
            qpack_encode_integer(value.size(), static_cast<uint8_t>(prefix_bits - 1), 0, output);
            byte_writer(output).write_bytes(reinterpret_cast<const byte_t*>(value.data()), value.size());
            return;
        }
        byte_vector huffman;
        huffman_encode(reinterpret_cast<const byte_t*>(value.data()), value.size(), huffman);
        if (huffman.size() < value.size()) {
            qpack_encode_integer(huffman.size(), static_cast<uint8_t>(prefix_bits - 1), 0x80, output);
            output.insert(output.end(), huffman.begin(), huffman.end());
            return;
        }
        qpack_encode_integer(value.size(), static_cast<uint8_t>(prefix_bits - 1), 0, output);
        byte_writer(output).write_bytes(reinterpret_cast<const byte_t*>(value.data()), value.size());
    }

    void append_string(string_view value, byte_vector& output) {
        byte_writer(output).write_bytes(reinterpret_cast<const byte_t*>(value.data()), value.size());
    }
} // namespace


const vector<qpack_static_entry>& qpack_static_entry::static_table() {
    static const vector<qpack_static_entry> table = {
            {":authority", ""},
            {":path", "/"},
            {"age", "0"},
            {"content-disposition", ""},
            {"content-length", "0"},
            {"cookie", ""},
            {"date", ""},
            {"etag", ""},
            {"if-modified-since", ""},
            {"if-none-match", ""},
            {"last-modified", ""},
            {"link", ""},
            {"location", ""},
            {"referer", ""},
            {"set-cookie", ""},
            {":method", "CONNECT"},
            {":method", "DELETE"},
            {":method", "GET"},
            {":method", "HEAD"},
            {":method", "OPTIONS"},
            {":method", "POST"},
            {":method", "PUT"},
            {":scheme", "http"},
            {":scheme", "https"},
            {":status", "103"},
            {":status", "200"},
            {":status", "304"},
            {":status", "404"},
            {":status", "503"},
            {"accept", "*/*"},
            {"accept", "application/dns-message"},
            {"accept-encoding", "gzip, deflate, br"},
            {"accept-ranges", "bytes"},
            {"access-control-allow-headers", "cache-control"},
            {"access-control-allow-headers", "content-type"},
            {"access-control-allow-origin", "*"},
            {"cache-control", "max-age=0"},
            {"cache-control", "max-age=2592000"},
            {"cache-control", "max-age=604800"},
            {"cache-control", "no-cache"},
            {"cache-control", "no-store"},
            {"cache-control", "public, max-age=31536000"},
            {"content-encoding", "br"},
            {"content-encoding", "gzip"},
            {"content-type", "application/dns-message"},
            {"content-type", "application/javascript"},
            {"content-type", "application/json"},
            {"content-type", "application/x-www-form-urlencoded"},
            {"content-type", "image/gif"},
            {"content-type", "image/jpeg"},
            {"content-type", "image/png"},
            {"content-type", "text/css"},
            {"content-type", "text/html; charset=utf-8"},
            {"content-type", "text/plain"},
            {"content-type", "text/plain;charset=utf-8"},
            {"range", "bytes=0-"},
            {"strict-transport-security", "max-age=31536000"},
            {"strict-transport-security", "max-age=31536000; includesubdomains"},
            {"strict-transport-security", "max-age=31536000; includesubdomains; preload"},
            {"vary", "accept-encoding"},
            {"vary", "origin"},
            {"x-content-type-options", "nosniff"},
            {"x-xss-protection", "1; mode=block"},
            {":status", "100"},
            {":status", "204"},
            {":status", "206"},
            {":status", "302"},
            {":status", "400"},
            {":status", "403"},
            {":status", "421"},
            {":status", "425"},
            {":status", "500"},
            {"accept-language", ""},
            {"access-control-allow-credentials", "FALSE"},
            {"access-control-allow-credentials", "TRUE"},
            {"access-control-allow-headers", "*"},
            {"access-control-allow-methods", "get"},
            {"access-control-allow-methods", "get, post, options"},
            {"access-control-allow-methods", "options"},
            {"access-control-expose-headers", "content-length"},
            {"access-control-request-headers", "content-type"},
            {"access-control-request-method", "get"},
            {"access-control-request-method", "post"},
            {"alt-svc", "clear"},
            {"authorization", ""},
            {"content-security-policy", "script-src 'none'; object-src 'none'; base-uri 'none'"},
            {"early-data", "1"},
            {"expect-ct", ""},
            {"forwarded", ""},
            {"if-range", ""},
            {"origin", ""},
            {"purpose", "prefetch"},
            {"server", ""},
            {"timing-allow-origin", "*"},
            {"upgrade-insecure-requests", "1"},
            {"user-agent", ""},
            {"x-forwarded-for", ""},
            {"x-frame-options", "deny"},
            {"x-frame-options", "sameorigin"},
    };
    return table;
}

int32_t qpack_static_entry::static_find(string_view name, string_view value) {
    const auto& table = qpack_static_entry::static_table();
    for (size_t i = 0; i < table.size(); ++i) {
        if (table[i].name.compare(name) == 0 && table[i].value.compare(value) == 0) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

int32_t qpack_static_entry::static_find_name(string_view name) {
    const auto& table = qpack_static_entry::static_table();
    for (size_t i = 0; i < table.size(); ++i) {
        if (table[i].name.compare(name) == 0) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

void qpack_encode_integer(uint64_t value, uint8_t prefix_bits, uint8_t flags, byte_vector& output) {
    if (prefix_bits < 1 || prefix_bits > 8) {
        NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK integer prefix must be between 1 and 8 bits"));
    }

    const auto max_prefix = static_cast<uint8_t>((1U << prefix_bits) - 1);
    output.push_back(static_cast<byte_t>(flags & static_cast<uint8_t>(~max_prefix)));
    if (value < max_prefix) {
        output.back() |= static_cast<byte_t>(value);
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

bool qpack_decode_integer(byte_reader& cursor, uint8_t prefix_bits, uint64_t& value, qpack_error& error) {
    if (prefix_bits < 1 || prefix_bits > 8) {
        error = qpack_error::integer_overflow;
        return false;
    }

    auto first = cursor.read_u8();
    if (!first) {
        error = qpack_error::truncated;
        return false;
    }

    const auto max_prefix = static_cast<uint8_t>((1U << prefix_bits) - 1);
    uint64_t result = static_cast<uint64_t>(*first) & max_prefix;
    if (result < max_prefix) {
        value = result;
        return true;
    }

    uint32_t shift = 0;
    for (;;) {
        auto byte_opt = cursor.read_u8();
        if (!byte_opt) {
            error = qpack_error::truncated;
            return false;
        }
        const auto byte = *byte_opt;
        const auto chunk = static_cast<uint64_t>(byte & 0x7F);
        if (shift >= 64 || chunk > (qpack_max_integer >> shift)) {
            error = qpack_error::integer_overflow;
            return false;
        }
        const auto shifted = chunk << shift;
        if (result > qpack_max_integer - shifted) {
            error = qpack_error::integer_overflow;
            return false;
        }
        result += shifted;
        if ((byte & 0x80) == 0) {
            value = result;
            return true;
        }
        shift += 7;
    }
}

byte_size qpack_encoder::entry_size(size_t name_length, size_t value_length) noexcept {
    return byte_size(name_length) + value_length + qpack_entry_overhead;
}

qpack_encoder::qpack_encoder(byte_size max_table_capacity, uint64_t max_blocked_streams) :
max_capacity_(max_table_capacity),
max_blocked_streams_(max_blocked_streams) {}

bool qpack_encoder::is_evictable(const dynamic_entry& entry) const noexcept {
    return entry.reference_count == 0 && entry.absolute_index < known_received_count_;
}

bool qpack_encoder::can_make_room(byte_size entry_bytes) const {
    if (entry_bytes > capacity_) {
        return false;
    }
    byte_size projected = table_bytes_;
    for (size_t i = dynamic_table_.size(); i > 0; --i) {
        const auto& entry = dynamic_table_[i - 1];
        if (!is_evictable(entry)) {
            break;
        }
        projected -= entry_size(entry.name.size(), entry.value.size());
    }
    return projected + entry_bytes <= capacity_;
}

bool qpack_encoder::make_room(byte_size entry_bytes) {
    if (!can_make_room(entry_bytes)) {
        return false;
    }
    while (table_bytes_ + entry_bytes > capacity_ && !dynamic_table_.empty()) {
        const auto& oldest = dynamic_table_.back();
        table_bytes_ -= entry_size(oldest.name.size(), oldest.value.size());
        dynamic_table_.pop_back();
    }
    return true;
}

bool qpack_encoder::insert_entry(const string& name, const string& value) {
    const byte_size size = entry_size(name.size(), value.size());
    if (!make_room(size)) {
        return false;
    }

    dynamic_entry entry;
    entry.name = name;
    entry.value = value;
    entry.absolute_index = insert_count_++;
    table_bytes_ += size;
    dynamic_table_.insert(dynamic_table_.begin(), move(entry));
    return true;
}

int32_t qpack_encoder::find_exact(string_view name, string_view value, bool acknowledged_only) const noexcept {
    for (size_t i = 0; i < dynamic_table_.size(); ++i) {
        const auto& entry = dynamic_table_[i];
        if (acknowledged_only && entry.absolute_index >= known_received_count_) {
            continue;
        }
        if (string_view(entry.name.data(), entry.name.size()).compare(name) == 0 &&
            string_view(entry.value.data(), entry.value.size()).compare(value) == 0) {
            return static_cast<int32_t>(entry.absolute_index);
        }
    }
    return -1;
}

int32_t qpack_encoder::find_name(string_view name, bool acknowledged_only) const noexcept {
    for (size_t i = 0; i < dynamic_table_.size(); ++i) {
        const auto& entry = dynamic_table_[i];
        if (acknowledged_only && entry.absolute_index >= known_received_count_) {
            continue;
        }
        if (string_view(entry.name.data(), entry.name.size()).compare(name) == 0) {
            return static_cast<int32_t>(entry.absolute_index);
        }
    }
    return -1;
}

qpack_encoder::stream_record* qpack_encoder::find_stream(uint64_t stream_id) noexcept {
    for (auto& stream: streams_) {
        if (stream.stream_id == stream_id) {
            return &stream;
        }
    }
    return nullptr;
}

const qpack_encoder::stream_record* qpack_encoder::find_stream(uint64_t stream_id) const noexcept {
    for (const auto& stream: streams_) {
        if (stream.stream_id == stream_id) {
            return &stream;
        }
    }
    return nullptr;
}

bool qpack_encoder::is_stream_blocked(uint64_t stream_id) const noexcept {
    const auto* stream = find_stream(stream_id);
    if (stream == nullptr) {
        return false;
    }
    for (const auto& section: stream->sections) {
        if (section.required_insert_count > known_received_count_) {
            return true;
        }
    }
    return false;
}

void qpack_encoder::record_section(uint64_t stream_id, uint64_t required_insert_count,
                                   const vector<uint64_t>& references) {
    if (references.empty()) {
        return;
    }

    for (const auto abs: references) {
        for (auto& entry: dynamic_table_) {
            if (entry.absolute_index == abs) {
                ++entry.reference_count;
                break;
            }
        }
    }

    stream_record* stream = find_stream(stream_id);
    if (stream == nullptr) {
        stream_record record;
        record.stream_id = stream_id;
        streams_.push_back(move(record));
        stream = &streams_.back();
    }

    section_record section;
    section.required_insert_count = required_insert_count;
    section.references = references;
    stream->sections.push_back(move(section));
}

void qpack_encoder::release_section(section_record& section) noexcept {
    for (const auto abs: section.references) {
        for (auto& entry: dynamic_table_) {
            if (entry.absolute_index == abs) {
                if (entry.reference_count > 0) {
                    --entry.reference_count;
                }
                break;
            }
        }
    }
}

size_t qpack_encoder::blocked_stream_count() const noexcept {
    size_t count = 0;
    for (const auto& stream: streams_) {
        bool blocked = false;
        for (const auto& section: stream.sections) {
            if (section.required_insert_count > known_received_count_) {
                blocked = true;
                break;
            }
        }
        if (blocked) {
            ++count;
        }
    }
    return count;
}

size_t qpack_encoder::outstanding_sections(uint64_t stream_id) const noexcept {
    const auto* stream = find_stream(stream_id);
    return stream == nullptr ? 0 : stream->sections.size();
}

size_t qpack_encoder::buffered_decoder_bytes() const noexcept { return decoder_buffer_.size(); }

bool qpack_encoder::can_insert(size_t name_length, size_t value_length) const {
    return can_make_room(entry_size(name_length, value_length));
}

void qpack_encoder::set_huffman_enabled(bool enabled) noexcept { huffman_enabled_ = enabled; }

bool qpack_encoder::huffman_enabled() const noexcept { return huffman_enabled_; }

byte_vector qpack_encoder::set_dynamic_table_capacity(byte_size capacity) {
    if (capacity > max_capacity_) {
        NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK dynamic table capacity exceeds peer limit"));
    }

    byte_size projected = table_bytes_;
    for (size_t i = dynamic_table_.size(); i > 0; --i) {
        const auto& entry = dynamic_table_[i - 1];
        if (!is_evictable(entry)) {
            break;
        }
        projected -= entry_size(entry.name.size(), entry.value.size());
    }
    if (projected > capacity) {
        NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK capacity reduction would evict a referenced entry"));
    }

    while (table_bytes_ > capacity && !dynamic_table_.empty()) {
        const auto& oldest = dynamic_table_.back();
        table_bytes_ -= entry_size(oldest.name.size(), oldest.value.size());
        dynamic_table_.pop_back();
    }
    capacity_ = capacity;

    if (max_capacity_.is_zero()) {
        return {};
    }

    byte_vector output;
    qpack_encode_integer(capacity.bytes(), 5, 0x20, output);
    return output;
}

byte_vector qpack_encoder::insert_with_static_name(uint32_t static_index, string_view value) {
    if (static_index >= qpack_static_table_count) {
        NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK static table index out of range"));
    }
    const auto& entry = qpack_static_entry::static_table()[static_index];
    const string name = entry.name;
    const string field_value = value;

    if (!insert_entry(name, field_value)) {
        NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK dynamic table cannot accommodate the entry"));
    }

    byte_vector output;
    qpack_encode_integer(static_index, 6, 0xC0, output);
    encode_string(value, 8, output, huffman_enabled_);
    return output;
}

byte_vector qpack_encoder::insert_with_dynamic_name(uint32_t relative_index, string_view value) {
    if (relative_index >= dynamic_table_.size()) {
        NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK dynamic table relative index out of range"));
    }
    const string name = dynamic_table_[relative_index].name;
    const string field_value = value;

    if (!insert_entry(name, field_value)) {
        NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK dynamic table cannot accommodate the entry"));
    }

    byte_vector output;
    qpack_encode_integer(relative_index, 6, 0x80, output);
    encode_string(value, 8, output, huffman_enabled_);
    return output;
}

byte_vector qpack_encoder::insert(string_view name, string_view value) {
    const string field_name = name;
    const string field_value = value;
    if (!insert_entry(field_name, field_value)) {
        NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK dynamic table cannot accommodate the entry"));
    }

    byte_vector output;
    qpack_encode_integer(field_name.size(), 5, 0x40, output);
    append_string(name, output);
    encode_string(value, 8, output, huffman_enabled_);
    return output;
}

byte_vector qpack_encoder::duplicate(uint32_t relative_index) {
    if (relative_index >= dynamic_table_.size()) {
        NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK dynamic table relative index out of range"));
    }
    const string& name = dynamic_table_[relative_index].name;
    const string& value = dynamic_table_[relative_index].value;
    if (!insert_entry(name, value)) {
        NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK dynamic table cannot accommodate the entry"));
    }

    byte_vector output;
    qpack_encode_integer(relative_index, 5, 0x00, output);
    return output;
}

void qpack_encoder::encode_dynamic_reference(uint64_t absolute_index, uint64_t base, byte_vector& output) {
    if (absolute_index < base) {
        qpack_encode_integer(base - absolute_index - 1, 6, 0x80, output);
    } else {
        qpack_encode_integer(absolute_index - base, 4, 0x10, output);
    }
}

int32_t qpack_encoder::encode_literal_name_reference(string_view name, string_view value, bool never_index,
                                                     uint64_t base, byte_vector& output) {
    int32_t referenced = -1;
    const int32_t static_name = qpack_static_entry::static_find_name(name);
    if (static_name >= 0) {
        qpack_encode_integer(static_cast<uint64_t>(static_name), 4, 0x40 | (never_index ? 0x20 : 0x00) | 0x10, output);
    } else {
        const int32_t dynamic_name = find_name(name, false);
        if (dynamic_name >= 0) {
            referenced = dynamic_name;
            if (static_cast<uint64_t>(dynamic_name) < base) {
                qpack_encode_integer(base - static_cast<uint64_t>(dynamic_name) - 1, 4,
                                     0x40 | (never_index ? 0x20 : 0x00), output);
            } else {
                qpack_encode_integer(static_cast<uint64_t>(dynamic_name) - base, 3, never_index ? 0x08 : 0x00, output);
            }
        } else {
            qpack_encode_integer(name.size(), 3, never_index ? 0x10 : 0x00, output);
            append_string(name, output);
        }
    }
    encode_string(value, 8, output, huffman_enabled_);
    return referenced;
}

qpack_encoded_section qpack_encoder::encode(const vector<qpack_field>& fields, uint64_t stream_id) {
    qpack_encoded_section result;
    const uint64_t base = insert_count_;
    const bool stream_blocked = is_stream_blocked(stream_id);
    const bool allow_blocking = stream_blocked || blocked_stream_count() < max_blocked_streams_;

    vector<uint64_t> references;
    uint64_t largest_reference = 0;
    bool has_reference = false;
    auto add_reference = [&](uint64_t absolute_index) {
        references.push_back(absolute_index);
        if (!has_reference || absolute_index > largest_reference) {
            largest_reference = absolute_index;
        }
        has_reference = true;
    };

    byte_vector lines;
    for (const auto& field: fields) {
        const string_view name(field.name.data(), field.name.size());
        const string_view value(field.value.data(), field.value.size());

        if (!field.never_index) {
            const int32_t static_index = qpack_static_entry::static_find(name, value);
            if (static_index >= 0) {
                qpack_encode_integer(static_cast<uint64_t>(static_index), 6, 0xC0, lines);
                continue;
            }

            const int32_t exact = find_exact(name, value, !allow_blocking);
            if (exact >= 0) {
                encode_dynamic_reference(static_cast<uint64_t>(exact), base, lines);
                add_reference(static_cast<uint64_t>(exact));
                continue;
            }

            if (allow_blocking && can_insert(field.name.size(), field.value.size())) {
                const int32_t static_name = qpack_static_entry::static_find_name(name);
                const int32_t dynamic_name = find_name(name, false);
                byte_vector instruction;
                bool inserted = false;

                if (static_name >= 0) {
                    qpack_encode_integer(static_cast<uint64_t>(static_name), 6, 0xC0, instruction);
                    encode_string(value, 8, instruction, huffman_enabled_);
                    inserted = insert_entry(field.name, field.value);
                } else if (dynamic_name >= 0) {
                    const auto relative = insert_count_ - static_cast<uint64_t>(dynamic_name) - 1;
                    qpack_encode_integer(relative, 6, 0x80, instruction);
                    encode_string(value, 8, instruction, huffman_enabled_);
                    inserted = insert_entry(field.name, field.value);
                } else {
                    qpack_encode_integer(field.name.size(), 5, 0x40, instruction);
                    append_string(name, instruction);
                    encode_string(value, 8, instruction, huffman_enabled_);
                    inserted = insert_entry(field.name, field.value);
                }

                if (inserted) {
                    byte_writer(result.encoder_stream).write_bytes(instruction);
                    const uint64_t inserted_index = insert_count_ - 1;
                    qpack_encode_integer(inserted_index - base, 4, 0x10, lines);
                    add_reference(inserted_index);
                    continue;
                }
            }
        }

        if (allow_blocking) {
            const int32_t referenced = encode_literal_name_reference(name, value, field.never_index, base, lines);
            if (referenced >= 0) {
                add_reference(static_cast<uint64_t>(referenced));
            }
        } else {
            const int32_t static_name = qpack_static_entry::static_find_name(name);
            if (static_name >= 0) {
                qpack_encode_integer(static_cast<uint64_t>(static_name), 4,
                                     0x40 | (field.never_index ? 0x20 : 0x00) | 0x10, lines);
            } else {
                qpack_encode_integer(name.size(), 3, 0x20 | (field.never_index ? 0x10 : 0x00), lines);
                append_string(name, lines);
            }
            encode_string(value, 8, lines, huffman_enabled_);
        }
    }

    const uint64_t required_insert_count = has_reference ? largest_reference + 1 : 0;
    if (required_insert_count == 0) {
        qpack_encode_integer(0, 8, 0x00, result.field_section);
        qpack_encode_integer(0, 7, 0x00, result.field_section);
    } else {
        const byte_size max_entries = max_capacity_ / qpack_entry_overhead;
        const byte_size full_range = 2 * max_entries;
        if (full_range.is_zero()) {
            NEFORCE_THROW_EXCEPTION(qpack_exception("QPACK dynamic reference requires a non-zero table capacity"));
        }
        const uint64_t encoded_insert_count = (required_insert_count % full_range.bytes()) + 1;
        qpack_encode_integer(encoded_insert_count, 8, 0x00, result.field_section);
        if (base >= required_insert_count) {
            qpack_encode_integer(base - required_insert_count, 7, 0x00, result.field_section);
        } else {
            qpack_encode_integer(required_insert_count - base - 1, 7, 0x80, result.field_section);
        }
    }
    byte_writer(result.field_section).write_bytes(lines);

    record_section(stream_id, required_insert_count, references);
    return result;
}

bool qpack_encoder::process_decoder_instruction(byte_reader& cursor, qpack_error& error) {
    auto first = cursor.peek_byte();
    if (!first) {
        error = qpack_error::truncated;
        return false;
    }

    if ((*first & 0x80) != 0) {
        uint64_t stream_id = 0;
        if (!qpack_decode_integer(cursor, 7, stream_id, error)) {
            return false;
        }
        stream_record* stream = find_stream(stream_id);
        if (stream == nullptr || stream->sections.empty()) {
            error = qpack_error::invalid_decoder_instruction;
            return false;
        }
        section_record section = move(stream->sections.front());
        stream->sections.erase(stream->sections.begin());
        release_section(section);
        known_received_count_ = max(section.required_insert_count, known_received_count_);
        if (stream->sections.empty()) {
            for (size_t i = 0; i < streams_.size(); ++i) {
                if (streams_[i].stream_id == stream_id) {
                    streams_.erase(streams_.begin() + static_cast<ptrdiff_t>(i));
                    break;
                }
            }
        }
        return true;
    }

    if ((*first & 0x40) != 0) {
        uint64_t stream_id = 0;
        if (!qpack_decode_integer(cursor, 6, stream_id, error)) {
            return false;
        }
        for (size_t i = 0; i < streams_.size(); ++i) {
            if (streams_[i].stream_id != stream_id) {
                continue;
            }
            for (auto& section: streams_[i].sections) {
                release_section(section);
            }
            streams_.erase(streams_.begin() + static_cast<ptrdiff_t>(i));
            return true;
        }
        return true;
    }

    uint64_t increment = 0;
    if (!qpack_decode_integer(cursor, 6, increment, error)) {
        return false;
    }
    if (increment == 0 || increment > insert_count_ - known_received_count_) {
        error = qpack_error::invalid_insert_count_increment;
        return false;
    }
    known_received_count_ += increment;
    return true;
}

bool qpack_encoder::feed_decoder_stream(const byte_t* data, size_t len, qpack_error& error) {
    error = qpack_error::none;
    if (data != nullptr && len > 0) {
        byte_writer(decoder_buffer_).write_bytes(data, len);
    }

    size_t handled = 0;
    while (handled < decoder_buffer_.size()) {
        byte_reader cursor(decoder_buffer_.data() + handled, decoder_buffer_.size() - handled);
        auto instruction_error = qpack_error::none;
        if (!process_decoder_instruction(cursor, instruction_error)) {
            if (instruction_error == qpack_error::truncated) {
                break;
            }
            if (handled > 0) {
                decoder_buffer_.erase(decoder_buffer_.begin(),
                                      decoder_buffer_.begin() + static_cast<ptrdiff_t>(handled));
            }
            decoder_buffer_.clear();
            error = instruction_error;
            return false;
        }
        handled += cursor.position();
    }

    if (handled > 0) {
        decoder_buffer_.erase(decoder_buffer_.begin(), decoder_buffer_.begin() + static_cast<ptrdiff_t>(handled));
    }
    return true;
}

byte_size qpack_encoder::max_table_capacity() const noexcept { return max_capacity_; }

byte_size qpack_encoder::table_capacity() const noexcept { return capacity_; }

uint64_t qpack_encoder::insert_count() const noexcept { return insert_count_; }

uint64_t qpack_encoder::known_received_count() const noexcept { return known_received_count_; }

size_t qpack_encoder::table_size() const noexcept { return dynamic_table_.size(); }

byte_size qpack_encoder::table_bytes() const noexcept { return table_bytes_; }

byte_size qpack_decoder::entry_size(size_t name_length, size_t value_length) noexcept {
    return byte_size(name_length) + value_length + qpack_entry_overhead;
}

qpack_decoder::qpack_decoder(byte_size max_table_capacity, uint64_t max_blocked_streams,
                             const byte_size max_field_list_size, const byte_size max_encoder_buffer_size) :
max_capacity_(max_table_capacity),
max_blocked_streams_(max_blocked_streams),
max_field_list_size_(max_field_list_size),
max_encoder_buffer_size_(max_encoder_buffer_size) {}

const qpack_decoder::dynamic_entry* qpack_decoder::find_dynamic(uint64_t absolute_index) const noexcept {
    for (const auto& entry: dynamic_table_) {
        if (entry.absolute_index == absolute_index) {
            return &entry;
        }
    }
    return nullptr;
}

bool qpack_decoder::insert_entry(const string& name, const string& value, qpack_error& error) {
    const byte_size size = entry_size(name.size(), value.size());
    if (size > capacity_) {
        error = qpack_error::entry_too_large;
        return false;
    }

    while (table_bytes_ + size > capacity_ && !dynamic_table_.empty()) {
        const auto& oldest = dynamic_table_.back();
        table_bytes_ -= entry_size(oldest.name.size(), oldest.value.size());
        dynamic_table_.pop_back();
    }

    dynamic_entry entry;
    entry.name = name;
    entry.value = value;
    entry.absolute_index = insert_count_++;
    table_bytes_ += size;
    dynamic_table_.insert(dynamic_table_.begin(), move(entry));
    return true;
}

bool qpack_decoder::decode_encoder_instruction(byte_reader& cursor, qpack_error& error) {
    auto first = cursor.peek_byte();
    if (!first) {
        error = qpack_error::truncated;
        return false;
    }

    if ((*first & 0x80) != 0) {
        const bool from_static = (*first & 0x40) != 0;
        uint64_t index = 0;
        if (!qpack_decode_integer(cursor, 6, index, error)) {
            return false;
        }
        string value;
        if (!decode_string(cursor, 8, value, error)) {
            return false;
        }

        string name;
        if (from_static) {
            if (index >= qpack_static_table_count) {
                error = qpack_error::invalid_static_index;
                return false;
            }
            const auto& entry = qpack_static_entry::static_table()[static_cast<size_t>(index)];
            name.assign(entry.name.data(), entry.name.size());
        } else {
            if (index >= dynamic_table_.size()) {
                error = qpack_error::invalid_dynamic_index;
                return false;
            }
            name = dynamic_table_[static_cast<size_t>(index)].name;
        }
        return insert_entry(name, value, error);
    }

    if ((*first & 0x40) != 0) {
        string name;
        if (!decode_string(cursor, 6, name, error)) {
            return false;
        }
        string value;
        if (!decode_string(cursor, 8, value, error)) {
            return false;
        }
        return insert_entry(name, value, error);
    }

    if ((*first & 0x20) != 0) {
        uint64_t capacity = 0;
        if (!qpack_decode_integer(cursor, 5, capacity, error)) {
            return false;
        }
        if (capacity > max_capacity_.bytes()) {
            error = qpack_error::capacity_exceeded;
            return false;
        }
        while (table_bytes_.bytes() > capacity && !dynamic_table_.empty()) {
            const auto& oldest = dynamic_table_.back();
            table_bytes_ -= entry_size(oldest.name.size(), oldest.value.size());
            dynamic_table_.pop_back();
        }
        capacity_ = byte_size{capacity};
        return true;
    }

    uint64_t index = 0;
    if (!qpack_decode_integer(cursor, 5, index, error)) {
        return false;
    }
    if (index >= dynamic_table_.size()) {
        error = qpack_error::invalid_dynamic_index;
        return false;
    }
    const string& name = dynamic_table_[static_cast<size_t>(index)].name;
    const string& value = dynamic_table_[static_cast<size_t>(index)].value;
    return insert_entry(name, value, error);
}

void qpack_decoder::block_stream(uint64_t stream_id, uint64_t required_insert_count) {
    for (auto& blocked: blocked_streams_) {
        if (blocked.stream_id == stream_id) {
            blocked.required_insert_counts.push_back(required_insert_count);
            return;
        }
    }
    blocked_stream stream;
    stream.stream_id = stream_id;
    stream.required_insert_counts.push_back(required_insert_count);
    blocked_streams_.push_back(move(stream));
}

void qpack_decoder::unblock_stream(uint64_t stream_id) {
    for (size_t i = 0; i < blocked_streams_.size(); ++i) {
        if (blocked_streams_[i].stream_id != stream_id) {
            continue;
        }
        if (!blocked_streams_[i].required_insert_counts.empty()) {
            blocked_streams_[i].required_insert_counts.erase(blocked_streams_[i].required_insert_counts.begin());
        }
        if (blocked_streams_[i].required_insert_counts.empty()) {
            blocked_streams_.erase(blocked_streams_.begin() + static_cast<ptrdiff_t>(i));
        }
        return;
    }
}

bool qpack_decoder::is_stream_blocked(uint64_t stream_id) const noexcept {
    for (const auto& blocked: blocked_streams_) {
        if (blocked.stream_id == stream_id) {
            return true;
        }
    }
    return false;
}

size_t qpack_decoder::buffered_encoder_bytes() const noexcept { return encoder_buffer_.size(); }

bool qpack_decoder::has_error() const noexcept { return error_ != qpack_error::none; }

qpack_error qpack_decoder::error() const noexcept { return error_; }

void qpack_decoder::reset_error() noexcept { error_ = qpack_error::none; }

bool qpack_decoder::feed_encoder_stream(const byte_t* data, size_t len, qpack_error& error) {
    error = qpack_error::none;
    if (data != nullptr && len > 0) {
        byte_writer(encoder_buffer_).write_bytes(data, len);
    }
    if (encoder_buffer_.size() > max_encoder_buffer_size_.bytes()) {
        // An unfinished encoder instruction can never grow beyond the configured reassembly budget.
        encoder_buffer_.clear();
        error = qpack_error::encoder_stream_overflow;
        error_ = error;
        return false;
    }

    size_t handled = 0;
    while (handled < encoder_buffer_.size()) {
        byte_reader cursor(encoder_buffer_.data() + handled, encoder_buffer_.size() - handled);
        auto instruction_error = qpack_error::none;
        if (!decode_encoder_instruction(cursor, instruction_error)) {
            if (instruction_error == qpack_error::truncated) {
                break;
            }
            if (handled > 0) {
                encoder_buffer_.erase(encoder_buffer_.begin(),
                                      encoder_buffer_.begin() + static_cast<ptrdiff_t>(handled));
            }
            encoder_buffer_.clear();
            error = instruction_error;
            error_ = instruction_error;
            return false;
        }
        handled += cursor.position();
    }

    if (handled > 0) {
        encoder_buffer_.erase(encoder_buffer_.begin(), encoder_buffer_.begin() + static_cast<ptrdiff_t>(handled));
    }
    return true;
}

bool qpack_decoder::decode_field_section(uint64_t stream_id, const byte_t* data, size_t len,
                                         vector<qpack_field>& fields, qpack_error& error) {
    error = qpack_error::none;
    fields.clear();
    if (data == nullptr && len > 0) {
        error = qpack_error::truncated;
        error_ = error;
        return false;
    }

    byte_reader cursor(data, len);
    uint64_t encoded_insert_count = 0;
    if (!qpack_decode_integer(cursor, 8, encoded_insert_count, error)) {
        error_ = error;
        return false;
    }

    uint64_t required_insert_count = 0;
    if (encoded_insert_count != 0) {
        const uint64_t max_entries = max_capacity_.bytes() / qpack_entry_overhead;
        const uint64_t full_range = 2 * max_entries;
        if (full_range == 0 || encoded_insert_count > full_range) {
            error = qpack_error::invalid_required_insert_count;
            error_ = error;
            return false;
        }
        const uint64_t max_value = insert_count_ > numeric_traits<uint64_t>::max() - max_entries
                                           ? numeric_traits<uint64_t>::max()
                                           : insert_count_ + max_entries;
        const uint64_t max_wrapped = (max_value / full_range) * full_range;
        required_insert_count = max_wrapped + encoded_insert_count - 1;
        if (required_insert_count > max_value) {
            if (required_insert_count <= full_range) {
                error = qpack_error::invalid_required_insert_count;
                error_ = error;
                return false;
            }
            required_insert_count -= full_range;
        }
        if (required_insert_count == 0) {
            error = qpack_error::invalid_required_insert_count;
            error_ = error;
            return false;
        }
    }

    if (required_insert_count > insert_count_) {
        if (!is_stream_blocked(stream_id) && blocked_streams_.size() >= max_blocked_streams_) {
            error = qpack_error::blocked_stream_limit;
            error_ = error;
            return false;
        }
        block_stream(stream_id, required_insert_count);
        error = qpack_error::blocked;
        error_ = error;
        return false;
    }

    auto first_base = cursor.peek_byte();
    if (!first_base) {
        error = qpack_error::truncated;
        error_ = error;
        return false;
    }
    const bool negative_base = ((*first_base) & 0x80) != 0;
    uint64_t delta_base = 0;
    if (!qpack_decode_integer(cursor, 7, delta_base, error)) {
        error_ = error;
        return false;
    }
    if (negative_base && required_insert_count <= delta_base) {
        error = qpack_error::invalid_base;
        error_ = error;
        return false;
    }
    uint64_t base = 0;
    if (negative_base) {
        base = required_insert_count - delta_base - 1;
    } else {
        if (delta_base > numeric_traits<uint64_t>::max() - required_insert_count) {
            error = qpack_error::invalid_base;
            error_ = error;
            return false;
        }
        base = required_insert_count + delta_base;
    }

    uint64_t largest_reference = 0;
    bool has_reference = false;
    uint64_t field_list_bytes = 0;
    auto accept_dynamic = [&](uint64_t absolute_index) -> const dynamic_entry* {
        if (absolute_index >= required_insert_count) {
            error = qpack_error::invalid_dynamic_index;
            return nullptr;
        }
        const auto* entry = find_dynamic(absolute_index);
        if (entry == nullptr) {
            error = qpack_error::invalid_dynamic_index;
        }
        return entry;
    };
    auto track_reference = [&](uint64_t absolute_index) {
        if (!has_reference || absolute_index > largest_reference) {
            largest_reference = absolute_index;
        }
        has_reference = true;
    };

    while (!cursor.exhausted()) {
        auto first = cursor.peek_byte();
        if (!first) {
            break;
        }

        qpack_field field;
        uint64_t index = 0;

        if ((*first & 0x80) != 0) {
            const bool from_static = (*first & 0x40) != 0;
            if (!qpack_decode_integer(cursor, 6, index, error)) {
                error_ = error;
                return false;
            }
            if (from_static) {
                if (index >= qpack_static_table_count) {
                    error = qpack_error::invalid_static_index;
                    error_ = error;
                    return false;
                }
                const auto& entry = qpack_static_entry::static_table()[static_cast<size_t>(index)];
                field.name.assign(entry.name.data(), entry.name.size());
                field.value.assign(entry.value.data(), entry.value.size());
            } else {
                if (index >= base) {
                    error = qpack_error::invalid_dynamic_index;
                    error_ = error;
                    return false;
                }
                const uint64_t absolute_index = base - index - 1;
                const auto* entry = accept_dynamic(absolute_index);
                if (entry == nullptr) {
                    error_ = error;
                    return false;
                }
                field.name = entry->name;
                field.value = entry->value;
                track_reference(absolute_index);
            }
        } else if ((*first & 0x40) != 0) {
            const bool never_index = (*first & 0x20) != 0;
            const bool from_static = (*first & 0x10) != 0;
            if (!qpack_decode_integer(cursor, 4, index, error)) {
                error_ = error;
                return false;
            }
            if (from_static) {
                if (index >= qpack_static_table_count) {
                    error = qpack_error::invalid_static_index;
                    error_ = error;
                    return false;
                }
                const auto& entry = qpack_static_entry::static_table()[static_cast<size_t>(index)];
                field.name.assign(entry.name.data(), entry.name.size());
            } else {
                if (index >= base) {
                    error = qpack_error::invalid_dynamic_index;
                    error_ = error;
                    return false;
                }
                const uint64_t absolute_index = base - index - 1;
                const auto* entry = accept_dynamic(absolute_index);
                if (entry == nullptr) {
                    error_ = error;
                    return false;
                }
                field.name = entry->name;
                track_reference(absolute_index);
            }
            if (!decode_string(cursor, 8, field.value, error)) {
                error_ = error;
                return false;
            }
            field.never_index = never_index;
        } else if ((*first & 0x20) != 0) {
            field.never_index = (*first & 0x10) != 0;
            if (!decode_string(cursor, 4, field.name, error)) {
                error_ = error;
                return false;
            }
            if (!decode_string(cursor, 8, field.value, error)) {
                error_ = error;
                return false;
            }
        } else if ((*first & 0x10) != 0) {
            if (!qpack_decode_integer(cursor, 4, index, error)) {
                error_ = error;
                return false;
            }
            if (index > numeric_traits<uint64_t>::max() - base) {
                error = qpack_error::invalid_dynamic_index;
                error_ = error;
                return false;
            }
            const uint64_t absolute_index = base + index;
            const auto* entry = accept_dynamic(absolute_index);
            if (entry == nullptr) {
                error_ = error;
                return false;
            }
            field.name = entry->name;
            field.value = entry->value;
            track_reference(absolute_index);
        } else {
            field.never_index = (*first & 0x08) != 0;
            if (!qpack_decode_integer(cursor, 3, index, error)) {
                error_ = error;
                return false;
            }
            if (index > numeric_traits<uint64_t>::max() - base) {
                error = qpack_error::invalid_dynamic_index;
                error_ = error;
                return false;
            }
            const uint64_t absolute_index = base + index;
            const auto* entry = accept_dynamic(absolute_index);
            if (entry == nullptr) {
                error_ = error;
                return false;
            }
            field.name = entry->name;
            track_reference(absolute_index);
            if (!decode_string(cursor, 8, field.value, error)) {
                error_ = error;
                return false;
            }
        }

        field_list_bytes += field.name.size() + field.value.size() + 32;
        if (field_list_bytes > max_field_list_size_.bytes()) {
            fields.clear();
            unblock_stream(stream_id);
            error = qpack_error::field_list_too_large;
            error_ = error;
            return false;
        }
        fields.push_back(move(field));
    }

    if (has_reference && largest_reference + 1 < required_insert_count) {
        error = qpack_error::invalid_required_insert_count;
        error_ = error;
        return false;
    }
    if (required_insert_count != 0 && !has_reference) {
        error = qpack_error::invalid_required_insert_count;
        error_ = error;
        return false;
    }

    unblock_stream(stream_id);
    if (required_insert_count != 0) {
        qpack_encode_integer(stream_id, 7, 0x80, decoder_output_);
        known_received_count_ = max(required_insert_count, known_received_count_);
    }
    error_ = qpack_error::none;
    return true;
}

byte_vector qpack_decoder::take_decoder_output() {
    byte_vector output = move(decoder_output_);
    decoder_output_.clear();
    return output;
}

byte_vector qpack_decoder::cancel_stream(uint64_t stream_id) {
    byte_vector output;
    qpack_encode_integer(stream_id, 6, 0x40, output);
    unblock_stream(stream_id);
    return output;
}

byte_vector qpack_decoder::insert_count_increment() {
    byte_vector output;
    if (insert_count_ > known_received_count_) {
        const uint64_t increment = insert_count_ - known_received_count_;
        qpack_encode_integer(increment, 6, 0x00, output);
        known_received_count_ = insert_count_;
    }
    return output;
}

byte_size qpack_decoder::max_table_capacity() const noexcept { return max_capacity_; }

byte_size qpack_decoder::table_capacity() const noexcept { return capacity_; }

uint64_t qpack_decoder::insert_count() const noexcept { return insert_count_; }

uint64_t qpack_decoder::known_received_count() const noexcept { return known_received_count_; }

size_t qpack_decoder::table_size() const noexcept { return dynamic_table_.size(); }

byte_size qpack_decoder::table_bytes() const noexcept { return table_bytes_; }

size_t qpack_decoder::blocked_stream_count() const noexcept { return blocked_streams_.size(); }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
