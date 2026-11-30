#include <gtest/gtest.h>
#include <cstdio>
#include <fstream>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include "utils.hpp"

using namespace neforce;
using namespace neforce::http;

namespace {
    ports allocate_loopback_port() {
        tcp_acceptor probe;
        probe.open(ip_address::loopback());
        ports port(0u);
        const auto endpoint = probe.local_endpoint();
        if (endpoint.has_value()) {
            port = endpoint->port();
        }
        probe.close();
        return port;
    }

    struct captured_process {
        int exit_code{-1};
        string output;
        string error;
    };

    captured_process run_capture(const string& executable, const vector<string>& args, int timeout_ms = 15000) {
        process child;
        child.set_capture_stdout(true).set_capture_stderr(true);
        child.start(executable, args);
        const int rc = child.wait(timeout_ms);
        captured_process result;
        result.exit_code = rc;
        result.output = child.stdout_output();
        result.error = child.stderr_output();
        return result;
    }

    string python_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "python";
#else
        return "python3";
#endif
    }
} // namespace

class HttpProcessInteropTest : public ::testing::Test {
protected:
    reactor ctx_;
};

TEST_F(HttpProcessInteropTest, CurlClientAgainstNeForceServer) {
    const ports port = allocate_loopback_port();
    http_server server(port, ctx_, 2);
    server.router().use(make_unique<cors_filter>("*"));
    server.router().get("/get", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.status_message = "OK";
        res.set_header("X-Interop", "curl");
        res.body = "hello-from-nexusforce";
    });
    server.router().post("/echo", [](http_request& request, http_response& res) {
        res.status = http_status::ok;
        res.status_message = "OK";
        res.body = request.body;
    });
    server.router().get("/chunked", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.status_message = "OK";
        res.chunked_encoding = true;
        res.body = "chunked-body";
    });
    ASSERT_TRUE(server.start());

    const string base = "http://127.0.0.1:" + to_string(port.value());
    const auto get_result = run_capture("curl", {"-sS", "-D", "-", "-o", "-", base + "/get"});
    ASSERT_EQ(get_result.exit_code, 0);
    EXPECT_TRUE(get_result.output.contains("HTTP/1.1 200 OK"));
    EXPECT_TRUE(get_result.output.contains("Date: "));
    EXPECT_TRUE(get_result.output.contains("X-Interop: curl"));
    EXPECT_TRUE(get_result.output.contains("hello-from-nexusforce"));

    const auto post_result = run_capture(
            "curl", {"-sS", "-D", "-", "-o", "-", "-X", "POST", "--data-binary", "payload", base + "/echo"});
    ASSERT_EQ(post_result.exit_code, 0);
    EXPECT_TRUE(post_result.output.contains(" 200 "));
    EXPECT_TRUE(post_result.output.ends_with("payload"));

    const auto head_result = run_capture("curl", {"-sS", "-I", base + "/get"});
    ASSERT_EQ(head_result.exit_code, 0);
    EXPECT_TRUE(head_result.output.contains(" 200 "));
    EXPECT_FALSE(head_result.output.contains("hello-from-nexusforce"));

    const auto method_result = run_capture("curl", {"-sS", "-D", "-", "-o", "-", "-X", "DELETE", base + "/get"});
    ASSERT_EQ(method_result.exit_code, 0);
    EXPECT_TRUE(method_result.output.contains(" 405 "));
    EXPECT_TRUE(method_result.output.contains("Allow: GET, HEAD"));

    const auto cors_result =
            run_capture("curl", {"-sS", "-D", "-", "-o", "-", "-X", "OPTIONS", "-H", "Origin: https://example.com",
                                 "-H", "Access-Control-Request-Method: GET", base + "/get"});
    ASSERT_EQ(cors_result.exit_code, 0);
    EXPECT_TRUE(cors_result.output.contains(" 204 "));
    EXPECT_TRUE(cors_result.output.contains("Access-Control-Allow-Origin: https://example.com"));

    const auto chunked_result = run_capture("curl", {"-sS", "-D", "-", "-o", "-", base + "/chunked"});
    ASSERT_EQ(chunked_result.exit_code, 0);
    EXPECT_TRUE(chunked_result.output.contains("Transfer-Encoding: chunked"));
    EXPECT_TRUE(chunked_result.output.contains("chunked-body"));

    server.stop();
}

