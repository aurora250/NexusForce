#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/ftp/ftp_client.hpp>
#include <NeForce/network/ftp/ftp_server.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::ftp;

namespace {
    struct captured_process {
        int exit_code{-1};
        string output;
        string error;
    };

    captured_process run_capture(const string& executable, const vector<string>& args, const int timeout_ms = 20000) {
        process child;
        child.set_capture_stdout(true);
        child.set_capture_stderr(true);
        child.start(executable, args);
        captured_process result;
        result.exit_code = child.wait(timeout_ms);
        result.output = child.stdout_output();
        result.error = child.stderr_output();
        return result;
    }

    ports allocate_loopback_port() {
        tcp_acceptor probe;
        probe.open(ip_address::loopback(ports{0}));
        const auto port = probe.local_endpoint()->port();
        probe.close();
        return port;
    }

    path repository_root() {
        path directory = path::current_path();
        for (int depth = 0; depth < 8; ++depth) {
            if ((directory / path{"tests"} / path{"resource"}).exists()) {
                return directory;
            }
            directory = directory.parent_path();
        }
        return path::current_path();
    }

    string python_executable() {
        const string configured = environment::get("NEFORCE_FTP_PYTHON");
        if (!configured.empty()) {
            return configured;
        }
        const path venv_python = repository_root() / path{".tmp"} / path{"ftp-venv"} / path{"bin"} / path{"python"};
        if (venv_python.exists()) {
            return venv_python.str();
        }
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "python";
#else
        return "python3";
#endif
    }

    string python_code(const string& script) {
        return "import base64;exec(base64.b64decode('" + base64_encode(script.view()) + "'))";
    }

    path resource_file(const char* name) {
        path directory = path::current_path();
        for (int depth = 0; depth < 8; ++depth) {
            const path candidate = directory / path{"tests"} / path{"resource"} / path{name};
            if (candidate.exists()) {
                return candidate;
            }
            directory = directory.parent_path();
        }
        return {};
    }

    struct temporary_root {
        path value;

        explicit temporary_root(const string& name) {
            value = filesystem::temp_directory() / path{"nexusforce_ftp_external_" + name};
            filesystem::remove_all(value);
            filesystem::create_directories(value / path{"sub"});
            filesystem::create_and_write(value / path{"hello.txt"}, "hello");
            filesystem::create_and_write(value / path{"text.txt"}, "a\nb");
        }

        ~temporary_root() { filesystem::remove_all(value); }
    };

    struct server_fixture {
        ftp_server server;
        ssl_context tls_context{ssl_method::tls_server};
        string error;
        bool use_tls{false};
        ports port;
    };

    bool has_entry(const vector<ftp_list_entry>& entries, const string& name, const bool directory) {
        for (const auto& entry: entries) {
            if (entry.name == name && entry.is_directory == directory) {
                return true;
            }
        }
        return false;
    }

    string as_text(const vector<char>& data) {
        return data.empty() ? string{} : string{string_view(data.data(), data.size())};
    }

    string read_text(const path& file_path) {
        file handle{file_path, false, file_access::read, file_shared::share_read_write, file_creation::open_exist};
        if (!handle.is_opened()) {
            return {};
        }
        return handle.read_binary();
    }

