#ifndef NEFORCE_TESTS_INTEGRATION_UTILS_HPP__
#define NEFORCE_TESTS_INTEGRATION_UTILS_HPP__
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/udp_socket.hpp>

inline bool network_available() {
    using namespace neforce;

    udp_socket sock;
    if (!sock.try_open(ip_family::inet4, socket_type::dgram)) {
        return false;
    }
    sock.set_reuse_address(true);
    auto addr = ip_address::any();
    sock.bind(addr);
    auto local = sock.local_endpoint();
    sock.close();
    return local.has_value();
}

inline neforce::byte_vector read_file(const neforce::string_view relative) {
    using namespace neforce;

    static const path prefixes[] = {path{""}, path{".."}, path{"../.."}, path{"../../.."}};
    for (const path& prefix: prefixes) {
        path candidate = prefix / relative;
        file input;
        if (!input.open(move(candidate), false, file_access::read)) {
            continue;
        }
        const string content = input.read_binary();
        return byte_vector(reinterpret_cast<const byte_t*>(content.data()), content.size());
    }
    return {};
}

inline neforce::optional<neforce::byte_vector> fixture_bytes(const neforce::string_view name) {
    using namespace neforce;

    string relative = "tests/resource/crypto/";
    relative += name;
    byte_vector data = read_file(relative.view());
    if (data.empty()) {
        return none;
    }
    return data;
}

inline neforce::optional<neforce::path> fixture_path(const neforce::string_view name) {
    using namespace neforce;

    static const path prefixes[] = {path{""}, path{".."}, path{"../.."}, path{"../../.."}};
    string relative = "tests/resource/crypto/";
    relative += name;
    for (const path& prefix: prefixes) {
        path candidate = prefix / relative.view();
        file input;
        if (input.open(candidate, false, file_access::read)) {
            return candidate;
        }
    }
    return none;
}

inline bool has_root() noexcept {
    using namespace neforce;

    return process::privilege_level::privileged == process::current_privilege_level();
}

static neforce::path server_cert = []() -> neforce::path {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const neforce::path external{"D:/OpenSSL/server.crt"};
#else
    const neforce::path external{"/home/huenqi/server.crt"};
#endif
    if (external.exists()) {
        return external;
    }
    neforce::path base = neforce::path::current_path();
    for (int depth = 0; depth < 5; ++depth) {
        const neforce::path candidate = base / "tests/resource/test-server.crt";
        if (candidate.exists()) {
            return candidate;
        }
        base = base.parent_path();
    }
    return neforce::path{"tests/resource/test-server.crt"};
}();
static neforce::path server_key = []() -> neforce::path {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const neforce::path external{"D:/OpenSSL/server.key"};
#else
    const neforce::path external{"/home/huenqi/server.key"};
#endif
    if (external.exists()) {
        return external;
    }
    neforce::path base = neforce::path::current_path();
    for (int depth = 0; depth < 5; ++depth) {
        const neforce::path candidate = base / "tests/resource/test-server.key";
        if (candidate.exists()) {
            return candidate;
        }
        base = base.parent_path();
    }
    return neforce::path{"tests/resource/test-server.key"};
}();

#endif // NEFORCE_TESTS_INTEGRATION_UTILS_HPP__
