#include <NeForce/core/async/future/future.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/network/http/grpc/grpc.hpp>
#include <NeForce/network/http/websocket/websocket.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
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
    vector<string> python_script_arguments(const string& script, const vector<string>& args) {
        const string code = "import base64;exec(base64.b64decode('" + base64_encode(script.view()) + "'))";
        vector<string> full_args = {"-u", "-c", code};
        for (const auto& arg: args) {
            full_args.push_back(arg);
        }
        return full_args;
    }

    captured_process run_python_script(const string& script, const vector<string>& args, const int timeout_ms = 15000) {
        return run_capture(python_executable(), python_script_arguments(script, args), timeout_ms);
    }

    captured_process run_python_script_retry(const string& script, const vector<string>& args,
                                             const int timeout_ms = 15000, const int attempts = 2) {
        captured_process result;
        for (int attempt = 0; attempt < attempts; ++attempt) {
            result = run_python_script(script, args, timeout_ms);
            if (result.exit_code == 0) {
                break;
            }
            this_thread::sleep_for(milliseconds(100));
        }
        return result;
    }
    path find_executable(const string& env_name, const string& name) {
        const string configured = environment::get(env_name);
        if (!configured.empty()) {
            const path candidate{configured};
            if (candidate.exists() && !candidate.is_directory()) {
                return candidate;
            }
        }

        vector<string> names{name};
#ifdef NEFORCE_PLATFORM_WINDOWS
        names.push_back(name + ".exe");
        names.push_back(name + ".cmd");
        names.push_back(name + ".bat");
#endif
        for (const auto& directory: environment::path_list()) {
            if (directory.empty()) {
                continue;
            }
            for (const auto& candidate_name: names) {
                const path candidate = path{directory} / candidate_name.view();
                if (candidate.exists() && !candidate.is_directory()) {
                    return candidate;
                }
            }
        }
        return {};
    }

    bool tool_responds(const path& tool, const vector<string>& args, const string& marker) {
        try {
            const captured_process result = run_capture(tool.str(), args, 15000);
            return (result.output + result.error).contains(marker);
        } catch (const exception&) {
            return false;
        }
    }

    struct tls_credentials {
        path certificate;
        path private_key;

        NEFORCE_NODISCARD bool available() const { return certificate.exists() && private_key.exists(); }
    };

    tls_credentials resolve_tls_credentials() {
        if (server_cert.exists() && server_key.exists()) {
            return {server_cert, server_key};
        }
        const vector<path> roots = {path::current_path(), path::current_path() / "..", path::current_path() / "../.."};
        for (const auto& root: roots) {
            const path certificate = root / "tests/resource/test-server.crt";
            const path private_key = root / "tests/resource/test-server.key";
            if (certificate.exists() && private_key.exists()) {
                return {certificate, private_key};
            }
        }
        return {};
    }

    size_t count_occurrences(const string& text, string_view needle) {
        size_t count = 0;
        size_t offset = 0;
        while ((offset = text.find(needle, offset)) != string::npos) {
            ++count;
            offset += needle.size();
        }
        return count;
    }

    struct temporary_directory {
        path directory;

        ~temporary_directory() {
            if (!directory.str().empty()) {
                filesystem::remove_all(directory);
            }
        }
    };
} // namespace


class HttpProcessInteropTest : public ::testing::Test {
protected:
    reactor ctx_;
};

TEST_F(HttpProcessInteropTest, H2SpecTlsConformance) {
    const path h2spec = find_executable("H2SPEC", "h2spec");
    if (h2spec.empty()) {
        GTEST_SKIP() << "h2spec not found: add it to PATH or set H2SPEC to the executable path";
    }
    if (!tool_responds(h2spec, {"--version"}, "Version:")) {
        GTEST_SKIP() << "h2spec at " << h2spec.str().data() << " is not runnable";
    }
    const tls_credentials credentials = resolve_tls_credentials();
    if (!credentials.available()) {
        GTEST_SKIP() << "TLS certificate is not available; see docs/http-external-suites.md";
    }

    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(credentials.certificate, credentials.private_key));
    reactor server_ioc;
    http_server server(ports(0u), server_ioc, move(server_ctx), 2);
    server.router().get("/", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.status_message = "OK";
        res.body = "h2spec";
    });
    ASSERT_TRUE(server.start());

    captured_process result;
    try {
        for (int attempt = 0; attempt < 3; ++attempt) {
            result = run_capture(h2spec.str(),
                                 {"-t", "-k", "-h", "127.0.0.1", "-p", to_string(server.port().value()), "-o", "2"},
                                 180000);
            if (result.exit_code == 0) {
                break;
            }
            this_thread::sleep_for(milliseconds(200));
        }
    } catch (const exception& e) {
        server.stop();
        GTEST_SKIP() << "failed to execute h2spec: " << e.what();
    }
    server.stop();
    EXPECT_EQ(result.exit_code, 0) << "h2spec report:\n" << result.output.data() << "\n" << result.error.data();
}

TEST_F(HttpProcessInteropTest, H3SpecConformance) {
    const path h3spec = find_executable("H3SPEC", "h3spec");
    if (h3spec.empty()) {
        GTEST_SKIP() << "h3spec not found: add it to PATH or set H3SPEC to the executable path";
    }
    if (!tool_responds(h3spec, {"--help"}, "Usage:")) {
        GTEST_SKIP() << "h3spec at " << h3spec.str().data() << " is not runnable";
    }
    const tls_credentials credentials = resolve_tls_credentials();
    if (!credentials.available()) {
        GTEST_SKIP() << "TLS certificate is not available; see docs/http-external-suites.md";
    }

    reactor server_ioc;
    http_server server(ports(0u), server_ioc, 2);
    http_server::http3_server_config configuration;
    configuration.certificate_pem = file(credentials.certificate, false, file_access::read).read();
    configuration.private_key_pem = file(credentials.private_key, false, file_access::read).read();
    server.router().get("/", [](http_request&, http_response& res) { res.body = "h3spec"; });
    try {
        ASSERT_TRUE(server.enable_http3(move(configuration)));
    } catch (const exception& e) {
        FAIL() << "enable_http3 failed: " << e.what();
    }
    ASSERT_TRUE(server.start());

    captured_process result;
    try {
        result = run_capture(h3spec.str(), {"-n", "-t", "2000", "127.0.0.1", to_string(server.http3_port().value())},
                             180000);
    } catch (const exception& e) {
        server.stop();
        GTEST_SKIP() << "failed to execute h3spec: " << e.what();
    }
    server.stop();
    EXPECT_EQ(result.exit_code, 0) << "h3spec report:\n" << result.output.data() << "\n" << result.error.data();
}

