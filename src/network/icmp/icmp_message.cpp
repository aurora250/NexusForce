#include <NeForce/network/icmp/icmp_message.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_ICMP__

namespace {
    constexpr size_t icmp_header_size = 8;
    constexpr size_t ipv4_min_header_size = 20;
    constexpr size_t error_original_min_size = ipv4_min_header_size + 8;

    NEFORCE_NODISCARD bool is_error_type(const icmp_type type) noexcept {
        switch (type) {
            case icmp_type::destination_unreachable:
            case icmp_type::source_quench:
            case icmp_type::redirect:
            case icmp_type::time_exceeded:
            case icmp_type::parameter_problem:
                return true;
            default:
                return false;
        }
    }

    NEFORCE_NODISCARD bool has_length_attribute(const icmp_type type) noexcept {
        return type == icmp_type::destination_unreachable || type == icmp_type::time_exceeded ||
               type == icmp_type::parameter_problem;
    }

    void require(const bool condition, const char* message) {
        if (!condition) {
            NEFORCE_THROW_EXCEPTION(icmp_exception(message));
        }
    }

    NEFORCE_NODISCARD uint16_t read_u16(const byte_vector& data, const size_t offset) noexcept {
        return endian::read_be16(data.data() + offset);
    }

    NEFORCE_NODISCARD uint32_t read_u32(const byte_vector& data, const size_t offset) noexcept {
        return endian::read_be32(data.data() + offset);
    }

    void write_u16(byte_vector& data, const size_t offset, const uint16_t value) noexcept {
        endian::write_be16(data.data() + offset, value);
    }

    void write_u32(byte_vector& data, const size_t offset, const uint32_t value) noexcept {
        endian::write_be32(data.data() + offset, value);
    }

    void append_bytes(byte_vector& out, const memory_view<const byte_t> data) {
        if (data.empty()) {
            return;
        }
        const size_t old_size = out.size();
        out.resize(old_size + data.size());
        memory_copy(out.data() + old_size, data.data(), data.size());
    }

    NEFORCE_NODISCARD icmp_message make_base(const icmp_type type, const uint8_t code) {
        byte_vector raw(icmp_header_size, byte_t{0});
        raw[0] = static_cast<byte_t>(type);
        raw[1] = code;
        return icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
    }

    NEFORCE_NODISCARD icmp_message make_echo(const icmp_type type, const uint16_t identifier, const uint16_t sequence,
                                             const memory_view<const byte_t> data) {
        require(data.size() <= 65507, "ICMP Echo payload is larger than the IPv4 maximum");
        icmp_message message = make_base(type, 0);
        byte_vector raw = message.serialize();
        write_u16(raw, 4, identifier);
        write_u16(raw, 6, sequence);
        append_bytes(raw, data);
        message = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
        message.update_checksum();
        return message;
    }

    NEFORCE_NODISCARD icmp_message make_error(const icmp_type type, const uint8_t code, const uint8_t pointer,
                                              const uint16_t next_hop_mtu, const ip_address* gateway,
                                              const memory_view<const byte_t> original) {
        require(original.size() >= error_original_min_size,
                "ICMP error message requires at least an IPv4 header and 8 data bytes");
        if (gateway != nullptr) {
            require(gateway->is_valid() && gateway->is_ipv4(), "ICMP Redirect gateway must be a valid IPv4 address");
        }
        const size_t original_offset = gateway != nullptr ? icmp_header_size + 4 : icmp_header_size;
        byte_vector raw(original_offset + original.size(), byte_t{0});
        raw[0] = static_cast<byte_t>(type);
        raw[1] = code;
        if (type == icmp_type::parameter_problem) {
            raw[4] = pointer;
        } else if (gateway != nullptr) {
            const auto* address = reinterpret_cast<const ::sockaddr_in*>(gateway->data());
            memory_copy(raw.data() + 4, &address->sin_addr, 4);
        } else if (type == icmp_type::destination_unreachable) {
            write_u16(raw, 6, next_hop_mtu);
        }
        memory_copy(raw.data() + original_offset, original.data(), original.size());
        icmp_message message = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
        message.update_checksum();
        return message;
    }

