#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/string/format.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/dns/dns_update.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/network/udp_socket.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

namespace {
    dns_record empty_record(const string& name, const dns_record::raw type, const dns_class qclass) {
        return dns_record::raw_record(name, static_cast<uint16_t>(type), qclass, seconds{0}, {});
    }

    NEFORCE_NORETURN void update_error(const char* message) { NEFORCE_THROW_EXCEPTION(dns_exception(message)); }

    byte_vector read_tcp_message(tcp_socket& socket, const milliseconds timeout) {
        const auto deadline = steady_clock::now() + timeout;
        byte_t length_bytes[2]{0, 0};
        size_t got = 0;
        while (got < 2) {
            const auto remaining = deadline - steady_clock::now();
            if (remaining <= milliseconds(0)) {
                update_error("DNS UPDATE TCP length read timed out");
            }
            const auto n = socket.receive(memory_view<char>(reinterpret_cast<char*>(length_bytes + got), 2 - got));
            if (n <= 0) {
                update_error("DNS UPDATE TCP connection closed");
            }
            got += static_cast<size_t>(n);
        }
        const uint16_t length = endian::network_to_host(*reinterpret_cast<uint16_t*>(length_bytes));
        byte_vector response(length);
        got = 0;
        while (got < length) {
            const auto remaining = deadline - steady_clock::now();
            if (remaining <= milliseconds(0)) {
                update_error("DNS UPDATE TCP response read timed out");
            }
            const auto n =
                    socket.receive(memory_view<char>(reinterpret_cast<char*>(response.data() + got), length - got));
            if (n <= 0) {
                update_error("DNS UPDATE TCP connection closed");
            }
            got += static_cast<size_t>(n);
        }
        return response;
    }

    dns_query_result parse_update_response(const byte_vector& data, const uint16_t id, const dns_opcode opcode) {
        dns_parse_options options;
        options.check_id = id;
        const auto message = dns_message::parse(data, options);
        if (!message.qr) {
            update_error("DNS UPDATE response is not a response");
        }
        if (message.opcode != opcode) {
            update_error("DNS UPDATE response opcode mismatch");
        }
        dns_query_result result;
        result.response_code = message.rcode;
        result.extended_rcode = message.extended_rcode;
        result.truncated = message.tc;
        return result;
    }

    dns_query_result request_udp(const ip_address& endpoint, const byte_vector& wire, const milliseconds timeout,
                                 const dns_opcode opcode) {
        udp_socket socket;
        socket.open();
        socket.bind(ip_address::any());
        socket.set_receive_timeout(timeout);
        socket.send_to(memory_view<const char>(reinterpret_cast<const char*>(wire.data()), wire.size()), endpoint);

        byte_vector response(65535);
        const auto deadline = steady_clock::now() + timeout;
        while (steady_clock::now() < deadline) {
            const auto received =
                    socket.receive_from(memory_view<char>(reinterpret_cast<char*>(response.data()), response.size()));
            if (received.first > 0) {
                response.resize(static_cast<size_t>(received.first));
                return parse_update_response(response, static_cast<uint16_t>((wire[0] << 8) | wire[1]), opcode);
            }
        }
        update_error("DNS UPDATE UDP response timed out");
    }