TEST_F(HttpProcessInteropTest, Nghttp2TlsClientConformance) {
    path tool;
    vector<string> prefix;
    const path wsl = find_executable("WSL", "wsl");
    if (!wsl.empty()) {
        captured_process probe;
        try {
            probe = run_capture(wsl.str(), {"-d", "Ubuntu", "-e", "sh", "-c", "command -v nghttp"}, 15000);
        } catch (const exception&) {
            GTEST_SKIP() << "wsl is not runnable";
        }
        if (probe.exit_code != 0) {
            GTEST_SKIP() << "nghttp not found inside WSL Ubuntu (install nghttp2-client)";
        }
        tool = wsl;
        prefix = {"-d", "Ubuntu", "-e", "nghttp"};
    } else {
        tool = find_executable("NGHTTP2", "nghttp");
        if (tool.empty()) {
            GTEST_SKIP() << "nghttp not found: install nghttp2-client or set NGHTTP2";
        }
        if (!tool_responds(tool, {"--version"}, "nghttp2/")) {
            GTEST_SKIP() << "nghttp at " << tool.str().data() << " is not runnable";
        }
    }

    const tls_credentials credentials = resolve_tls_credentials();
    if (!credentials.available()) {
        GTEST_SKIP() << "TLS certificate is not available; see docs/http-external-suites.md";
    }

    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(credentials.certificate, credentials.private_key));
    reactor server_ioc;
    http_server server(ports(0u), server_ioc, move(server_ctx), 2);
    server.router().get("/nghttp2", [](http_request&, http_response& res) {
        res.set_content_type("text/plain");
        res.body = "nghttp2-ok";
    });
    ASSERT_TRUE(server.start());

    captured_process result;
    try {
        const string url = "https://127.0.0.1:" + to_string(server.port().value()) + "/nghttp2";
        vector<string> args = prefix;
        args.push_back("-nv");
        args.push_back("-y");
        args.push_back(url);
        result = run_capture(tool.str(), args, 60000);
    } catch (const exception&) {
        server.stop();
        GTEST_SKIP();
    }
    eprintln("NGHTTP2-OUT:", result.output, "\nNGHTTP2-ERR:", result.error);
    EXPECT_EQ(result.exit_code, 0) << result.error.data();
    EXPECT_TRUE(result.output.contains(":status: 200"));
    EXPECT_TRUE(result.output.contains("recv DATA frame"));
    server.stop();
}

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
    this_thread::sleep_for(milliseconds(300));
}

TEST_F(HttpProcessInteropTest, CurlHttp2TlsClientAgainstNeForceServer) {
    const tls_credentials credentials = resolve_tls_credentials();
    if (!credentials.available()) {
        GTEST_SKIP() << "TLS certificate is not available; see docs/http-external-suites.md";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(credentials.certificate, credentials.private_key));
    reactor server_ioc;
    http_server server(ports(0u), server_ioc, move(server_ctx), 2);
    server.router().get("/curl-h2", [](http_request&, http_response& res) {
        res.status = http_status::ok;
        res.status_message = "OK";
        res.body = "curl-h2-ok";
    });
    ASSERT_TRUE(server.start());

    const string url = "https://127.0.0.1:" + to_string(server.port().value()) + "/curl-h2";
    const auto result = run_capture("curl", {"-sS", "--http2", "-k", "-D", "-", "-o", "-", url}, 30000);
    server.stop();
    if (result.output.contains("does not support") || result.error.contains("does not support") ||
        result.output.contains("unrecognized option") || result.error.contains("unrecognized option")) {
        GTEST_SKIP() << "Installed curl lacks HTTP/2 support: " << result.error.data() << result.output.data();
    }
    ASSERT_EQ(result.exit_code, 0) << result.error.data() << result.output.data();
    EXPECT_TRUE(result.output.contains("HTTP/2 200"));
    EXPECT_TRUE(result.output.contains("curl-h2-ok"));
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
    const path curl = find_executable("CURL", "curl");
    if (curl.empty()) {
        GTEST_SKIP() << "curl not found: add curl to PATH or set CURL to the executable path";
    }
    if (!server_cert.exists() || !server_key.exists()) {
        GTEST_SKIP();
    }

    temporary_directory temporary;
    const path scratch = path(filesystem::temp_directory()) /
                         path("neforce_connect_" + to_string(static_cast<unsigned long>(process::current_id())) + "_" +
                              to_string(allocate_loopback_port().value()));
    ASSERT_TRUE(filesystem::create_directories(scratch));
    temporary.directory = scratch;
    const path ready_file = scratch / "ready";
    const string script = R"PY(
import os, socket, ssl, sys
cert, key, ready_file = sys.argv[1], sys.argv[2], sys.argv[3]
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)
server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(('127.0.0.1', 0))
server.listen(1)
with open(ready_file + '.tmp', 'w') as ready:
    ready.write(str(server.getsockname()[1]))
