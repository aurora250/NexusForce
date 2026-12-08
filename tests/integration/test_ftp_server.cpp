#include <gtest/gtest.h>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/ftp/ftp_client.hpp>
#include <NeForce/network/ftp/ftp_server.hpp>
#include <NeForce/network/ftp/ftp_session.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include "../helper/utils.hpp"
using namespace neforce;
using namespace neforce::ftp;

namespace {
    ports allocate_loopback_port() {
        tcp_acceptor probe;
        probe.open(ip_address::loopback(ports{0}));
        const auto port = probe.local_endpoint()->port();
        probe.close();
        return port;
    }

    string read_line(tcp_socket& socket) {
        string line;
        char ch = 0;
        while (true) {
            const ssize_t received = socket.receive(memory_view<char>(&ch, 1));
            if (received <= 0) {
                return line;
            }
            if (ch == '\n') {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                return line;
            }
            line += ch;
        }
    }

    ftp_response read_reply(tcp_socket& socket) {
        ftp_response_parser parser;
        while (!parser.complete()) {
            const string line = read_line(socket);
            if (line.empty() && !socket.is_open()) {
                break;
            }
            parser.feed_line(line.view());
        }
        return parser.response();
    }

    void send_line(tcp_socket& socket, const string_view line) {
        const string full = string{line} + "\r\n";
        socket.send_all(memory_view<const char>(full.data(), full.size()));
    }

    path resource_file(const char* name) {
        path directory = path::current_path();
        for (int depth = 0; depth < 6; ++depth) {
            const path candidate = directory / path{name};
            if (candidate.exists()) {
                return candidate;
            }
            const path nested = directory / "tests" / "resource" / path{name};
            if (nested.exists()) {
                return nested;
            }
            directory = directory.parent_path();
        }
        return {};
    }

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

    class ftp_test_server {
    public:
        tcp_acceptor acceptor;
        thread worker;
        path root;
        string error;
        bool read_only{false};
        bool implicit_tls{false};
        bool require_tls{false};
        bool enable_tls{false};
        ports port;

        ftp_test_server() {
            port = allocate_loopback_port();
            root = filesystem::temp_directory() / path{"nexusforce_ftp_server_" + to_string(port.value())};
            filesystem::remove_all(root);
            filesystem::create_directories(root / path{"sub"});
            filesystem::create_and_write(root / path{"hello.txt"}, "hello");
#ifdef NEFORCE_PLATFORM_WINDOWS
            filesystem::create_and_write(root / path{"text.txt"}, "a\r\nb");
#else
            filesystem::create_and_write(root / path{"text.txt"}, "a\nb");
#endif
            acceptor.open(ip_address::loopback(ports{0}));
            port = acceptor.local_endpoint()->port();
        }

        ~ftp_test_server() {
            if (worker.joinable()) {
                worker.join();
            }
            acceptor.close();
            filesystem::remove_all(root);
        }

        void start() {
            worker = thread([this] { run(); });
        }

    private:
        void run() {
            try {
                tcp_socket sock = acceptor.accept();
                ftp_session session{move(sock)};
                ftp_session::config config;
                config.root = root;
                config.hostname = "nexusforce.test";
                config.data_timeout = milliseconds{5000};
                config.allow_anonymous = false;
                config.enable_utf8 = true;
                config.read_only = read_only;
                config.require_tls = require_tls;
                session.set_config(config);
                session.set_authenticator([](string_view username, string_view password, string& reason) {
                    if (username == "alice" && password == "secret") {
                        return true;
                    }
                    reason = "invalid credentials";
                    return false;
                });
                ssl_context tls{ssl_method::tls_server};
                const path certificate = resource_file("test-server.crt");
                const path key = resource_file("test-server.key");
                if (enable_tls && certificate.exists() && key.exists() && tls.load_certificate(certificate, key)) {
                    session.set_tls_context(tls);
                    if (implicit_tls) {
                        session.start_implicit_tls();
                    }
                }
                session.run();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& e) {
                error = e.what();
            }
        }
    };

    class FtpServerTest : public ::testing::Test {
    protected:
        ftp_test_server server_;

        void SetUp() override { server_.start(); }