TEST_F(HttpProcessInteropTest, NeForceClientAgainstPythonServer) {
    const ports port = allocate_loopback_port();
    const string script = R"PY(
import socket, sys
port = int(sys.argv[1])
server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(('127.0.0.1', port))
server.listen(1)
conn, _ = server.accept()
data = b''
while b'\r\n\r\n' not in data:
    chunk = conn.recv(4096)
    if not chunk:
        break
    data += chunk
conn.sendall(b'HTTP/1.1 200 OK\r\nContent-Length: 11\r\nConnection: close\r\n\r\npython-ok!!')
conn.close()
server.close()
)PY";

    process server_process;
    server_process.set_capture_stdout(true).set_capture_stderr(true);
    try {
        server_process.start(python_executable(), {"-u", "-c", script, to_string(port.value())});
    } catch (const exception& e) {
        GTEST_SKIP();
    }
    this_thread::sleep_for(milliseconds(500));

    http_client client(ctx_);
    const auto response = client.get("http://127.0.0.1:" + to_string(port.value()) + "/");
    EXPECT_TRUE(response.is_success());
    EXPECT_EQ(response.body, "python-ok!!");
    EXPECT_EQ(response.status, http_status::ok);
    client.close();

    const int rc = server_process.wait(10000);
    EXPECT_EQ(rc, 0);
}

TEST_F(HttpProcessInteropTest, CurlThroughNeForceConnectToExternalTlsServer) {
    const string cert = SERVER_CERT;
    const string key = SERVER_KEY;
    if (!path(cert).exists() || !path(key).exists()) {
        GTEST_SKIP();
    }

    const ports name_port = allocate_loopback_port();
    const string ready_file = path::current_path().str() + "/http_tls_ready_" + to_string(name_port.value()) + ".tmp";
    const string script = R"PY(
import socket, ssl, sys
cert, key, ready_file = sys.argv[1], sys.argv[2], sys.argv[3]
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)
server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(('127.0.0.1', 0))
server.listen(1)
open(ready_file, 'w').write(str(server.getsockname()[1]))
conn, _ = server.accept()
tls = context.wrap_socket(conn, server_side=True)
data = b''
while b'\r\n\r\n' not in data:
    chunk = tls.recv(4096)
    if not chunk:
        break
    data += chunk
tls.sendall(b'HTTP/1.1 200 OK\r\nContent-Length: 12\r\nConnection: close\r\n\r\ntls-proxy-ok')
tls.close()
server.close()
)PY";

    process tls_process;
    tls_process.set_capture_stdout(true).set_capture_stderr(true);
    try {
        tls_process.set_work_dir(path::current_path())
                .start(python_executable(), {"-u", "-c", script, cert, key, ready_file});
    } catch (const exception&) {
        GTEST_SKIP();
    }
    for (int attempt = 0; attempt < 150 && !path(ready_file).exists(); ++attempt) {
        this_thread::sleep_for(milliseconds(100));
    }
    if (!path(ready_file).exists()) {
        tls_process.terminate();
        GTEST_SKIP();
    }
    int tls_port_number = 0;
    {
        std::ifstream ready_stream(std::string(ready_file.data(), ready_file.size()));
        ready_stream >> tls_port_number;
    }
    if (tls_port_number <= 0 || tls_port_number > 65535) {
        tls_process.terminate();
        ::remove(ready_file.data());
        GTEST_SKIP();
    }
    const ports tls_port(static_cast<uint16_t>(tls_port_number));
    ports proxy_port = allocate_loopback_port();
    while (proxy_port == tls_port) {
        proxy_port = allocate_loopback_port();
    }

    http_server proxy(proxy_port, ctx_, 1);
    proxy.enable_connect = true;
    proxy.connect_allowlist = {"127.0.0.1:" + to_string(tls_port.value())};
    ASSERT_TRUE(proxy.start());

    const string proxy_url = "http://127.0.0.1:" + to_string(proxy_port.value());
    const string target_url = "https://127.0.0.1:" + to_string(tls_port.value()) + "/";
    const auto result = run_capture("curl", {"-sS", "-k", "-x", proxy_url, target_url});
    EXPECT_EQ(result.exit_code, 0);
    EXPECT_EQ(result.output, "tls-proxy-ok");

    proxy.stop();
    EXPECT_EQ(tls_process.wait(10000), 0);
    ::remove(ready_file.data());
}