os.replace(ready_file + '.tmp', ready_file)
conn, _ = server.accept()
conn.settimeout(5)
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
                .start(python_executable(),
                       python_script_arguments(script, {server_cert.str(), server_key.str(), ready_file.str()}));
    } catch (const exception&) {
        FAIL() << "TLS origin did not start: " << tls_process.stderr_output().data();
    }
    for (int attempt = 0; attempt < 150 && !ready_file.exists(); ++attempt) {
        this_thread::sleep_for(milliseconds(100));
    }
    if (!ready_file.exists()) {
        tls_process.terminate();
        GTEST_SKIP();
    }
    int tls_port_number = 0;
    {
        file ready_stream(ready_file);
        tls_port_number = to_int32(ready_stream.read().view());
    }
    if (tls_port_number <= 0 || tls_port_number > 65535) {
        tls_process.terminate();
        FAIL() << "TLS origin published an invalid port: " << tls_process.stderr_output().data();
    }
    const ports tls_port(static_cast<uint16_t>(tls_port_number));
    http_server proxy(ports(0u), ctx_, 1);
    proxy.enable_connect = true;
    proxy.connect_allowlist = {"127.0.0.1:" + to_string(tls_port.value())};
    ASSERT_TRUE(proxy.start());

    const string proxy_url = "http://127.0.0.1:" + to_string(proxy.port().value());
    const string target_url = "https://127.0.0.1:" + to_string(tls_port.value()) + "/";
    const auto result = run_capture(curl.str(), {"-sS", "-k", "--noproxy", "", "-x", proxy_url, target_url});
    EXPECT_EQ(result.exit_code, 0) << result.error.data();
    EXPECT_EQ(result.output, "tls-proxy-ok");

    proxy.stop();
    const int origin_exit = tls_process.wait(10000);
    if (origin_exit == -1) {
        tls_process.terminate();
    }
    EXPECT_EQ(origin_exit, 0) << tls_process.stderr_output().data();
}

TEST_F(HttpProcessInteropTest, NeForceClientPreservesTlsPolicyThroughExternalConnectProxy) {
    const auto cert = path(NEFORCE_TEST_RESOURCE_DIR) / "test-server.crt";
    const auto key = path(NEFORCE_TEST_RESOURCE_DIR) / "test-server.key";
    ASSERT_TRUE(cert.exists());
    ASSERT_TRUE(key.exists());

    const ports tls_port = allocate_loopback_port();
    ports proxy_port = allocate_loopback_port();
    while (proxy_port == tls_port) {
        proxy_port = allocate_loopback_port();
    }

    temporary_directory temporary;
    temporary.directory = path::temp_directory_path() / path("neforce-connect-" + to_string(proxy_port.value()));
    ASSERT_TRUE(filesystem::create_directories(temporary.directory));
    const path ready_file = temporary.directory / "ready";

    const string script = R"PY(
import select, socket, ssl, sys, threading
cert, key, tls_port, proxy_port, ready_file = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)
origin_ready = threading.Event()

def tls_server():
    server = socket.socket()
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(('127.0.0.1', tls_port))
    server.listen(1)
    origin_ready.set()
    conn, _ = server.accept()
    tls = context.wrap_socket(conn, server_side=True)
    assert tls.version() == "TLSv1.2", tls.version()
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
assert origin_ready.wait(5)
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
                .start(python_executable(),
                       python_script_arguments(script, {cert.str(), key.str(), to_string(tls_port.value()),
                                                        to_string(proxy_port.value()), ready_file.str()}));
    } catch (const exception&) {
        GTEST_SKIP();
    }
    for (int attempt = 0; attempt < 50 && !ready_file.exists() && proxy_process.is_running(); ++attempt) {
        this_thread::sleep_for(milliseconds(100));
    }
    if (!ready_file.exists()) {
        if (proxy_process.is_running()) {
            proxy_process.terminate();
        }
        proxy_process.wait(3000);
        FAIL() << proxy_process.stderr_output().data();
    }

    http_client::config cfg;
    cfg.proxy_host = "127.0.0.1";
    cfg.proxy_port = proxy_port;
    ssl_context tls(ssl_method::tls_client);
    ASSERT_TRUE(tls.load_verify_locations(cert));
    tls.set_min_version(tls_version::tls_1_2);
    tls.set_max_version(tls_version::tls_1_2);
    http_client client(ctx_, move(tls), cfg);
    const auto response = client.get("https://127.0.0.1:" + to_string(tls_port.value()) + "/");
    EXPECT_TRUE(response.is_success());
    EXPECT_EQ(response.body, "tls-proxy-ok");
    client.close();

    EXPECT_EQ(proxy_process.wait(10000), 0);
    filesystem::remove(ready_file);
}

class Http3AioquicInteropTest : public HttpProcessInteropTest, public ::testing::WithParamInterface<bool> {};

TEST_F(HttpProcessInteropTest, QuicGoClientVerifiesCertificateAndReusesHttp3Connection) {
    const path client = find_executable("QUICGO_H3", "quic-go-h3");
    if (client.empty()) {
        GTEST_SKIP() << "set QUICGO_H3 to the quic-go HTTP/3 fixture executable";
    }
    const auto cert = path(NEFORCE_TEST_RESOURCE_DIR) / "test-server.crt";
    const auto key = path(NEFORCE_TEST_RESOURCE_DIR) / "test-server.key";
    reactor reactor_context;
    http_server server(ports(0u), reactor_context, 2);
    http_server::http3_server_config configuration;
    configuration.certificate_pem = file(cert).read();
    configuration.private_key_pem = file(key).read();
    server.router().get("/quic-go", [](http_request&, http_response& response) { response.body = "quic-go-ok"; });
    ASSERT_TRUE(server.enable_http3(move(configuration)));
    ASSERT_TRUE(server.start());
    const auto address = "https://127.0.0.1:" + to_string(server.http3_port().value()) + "/quic-go";
    const auto result = run_capture(client.str(), {cert.str(), address, address}, 12000);
    server.stop();
    ASSERT_EQ(result.exit_code, 0) << result.error.data();
    EXPECT_EQ(count_occurrences(result.output, "HTTP/3.0 200 quic-go-ok"), 2u);
}