        void TearDown() override {
            if (server_.worker.joinable()) {
                server_.worker.join();
            }
            if (!server_.error.empty()) {
                ADD_FAILURE() << "server error: " << server_.error.data();
            }
        }
    };
} // namespace

TEST_F(FtpServerTest, ClientRoundTrip) {
    ftp_client client;
    client.connect("127.0.0.1", server_.port);
    EXPECT_THROW(client.login("alice", "wrong"), ftp_exception);
    client.login("alice", "secret");

    EXPECT_EQ(client.pwd(), "/");
    client.set_utf8(true);
    client.feat();
    EXPECT_TRUE(client.supports_feature("UTF8"));
    EXPECT_TRUE(client.supports_feature("MLST"));
    EXPECT_TRUE(client.syst().find("UNIX") != string::npos);

    const auto entries = client.list("/");
    EXPECT_TRUE(has_entry(entries, "hello.txt", false));
    EXPECT_TRUE(has_entry(entries, "text.txt", false));
    EXPECT_TRUE(has_entry(entries, "sub", true));

    const auto names = client.nlst("/");
    EXPECT_EQ(names.size(), 3U);
    const auto machine_entries = client.mlsd("/");
    EXPECT_TRUE(has_entry(machine_entries, "hello.txt", false));
    EXPECT_EQ(client.mlst("hello.txt").size, 5_B);

    EXPECT_EQ(client.file_size("hello.txt"), 5U);
    EXPECT_EQ(client.modified_time("hello.txt").size(), 14U);
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    EXPECT_EQ(as_text(client.download_resume("hello.txt", 2)), "llo");

    client.upload("file with space.txt", "x", 1);
    EXPECT_TRUE(has_entry(client.list("/"), "file with space.txt", false));
    EXPECT_EQ(as_text(client.download("file with space.txt")), "x");
    client.remove("file with space.txt");

    client.upload("upload.txt", "abc", 3);
    EXPECT_EQ(client.file_size("upload.txt"), 3U);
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

    client.set_data_connection_mode(data_connection_mode::active);
    EXPECT_TRUE(has_entry(client.list("/"), "hello.txt", false));
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    client.set_data_connection_mode(data_connection_mode::passive);

    const string chinese_name = "\xE4\xB8\xAD\xE6\x96\x87.txt";
    client.upload(chinese_name, "hi", 2);
    EXPECT_TRUE(has_entry(client.list("/"), chinese_name, false));
    EXPECT_EQ(as_text(client.download(chinese_name)), "hi");
    client.remove(chinese_name);

    const path outside = filesystem::temp_directory() / path{"nexusforce_ftp_outside.txt"};
    static_cast<void>(filesystem::create_and_write(outside, "outside"));
    EXPECT_THROW(static_cast<void>(client.file_size("../nexusforce_ftp_outside.txt")), ftp_exception);
    static_cast<void>(filesystem::remove(outside));

    client.set_transfer_mode(transfer_mode::ascii);
    EXPECT_EQ(as_text(client.download("text.txt")), "a\nb");
    client.upload("ascii.txt", "x\ny", 3);
    client.set_transfer_mode(transfer_mode::binary);
    EXPECT_EQ(as_text(client.download("ascii.txt")), "x\ny");
    client.remove("ascii.txt");

    client.noop();
    client.disconnect();
}