    template <typename Action>
    void run_server_case(server_fixture& fixture, const path& root, const bool use_tls, const path& certificate,
                         const path& key, Action action) {
        fixture.use_tls = use_tls;
        if (use_tls && !fixture.tls_context.load_certificate(certificate, key)) {
            ADD_FAILURE() << "failed to load TLS certificate";
            return;
        }

        ftp_session::config config;
        config.root = root;
        config.hostname = "nexusforce.external";
        config.allow_anonymous = false;
        config.data_timeout = milliseconds{10000};
        fixture.server.set_session_config(config);
        fixture.server.set_authenticator([](string_view username, string_view password, string& reason) {
            if (username == "alice" && password == "secret") {
                return true;
            }
            reason = "invalid credentials";
            return false;
        });
        if (use_tls) {
            fixture.server.set_tls_context(fixture.tls_context);
        }
        fixture.server.listen(ip_address::loopback(ports{0}));
        fixture.port = fixture.server.local_endpoint()->port();

        fixture.server.set_nonblocking(true);
        atomic<bool> stop{false};
        thread worker([&] {
            try {
                while (!stop.load()) {
                    auto session = fixture.server.accept_nonblock();
                    if (!session) {
                        this_thread::sleep_for(milliseconds(10));
                        continue;
                    }
                    session->run();
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& e) {
                fixture.error = e.what();
            }
        });

        try {
            action(fixture.port);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            stop.store(true);
            if (worker.joinable()) {
                worker.join();
            }
            throw;
        }

        stop.store(true);
        if (worker.joinable()) {
            worker.join();
        }
        fixture.server.close();
        EXPECT_TRUE(fixture.error.empty()) << fixture.error.data();
    }

    bool has_curl() {
        try {
            const auto result = run_capture("curl", {"--version"}, 5000);
            return result.exit_code == 0;
        } catch (const exception&) {
            return false;
        }
    }

    const char* python_ftplib_script = R"PY(
import ftplib
import io
import sys

host = sys.argv[1]
port = int(sys.argv[2])

ftp = ftplib.FTP()
ftp.connect(host, port, timeout=10)
ftp.login('alice', 'secret')
assert ftp.pwd() == '/'
assert 'UTF8' in ftp.sendcmd('FEAT')
assert 'MLST' in ftp.sendcmd('FEAT')
assert 'UNIX' in ftp.sendcmd('SYST')
ftp.voidcmd('TYPE I')
assert ftp.size('hello.txt') == 5
assert ftp.sendcmd('MDTM hello.txt').startswith('213 ')
assert 'hello.txt' in ftp.nlst()

lines = []
ftp.retrlines('LIST', lines.append)
assert any('hello.txt' in line for line in lines)
assert any(name == 'hello.txt' for name, facts in ftp.mlsd())

payload = io.BytesIO()
ftp.retrbinary('RETR hello.txt', payload.write)
assert payload.getvalue() == b'hello'

payload = io.BytesIO()
ftp.retrbinary('RETR hello.txt', payload.write, rest=2)
assert payload.getvalue() == b'llo'

ftp.storbinary('STOR upload.txt', io.BytesIO(b'abc'))
ftp.storbinary('APPE upload.txt', io.BytesIO(b'de'))
payload = io.BytesIO()
ftp.retrbinary('RETR upload.txt', payload.write)
assert payload.getvalue() == b'abcde'
ftp.rename('upload.txt', 'renamed.txt')
assert 'renamed.txt' in ftp.nlst()
ftp.delete('renamed.txt')

lines = []
ftp.retrlines('RETR text.txt', lines.append)
assert lines == ['a', 'b']

chinese_name = '中文.txt'
ftp.storbinary('STOR ' + chinese_name, io.BytesIO(b'hi'))
assert chinese_name in ftp.nlst()
payload = io.BytesIO()
ftp.retrbinary('RETR ' + chinese_name, payload.write)
assert payload.getvalue() == b'hi'
ftp.delete(chinese_name)

ftp.mkd('newdir')
ftp.cwd('newdir')
assert ftp.pwd() == '/newdir'
ftp.cwd('/')
ftp.rmd('newdir')

ftp.set_pasv(False)
payload = io.BytesIO()
ftp.retrbinary('RETR hello.txt', payload.write)
assert payload.getvalue() == b'hello'
ftp.set_pasv(True)

ftp.quit()
print('OK')
)PY";

    const char* python_ftplib_tls_script = R"PY(
import ftplib
import io
import ssl
import sys

host = sys.argv[1]
port = int(sys.argv[2])

ftp = ftplib.FTP_TLS(context=ssl._create_unverified_context())
ftp.connect(host, port, timeout=10)
ftp.auth()
ftp.login('alice', 'secret')
ftp.prot_p()
assert ftp.pwd() == '/'

payload = io.BytesIO()
ftp.retrbinary('RETR hello.txt', payload.write)
assert payload.getvalue() == b'hello'

ftp.storbinary('STOR secure.txt', io.BytesIO(b'secret'))
payload = io.BytesIO()
ftp.retrbinary('RETR secure.txt', payload.write)
assert payload.getvalue() == b'secret'
ftp.delete('secure.txt')

resp = ftp.ccc()
assert resp.startswith('200')
payload = io.BytesIO()
ftp.retrbinary('RETR hello.txt', payload.write)
assert payload.getvalue() == b'hello'
assert ftp.pwd() == '/'

ftp.quit()
print('OK')
)PY";

    const char* pyftpdlib_tls_server_script = R"PY(
import sys

from pyftpdlib.authorizers import DummyAuthorizer
from pyftpdlib.handlers import TLS_FTPHandler
from pyftpdlib.servers import FTPServer

port = int(sys.argv[1])
root = sys.argv[2]
ready = sys.argv[3]
certfile = sys.argv[4]
keyfile = sys.argv[5]