TEST_P(Http3AioquicInteropTest, AioquicClientAgainstNeForceHttp3Server) {
    if (run_capture(python_executable(), {"-c", "import aioquic"}).exit_code != 0) {
        GTEST_SKIP() << "aioquic is not installed in the Python environment";
    }
    http_server server(ports(0), ctx_, 2);
    server.router().get("/h3", [](http_request&, http_response& response) { response.body = "h3-interop"; });
    const auto fixtures = path(NEFORCE_TEST_RESOURCE_DIR) / "crypto/ecc-dtls";
    const auto client_cert = fixtures / "client-ec.crt";
    const auto client_key = fixtures / "client-ec.key";
    const auto ca = fixtures / "ca.crt";
    http_server::http3_server_config h3;
    h3.certificate_pem = file(fixtures / "server-ec.crt").read();
    h3.private_key_pem = file(fixtures / "server-ec.key").read();
    auto trust = make_shared<x509_store>();
    ASSERT_TRUE(trust->load_file(ca));
    h3.verify_client = GetParam();
    h3.client_trust_store = trust;
    ASSERT_TRUE(server.enable_http3(h3));
    ASSERT_TRUE(server.start());

    const string script = R"PY(
import asyncio
import logging
import ssl
import sys
from aioquic.asyncio import QuicConnectionProtocol, connect
from aioquic.h3.connection import H3_ALPN, H3Connection
from aioquic.h3.events import DataReceived, HeadersReceived
from aioquic.quic.configuration import QuicConfiguration
from aioquic.quic.logger import QuicLogger

class Client(QuicConnectionProtocol):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.http = H3Connection(self._quic)
        self.done = asyncio.Event()
        self.body = bytearray()
        self.status = None

    def quic_event_received(self, event):
        for message in self.http.handle_event(event):
            if isinstance(message, HeadersReceived):
                self.status = dict(message.headers).get(b":status")
            elif isinstance(message, DataReceived):
                self.body.extend(message.data)
            if isinstance(message, (HeadersReceived, DataReceived)) and message.stream_ended:
                self.done.set()

async def exercise_connection(port):
    configuration = QuicConfiguration(is_client=True, alpn_protocols=H3_ALPN, server_name="localhost")
    configuration.verify_mode = ssl.CERT_REQUIRED
    configuration.load_verify_locations(cafile=sys.argv[5])
    if sys.argv[4] == "mtls":
        configuration.load_cert_chain(sys.argv[2], sys.argv[3])
    configuration.quic_logger = QuicLogger()
    try:
        async with connect("127.0.0.1", port, configuration=configuration, create_protocol=Client) as client:
            stream = client._quic.get_next_available_stream_id()
            client.http.send_headers(stream, [
                (b":method", b"GET"), (b":scheme", b"https"), (b":authority", b"localhost"), (b":path", b"/h3")
            ], end_stream=True)
            client.transmit()
            await asyncio.wait_for(client.done.wait(), timeout=5)
            assert client.status == b"200", client.status
            assert client.body == b"h3-interop", client.body
            return client.status, bytes(client.body)
    except (Exception, asyncio.CancelledError):
        for trace in configuration.quic_logger.to_dict()["traces"]:
            for event in trace["events"]:
                if event["name"].split(":")[-1] in ("packet_sent", "packet_received", "packet_dropped"):
                    packet = event["data"]
                    print(event["time"], event["name"], packet.get("header"), packet.get("details"),
                          [frame["frame_type"] for frame in packet.get("frames", [])], file=sys.stderr)
        raise

async def exercise(port):
    results = await asyncio.gather(
        exercise_connection(port),
        exercise_connection(port),
    )
    assert len(results) == 2, results
    for status, body in results:
        assert status == b"200", status
        assert body == b"h3-interop", body

logging.basicConfig(level=logging.WARNING)
asyncio.run(asyncio.wait_for(exercise(int(sys.argv[1])), timeout=12))
)PY";
    const auto result = run_python_script(script,
                                          {to_string(server.http3_port().value()), client_cert.str(), client_key.str(),
                                           GetParam() ? "mtls" : "tls", ca.str()},
                                          30000);
    EXPECT_EQ(result.exit_code, 0) << result.error.data() << result.output.data();
}

INSTANTIATE_TEST_SUITE_P(TlsModes, Http3AioquicInteropTest, ::testing::Bool());

