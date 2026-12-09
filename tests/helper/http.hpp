#ifndef NEFORCE_TESTS_HTTP_HELPER_HPP__
#define NEFORCE_TESTS_HTTP_HELPER_HPP__
#include <NeForce/network/http/http_cache.hpp>
#include <NeForce/network/http/http_constants.hpp>
#include <NeForce/network/http/http_server_message.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <gtest/gtest.h>
#include <helper/bytes.hpp>
namespace test {
    using namespace neforce;
    using namespace neforce::http;

    inline http_request make_request(const http_method& method, const string& path, const string& query = {}) {
        http_request request;
        request.method = method;
        request.path = path;
        request.query = query;
        request.remote_address = "127.0.0.1";
        return request;
    }

    inline void raw_send(tcp_socket& sock, const string_view data) {
        sock.send_all(memory_view<const char>(data.data(), data.size()));
    }

    inline void raw_send(tcp_socket& sock, const byte_vector& data) {
        sock.send_all(memory_view<const char>(reinterpret_cast<const char*>(data.data()), data.size()));
    }
} // namespace test
#endif // NEFORCE_TESTS_HTTP_HELPER_HPP__