authorizer = DummyAuthorizer()
authorizer.add_user('alice', 'secret', root, perm='elradfmwMT')
handler = TLS_FTPHandler
handler.certfile = certfile
handler.keyfile = keyfile
handler.authorizer = authorizer
handler.banner = 'pyftpdlib external FTPS server'

server = FTPServer(('127.0.0.1', port), handler)
with open(ready, 'w') as handle:
    handle.write('ready')
server.serve_forever()
)PY";

    const char* pyftpdlib_server_script = R"PY(
import sys

from pyftpdlib.authorizers import DummyAuthorizer
from pyftpdlib.handlers import FTPHandler
from pyftpdlib.servers import FTPServer

port = int(sys.argv[1])
root = sys.argv[2]
ready = sys.argv[3]

authorizer = DummyAuthorizer()
authorizer.add_user('alice', 'secret', root, perm='elradfmwMT')
handler = FTPHandler
handler.authorizer = authorizer
handler.banner = 'pyftpdlib external FTP server'

server = FTPServer(('127.0.0.1', port), handler)
with open(ready, 'w') as handle:
    handle.write('ready')
server.serve_forever()
)PY";

    const char* python_acct_server_script = R"PY(
import socket
import sys

port = int(sys.argv[1])
ready = sys.argv[2]

listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
listener.bind(('127.0.0.1', port))
listener.listen(1)
with open(ready, 'w') as handle:
    handle.write('ready')
control, _ = listener.accept()
listener.close()
control.sendall(b'220 ACCT test server ready\r\n')
reader = control.makefile('rb')
account_given = False

def reply(text):
    control.sendall(text.encode('ascii') + b'\r\n')

while True:
    line = reader.readline()
    if not line:
        break
    command = line.decode('ascii', 'replace').strip().upper()
    if command.startswith('USER'):
        reply('331 Password required')
    elif command.startswith('PASS'):
        reply('230 Logged in')
    elif command.startswith('PWD'):
        if account_given:
            reply('257 "/"')
        else:
            reply('332 Need account for this operation')
    elif command.startswith('TYPE'):
        reply('200 Type set')
    elif command.startswith('ACCT'):
        account_given = True
        reply('230 Account accepted')
    elif command.startswith('QUIT'):
        reply('221 Goodbye')
        break
    else:
        reply('502 Command not implemented')

control.close()
)PY";

    bool wait_ready(const path& ready_file, const process& child, const int timeout_ms = 5000) {
        const auto deadline = steady_clock::now() + milliseconds(timeout_ms);
        while (steady_clock::now() < deadline) {
            if (ready_file.exists()) {
                return true;
            }
            if (!child.is_running()) {
                return false;
            }
            this_thread::sleep_for(milliseconds(50));
        }
        return false;
    }
} // namespace

TEST(FtpExternal, PythonFtplibClient) {
    temporary_root root{"pyftplib"};
    server_fixture fixture;
    run_server_case(fixture, root.value, false, path{}, path{}, [&](const ports port) {
        const auto result = run_capture(python_executable(), {"-u", "-c", python_code(python_ftplib_script),
                                                              "127.0.0.1", to_string(port.value())});
        EXPECT_EQ(result.exit_code, 0) << result.error.data();
        EXPECT_TRUE(result.output.find("OK") != string::npos) << result.output.data();
    });
    EXPECT_TRUE((root.value / path{"hello.txt"}).exists());
}

TEST(FtpExternal, PythonFtplibTlsClient) {
    const path certificate = resource_file("test-server.crt");
    const path key = resource_file("test-server.key");
    if (!certificate.exists() || !key.exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }
    temporary_root root{"pyftplibs"};
    server_fixture fixture;
    run_server_case(fixture, root.value, true, certificate, key, [&](const ports port) {
        const auto result = run_capture(python_executable(), {"-u", "-c", python_code(python_ftplib_tls_script),
                                                              "127.0.0.1", to_string(port.value())});
        EXPECT_EQ(result.exit_code, 0) << result.error.data();
        EXPECT_TRUE(result.output.find("OK") != string::npos) << result.output.data();
    });
}

