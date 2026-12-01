#include <NeForce/network/dns/dns_message.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <WS2tcpip.h>
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <arpa/inet.h>
#    include <cerrno>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

dns_record::dns_record() = default;

dns_record::dns_record(string n, const raw t, const dns_class c, const uint32_t ttl_val, string d) :
name(move(n)),
data(move(d)),
ttl(ttl_val),
type(t),
class_type(c) {}

dns_srv_record::dns_srv_record() = default;

dns_srv_record::dns_srv_record(const uint16_t prio, const uint16_t w, const uint16_t p, string t) :
priority(prio),
weight(w),
port(p),
target(move(t)) {}

dns_soa_record::dns_soa_record() = default;

dns_edns_option edns::make_client_subnet(const string_view address, const uint8_t source_prefix) {
    const string text(address);
    uint16_t family = 0;
    byte_t bytes[16] = {};
    if (address.contains(':')) {
        family = 2;
        if (source_prefix > 128 || ::inet_pton(AF_INET6, text.data(), bytes) != 1) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Invalid IPv6 ECS address or prefix"));
        }
    } else {
        family = 1;
        if (source_prefix > 32 || ::inet_pton(AF_INET, text.data(), bytes) != 1) {
            NEFORCE_THROW_EXCEPTION(dns_exception("Invalid IPv4 ECS address or prefix"));
        }
    }

    const size_t prefix_bytes = (static_cast<size_t>(source_prefix) + 7) / 8;
    dns_edns_option option;
    option.code = edns::client_subnet;
    option.data.reserve(4 + prefix_bytes);
    option.data.push_back(static_cast<byte_t>((family >> 8) & 0xFF));
    option.data.push_back(static_cast<byte_t>(family & 0xFF));
    option.data.push_back(source_prefix);
    option.data.push_back(0);
    option.data.insert(option.data.end(), bytes, bytes + prefix_bytes);
    if (prefix_bytes > 0 && (source_prefix % 8) != 0) {
        const auto mask = static_cast<uint8_t>(0xFF << (8 - (source_prefix % 8)));
        option.data.back() = static_cast<byte_t>(option.data.back() & mask);
    }
    return option;
}

dns_edns_option edns::make_cookie(const byte_vector& client_cookie, const byte_vector& server_cookie) {
    if (client_cookie.size() != 8) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS client cookie must be exactly 8 bytes"));
    }
    if (!server_cookie.empty() && (server_cookie.size() < 8 || server_cookie.size() > 32)) {
        NEFORCE_THROW_EXCEPTION(dns_exception("DNS server cookie must be 8-32 bytes"));
    }
    dns_edns_option option;
    option.code = edns::cookie;
    option.data = client_cookie;
    option.data.insert(option.data.end(), server_cookie.begin(), server_cookie.end());
    return option;
}

dns_edns_option edns::make_padding(const size_t size) {
    dns_edns_option option;
    option.code = edns::padding;
    option.data.assign(size, 0);
    return option;
}

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