TEST_F(HttpProcessInteropTest, NeForceClientTlsInTlsThroughExternalConnectProxy) {
    const string cert = SERVER_CERT;
    const string key = SERVER_KEY;
    if (!path(cert).exists() || !path(key).exists()) {
        GTEST_SKIP();
    }

    const ports tls_port = allocate_loopback_port();
    ports proxy_port = allocate_loopback_port();
    while (proxy_port == tls_port) {
        proxy_port = allocate_loopback_port();
    }
    const string ready_file =
            path::current_path().str() + "/http_proxy_ready_" + to_string(proxy_port.value()) + ".tmp";

    const string script = R"PY(
import select, socket, ssl, sys, threading
cert, key, tls_port, proxy_port, ready_file = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)

def tls_server():
    server = socket.socket()
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(('127.0.0.1', tls_port))
    server.listen(1)
    conn, _ = server.accept()
    tls = context.wrap_socket(conn, server_side=True)
    data = b''
    while b'\r\n\r\n' not in data:
        chunk = tls.recv(4096)
        if not chunk:
            break
        data += chunk
    tls.sendall(b'HTTP/1.1 200 OK\r\nContent-Length: 12\r\nConnection: close\r\n\r\ntls-proxy-ok')
    tls.close()
    server.close()

threading.Thread(target=tls_server, daemon=True).start()
proxy = socket.socket()
proxy.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
proxy.bind(('127.0.0.1', proxy_port))
proxy.listen(1)
open(ready_file, 'w').write('ready')
client, _ = proxy.accept()
data = b''
while b'\r\n\r\n' not in data:
    chunk = client.recv(4096)
    if not chunk:
        break
    data += chunk
upstream = socket.create_connection(('127.0.0.1', tls_port))
client.sendall(b'HTTP/1.1 200 Connection Established\r\n\r\n')
sockets = [client, upstream]
while sockets:
    readable, _, _ = select.select(sockets, [], [], 5)
    if not readable:
        break
    for src in readable:
        chunk = src.recv(4096)
        if not chunk:
            sockets.remove(src)
            try:
                dst = upstream if src is client else client
                dst.shutdown(socket.SHUT_WR)
            except OSError:
                pass
            continue
        (upstream if src is client else client).sendall(chunk)
client.close()
upstream.close()
proxy.close()
)PY";

    process proxy_process;
    proxy_process.set_capture_stdout(true).set_capture_stderr(true);
    try {
        proxy_process.set_work_dir(path::current_path())
                .start(python_executable(), {"-u", "-c", script, cert, key, to_string(tls_port.value()),
                                             to_string(proxy_port.value()), ready_file});
    } catch (const exception&) {
        GTEST_SKIP();
    }
    for (int attempt = 0; attempt < 150 && !path(ready_file).exists(); ++attempt) {
        this_thread::sleep_for(milliseconds(100));
    }
    if (!path(ready_file).exists()) {
        proxy_process.terminate();
        GTEST_SKIP();
    }

    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.proxy_host = "127.0.0.1";
    cfg.proxy_port = proxy_port;
    http_client client(ctx_, cfg);
    const auto response = client.get("https://127.0.0.1:" + to_string(tls_port.value()) + "/");
    EXPECT_TRUE(response.is_success());
    EXPECT_EQ(response.body, "tls-proxy-ok");
    client.close();

    EXPECT_EQ(proxy_process.wait(10000), 0);
    ::remove(ready_file.data());
}