TEST_F(FtpServerTest, RawProtocolReplies) {
    tcp_socket control;
    control.open();
    ASSERT_TRUE(control.connect(ip_address::loopback(server_.port), milliseconds{2000}));

    auto reply = read_reply(control);
    EXPECT_EQ(reply.code, 220);

    send_line(control, "FEAT");
    reply = read_reply(control);
    EXPECT_EQ(reply.code, 211);
    EXPECT_TRUE(reply.message.find("UTF8") != string::npos);
    EXPECT_TRUE(reply.message.find("MLST") != string::npos);

    send_line(control, "PWD");
    EXPECT_EQ(read_reply(control).code, 530);
    send_line(control, "PASV");
    EXPECT_EQ(read_reply(control).code, 530);
    send_line(control, "AUTH TLS");
    EXPECT_EQ(read_reply(control).code, 502);

    send_line(control, "OPTS UTF8 ON");
    EXPECT_EQ(read_reply(control).code, 200);

    send_line(control, "USER alice");
    EXPECT_EQ(read_reply(control).code, 331);
    send_line(control, "PASS secret");
    EXPECT_EQ(read_reply(control).code, 230);

    send_line(control, "MODE S");
    EXPECT_EQ(read_reply(control).code, 200);
    send_line(control, "MODE B");
    EXPECT_EQ(read_reply(control).code, 504);
    send_line(control, "STRU F");
    EXPECT_EQ(read_reply(control).code, 200);
    send_line(control, "STRU R");
    EXPECT_EQ(read_reply(control).code, 504);
    send_line(control, "TYPE E");
    EXPECT_EQ(read_reply(control).code, 504);
    send_line(control, "TYPE I");
    EXPECT_EQ(read_reply(control).code, 200);

    send_line(control, "SIZE hello.txt");
    EXPECT_EQ(read_reply(control).code, 213);
    send_line(control, "MDTM hello.txt");
    EXPECT_EQ(read_reply(control).code, 213);

    send_line(control, "CWD /sub");
    EXPECT_EQ(read_reply(control).code, 250);
    send_line(control, "PWD");
    reply = read_reply(control);
    EXPECT_EQ(reply.code, 257);
    EXPECT_TRUE(reply.message.find("/sub") != string::npos);
    send_line(control, "CDUP");
    EXPECT_EQ(read_reply(control).code, 250);

    send_line(control, "SITE CHMOD 644 hello.txt");
    EXPECT_EQ(read_reply(control).code, 502);
    send_line(control, "ALLO 1024");
    EXPECT_EQ(read_reply(control).code, 202);
    send_line(control, "CLNT test-client");
    EXPECT_EQ(read_reply(control).code, 200);
    send_line(control, "HOST example.test");
    EXPECT_EQ(read_reply(control).code, 504);
    send_line(control, "SMNT /tmp");
    EXPECT_EQ(read_reply(control).code, 502);
    send_line(control, "STOU");
    EXPECT_EQ(read_reply(control).code, 502);
    send_line(control, "ABOR");
    EXPECT_EQ(read_reply(control).code, 225);
    send_line(control, "CCC");
    EXPECT_EQ(read_reply(control).code, 503);

    send_line(control, "TYPE A");
    EXPECT_EQ(read_reply(control).code, 200);
    send_line(control, "SIZE hello.txt");
    EXPECT_EQ(read_reply(control).code, 550);
    send_line(control, "REST 1");
    EXPECT_EQ(read_reply(control).code, 550);
    send_line(control, "TYPE I");
    EXPECT_EQ(read_reply(control).code, 200);
    send_line(control, "REST 1");
    EXPECT_EQ(read_reply(control).code, 350);

    send_line(control, "CWD \xE4\xB8");
    EXPECT_EQ(read_reply(control).code, 550);

    send_line(control, "EPSV ALL");
    EXPECT_EQ(read_reply(control).code, 200);
    send_line(control, "PORT 127,0,0,1,10,20");
    EXPECT_EQ(read_reply(control).code, 501);
    send_line(control, "PASV");
    EXPECT_EQ(read_reply(control).code, 501);

    send_line(control, "STAT");
    EXPECT_EQ(read_reply(control).code, 211);
    send_line(control, "HELP");
    EXPECT_EQ(read_reply(control).code, 214);

    send_line(control, "QUIT");
    EXPECT_EQ(read_reply(control).code, 221);
    control.close();
}

TEST(FtpServerComponent, AcceptAppliesConfigAndAuthenticator) {
    const path root = filesystem::temp_directory() / path{"nexusforce_ftp_accept"};
    filesystem::remove_all(root);
    filesystem::create_directories(root);
    filesystem::create_and_write(root / path{"hello.txt"}, "hello");

    ftp_server server;
    ftp_session::config config;
    config.root = root;
    config.hostname = "accept.test";
    config.allow_anonymous = false;
    server.set_session_config(config);
    server.set_authenticator([](string_view username, string_view password, string& reason) {
        if (username == "alice" && password == "secret") {
            return true;
        }
        reason = "invalid credentials";
        return false;
    });
    server.listen(ip_address::loopback(ports{0}));
    const ports port = server.local_endpoint()->port();

    string server_error;
    thread worker([&] {
        try {
            auto session = server.accept();
            session.run();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            server_error = e.what();
        }
    });

    ftp_client client;
    client.connect("127.0.0.1", port);
    client.login("alice", "secret");
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    client.disconnect();

    if (worker.joinable()) {
        worker.join();
    }
    server.close();
    filesystem::remove_all(root);
    EXPECT_TRUE(server_error.empty()) << server_error.data();
}

