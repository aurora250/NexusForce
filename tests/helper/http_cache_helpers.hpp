#ifndef NEFORCE_TESTS_HELPER_HTTP_CACHE_HELPERS_HPP__
#define NEFORCE_TESTS_HELPER_HTTP_CACHE_HELPERS_HPP__
#include <NeForce/network/http/http_cache.hpp>
#include <gtest/gtest.h>
namespace neforce::test {
    inline void store_cached(http::cache_filter& filter, http::http_request& request, const string& body,
                             const string& cache_control = "max-age=60") {
        http::http_response response;
        response.status = http::http_status::ok;
        response.status_message = "OK";
        response.body = body;
        response.set_header(http::http_key::Cache_Control(), cache_control);
        EXPECT_TRUE(filter.pre_filter(request, response));
        filter.post_filter(request, response);
    }
} // namespace neforce::test
#endif // NEFORCE_TESTS_HELPER_HTTP_CACHE_HELPERS_HPP__
