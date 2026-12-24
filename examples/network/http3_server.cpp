/**
 * @example http3_server.cpp
 * @brief HTTP/3 over QUIC 服务器示例
 *
 * 演示如何在同一台主机上同时开启 TCP HTTP/1.1 + HTTP/2 监听与 UDP HTTP/3 监听：
 * - `http_server::enable_http3()` 配置证书、私钥与 UDP 端口
 * - ALPN 固定为 `h3`
 * - 与 TCP 路由共享同一个 `http_router`
 *
 * 运行：
 * @code
 * NexusForceHttp3ServerExample tests/resource/test-server.crt tests/resource/test-server.key 8443
 * @endcode
 *
 * @note 第四个参数可传入客户端 CA 文件启用 HTTP/3 双向证书认证，仅作用于 QUIC 监听
 */
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/network/http/http_server.hpp>
using namespace neforce;
using namespace neforce::http;

int main(const int argc, char** argv) {
    const path cert = argc > 1 ? path(argv[1]) : path("tests/resource/test-server.crt");
    const path key = argc > 2 ? path(argv[2]) : path("tests/resource/test-server.key");
    const ports h3_port = argc > 3 ? ports{uinteger16::parse(argv[3]).value()} : ports{8443};

    reactor context;
    http_server server(ports(8080u), context);
    server.router().get("/", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_content_type("text/plain");
        response.body = "hello over HTTP/1.1, HTTP/2 or HTTP/3";
    });

    http_server::http3_server_config h3;
    h3.port = h3_port;
    h3.certificate_pem = file(cert).read();
    h3.private_key_pem = file(key).read();
    if (argc > 4) {
        auto trust = make_shared<x509_store>();
        if (!trust->load_file(path(argv[4]))) {
            println("failed to load the HTTP/3 client trust store");
            return 1;
        }
        h3.verify_client = true;
        h3.client_trust_store = move(trust);
    }
    if (!server.enable_http3(h3)) {
        println("failed to enable HTTP/3 on UDP port ", h3_port);
        return 1;
    }
    if (!server.start()) {
        println("failed to start TCP listener on 8080");
        return 1;
    }

    thread io_thread([&context] { context.run(); });
    println("HTTP/1.1 + HTTP/2: http://127.0.0.1:8080/");
    println("HTTP/3:          quic://127.0.0.1:", server.http3_port().value(), "/");
    while (server.is_running()) {
        this_thread::sleep_for(milliseconds{500});
    }
    server.stop();
    return 0;
}
