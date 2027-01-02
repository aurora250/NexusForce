#ifndef NEXUSFORCE_TESTS_FUZZ_TLS_TRANSPORT_HPP__
#define NEXUSFORCE_TESTS_FUZZ_TLS_TRANSPORT_HPP__
#include "fuzz_support.hpp"
#include "../../src/network/ssl/dtls13_record.hpp"
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/time/duration.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <cstdio>
#include <cstdlib>
#if !defined(NEFORCE_PLATFORM_WINDOWS)
#    include <sys/socket.h>
#    include <unistd.h>
#endif
namespace neforce_fuzz {
    using namespace neforce;

#if !defined(NEFORCE_PLATFORM_WINDOWS)
    inline ssl_context* tls_server_context() {
        static ssl_context context(ssl_method::tls_server);
        static const bool ready = [&]() {
            try {
                if (!context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
                    return false;
                }
                context.enable_session_reuse(false);
                return true;
            } catch (...) {
                return false;
            }
        }();
        if (!ready) {
            std::fprintf(stderr, "fuzz_tls: failed to initialize the server context\n");
            std::abort();
        }
        return &context;
    }

    inline ssl_context* tls_client_context() {
        static ssl_context context(ssl_method::tls_client);
        static const bool ready = [&]() {
            try {
                context.set_verify_mode(ssl_verify::none);
                context.enable_session_reuse(false);
                return true;
            } catch (...) {
                return false;
            }
        }();
        if (!ready) {
            std::fprintf(stderr, "fuzz_tls: failed to initialize the client context\n");
            std::abort();
        }
        return &context;
    }

    inline ssl_context* dtls_server_context_12() {
        static ssl_context context(ssl_method::dtls_server);
        static const bool ready = [&]() {
            try {
                if (!context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
                    return false;
                }
                context.set_max_version(tls_version::tls_1_2);
                context.enable_session_reuse(false);
                return true;
            } catch (...) {
                return false;
            }
        }();
        if (!ready) {
            std::fprintf(stderr, "fuzz_tls: failed to initialize the DTLS 1.2 server context\n");
            std::abort();
        }
        return &context;
    }

    inline ssl_context* dtls_server_context_13() {
        static ssl_context context(ssl_method::dtls_server);
        static const bool ready = [&]() {
            try {
                if (!context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
                    return false;
                }
                context.set_max_version(tls_version::tls_1_3);
                context.set_min_version(tls_version::tls_1_3);
                context.enable_session_reuse(false);
                return true;
            } catch (...) {
                return false;
            }
        }();
        if (!ready) {
            std::fprintf(stderr, "fuzz_tls: failed to initialize the DTLS 1.3 server context\n");
            std::abort();
        }
        return &context;
    }

    inline ssl_context* dtls_client_context_12() {
        static ssl_context context(ssl_method::dtls_client);
        static const bool ready = [&]() {
            try {
                context.set_verify_mode(ssl_verify::none);
                context.set_max_version(tls_version::tls_1_2);
                context.enable_session_reuse(false);
                return true;
            } catch (...) {
                return false;
            }
        }();
        if (!ready) {
            std::fprintf(stderr, "fuzz_tls: failed to initialize the DTLS 1.2 client context\n");
            std::abort();
        }
        return &context;
    }

    inline ssl_context* dtls_client_context_13() {
        static ssl_context context(ssl_method::dtls_client);
        static const bool ready = [&]() {
            try {
                context.set_verify_mode(ssl_verify::none);
                context.set_max_version(tls_version::tls_1_3);
                context.set_min_version(tls_version::tls_1_3);
                context.enable_session_reuse(false);
                return true;
            } catch (...) {
                return false;
            }
        }();
        if (!ready) {
            std::fprintf(stderr, "fuzz_tls: failed to initialize the DTLS 1.3 client context\n");
            std::abort();
        }
        return &context;
    }

    struct socket_pair {
        int fds[2]{-1, -1};

        socket_pair() = default;
        socket_pair(const socket_pair&) = delete;
        socket_pair& operator=(const socket_pair&) = delete;

        ~socket_pair() { close(); }

        bool open(const int type) noexcept {
            int pair[2] = {-1, -1};
            if (::socketpair(AF_UNIX, type, 0, pair) != 0) {
                return false;
            }
            fds[0] = pair[0];
            fds[1] = pair[1];
            return true;
        }

        void close() noexcept {
            for (int& fd: fds) {
                if (fd >= 0) {
                    ::close(fd);
                    fd = -1;
                }
            }
        }
    };

    inline bool write_stream(const int fd, const byte_t* data, const size_t size) noexcept {
        size_t written = 0;
        while (written < size) {
            const ssize_t count = ::write(fd, data + written, size - written);
            if (count <= 0) {
                return false;
            }
            written += static_cast<size_t>(count);
        }
        return true;
    }

    inline bool send_datagram(const int fd, const byte_t* data, const size_t size) noexcept {
        return ::send(fd, data, size, 0) == static_cast<ssize_t>(size);
    }

    inline void tls_stream_exchange(ssl_context& context, const bool server, const byte_t* data, const size_t size) {
        socket_pair pair;
        if (!pair.open(SOCK_STREAM)) {
            return;
        }
        if (!write_stream(pair.fds[1], data, size)) {
            return;
        }
        (void) ::shutdown(pair.fds[1], SHUT_WR);
        try {
            ssl_stream stream(context);
            stream.set_fd(pair.fds[0]);
            stream.set_io_deadline(steady_clock::now() + milliseconds(250));
            if (server) {
                stream.accept();
            } else {
                stream.set_peer_identity("localhost");
                stream.set_sni_hostname("localhost");
                (void) stream.connect();
            }
        } catch (...) {
        }
    }

    inline byte_vector dtls12_terminator() {
        byte_vector terminator;
        const byte_t value[] = {22, 0x03, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        terminator.assign(value, value + sizeof(value));
        return terminator;
    }

    inline byte_vector dtls13_terminator() {
        byte_vector fragment(12, 0);
        fragment[0] = 1;
        fragment[9] = 0;
        fragment[10] = 0;
        fragment[11] = 1;
        return dtls13_seal_plaintext(tls_content_type::handshake, 0, 0, fragment.view());
    }

    inline void dtls_handshake_exchange(ssl_context& context, const bool server, const vector<byte_vector>& datagrams,
                                        const bool tls13) {
        socket_pair pair;
        if (!pair.open(SOCK_DGRAM)) {
            return;
        }
        for (const byte_vector& datagram: datagrams) {
            if (!send_datagram(pair.fds[1], datagram.data(), datagram.size())) {
                return;
            }
        }
        const byte_vector terminator = tls13 ? dtls13_terminator() : dtls12_terminator();
        if (!send_datagram(pair.fds[1], terminator.data(), terminator.size())) {
            return;
        }
        try {
            ssl_stream stream(context);
            stream.set_fd(pair.fds[0]);
            if (server) {
                stream.accept();
            } else {
                stream.set_peer_identity("localhost");
                stream.set_sni_hostname("localhost");
                (void) stream.connect();
            }
        } catch (...) {
        }
    }
#endif
} // namespace neforce_fuzz
#endif // NEXUSFORCE_TESTS_FUZZ_TLS_TRANSPORT_HPP__