    dns_query_result request_tcp(const ip_address& endpoint, const byte_vector& wire, const milliseconds timeout,
                                 const dns_opcode opcode) {
        try {
            tcp_socket socket;
            socket.open(endpoint.is_ipv4() ? ip_family::inet4 : ip_family::inet6);
            if (!socket.connect(endpoint, timeout)) {
                update_error("DNS UPDATE TCP connection failed");
            }
            socket.set_receive_timeout(timeout);
            socket.set_send_timeout(timeout);
            byte_vector framed(wire.size() + 2);
            framed[0] = static_cast<byte_t>((wire.size() >> 8) & 0xFF);
            framed[1] = static_cast<byte_t>(wire.size() & 0xFF);
            memory_copy(framed.data() + 2, wire.data(), wire.size());
            socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(framed.data()), framed.size()));
            const auto response = read_tcp_message(socket, timeout);
            return parse_update_response(response, static_cast<uint16_t>((wire[0] << 8) | wire[1]), opcode);
        } catch (const dns_exception&) {
            throw;
        } catch (...) {
            update_error("DNS UPDATE TCP request failed");
        }
    }

    dns_update_result exchange(const dns_update_client::config& config, const dns_message& message) {
        const auto endpoint = ip_address::parse(config.server, config.port);
        if (!endpoint) {
            update_error("DNS UPDATE server must be an IP literal");
        }
        const auto wire = message.serialize();
        dns_query_result response = config.use_tcp ? request_tcp(*endpoint, wire, config.timeout, message.opcode)
                                                   : request_udp(*endpoint, wire, config.timeout, message.opcode);
        if (response.truncated) {
            response = request_tcp(*endpoint, wire, config.timeout, message.opcode);
        }
        dns_update_result result;
        result.rcode = response.response_code;
        result.extended_rcode = response.extended_rcode;
        result.success = response.full_rcode() == 0;
        return result;
    }
} // namespace


dns_update::dns_update(string zone, const dns_class zone_class, const uint16_t id) :
zone_(move(zone)),
zone_class_(zone_class),
id_(id) {}

void dns_update::add(dns_record record) {
    record.class_type = dns_class::internet;
    updates_.push_back(move(record));
}

void dns_update::remove(dns_record record) {
    record.class_type = dns_class::none;
    record.ttl = seconds{0};
    updates_.push_back(move(record));
}

void dns_update::remove_rrset(string name, const dns_record::raw type) {
    updates_.push_back(empty_record(name, type, dns_class::any));
}

void dns_update::remove_name(string name) { updates_.push_back(empty_record(name, dns_record::ANY, dns_class::any)); }

void dns_update::require_rrset(string name, const dns_record::raw type) {
    prerequisites_.push_back(empty_record(name, type, dns_class::any));
}

void dns_update::require_record(dns_record record) {
    record.class_type = dns_class::internet;
    record.ttl = seconds{0};
    prerequisites_.push_back(move(record));
}

void dns_update::require_absent(string name, const dns_record::raw type) {
    prerequisites_.push_back(empty_record(name, type, dns_class::none));
}

void dns_update::require_name(string name) {
    prerequisites_.push_back(empty_record(name, dns_record::ANY, dns_class::any));
}

void dns_update::require_name_absent(string name) {
    prerequisites_.push_back(empty_record(name, dns_record::ANY, dns_class::none));
}

dns_message dns_update::build() const {
    dns_message message;
    message.id = id_ != 0 ? id_ : static_cast<uint16_t>(steady_clock::now().since_epoch().count() & 0xFFFF);
    message.opcode = dns_opcode::update;
    message.rd = false;
    message.questions.push_back(dns_question{zone_, dns_record::SOA, zone_class_});
    message.authorities = prerequisites_;
    message.additionals = updates_;
    return message;
}

dns_update_client::dns_update_client(config cfg) :
config_(move(cfg)) {
    if (config_.server.empty()) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS UPDATE server cannot be empty"));
    }
    if (config_.timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS UPDATE timeout must be positive"));
    }
}

dns_update_result dns_update_client::send(const dns_update& update) { return exchange(config_, update.build()); }

dns_update_result dns_update_client::notify(const string_view zone, const uint32_t serial) {
    dns_message message;
    message.id = static_cast<uint16_t>(steady_clock::now().since_epoch().count() & 0xFFFF);
    message.opcode = dns_opcode::notify;
    message.questions.push_back(dns_question{string(zone), dns_record::SOA, dns_class::internet});
    if (serial != 0) {
        const string data = ". . " + to_string(serial) + " 0 0 0 0";
        message.answers.emplace_back(string(zone), dns_record::SOA, dns_class::internet, 0, data);
    }
    return exchange(config_, message);
}

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