TEST(FtpExternal, CurlClient) {
    if (!has_curl()) {
        GTEST_SKIP() << "curl is not available";
    }
    temporary_root root{"curl"};
    const string url_base = "ftp://127.0.0.1:";

    {
        server_fixture fixture;
        run_server_case(fixture, root.value, false, path{}, path{}, [&](const ports port) {
            const auto result = run_capture("curl", {"--silent", "--show-error", "--fail", "--user", "alice:secret",
                                                     url_base + to_string(port.value()) + "/hello.txt"});
            EXPECT_EQ(result.exit_code, 0) << result.error.data();
            EXPECT_EQ(result.output, "hello");
        });
    }

    {
        server_fixture fixture;
        run_server_case(fixture, root.value, false, path{}, path{}, [&](const ports port) {
            const path upload = root.value / path{"curl_upload.txt"};
            filesystem::create_and_write(upload, "uploaded");
            const auto result =
                    run_capture("curl", {"--silent", "--show-error", "--fail", "--user", "alice:secret", "-T",
                                         upload.str(), url_base + to_string(port.value()) + "/curl_upload.txt"});
            EXPECT_EQ(result.exit_code, 0) << result.error.data();
        });
        const path uploaded = root.value / path{"curl_upload.txt"};
        ASSERT_TRUE(uploaded.exists());
        EXPECT_EQ(read_text(uploaded), "uploaded");
    }

    {
        server_fixture fixture;
        run_server_case(fixture, root.value, false, path{}, path{}, [&](const ports port) {
            const auto result =
                    run_capture("curl", {"--silent", "--show-error", "--fail", "--user", "alice:secret", "--ftp-port",
                                         "127.0.0.1", url_base + to_string(port.value()) + "/hello.txt"});
            EXPECT_EQ(result.exit_code, 0) << result.error.data();
            EXPECT_EQ(result.output, "hello");
        });
    }

    {
        server_fixture fixture;
        run_server_case(fixture, root.value, false, path{}, path{}, [&](const ports port) {
            const auto result = run_capture("curl", {"--silent", "--show-error", "--fail", "--user", "alice:secret",
                                                     "--list-only", url_base + to_string(port.value()) + "/"});
            EXPECT_EQ(result.exit_code, 0) << result.error.data();
            EXPECT_TRUE(result.output.find("hello.txt") != string::npos) << result.output.data();
        });
    }

    const path certificate = resource_file("test-server.crt");
    const path key = resource_file("test-server.key");
    if (certificate.exists() && key.exists()) {
        server_fixture fixture;
        run_server_case(fixture, root.value, true, certificate, key, [&](const ports port) {
            const auto result =
                    run_capture("curl", {"--silent", "--show-error", "--fail", "--user", "alice:secret", "--ssl-reqd",
                                         "--insecure", url_base + to_string(port.value()) + "/hello.txt"});
            EXPECT_EQ(result.exit_code, 0) << result.error.data();
            EXPECT_EQ(result.output, "hello");
        });
    }
}

TEST(FtpExternal, ClientAgainstPyftpdlib) {
    temporary_root root{"client_server"};
    const ports port = allocate_loopback_port();
    const string ready_name = "pyftpdlib_ready_" + to_string(port.value()) + ".tmp";
    const path ready = path::current_path() / ready_name.view();
    filesystem::remove(ready);

    process server;
    server.set_capture_stdout(true);
    server.set_capture_stderr(true);
    try {
        server.start(python_executable(), {"-u", "-c", python_code(pyftpdlib_server_script), to_string(port.value()),
                                           root.value.str(), ready.str()});
    } catch (const exception&) {
        GTEST_SKIP() << "python3 is not available";
    }

    if (!wait_ready(ready, server)) {
        server.terminate();
        server.wait(2000);
        filesystem::remove(ready);
        GTEST_SKIP() << "pyftpdlib is not available: " << server.stderr_output().data();
    }

    struct process_guard {
        process& child;
        path ready_file;

        ~process_guard() {
            if (child.is_running()) {
                child.terminate();
            }
            child.wait(3000);
            filesystem::remove(ready_file);
        }
    } guard{server, ready};

    ftp_client client;
    client.connect("127.0.0.1", port);
    client.login("alice", "secret");
    EXPECT_EQ(client.pwd(), "/");
    client.feat();
    EXPECT_TRUE(client.supports_feature("MLST"));
    EXPECT_TRUE(client.supports_feature("SIZE"));
    EXPECT_TRUE(client.supports_feature("MDTM"));

    EXPECT_TRUE(has_entry(client.list("/"), "hello.txt", false));
    EXPECT_TRUE(has_entry(client.mlsd("/"), "hello.txt", false));
    EXPECT_EQ(client.file_size("hello.txt"), 5U);
    EXPECT_EQ(client.modified_time("hello.txt").size(), 14U);
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    EXPECT_EQ(as_text(client.download_resume("hello.txt", 2)), "llo");

    client.upload("upload.txt", "abc", 3);
    client.upload_resume("upload.txt", "XY", 2, 1);
    EXPECT_EQ(as_text(client.download("upload.txt")), "aXY");
    client.append("upload.txt", "de", 2);
    EXPECT_EQ(as_text(client.download("upload.txt")), "aXYde");

    client.mkdir("newdir");
    client.cwd("newdir");
    EXPECT_EQ(client.pwd(), "/newdir");
    client.cdup();
    EXPECT_EQ(client.pwd(), "/");
    client.rmdir("newdir");

    client.rename("upload.txt", "renamed.txt");
    EXPECT_EQ(client.file_size("renamed.txt"), 5U);
    client.remove("renamed.txt");

    client.set_transfer_mode(transfer_mode::ascii);
    EXPECT_EQ(as_text(client.download("text.txt")), "a\nb");
    client.set_transfer_mode(transfer_mode::binary);

    client.set_data_connection_mode(data_connection_mode::active);
    EXPECT_TRUE(has_entry(client.list("/"), "hello.txt", false));
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    client.set_data_connection_mode(data_connection_mode::passive);

    const string chinese_name = "\xE4\xB8\xAD\xE6\x96\x87.txt";
    client.upload(chinese_name, "hi", 2);
    EXPECT_TRUE(has_entry(client.list("/"), chinese_name, false));
    EXPECT_EQ(as_text(client.download(chinese_name)), "hi");
    client.remove(chinese_name);

    client.disconnect();
}