TEST(FtpServerComponent, ExplicitTlsThroughServer) {
    const path certificate = resource_file("test-server.crt");
    const path key = resource_file("test-server.key");
    if (!certificate.exists() || !key.exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }

    const path root = filesystem::temp_directory() / path{"nexusforce_ftp_accept_tls"};
    filesystem::remove_all(root);
    filesystem::create_directories(root);
    filesystem::create_and_write(root / path{"hello.txt"}, "hello");

    ssl_context server_tls{ssl_method::tls_server};
    ASSERT_TRUE(server_tls.load_certificate(certificate, key));

    ftp_server server;
    ftp_session::config config;
    config.root = root;
    config.hostname = "accept.test";
    config.allow_anonymous = false;
    server.set_session_config(config);
    server.set_authenticator([](string_view username, string_view password, string& reason) {
        if (username == "alice" && password == "secret") {
            return true;
        }
        reason = "invalid credentials";
        return false;
    });
    server.set_tls_context(server_tls);
    server.listen(ip_address::loopback(ports{0}));
    const ports port = server.local_endpoint()->port();

    string server_error;
    thread worker([&] {
        try {
            auto session = server.accept();
            session.run();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            server_error = e.what();
        }
    });

    ssl_context client_tls{ssl_method::tls_client};
    client_tls.set_verify_mode(ssl_verify::none);
    ftp_client client;
    client.connect("127.0.0.1", port, tls_mode::explicit_, nullptr, &client_tls, "localhost");
    client.login("alice", "secret");
    client.set_data_protection(data_protection::private_);
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    client.disconnect();

    if (worker.joinable()) {
        worker.join();
    }
    server.close();
    filesystem::remove_all(root);
    EXPECT_TRUE(server_error.empty()) << server_error.data();
}

TEST(FtpServerPolicy, ReadOnlyBlocksWrites) {
    ftp_test_server server;
    server.read_only = true;
    server.start();

    ftp_client client;
    client.connect("127.0.0.1", server.port);
    client.login("alice", "secret");
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    EXPECT_THROW(client.upload("blocked.txt", "x", 1), ftp_exception);
    EXPECT_THROW(client.remove("hello.txt"), ftp_exception);
    EXPECT_THROW(client.mkdir("blocked"), ftp_exception);
    EXPECT_FALSE((server.root / path{"blocked.txt"}).exists());
    EXPECT_TRUE((server.root / path{"hello.txt"}).exists());
    client.disconnect();

    if (server.worker.joinable()) {
        server.worker.join();
    }
    EXPECT_TRUE(server.error.empty()) << server.error.data();
}

TEST(FtpServerPolicy, RequiresTlsBeforeLogin) {
    const path certificate = resource_file("test-server.crt");
    const path key = resource_file("test-server.key");
    if (!certificate.exists() || !key.exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }

    ftp_test_server server;
    server.require_tls = true;
    server.enable_tls = true;
    server.start();

    ssl_context client_tls{ssl_method::tls_client};
    client_tls.set_verify_mode(ssl_verify::none);
    ftp_client client;
    client.connect("127.0.0.1", server.port);
    EXPECT_THROW(client.login("alice", "secret"), ftp_exception);
    const auto upgraded = client.upgrade_tls(client_tls, "localhost");
    EXPECT_TRUE(upgraded.active);
    client.login("alice", "secret");
    client.set_data_protection(data_protection::private_);
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    client.disconnect();

    if (server.worker.joinable()) {
        server.worker.join();
    }
    EXPECT_TRUE(server.error.empty()) << server.error.data();
}