    NEFORCE_NODISCARD bool valid_extension_layout(const byte_vector& raw) noexcept {
        if (raw.size() < icmp_header_size || raw[5] == 0) {
            return false;
        }
        const size_t extension_offset = icmp_header_size + static_cast<size_t>(raw[5]) * 4;
        if (extension_offset + 4 > raw.size()) {
            return false;
        }
        const uint8_t version_reserved = raw[extension_offset];
        if ((version_reserved >> 4U) != 2 || (version_reserved & 0x0FU) != 0) {
            return false;
        }
        const uint16_t extension_checksum = read_u16(raw, extension_offset + 2);
        if (extension_checksum != 0 && internet_checksum(memory_view<const byte_t>(
                                               raw.data() + extension_offset, raw.size() - extension_offset)) != 0) {
            return false;
        }
        size_t offset = extension_offset + 4;
        while (offset < raw.size()) {
            if (offset + 4 > raw.size()) {
                return false;
            }
            const uint16_t length = read_u16(raw, offset);
            if (length < 4 || (length & 3U) != 0 || offset + length > raw.size()) {
                return false;
            }
            offset += length;
        }
        return offset == raw.size();
    }

    NEFORCE_NODISCARD size_t original_length(const icmp_message& message) {
        const auto& raw = message.raw();
        const size_t offset = message.type() == icmp_type::redirect ? icmp_header_size + 4 : icmp_header_size;
        if (raw.size() <= offset || !is_error_type(message.type())) {
            return 0;
        }
        if (has_length_attribute(message.type())) {
            const size_t declared = static_cast<size_t>(raw[5]) * 4;
            if (declared != 0) {
                return declared <= raw.size() - offset ? declared : 0;
            }
        }
        return raw.size() - offset;
    }
} // namespace


uint16_t internet_checksum(const memory_view<const byte_t> data) noexcept {
    uint32_t sum = 0;
    size_t index = 0;
    while (index + 1 < data.size()) {
        sum += (static_cast<uint32_t>(data[index]) << 8) | static_cast<uint32_t>(data[index + 1]);
        index += 2;
    }
    if (index < data.size()) {
        sum += static_cast<uint32_t>(data[index]) << 8;
    }
    while ((sum >> 16U) != 0U) {
        sum = (sum & 0xFFFFU) + (sum >> 16U);
    }
    return static_cast<uint16_t>(~sum);
}

icmp_message::icmp_message() noexcept = default;

icmp_message icmp_message::parse(const memory_view<const byte_t> data) {
    require(data.size() >= icmp_header_size, "ICMP message is shorter than 8 bytes");
    require(data.size() <= 65515, "ICMP message is larger than the IPv4 maximum");
    icmp_message message;
    message.raw_.resize(data.size());
    memory_copy(message.raw_.data(), data.data(), data.size());
    return message;
}

icmp_message icmp_message::make_echo_request(const uint16_t identifier, const uint16_t sequence,
                                             const memory_view<const byte_t> data) {
    return make_echo(icmp_type::echo_request, identifier, sequence, data);
}

icmp_message icmp_message::make_echo_reply(const uint16_t identifier, const uint16_t sequence,
                                           const memory_view<const byte_t> data) {
    return make_echo(icmp_type::echo_reply, identifier, sequence, data);
}

icmp_message icmp_message::make_destination_unreachable(const uint8_t code, const memory_view<const byte_t> original,
                                                        const uint16_t next_hop_mtu) {
    return make_error(icmp_type::destination_unreachable, code, 0, next_hop_mtu, nullptr, original);
}

icmp_message icmp_message::make_time_exceeded(const uint8_t code, const memory_view<const byte_t> original) {
    return make_error(icmp_type::time_exceeded, code, 0, 0, nullptr, original);
}

icmp_message icmp_message::make_parameter_problem(const uint8_t code, const uint8_t pointer,
                                                  const memory_view<const byte_t> original) {
    return make_error(icmp_type::parameter_problem, code, pointer, 0, nullptr, original);
}

icmp_message icmp_message::make_redirect(const uint8_t code, const ip_address& gateway,
                                         const memory_view<const byte_t> original) {
    return make_error(icmp_type::redirect, code, 0, 0, &gateway, original);
}

