#ifndef NEFORCE_SRC_NETWORK_HTTP_HTTP3_CALLBACK_HPP__
#define NEFORCE_SRC_NETWORK_HTTP_HTTP3_CALLBACK_HPP__
#include <NeForce/network/http/http_server.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__
NEFORCE_BEGIN_INNER__

bool in_http3_request_callback() noexcept;

class http3_request_callback_scope {
    const http_server* previous_;

public:
    explicit http3_request_callback_scope(const http_server* server) noexcept;
    ~http3_request_callback_scope();

    http3_request_callback_scope(const http3_request_callback_scope&) = delete;
    http3_request_callback_scope& operator=(const http3_request_callback_scope&) = delete;
};

bool in_http3_request_callback(const http_server* server) noexcept;

NEFORCE_END_INNER__
NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif
