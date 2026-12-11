#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/utility/byte_size.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr auto max_element_length = 16_MB;
    constexpr size_t max_nesting_depth = 64;

    void append_length_bytes(byte_vector& out, const size_t length) {
        if (length < 0x80U) {
            out.push_back(static_cast<byte_t>(length));
            return;
        }

        byte_t reversed[sizeof(size_t)];
        size_t count = 0;
        size_t value = length;
        while (value != 0) {
            reversed[count++] = static_cast<byte_t>(value & 0xFFU);
            value >>= 8;
        }
        out.push_back(static_cast<byte_t>(0x80U | count));
        for (size_t i = count; i > 0; --i) {
            out.push_back(reversed[i - 1]);
        }
    }
} // namespace


der_reader::der_reader(const const_byte_view data) noexcept :
data_(data),
offset_(0) {}

bool der_reader::empty() const noexcept { return offset_ >= data_.size(); }

const_byte_view der_reader::remaining() const noexcept { return data_.view(offset_); }

bool der_reader::next(asn1_element& element) {
    if (offset_ >= data_.size()) {
        return false;
    }

    const size_t start = offset_;
    const uint8_t identifier = data_[start];
    const auto tag_class = static_cast<asn1_class>(identifier >> 6);

    const uint8_t tag_number = identifier & 0x1FU;
    // High-tag-number form is not supported.
    if (tag_number == 0x1FU) {
        return false;
    }
    const bool constructed = (identifier & 0x20U) != 0;

    auto tag = asn1_tag::null_value;
    if (tag_class == asn1_class::universal) {
        switch (tag_number) {
            case 0x01:
                tag = asn1_tag::boolean;
                break;
            case 0x02:
                tag = asn1_tag::integer;
                break;
            case 0x03:
                tag = asn1_tag::bit_string;
                break;
            case 0x04:
                tag = asn1_tag::octet_string;
                break;
            case 0x05:
                tag = asn1_tag::null_value;
                break;
            case 0x06:
                tag = asn1_tag::oid;
                break;
            case 0x07:
                tag = asn1_tag::object_descriptor;
                break;
            case 0x09:
                tag = asn1_tag::real;
                break;
            case 0x0A:
                tag = asn1_tag::enumerated;
                break;
            case 0x0C:
                tag = asn1_tag::utf8_string;
                break;
            case 0x0D:
                tag = asn1_tag::relative_oid;
                break;
            case 0x12:
                tag = asn1_tag::numeric_string;
                break;
            case 0x13:
                tag = asn1_tag::printable_string;
                break;
            case 0x14:
                tag = asn1_tag::t61_string;
                break;
            case 0x15:
                tag = asn1_tag::videotex_string;
                break;
            case 0x16:
                tag = asn1_tag::ia5_string;
                break;
            case 0x17:
                tag = asn1_tag::utc_time;
                break;
            case 0x18:
                tag = asn1_tag::generalized_time;
                break;
            case 0x19:
                tag = asn1_tag::graphic_string;
                break;
            case 0x1A:
                tag = asn1_tag::visible_string;
                break;
            case 0x1B:
                tag = asn1_tag::general_string;
                break;
            case 0x1C:
                tag = asn1_tag::universal_string;
                break;
            case 0x1E:
                tag = asn1_tag::bmp_string;
                break;
            case 0x10:
                tag = asn1_tag::sequence;
                break;
            case 0x11:
                tag = asn1_tag::set;
                break;
            default:
                return false;
        }
        // DER requires SEQUENCE and SET to be constructed and every other universal tag to be primitive.
        const bool must_be_constructed = tag_number == 0x10 || tag_number == 0x11;
        if (constructed != must_be_constructed) {
            return false;
        }
    } else {
        // Context-specific, application and private tags keep the raw identifier as placeholder.
        tag = static_cast<asn1_tag>(identifier);
    }

    const size_t cursor = start + 1;
    if (cursor >= data_.size()) {
        return false;
    }

    const uint8_t first_length = data_[cursor];
    size_t content_length = 0;
    size_t length_octets = 0;
    if (first_length < 0x80U) {
        content_length = first_length;
    } else {
        // Indefinite length is forbidden in DER.
        if (first_length == 0x80U) {
            return false;
        }
        const size_t count = first_length & 0x7FU;
        if (count > sizeof(size_t)) {
            return false;
        }
        if (cursor + count >= data_.size()) {
            return false;
        }
        // DER requires the shortest possible length encoding.
        if (data_[cursor + 1] == 0x00U) {
            return false;
        }
        if (count == 1 && data_[cursor + 1] < 0x80U) {
            return false;
        }
        for (size_t i = 0; i < count; ++i) {
            content_length = (content_length << 8) | data_[cursor + 1 + i];
        }
        length_octets = count;
    }

    if (content_length > max_element_length.bytes()) {
        return false;
    }

    const size_t header_size = 2 + length_octets;
    if (header_size > data_.size() - start) {
        return false;
    }
    const size_t content_offset = start + header_size;
    if (content_length > data_.size() - content_offset) {
        return false;
    }

    element.tag = tag;
    element.constructed = constructed;
    element.header_size = header_size;
    element.value = data_.view(content_offset, content_length);
    element.raw = data_.view(start, header_size + content_length);
    element.tag_class = tag_class;
    element.tag_number = tag_number;
    offset_ = content_offset + content_length;
    return true;
}

