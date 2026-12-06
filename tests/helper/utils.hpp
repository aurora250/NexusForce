#ifndef NEFORCE_TESTS_INTEGRATION_UTILS_HPP__
#define NEFORCE_TESTS_INTEGRATION_UTILS_HPP__
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/system/process.hpp>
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

inline bool has_root() noexcept {
    using namespace neforce;

#ifdef NEFORCE_PLATFORM_POSIX
    return process::privilege_level::privileged == process::current_privilege_level();
#else
    return true;
#endif
}

#ifdef NEFORCE_PLATFORM_WINDOWS
static neforce::path server_cert{"D:/OpenSSL/server.crt"};
static neforce::path server_key{"D:/OpenSSL/server.key"};
#else
static neforce::path server_cert{"/home/huenqi/server.crt"};
static neforce::path server_key{"/home/huenqi/server.key"};
#endif

#endif // NEFORCE_TESTS_INTEGRATION_UTILS_HPP__