TEST_F(HttpProcessInteropTest, NeForceHttp3ClientStreamsFromAioquicWithRetryAndMutualTls) {
    if (run_capture(python_executable(), {"-c", "import aioquic"}).exit_code != 0) {
        GTEST_SKIP() << "aioquic is not installed in the Python environment";
    }
    const auto fixtures = path(NEFORCE_TEST_RESOURCE_DIR) / "crypto/ecc-dtls";
    const auto client_cert = fixtures / "client-ec.crt";
    const auto client_key = fixtures / "client-ec.key";
    ASSERT_TRUE(client_cert.exists());
    ASSERT_TRUE(client_key.exists());

    temporary_directory temporary;
    temporary.directory =
            path::temp_directory_path() / path("neforce-h3-" + to_string(allocate_loopback_port().value()));
    ASSERT_TRUE(filesystem::create_directories(temporary.directory));
    const auto ready = temporary.directory / "port";
    const auto first_chunk = temporary.directory / "first-chunk";
    const string script = R"PY(
import asyncio
import pathlib
import sys
from aioquic.asyncio import QuicConnectionProtocol, serve
from aioquic.h3.connection import H3_ALPN, H3Connection
from aioquic.h3.events import HeadersReceived
from aioquic.quic.configuration import QuicConfiguration
from cryptography import x509
from cryptography.hazmat.primitives import hashes

cert, key, client_cert, port_file, first_chunk = sys.argv[1:]
expected = x509.load_pem_x509_certificate(pathlib.Path(client_cert).read_bytes()).fingerprint(hashes.SHA256())

async def main():
    complete = asyncio.get_running_loop().create_future()

    class Server(QuicConnectionProtocol):
        def __init__(self, *args, **kwargs):
            super().__init__(*args, **kwargs)
            self.http = H3Connection(self._quic)
            initialize = self._quic._initialize

            def request_certificate(*args):
                initialize(*args)
                self._quic.tls._request_client_certificate = True

            self._quic._initialize = request_certificate

        async def respond(self, stream):
            try:
                peer = self._quic.tls._peer_certificate
                assert peer is not None and peer.fingerprint(hashes.SHA256()) == expected
                self.http.send_headers(stream, [(b":status", b"200")])
                self.http.send_data(stream, b"first", end_stream=False)
                self.transmit()
                while not pathlib.Path(first_chunk).exists():
                    await asyncio.sleep(0.01)
                self._quic.request_key_update()
                self.http.send_data(stream, b"second", end_stream=False)
                self.http.send_headers(stream, [(b"x-finished", b"yes")], end_stream=True)
                self.transmit()
                await asyncio.sleep(0.25)
                complete.set_result(None)
            except Exception as exc:
                complete.set_exception(exc)

        def quic_event_received(self, event):
            for message in self.http.handle_event(event):
                if isinstance(message, HeadersReceived) and message.stream_ended:
                    asyncio.create_task(self.respond(message.stream_id))

    config = QuicConfiguration(is_client=False, alpn_protocols=H3_ALPN)
    config.load_cert_chain(cert, key)
    server = await serve("127.0.0.1", 0, configuration=config, create_protocol=Server, retry=True)
    try:
        ready = pathlib.Path(port_file).with_suffix(".tmp")
        ready.write_text(str(server._transport.get_extra_info("sockname")[1]))
        ready.replace(port_file)
        await asyncio.wait_for(complete, timeout=10)
    finally:
        server.close()

asyncio.run(main())
)PY";
    process child;
    child.set_capture_stdout(true).set_capture_stderr(true);
    child.start(python_executable(),
                python_script_arguments(script, {(fixtures / "server-ec.crt").str(), (fixtures / "server-ec.key").str(),
                                                 client_cert.str(), ready.str(), first_chunk.str()}));
    for (size_t attempt = 0; attempt < 200 && !ready.exists() && child.is_running(); ++attempt) {
        this_thread::sleep_for(milliseconds(10));
    }
    if (!ready.exists()) {
        if (child.is_running()) {
            child.terminate();
        }
        child.wait(3000);
        FAIL() << child.stderr_output().data();
    }

    http_client::config config;
    config.preferred = http_client::protocol_preference::http3;
    config.fallback_to_http1 = false;
    config.connect_timeout = milliseconds(2500);
    config.receive_timeout = milliseconds(2500);
    config.stream_idle_timeout = milliseconds(2500);
    config.http3_certificate_pem = file(client_cert).read();
    config.http3_private_key_pem = file(client_key).read();
    auto trust = make_shared<x509_store>();
    if (!trust->load_file(fixtures / "ca.crt")) {
        child.terminate();
        child.wait(3000);
        FAIL() << "Could not load the test server trust anchor";
    }
    config.http3_trust_store = trust;
    http_client client(ctx_, config);
    http_client_request request;
    request.method = http_method::GET();
    request.scheme = "https";
    request.host = "127.0.0.1";
    request.port = ports(uinteger16::parse(file(ready).read().view()).value());
    request.path = "/";
    string received;
    http_stream_observer observer;
    observer.on_data = [&](string_view chunk) {
        received += chunk;
        if (received == "first") {
            file signal(first_chunk, false, file_access::read_write, file_shared::share_read_write,
                        file_creation::create_no_exist);
            EXPECT_EQ(signal.write("ready"), 5u);
        }
        return true;
    };
    auto pending = client.request_stream_async(request, observer);
    ctx_.run_one(500);
    ASSERT_EQ(pending.wait_for(milliseconds(0)), future_status::ready);
    const auto response = pending.get();
    EXPECT_EQ(response.status, http_status::ok) << response.status_message.data();
    EXPECT_EQ(received, "firstsecond") << response.status_message.data();
    EXPECT_TRUE(response.trailers.contains("x-finished"));
    EXPECT_EQ(child.wait(12000), 0) << child.stderr_output().data();
}

TEST_F(HttpProcessInteropTest, PythonH2ClientAgainstNeForceServer) {
    reactor server_ctx;
    http_server server(ports(0u), server_ctx, 2);
    server.router().get("/bootstrap", [](http_request&, http_response& res) { res.body = "boot"; });
    server.router().get("/h2", [](http_request&, http_response& res) { res.body = "h2-ok"; });
    ASSERT_TRUE(server.start());
    const ports port = server.port();

    const string script = R"PY(
import base64, socket, sys
from h2.connection import H2Connection
from h2.config import H2Configuration
from h2.events import ResponseReceived, DataReceived, TrailersReceived, StreamEnded

host, port = "127.0.0.1", int(sys.argv[1])
sock = socket.create_connection((host, port), 5)
sock.settimeout(5)
client = H2Connection(config=H2Configuration(client_side=True, header_encoding="utf-8"))
settings = client.initiate_upgrade_connection()
settings_b64 = settings.decode()
request = ("GET /bootstrap HTTP/1.1\r\nHost: %s:%d\r\nConnection: Upgrade, HTTP2-Settings\r\n"
           "Upgrade: h2c\r\nHTTP2-Settings: %s\r\n\r\n" % (host, port, settings_b64))
sock.sendall(request.encode())
buf = b""
while b"\r\n\r\n" not in buf:
    buf += sock.recv(65535)
head, rest = buf.split(b"\r\n\r\n", 1)
assert b" 101 " in head, head
client.receive_data(rest)
sock.sendall(client.data_to_send())

def read_stream(stream_id):
    body = b""
    status = None
    trailers = {}
    ended = False
    while not ended:
        data = sock.recv(65535)
        if not data:
            break
        for event in client.receive_data(data):
            if isinstance(event, ResponseReceived) and event.stream_id == stream_id:
                status = int(dict(event.headers).get(":status", 0))
            elif isinstance(event, DataReceived) and event.stream_id == stream_id:
                body += event.data
            elif isinstance(event, TrailersReceived) and event.stream_id == stream_id:
                trailers = dict(event.headers)
            elif isinstance(event, StreamEnded) and event.stream_id == stream_id:
                ended = True
        out = client.data_to_send()
        if out:
            sock.sendall(out)
    return status, body, trailers

print("BOOT", read_stream(1))
client.send_headers(3, [(":method", "GET"), (":scheme", "http"), (":path", "/h2"),
                        (":authority", "%s:%d" % (host, port))], end_stream=True)
sock.sendall(client.data_to_send())
print("GET", read_stream(3))
sock.close()
)PY";
    const auto result = run_python_script_retry(script, {to_string(port.value())}, 15000);
    ASSERT_EQ(result.exit_code, 0) << result.error.data();
    EXPECT_TRUE(result.output.contains("BOOT (200, b'boot', {})"));
    EXPECT_TRUE(result.output.contains("GET (200, b'h2-ok', {})"));
    server.stop();
    this_thread::sleep_for(milliseconds(300));
}