TEST(FtpExternal, ClientAgainstPyftpdlibTls) {
    const path certificate = resource_file("test-server.crt");
    const path key = resource_file("test-server.key");
    if (!certificate.exists() || !key.exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }

    temporary_root root{"client_server_tls"};
    const ports port = allocate_loopback_port();
    const string ready_name = "pyftpdlib_tls_ready_" + to_string(port.value()) + ".tmp";
    const path ready = path::current_path() / ready_name.view();
    filesystem::remove(ready);

    process server;
    server.set_capture_stdout(true);
    server.set_capture_stderr(true);
    try {
        server.start(python_executable(),
                     {"-u", "-c", python_code(pyftpdlib_tls_server_script), to_string(port.value()), root.value.str(),
                      ready.str(), certificate.str(), key.str()});
    } catch (const exception&) {
        GTEST_SKIP() << "python3 is not available";
    }

    if (!wait_ready(ready, server)) {
        server.terminate();
        server.wait(2000);
        filesystem::remove(ready);
        GTEST_SKIP() << "pyftpdlib TLS support is not available: " << server.stderr_output().data();
    }

    struct process_guard {
        process& child;
        path ready_file;

        ~process_guard() {
            if (child.is_running()) {
                child.terminate();
            }
            child.wait(3000);
            filesystem::remove(ready_file);
        }
    } guard{server, ready};

    ssl_context client_tls{ssl_method::tls_client};
    client_tls.set_verify_mode(ssl_verify::none);
    ftp_client client;
    client.connect("127.0.0.1", port, tls_mode::explicit_, nullptr, &client_tls, "localhost");
    client.login("alice", "secret");
    client.set_data_protection(data_protection::private_);
    EXPECT_TRUE(client.get_tls_info().active);
    EXPECT_TRUE(client.get_tls_info().data_channel);
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    client.upload("secure.txt", "secret", 6);
    EXPECT_EQ(as_text(client.download("secure.txt")), "secret");
    client.remove("secure.txt");
    client.disconnect();
}

TEST(FtpExternal, AccountRequiredByOperation) {
    const ports port = allocate_loopback_port();
    const string ready_name = "ftp_acct_ready_" + to_string(port.value()) + ".tmp";
    const path ready = path::current_path() / ready_name.view();
    filesystem::remove(ready);

    process server;
    server.set_capture_stdout(true);
    server.set_capture_stderr(true);
    try {
        server.start(python_executable(),
                     {"-u", "-c", python_code(python_acct_server_script), to_string(port.value()), ready.str()});
    } catch (const exception&) {
        GTEST_SKIP() << "python3 is not available";
    }

    if (!wait_ready(ready, server)) {
        server.terminate();
        server.wait(2000);
        filesystem::remove(ready);
        GTEST_FAIL() << "ACCT mock server did not start: " << server.stderr_output().data();
    }

    struct process_guard {
        process& child;
        path ready_file;

        ~process_guard() {
            if (child.is_running()) {
                child.terminate();
            }
            child.wait(3000);
            filesystem::remove(ready_file);
        }
    } guard{server, ready};

    ftp_client client;
    client.connect("127.0.0.1", port);
    client.login("alice", "secret", "billing");
    EXPECT_EQ(client.pwd(), "/");
    client.disconnect();
}