icmp_message icmp_message::make_timestamp_request(const uint16_t identifier, const uint16_t sequence,
                                                  const uint32_t originate) {
    icmp_message message = make_base(icmp_type::timestamp, 0);
    byte_vector raw = message.serialize();
    raw.resize(icmp_header_size + 12, byte_t{0});
    write_u16(raw, 4, identifier);
    write_u16(raw, 6, sequence);
    write_u32(raw, 8, originate);
    message = icmp_message::parse(raw.view());
    message.update_checksum();
    return message;
}

icmp_message icmp_message::make_timestamp_reply(const uint16_t identifier, const uint16_t sequence,
                                                const uint32_t originate, const uint32_t receive,
                                                const uint32_t transmit) {
    icmp_message message = make_timestamp_request(identifier, sequence, originate);
    byte_vector raw = message.serialize();
    raw[0] = static_cast<byte_t>(icmp_type::timestamp_reply);
    write_u32(raw, 12, receive);
    write_u32(raw, 16, transmit);
    message = icmp_message::parse(raw.view());
    message.update_checksum();
    return message;
}

icmp_message icmp_message::make_address_mask(const icmp_type type, const uint16_t identifier, const uint16_t sequence,
                                             const uint32_t mask) {
    require(type == icmp_type::address_mask_request || type == icmp_type::address_mask_reply,
            "ICMP address mask type must be 17 or 18");
    icmp_message message = make_base(type, 0);
    byte_vector raw = message.serialize();
    raw.resize(icmp_header_size + 4, byte_t{0});
    write_u16(raw, 4, identifier);
    write_u16(raw, 6, sequence);
    write_u32(raw, 8, mask);
    message = icmp_message::parse(raw.view());
    message.update_checksum();
    return message;
}

icmp_type icmp_message::type() const noexcept { return static_cast<icmp_type>(raw_.empty() ? 0 : raw_[0]); }

uint8_t icmp_message::code() const noexcept { return raw_.size() > 1 ? raw_[1] : 0; }

uint16_t icmp_message::checksum() const noexcept { return raw_.size() >= icmp_header_size ? read_u16(raw_, 2) : 0; }

const byte_vector& icmp_message::raw() const noexcept { return raw_; }

memory_view<const byte_t> icmp_message::rest_of_header() const noexcept {
    if (raw_.size() < icmp_header_size) {
        return {};
    }
    return memory_view<const byte_t>(raw_.data() + 4, 4);
}

memory_view<const byte_t> icmp_message::payload() const noexcept {
    if (raw_.size() <= icmp_header_size) {
        return {};
    }
    return memory_view<const byte_t>(raw_.data() + icmp_header_size, raw_.size() - icmp_header_size);
}

memory_view<const byte_t> icmp_message::original_datagram() const noexcept {
    const size_t offset = type() == icmp_type::redirect ? icmp_header_size + 4 : icmp_header_size;
    const size_t length = original_length(*this);
    if (length == 0 || raw_.size() < offset + length) {
        return {};
    }
    return memory_view<const byte_t>(raw_.data() + offset, length);
}

bool icmp_message::has_extension() const { return extension().has_value(); }

optional<icmp_extension> icmp_message::extension() const {
    if (raw_.size() < icmp_header_size || !has_length_attribute(type())) {
        return none;
    }
    const size_t words = raw_[5];
    if (words == 0) {
        return none;
    }
    const size_t extension_offset = icmp_header_size + words * 4;
    if (extension_offset + 4 > raw_.size()) {
        return none;
    }
    const uint8_t version_reserved = raw_[extension_offset];
    if ((version_reserved >> 4U) != 2 || (version_reserved & 0x0FU) != 0) {
        return none;
    }
    icmp_extension result;
    result.version = 2;
    result.checksum = read_u16(raw_, extension_offset + 2);
    const auto extension_view =
            memory_view<const byte_t>(raw_.data() + extension_offset, raw_.size() - extension_offset);
    result.valid_checksum = result.checksum == 0 || internet_checksum(extension_view) == 0;
    size_t offset = extension_offset + 4;
    while (offset < raw_.size()) {
        if (offset + 4 > raw_.size()) {
            return none;
        }
        const uint16_t length = read_u16(raw_, offset);
        if (length < 4 || (length & 3U) != 0 || offset + length > raw_.size()) {
            return none;
        }
        icmp_extension_object object;
        object.length = length;
        object.class_num = raw_[offset + 2];
        object.c_type = raw_[offset + 3];
        if (length > 4) {
            object.payload.resize(length - 4);
            memory_copy(object.payload.data(), raw_.data() + offset + 4, length - 4);
        }
        result.objects.push_back(move(object));
        offset += length;
    }
    if (offset != raw_.size()) {
        return none;
    }
    return result;
}