TEST_F(HttpProcessInteropTest, PythonGrpcClientAgainstNeForceServer) {
    reactor server_ctx;
    http_server server(ports(0u), server_ctx, 2);
    server.router().get("/bootstrap", [](http_request&, http_response& res) { res.body = "boot"; });
    server.router().post("/helloworld.Greeter/SayHello", [](http_request& request, http_response& res) {
        grpc_framer framer;
        vector<grpc_message> messages;
        if (framer.decode(reinterpret_cast<const byte_t*>(request.body.data()), request.body.size(), messages) <= 0 ||
            messages.empty()) {
            grpc_handler::send_error(res, grpc_status::invalid_argument, "bad frame");
            return;
        }
        const string name(reinterpret_cast<const char*>(messages[0].payload.data()), messages[0].payload.size());
        grpc_message reply;
        const string text = "Hello, " + name + "!";
        reply.payload.assign(text.begin(), text.end());
        const auto encoded = grpc_framer::encode(reply);
        res.body = string(reinterpret_cast<const char*>(encoded.data()), encoded.size());
        res.set_content_type("application/grpc");
        res.trailers["grpc-status"] = "0";
        res.trailers["grpc-message"] = "";
    });
    ASSERT_TRUE(server.start());
    const ports port = server.port();

    const string script = R"PY(
import socket, sys
from h2.connection import H2Connection
from h2.config import H2Configuration
from h2.events import ResponseReceived, DataReceived, TrailersReceived, StreamEnded

host, port = "127.0.0.1", int(sys.argv[1])
sock = socket.create_connection((host, port), 5)
sock.settimeout(5)
client = H2Connection(config=H2Configuration(client_side=True, header_encoding="utf-8"))
settings = client.initiate_upgrade_connection()
request = ("GET /bootstrap HTTP/1.1\r\nHost: %s:%d\r\nConnection: Upgrade, HTTP2-Settings\r\n"
           "Upgrade: h2c\r\nHTTP2-Settings: %s\r\n\r\n" % (host, port, settings.decode()))
sock.sendall(request.encode())
buf = b""
while b"\r\n\r\n" not in buf:
    buf += sock.recv(65535)
head, rest = buf.split(b"\r\n\r\n", 1)
assert b" 101 " in head, head
client.receive_data(rest)
sock.sendall(client.data_to_send())

def read_stream(stream_id):
    body = b""
    status = None
    trailers = {}
    ended = False
    while not ended:
        data = sock.recv(65535)
        if not data:
            break
        for event in client.receive_data(data):
            if isinstance(event, ResponseReceived) and event.stream_id == stream_id:
                status = int(dict(event.headers).get(":status", 0))
            elif isinstance(event, DataReceived) and event.stream_id == stream_id:
                body += event.data
            elif isinstance(event, TrailersReceived) and event.stream_id == stream_id:
                trailers = dict(event.headers)
            elif isinstance(event, StreamEnded) and event.stream_id == stream_id:
                ended = True
        out = client.data_to_send()
        if out:
            sock.sendall(out)
    return status, body, trailers

read_stream(1)
payload = b"Nexus"
frame = b"\x00" + len(payload).to_bytes(4, "big") + payload
client.send_headers(3, [(":method", "POST"), (":scheme", "http"),
                        (":path", "/helloworld.Greeter/SayHello"), (":authority", "%s:%d" % (host, port)),
                        ("content-type", "application/grpc"), ("te", "trailers")], end_stream=False)
client.send_data(3, frame, end_stream=True)
sock.sendall(client.data_to_send())
status, body, trailers = read_stream(3)
reply = body[5:].decode()
print("GRPC", status, reply, trailers.get("grpc-status"))
sock.close()
)PY";
    const auto result = run_python_script_retry(script, {to_string(port.value())}, 15000);
    ASSERT_EQ(result.exit_code, 0) << result.error.data();
    EXPECT_TRUE(result.output.contains("GRPC 200 Hello, Nexus! 0"));
    server.stop();
    this_thread::sleep_for(milliseconds(300));
}

