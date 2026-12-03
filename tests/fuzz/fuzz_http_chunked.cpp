#include <cstdint>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/network/util/ip_address.hpp>

namespace {
    using namespace neforce;
    using namespace neforce::http;

    struct chunked_server_state {
        reactor ctx;
        http_server server{ports(0u), ctx, 2};
        bool started{false};

        chunked_server_state() {
            server.body_read_timeout = milliseconds(500);
            server.max_server_body_size = 1_MB;
            server.router().post("/chunked", [](http_request& request, http_response& response) {
                response.status = http_status::ok;
                response.status_message = "OK";
                response.body = request.body;
            });
            started = server.start();
        }

        ~chunked_server_state() {
            if (started) {
                server.stop();
            }
        }
    };

    chunked_server_state& state() {
        static chunked_server_state instance;
        return instance;
    }

    void drain(tcp_socket& socket) {
        char buffer[4096];
        while (socket.receive(memory_view<char>{buffer, sizeof(buffer)}) > 0) {
        }
    }
} // namespace


NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 64u * 1024u) {
        return 0;
    }

    auto& server = state();
    if (!server.started) {
        return 0;
    }

    try {
        tcp_socket client;
        client.open(ip_family::inet4);
        client.set_receive_timeout(milliseconds(1000));
        if (!client.connect(ip_address::loopback(server.server.port()), milliseconds(500))) {
            return 0;
        }

        string request = "POST /chunked HTTP/1.1\r\nHost: fuzz\r\nTransfer-Encoding: chunked\r\n"
                         "Connection: close\r\n\r\n";
        request.append(reinterpret_cast<const char*>(data), size);
        client.send_all(memory_view<const char>{request.data(), request.size()});
        client.shutdown_send();
        drain(client);
    } catch (...) {
    }

    return 0;
}