bool icmp_message::verify_checksum() const noexcept {
    if (raw_.size() < icmp_header_size) {
        return false;
    }
    return internet_checksum(raw_.view()) == 0;
}

bool icmp_message::is_valid() const noexcept {
    if (raw_.size() < icmp_header_size || !verify_checksum()) {
        return false;
    }
    switch (type()) {
        case icmp_type::echo_reply:
        case icmp_type::echo_request:
            return code() == 0;
        case icmp_type::destination_unreachable:
            if (code() > static_cast<uint8_t>(destination_unreachable_code::precedence_cutoff) ||
                raw_.size() < icmp_header_size + error_original_min_size) {
                return false;
            }
            break;
        case icmp_type::source_quench:
            if (code() != 0 || raw_.size() < icmp_header_size + error_original_min_size) {
                return false;
            }
            break;
        case icmp_type::redirect:
            if (code() > static_cast<uint8_t>(redirect_code::tos_host) ||
                raw_.size() < icmp_header_size + 4 + error_original_min_size) {
                return false;
            }
            break;
        case icmp_type::time_exceeded:
            if (code() > static_cast<uint8_t>(time_exceeded_code::reassembly_timeout) ||
                raw_.size() < icmp_header_size + error_original_min_size) {
                return false;
            }
            break;
        case icmp_type::parameter_problem:
            if (code() > static_cast<uint8_t>(parameter_problem_code::bad_length) ||
                raw_.size() < icmp_header_size + error_original_min_size) {
                return false;
            }
            break;
        case icmp_type::timestamp:
        case icmp_type::timestamp_reply:
            return code() == 0 && raw_.size() >= icmp_header_size + 12;
        case icmp_type::address_mask_request:
        case icmp_type::address_mask_reply:
            return code() == 0 && raw_.size() >= icmp_header_size + 4;
        case icmp_type::information_request:
        case icmp_type::information_reply:
            return code() == 0;
        default:
            return false;
    }
    if (has_length_attribute(type()) && raw_[5] != 0) {
        return valid_extension_layout(raw_);
    }
    return true;
}

void icmp_message::update_checksum() noexcept {
    if (raw_.size() < icmp_header_size) {
        return;
    }
    write_u16(raw_, 2, 0);
    write_u16(raw_, 2, internet_checksum(raw_.view()));
}

optional<icmp_echo> icmp_message::echo() const {
    if ((type() != icmp_type::echo_reply && type() != icmp_type::echo_request) || raw_.size() < icmp_header_size) {
        return none;
    }
    icmp_echo result;
    result.identifier = read_u16(raw_, 4);
    result.sequence = read_u16(raw_, 6);
    if (raw_.size() > icmp_header_size) {
        result.data.resize(raw_.size() - icmp_header_size);
        memory_copy(result.data.data(), raw_.data() + icmp_header_size, result.data.size());
    }
    return result;
}

optional<icmp_destination_unreachable> icmp_message::destination_unreachable() const {
    if (type() != icmp_type::destination_unreachable || raw_.size() < icmp_header_size) {
        return none;
    }
    icmp_destination_unreachable result;
    result.code = code();
    result.next_hop_mtu = read_u16(raw_, 6);
    const auto original = original_datagram();
    if (!original.empty()) {
        result.original_datagram.resize(original.size());
        memory_copy(result.original_datagram.data(), original.data(), original.size());
    }
    return result;
}

optional<icmp_redirect> icmp_message::redirect() const {
    if (type() != icmp_type::redirect || raw_.size() < icmp_header_size) {
        return none;
    }
    ::sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = 0;
    memory_copy(&address.sin_addr, raw_.data() + 4, 4);
    icmp_redirect result;
    result.code = code();
    result.gateway = ip_address(address);
    const auto original = original_datagram();
    if (!original.empty()) {
        result.original_datagram.resize(original.size());
        memory_copy(result.original_datagram.data(), original.data(), original.size());
    }
    return result;
}