TEST_F(HttpProcessInteropTest, PythonWebSocketClientAgainstNeForceServer) {
    reactor server_ctx;
    http_server server(ports(0u), server_ctx, 1);
    server.websocket().set_subprotocol_selector([](const vector<string>& requested) {
        for (const auto& value: requested) {
            if (value == "chat") {
                return string("chat");
            }
        }
        return string{};
    });
    server.websocket().route("/echo", [](websocket_server::session_ptr session) {
        const weak_ptr<websocket_session> weak = session;
        session->set_message_handler([weak](const string& message, websocket_opcode opcode) {
            if (const auto current = weak.lock()) {
                current->send("echo:" + message, opcode);
            }
        });
    });
    ASSERT_TRUE(server.start());
    const ports port = server.port();

    const string script = R"PY(
import asyncio, sys, websockets

async def main():
    uri = "ws://127.0.0.1:%d/echo" % int(sys.argv[1])
    async with websockets.connect(uri, subprotocols=["chat"]) as ws:
        await ws.send("hello")
        text = await ws.recv()
        pong = await ws.ping("p")
        await asyncio.wait_for(pong, 2)
        await ws.send(b"bin")
        binary = await ws.recv()
        protocol = ws.subprotocol
        await ws.close(1000, "bye")
        print("WS", protocol, text, binary.decode())

asyncio.run(main())
)PY";
    const auto result = run_python_script_retry(script, {to_string(port.value())}, 15000);
    ASSERT_EQ(result.exit_code, 0) << result.error.data();
    EXPECT_TRUE(result.output.contains("WS chat echo:hello echo:bin"));
    server.stop();
    this_thread::sleep_for(milliseconds(300));
}

TEST_F(HttpProcessInteropTest, PythonH2TlsAlpnClient) {
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(server_cert, server_key));
    reactor server_ioc;
    http_server server(ports(0u), server_ioc, move(server_ctx), 2);
    server.router().get("/tls-h2", [](http_request&, http_response& res) { res.body = "tls-h2-ok"; });
    ASSERT_TRUE(server.start());

    const string script = R"PY(
import socket, ssl, sys
from h2.connection import H2Connection
from h2.config import H2Configuration
from h2.events import ResponseReceived, DataReceived, StreamEnded

host, port = "127.0.0.1", int(sys.argv[1])
context = ssl.create_default_context()
context.check_hostname = False
context.verify_mode = ssl.CERT_NONE
context.set_alpn_protocols(["h2"])
raw = socket.create_connection((host, port), 5)
sock = context.wrap_socket(raw, server_hostname="localhost")
print("ALPN", sock.selected_alpn_protocol())
client = H2Connection(config=H2Configuration(client_side=True, header_encoding="utf-8"))
client.initiate_connection()
sock.sendall(client.data_to_send())
client.send_headers(1, [(":method", "GET"), (":scheme", "https"), (":path", "/tls-h2"),
                        (":authority", "localhost:%d" % port)], end_stream=True)
sock.sendall(client.data_to_send())
status = None
body = b""
ended = False
while not ended:
    data = sock.recv(65535)
    if not data:
        break
    for event in client.receive_data(data):
        if isinstance(event, ResponseReceived) and event.stream_id == 1:
            status = int(dict(event.headers).get(":status", 0))
        elif isinstance(event, DataReceived) and event.stream_id == 1:
            body += event.data
        elif isinstance(event, StreamEnded) and event.stream_id == 1:
            ended = True
    out = client.data_to_send()
    if out:
        sock.sendall(out)
print("H2TLS", status, body.decode())
sock.close()
)PY";
    const auto result = run_python_script_retry(script, {to_string(server.port().value())}, 15000);
    ASSERT_EQ(result.exit_code, 0) << result.error.data();
    EXPECT_TRUE(result.output.contains("ALPN h2"));
    EXPECT_TRUE(result.output.contains("H2TLS 200 tls-h2-ok"));
    server.stop();
}

TEST_F(HttpProcessInteropTest, PythonWebSocketStressAndDeflate) {
    reactor server_ctx;
    http_server server(ports(0u), server_ctx, 2);
    server.websocket().set_subprotocol_selector([](const vector<string>& requested) {
        for (const auto& value: requested) {
            if (value == "chat") {
                return string("chat");
            }
        }
        return string{};
    });
    server.websocket().route("/echo", [](websocket_server::session_ptr session) {
        const weak_ptr<websocket_session> weak = session;
        session->set_message_handler([weak](const string& message, websocket_opcode opcode) {
            if (const auto current = weak.lock()) {
                current->send("echo:" + message, opcode);
            }
        });
    });
    ASSERT_TRUE(server.start());
    const ports port = server.port();

    const string script = R"PY(
import asyncio, sys, websockets

async def one(index):
    uri = "ws://127.0.0.1:%d/echo" % int(sys.argv[1])
    async with websockets.connect(uri, subprotocols=["chat"], compression="deflate", max_size=None) as ws:
        payload = ("x" * 100000) + str(index)
        await ws.send(payload)
        echoed = await ws.recv()
        await ws.send([b"frag", b"ment"])
        binary = await ws.recv()
        extensions = []
        protocol = getattr(ws, "protocol", None)
        if protocol is not None:
            extensions = [getattr(extension, "name", str(extension)) for extension in getattr(protocol, "extensions", [])]
        if not extensions:
            headers = getattr(ws, "response_headers", None)
            if headers is None:
                response = getattr(ws, "response", None)
                headers = getattr(response, "headers", None)
            if headers is not None:
                extensions = [headers.get("Sec-WebSocket-Extensions", "")]
        return echoed == ("echo:" + payload) and binary == b"echo:fragment" and any(
            "permessage-deflate" in name for name in extensions)

async def main():
    results = await asyncio.gather(*[one(i) for i in range(8)])
    print("WS-STRESS", all(results), len(results))

asyncio.run(main())
)PY";
    const auto result = run_python_script_retry(script, {to_string(port.value())}, 30000);
    ASSERT_EQ(result.exit_code, 0) << result.error.data();
    EXPECT_TRUE(result.output.contains("WS-STRESS True 8"));
    server.stop();
}