bool der_reader::enter(const asn1_element& element) {
    if (!element.constructed) {
        return false;
    }
    if (stack_.size() >= max_nesting_depth) {
        return false;
    }

    const auto begin = reinterpret_cast<uintptr_t>(data_.data());
    const auto end = begin + data_.size();
    const auto value_begin = reinterpret_cast<uintptr_t>(element.value.data());
    const auto value_end = value_begin + element.value.size();
    if (value_begin < begin || value_end > end) {
        return false;
    }

    stack_.push_back(context{data_, offset_});
    data_ = element.value;
    offset_ = 0;
    return true;
}

bool der_reader::leave() {
    if (stack_.empty()) {
        return false;
    }
    data_ = stack_.back().data;
    offset_ = stack_.back().offset;
    stack_.pop_back();
    return true;
}

der_writer::der_writer() = default;

void der_writer::write_header(const asn1_tag tag, const size_t content_length) {
    buffer_.push_back(static_cast<byte_t>(tag));
    append_length_bytes(buffer_, content_length);
}

void der_writer::write_integer(const bigint& value) {
    byte_vector content = value.to_bytes();
    if (content.empty() || (content[0] & 0x80U) != 0) {
        content.insert(content.begin(), static_cast<byte_t>(0x00));
    }
    write_header(asn1_tag::integer, content.size());
    buffer_.insert(buffer_.end(), content.begin(), content.end());
}

void der_writer::write_octet_string(const const_byte_view value) {
    write_header(asn1_tag::octet_string, value.size());
    buffer_.insert(buffer_.end(), value.begin(), value.end());
}

void der_writer::write_bit_string(const const_byte_view value, const uint8_t unused_bits) {
    if (unused_bits > 7) {
        NEFORCE_THROW_EXCEPTION(value_exception("DER BIT STRING unused bits must be in the range 0..7"));
    }
    if (value.empty() && unused_bits != 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("DER BIT STRING with empty content requires zero unused bits"));
    }

    write_header(asn1_tag::bit_string, value.size() + 1);
    buffer_.push_back(unused_bits);
    buffer_.insert(buffer_.end(), value.begin(), value.end());
}

void der_writer::write_oid(const const_byte_view encoded_oid) {
    write_header(asn1_tag::oid, encoded_oid.size());
    buffer_.insert(buffer_.end(), encoded_oid.begin(), encoded_oid.end());
}

void der_writer::begin_sequence() {
    buffer_.push_back(static_cast<byte_t>(asn1_tag::sequence));
    sequences_.push_back(sequence_frame{buffer_.size()});
}

void der_writer::end_sequence() {
    if (sequences_.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("DER writer end_sequence called without begin_sequence"));
    }

    const sequence_frame frame = sequences_.back();
    sequences_.pop_back();

    const size_t content_length = buffer_.size() - frame.content_offset;
    byte_vector encoded_length;
    append_length_bytes(encoded_length, content_length);
    buffer_.insert(buffer_.begin() + static_cast<byte_vector::difference_type>(frame.content_offset),
                   encoded_length.begin(), encoded_length.end());
}

byte_vector der_writer::finish() const {
    if (!sequences_.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("DER writer finish called with unclosed sequence"));
    }
    return buffer_;
}

oid::oid() noexcept = default;

optional<oid> oid::parse(const const_byte_view encoded) {
    if (encoded.empty()) {
        return none;
    }

    size_t index = 0;
    while (index < encoded.size()) {
        // A leading 0x80 group encodes a redundant leading zero.
        if (encoded[index] == 0x80U) {
            return none;
        }

        uint64_t subidentifier = 0;
        bool terminated = false;
        while (index < encoded.size()) {
            const byte_t octet = encoded[index++];
            if (subidentifier > (static_cast<uint64_t>(-1) >> 7)) {
                return none;
            }
            subidentifier = (subidentifier << 7) | (octet & 0x7FU);
            if ((octet & 0x80U) == 0) {
                terminated = true;
                break;
            }
        }
        if (!terminated) {
            return none;
        }
    }

    oid result;
    result.encoded_.assign(encoded.begin(), encoded.end());
    return result;
}

const_byte_view oid::encoded() const noexcept { return const_byte_view(encoded_.data(), encoded_.size()); }

string oid::to_string() const {
    if (encoded_.empty()) {
        return {};
    }

    string result;
    size_t index = 0;
    bool first = true;
    while (index < encoded_.size()) {
        uint64_t value = 0;
        bool terminated = false;
        while (index < encoded_.size()) {
            const byte_t octet = encoded_[index++];
            value = (value << 7) | (octet & 0x7FU);
            if ((octet & 0x80U) == 0) {
                terminated = true;
                break;
            }
        }
        if (!terminated) {
            return {};
        }

        if (first) {
            const uint64_t first_arc = value < 40U ? 0U : (value < 80U ? 1U : 2U);
            result += _NEFORCE to_string(first_arc);
            result.push_back('.');
            result += _NEFORCE to_string(value - first_arc * 40U);
            first = false;
        } else {
            result.push_back('.');
            result += _NEFORCE to_string(value);
        }
    }
    return result;
}

bool oid::equals(const oid& other) const noexcept {
    return encoded_.size() == other.encoded_.size() &&
           memory_compare(encoded_.data(), other.encoded_.data(), encoded_.size()) == 0;
}

NEFORCE_END_NAMESPACE__