optional<icmp_time_exceeded> icmp_message::time_exceeded() const {
    if (type() != icmp_type::time_exceeded || raw_.size() < icmp_header_size) {
        return none;
    }
    icmp_time_exceeded result;
    result.code = code();
    const auto original = original_datagram();
    if (!original.empty()) {
        result.original_datagram.resize(original.size());
        memory_copy(result.original_datagram.data(), original.data(), original.size());
    }
    return result;
}

optional<icmp_parameter_problem> icmp_message::parameter_problem() const {
    if (type() != icmp_type::parameter_problem || raw_.size() < icmp_header_size) {
        return none;
    }
    icmp_parameter_problem result;
    result.code = code();
    result.pointer = raw_[4];
    const auto original = original_datagram();
    if (!original.empty()) {
        result.original_datagram.resize(original.size());
        memory_copy(result.original_datagram.data(), original.data(), original.size());
    }
    return result;
}

optional<icmp_timestamp> icmp_message::timestamp() const {
    if ((type() != icmp_type::timestamp && type() != icmp_type::timestamp_reply) ||
        raw_.size() < icmp_header_size + 12) {
        return none;
    }
    icmp_timestamp result;
    result.identifier = read_u16(raw_, 4);
    result.sequence = read_u16(raw_, 6);
    result.originate = read_u32(raw_, 8);
    result.receive = read_u32(raw_, 12);
    result.transmit = read_u32(raw_, 16);
    return result;
}

optional<icmp_address_mask> icmp_message::address_mask() const {
    if ((type() != icmp_type::address_mask_request && type() != icmp_type::address_mask_reply) ||
        raw_.size() < icmp_header_size + 4) {
        return none;
    }
    icmp_address_mask result;
    result.identifier = read_u16(raw_, 4);
    result.sequence = read_u16(raw_, 6);
    result.mask = read_u32(raw_, 8);
    return result;
}

byte_vector icmp_message::serialize() const { return raw_; }

icmp_packet icmp_packet::parse(const memory_view<const byte_t> data) {
    require(data.size() >= ipv4_min_header_size, "IPv4 packet is shorter than 20 bytes");
    const auto version_ihl = data[0];
    require((version_ihl >> 4U) == 4, "ICMP packet is not IPv4");
    const auto ihl = static_cast<size_t>(version_ihl & 0x0FU);
    require(ihl >= 5, "IPv4 IHL is smaller than 5");
    const auto header_length = ihl * 4;
    require(header_length <= data.size(), "IPv4 header length exceeds packet");
    const auto total_length = endian::read_be16(data.data() + 2);
    require(total_length >= header_length + icmp_header_size, "IPv4 total length is smaller than IPv4 + ICMP header");
    require(total_length <= data.size(), "IPv4 total length exceeds captured bytes");
    const auto flags_fragment = endian::read_be16(data.data() + 6);
    const auto fragment_offset = flags_fragment & 0x1FFFU;
    require(fragment_offset == 0, "IPv4 fragment offset is not zero");
    require((flags_fragment & 0x2000U) == 0, "IPv4 packet has more fragments; ICMP message is incomplete");
    require(data[9] == 1, "IPv4 protocol is not ICMP");

    icmp_packet result;
    result.header_length = header_length;
    result.tos = data[1];
    result.identification = endian::read_be16(data.data() + 4);
    result.more_fragments = (flags_fragment & 0x2000U) != 0;
    result.dont_fragment = (flags_fragment & 0x4000U) != 0;
    result.ttl = data[8];
    result.valid_ip_checksum = internet_checksum(memory_view<const byte_t>(data.data(), header_length)) == 0;

    ::sockaddr_in source{};
    source.sin_family = AF_INET;
    memory_copy(&source.sin_addr, data.data() + 12, 4);
    result.source = ip_address(source);

    ::sockaddr_in destination{};
    destination.sin_family = AF_INET;
    memory_copy(&destination.sin_addr, data.data() + 16, 4);
    result.destination = ip_address(destination);

    result.message =
            icmp_message::parse(memory_view<const byte_t>(data.data() + header_length, total_length - header_length));
    return result;
}

NEFORCE_END_ICMP__
NEFORCE_END_NAMESPACE__