TEST(FtpServerTls, ExplicitAndImplicitTls) {
    const path certificate = resource_file("test-server.crt");
    const path key = resource_file("test-server.key");
    if (!certificate.exists() || !key.exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }

    const auto run_case = [&](const bool implicit) {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback(ports{0}));
        const ports port = acceptor.local_endpoint()->port();

        path root = filesystem::temp_directory() / path{"nexusforce_ftp_tls_" + to_string(port.value())};
        filesystem::remove_all(root);
        filesystem::create_directories(root);
        filesystem::create_and_write(root / path{"hello.txt"}, "hello");

        string server_error;
        thread worker([&] {
            try {
                tcp_socket sock = acceptor.accept();
                ftp_session session{move(sock)};
                ftp_session::config config;
                config.root = root;
                config.hostname = "nexusforce.test";
                config.data_timeout = milliseconds{5000};
                config.allow_anonymous = false;
                session.set_config(config);
                session.set_authenticator([](string_view username, string_view password, string& reason) {
                    if (username == "alice" && password == "secret") {
                        return true;
                    }
                    reason = "invalid credentials";
                    return false;
                });

                ssl_context server_tls{ssl_method::tls_server};
                if (!server_tls.load_certificate(certificate, key)) {
                    server_error = "failed to load TLS certificate";
                    return;
                }
                session.set_tls_context(server_tls);
                if (implicit) {
                    session.start_implicit_tls();
                }
                session.run();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& e) {
                server_error = e.what();
            }
        });

        ssl_context client_tls{ssl_method::tls_client};
        client_tls.set_verify_mode(ssl_verify::none);
        ftp_client client;
        client.connect("127.0.0.1", port, implicit ? tls_mode::implicit : tls_mode::explicit_, nullptr, &client_tls,
                       "localhost");
        client.login("alice", "secret");
        client.set_data_protection(data_protection::private_);
        EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
        client.upload("secure.txt", "secret", 6);
        EXPECT_EQ(as_text(client.download("secure.txt")), "secret");
        EXPECT_TRUE(client.get_tls_info().data_channel);
        client.clear_command_channel();
        EXPECT_FALSE(client.get_tls_info().active);
        EXPECT_TRUE(client.get_tls_info().data_channel);
        EXPECT_EQ(client.pwd(), "/");
        EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
        client.set_data_connection_mode(data_connection_mode::active);
        EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
        client.set_data_connection_mode(data_connection_mode::passive);
        client.set_data_protection(data_protection::clear);
        EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
        client.disconnect();

        if (worker.joinable()) {
            worker.join();
        }
        acceptor.close();
        filesystem::remove_all(root);
        EXPECT_TRUE(server_error.empty()) << server_error.data();
    };

    run_case(false);
    run_case(true);
}

TEST(FtpServerTls, ClientCertificateRequired) {
    const path certificate = resource_file("test-server.crt");
    const path key = resource_file("test-server.key");
    if (!certificate.exists() || !key.exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }

    const path root = filesystem::temp_directory() / path{"nexusforce_ftp_client_cert"};
    filesystem::remove_all(root);
    filesystem::create_directories(root);
    filesystem::create_and_write(root / path{"hello.txt"}, "hello");

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback(ports{0}));
    const ports port = acceptor.local_endpoint()->port();

    ssl_context server_tls{ssl_method::tls_server};
    ASSERT_TRUE(server_tls.load_certificate(certificate, key));
    ASSERT_TRUE(server_tls.load_verify_locations(certificate));
    server_tls.require_client_certificate();

    string server_error;
    thread worker([&] {
        try {
            tcp_socket sock = acceptor.accept();
            ftp_session session{move(sock)};
            ftp_session::config config;
            config.root = root;
            config.hostname = "client-cert.test";
            config.allow_anonymous = false;
            config.require_client_certificate = true;
            session.set_config(config);
            session.set_authenticator([](string_view username, string_view password, string& reason) {
                if (username == "alice" && password == "secret") {
                    return true;
                }
                reason = "invalid credentials";
                return false;
            });
            session.set_tls_context(server_tls);
            session.run();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            server_error = e.what();
        }
    });

    ssl_context client_tls{ssl_method::tls_client};
    client_tls.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(client_tls.load_certificate(certificate, key));

    ftp_client client;
    client.connect("127.0.0.1", port, tls_mode::explicit_, nullptr, &client_tls, "localhost");
    client.login("alice", "secret");
    EXPECT_EQ(as_text(client.download("hello.txt")), "hello");
    client.disconnect();

    if (worker.joinable()) {
        worker.join();
    }
    acceptor.close();
    filesystem::remove_all(root);
    EXPECT_TRUE(server_error.empty()) << server_error.data();
}
