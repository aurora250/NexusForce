#ifndef NEFORCE_TESTS_HELPER_NETWORK_HELPERS_HPP__
#define NEFORCE_TESTS_HELPER_NETWORK_HELPERS_HPP__
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/icmp/icmp_message.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/network/util/ip_address.hpp>
namespace neforce::test {
    inline byte_vector make_header(const uint16_t id, const uint16_t flags, const uint16_t qdcount = 0,
                                   const uint16_t ancount = 0, const uint16_t nscount = 0, const uint16_t arcount = 0) {
        byte_vector h;
        byte_writer writer(h);
        writer.write_be16(id).write_be16(flags).write_be16(qdcount).write_be16(ancount).write_be16(nscount).write_be16(
                arcount);
        return h;
    }

    inline byte_vector encode_name(const string& domain) {
        byte_vector encoded;
        byte_writer writer(encoded);
        string value(domain);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        if (value.empty()) {
            writer.write_u8(0);
            return encoded;
        }
        for (const auto& label: value.split('.', false)) {
            writer.write_u8(static_cast<uint8_t>(label.size()));
            writer.write_string(label.view());
        }
        writer.write_u8(0);
        return encoded;
    }

    inline void append_question(byte_vector& v, const string& name, const uint16_t qtype, const uint16_t qclass = 1) {
        const auto encoded = encode_name(name);
        byte_writer writer(v);
        writer.write_bytes(encoded).write_be16(qtype).write_be16(qclass);
    }

    inline void append_a_record(byte_vector& v, const string& name, const uint32_t ttl, const string& ip) {
        const auto encoded = encode_name(name);
        const auto parsed = ip_address::parse(ip);
        const auto* address_bytes = reinterpret_cast<const byte_t*>(&parsed->address().get<::sockaddr_in>().sin_addr);
        byte_writer writer(v);
        writer.write_bytes(encoded).write_be16(1).write_be16(1).write_be32(ttl).write_be16(4).write_bytes(address_bytes,
                                                                                                          4);
    }

    inline size_t question_end(const byte_vector& query) {
        size_t offset = 12;
        while (offset < query.size() && query[offset] != 0) {
            offset += static_cast<size_t>(query[offset]) + 1;
        }
        return offset + 1 + 4;
    }

    inline string question_name(const byte_vector& query) {
        string name;
        size_t offset = 12;
        while (offset < query.size() && query[offset] != 0) {
            const size_t length = query[offset];
            if (!name.empty()) {
                name += '.';
            }
            name.append(reinterpret_cast<const char*>(&query[offset + 1]), length);
            offset += length + 1;
        }
        return name.lowercase();
    }

    inline uint16_t question_type(const byte_vector& query) {
        return endian::read_be16(query.data() + question_end(query) - 4);
    }

    inline string read_control_line(tcp_socket& socket) {
        string line;
        char character = 0;
        while (true) {
            const ssize_t received = socket.receive(memory_view<char>(&character, 1));
            if (received <= 0) {
                return line;
            }
            if (character == '\n') {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                return line;
            }
            line.push_back(character);
        }
    }

    inline string make_temp_path() {
        static atomic<uint64_t> sequence{0};
        string result = filesystem::temp_directory().str();
        result += path::preferred_separator;
        result += "nexusforce-smtp-test-";
        result += to_string(static_cast<int64_t>(system_clock::now().since_epoch().count()));
        result += "-";
        result += to_string(static_cast<int64_t>(++sequence));
        return result;
    }

    inline smtp::smtp_message make_test_message() {
        smtp::smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.org", "carol@example.net"};
        message.cc = {"dave@example.org"};
        message.bcc = {"eve@example.net"};
        message.subject = "Hello from NeForce";
        message.body = "line one\r\nline two\n\n.dot line\r\n.\r\nend";
        message.is_html = true;
        message.extra_headers["X-Custom"] = "value%with\ttab";
        message.extra_headers["X-Newline"] = "line1\nline2";
        return message;
    }

    inline byte_vector ipv4_packet(const icmp::icmp_message& message, const uint16_t fragment = 0,
                                   const byte_t source_last = 1, const byte_t destination_last = 1) {
        const size_t total = 20 + message.raw().size();
        byte_vector packet(total, byte_t{0});
        packet[0] = 0x45;
        endian::write_be16(packet.data() + 2, static_cast<uint16_t>(total));
        endian::write_be16(packet.data() + 4, 0x1234);
        endian::write_be16(packet.data() + 6, fragment);
        packet[8] = 64;
        packet[9] = 1;
        packet[12] = 127;
        packet[15] = source_last;
        packet[16] = 127;
        packet[19] = destination_last;
        const uint16_t header_checksum = icmp::internet_checksum(memory_view<const byte_t>(packet.data(), 20));
        endian::write_be16(packet.data() + 10, header_checksum);
        memory_copy(packet.data() + 20, message.raw().data(), message.raw().size());
        return packet;
    }
} // namespace neforce::test
#endif // NEFORCE_TESTS_HELPER_NETWORK_HELPERS_HPP__