TEST_F(HttpProcessInteropTest, PythonOfficialGrpcChannelOverTls) {
    const path cert_file = path::current_path() / "tests/resource/test-server.crt";
    const path key_file = path::current_path() / "tests/resource/test-server.key";
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(cert_file, key_file));
    reactor server_ioc;
    http_server server(ports(0u), server_ioc, move(server_ctx), 2);
    server.router().post("/helloworld.Greeter/SayHello", [](http_request& request, http_response& res) {
        grpc_framer framer;
        vector<grpc_message> messages;
        if (framer.decode(reinterpret_cast<const byte_t*>(request.body.data()), request.body.size(), messages) <= 0 ||
            messages.empty()) {
            grpc_handler::send_error(res, grpc_status::invalid_argument, "bad frame");
            return;
        }
        const string name(reinterpret_cast<const char*>(messages[0].payload.data()), messages[0].payload.size());
        grpc_message reply;
        const string text = "Hello, " + name + "!";
        reply.payload.assign(text.begin(), text.end());
        const auto encoded = grpc_framer::encode(reply);
        res.body = string(reinterpret_cast<const char*>(encoded.data()), encoded.size());
        res.set_content_type("application/grpc");
        res.trailers["grpc-status"] = "0";
    });
    server.router().post("/helloworld.Greeter/Fail", [](http_request&, http_response& res) {
        grpc_handler::send_error(res, grpc_status::invalid_argument, "bad request");
    });
    ASSERT_TRUE(server.start());

    const string script = R"PY(
import grpc, sys
port, cert = int(sys.argv[1]), sys.argv[2]
credentials = grpc.ssl_channel_credentials(root_certificates=open(cert, "rb").read())
options = (("grpc.ssl_target_name_override", "localhost"),)
channel = grpc.secure_channel("127.0.0.1:%d" % port, credentials, options=options)
stub = channel.unary_unary("/helloworld.Greeter/SayHello", request_serializer=lambda v: v,
                           response_deserializer=lambda v: v)
print("GRPC-OK", stub(b"Nexus", timeout=15).decode())
fail_stub = channel.unary_unary("/helloworld.Greeter/Fail", request_serializer=lambda v: v,
                                response_deserializer=lambda v: v)
try:
    fail_stub(b"", timeout=15)
except grpc.RpcError as error:
    print("GRPC-ERR", error.code().name)
channel.close()
)PY";
    const auto result = run_python_script_retry(script, {to_string(server.port().value()), cert_file.str()}, 40000, 2);
    ASSERT_EQ(result.exit_code, 0) << result.error.data();
    EXPECT_TRUE(result.output.contains("GRPC-OK Hello, Nexus!"));
    EXPECT_TRUE(result.output.contains("GRPC-ERR INVALID_ARGUMENT"));
    server.stop();
    this_thread::sleep_for(milliseconds(300));
}

TEST_F(HttpProcessInteropTest, AutobahnFuzzingClientConformance) {
    const path wstest = find_executable("WSTEST", "wstest");
    if (wstest.empty()) {
        GTEST_SKIP() << "wstest not found: add Autobahn|Testsuite to PATH or set WSTEST to the executable path";
    }
    if (!tool_responds(wstest, {"--help"}, "fuzzingclient")) {
        GTEST_SKIP() << "wstest at " << wstest.str().data()
                     << " is not runnable; use a working Autobahn|Testsuite environment or wrapper";
    }

    temporary_directory temporary;
    temporary.directory = path(filesystem::temp_directory()) /
                          path("nexusforce_autobahn_" + to_string(static_cast<unsigned long>(process::current_id())));
    filesystem::remove_all(temporary.directory);
    if (!filesystem::create_directories(temporary.directory)) {
        GTEST_SKIP() << "cannot create temporary directory " << temporary.directory.str().data();
    }

    reactor server_ctx;
    http_server server(ports(0u), server_ctx, 2);
    server.websocket().route("/echo", [](websocket_server::session_ptr session) {
        const weak_ptr<websocket_session> weak = session;
        session->set_message_handler([weak](const string& message, websocket_opcode opcode) {
            if (const auto current = weak.lock()) {
                current->send(message, opcode);
            }
        });
    });
    ASSERT_TRUE(server.start());

    const string config = "{\n"
                          "  \"outdir\": \"reports\",\n"
                          "  \"servers\": [\n"
                          "    {\"agent\": \"NeForce\", \"url\": \"ws://127.0.0.1:" +
                          to_string(server.port().value()) +
                          "/echo\"}\n"
                          "  ],\n"
                          "  \"cases\": [\"1.1.1\", \"2.1\"],\n"
                          "  \"exclude-cases\": [],\n"
                          "  \"exclude-agent-cases\": {}\n"
                          "}\n";
    const path config_path = temporary.directory / "fuzzingclient.json";
    const path report_path = temporary.directory / "reports/index.json";
    ASSERT_TRUE(filesystem::create_and_write(config_path, config));

    process fuzzer;
    fuzzer.set_capture_stdout(true).set_capture_stderr(true).set_work_dir(temporary.directory);
    int exit_code = -1;
    try {
        fuzzer.start(wstest, {"-m", "fuzzingclient", "-s", "fuzzingclient.json"});
        exit_code = fuzzer.wait(180000);
    } catch (const exception& e) {
        server.stop();
        GTEST_SKIP() << "failed to start wstest: " << e.what();
    }
    if (exit_code == -1) {
        fuzzer.terminate();
    }
    server.stop();

    const string output = fuzzer.stdout_output();
    const string error = fuzzer.stderr_output();
    ASSERT_EQ(exit_code, 0) << "Autobahn|Testsuite timed out or failed\n(stdout):\n"
                            << output.data() << "\n(stderr):\n"
                            << error.data();
    ASSERT_TRUE(report_path.exists()) << "missing Autobahn report " << report_path.str().data();

    file report(report_path);
    const string json = report.read();
    EXPECT_TRUE(json.contains("\"1.1.1\"")) << json.data();
    EXPECT_TRUE(json.contains("\"2.1\"")) << json.data();
    EXPECT_EQ(count_occurrences(json, "\"FAILED\""), 0) << json.data();
    EXPECT_EQ(count_occurrences(json, "\"NON-STRICT\""), 0) << json.data();
    EXPECT_GE(count_occurrences(json, "\"behavior\": \"OK\""), 2) << json.data();
}
