#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/http/http_compress.hpp>

using namespace neforce;
using namespace neforce::http;

int main() {
    http3_client_response response;
    response.headers["content-type"].push_back("text/plain");
    if (response.header("content-type") != "text/plain") {
        return 1;
    }
#if defined(NEFORCE_SUPPORT_BROTLI) && defined(NEFORCE_SUPPORT_ZLIB)
    compress_filter filter;
    http_request request;
    request.set_header("Accept-Encoding", "br");
    http_response compressible;
    compressible.status = http_status::ok;
    compressible.set_content_type("text/plain");
    compressible.body = string(2048, 'a');
    filter.post_filter(request, compressible);
    if (compressible.header("Content-Encoding") != "br" || compressible.body.size() >= 2048) {
        return 1;
    }
#endif
    return 0;
}
