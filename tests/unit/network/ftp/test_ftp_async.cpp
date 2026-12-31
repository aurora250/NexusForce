#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/ftp/ftp_client.hpp>
#include <NeForce/network/ftp/ftp_server.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/ftp/ftp_session.hpp>
#include <helper/tls_vectors.hpp>
#include <helper/http_helpers.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <helper/async.hpp>
#include <helper/network_helpers.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;
using namespace neforce::ftp;

namespace {
    struct temporary_root {
        path value;

        temporary_root() {
            value = path{neforce::test::make_temp_path()};
            filesystem::remove_all(value);
            filesystem::create_directories(value / path{"sub"});
            filesystem::create_and_write(value / path{"hello.txt"}, "hello");
            filesystem::create_and_write(value / path{"text.txt"}, "a\nb");
        }

        ~temporary_root() { filesystem::remove_all(value); }
    };

    struct async_server {
        ftp_server server;
        ssl_context tls_context{ssl_method::tls_server};
        thread worker;
        string error;
        ports port;
        path root;

        async_server(path root_path, const bool tls, const path& certificate, const path& key) :
        root(move(root_path)) {
            ftp_session::config config;
            config.root = root;
            config.hostname = "async.test";
            config.allow_anonymous = false;
            config.data_timeout = milliseconds{5000};
            server.set_session_config(config);
            server.set_authenticator([](string_view username, string_view password, string& reason) {
                if (username == "alice" && password == "secret") {
                    return true;
                }
                reason = "invalid credentials";
                return false;
            });
            if (tls) {
                EXPECT_TRUE(tls_context.load_certificate(certificate, key));
                server.set_tls_context(tls_context);
            }
            server.listen(ip_address::loopback(ports{0}));
            port = server.local_endpoint()->port();
            worker = thread([this] {
                try {
                    auto session = server.accept();
                    session.run();
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception& e) {
                    error = e.what();
                }
            });
        }

        ~async_server() {
            if (worker.joinable()) {
                worker.join();
            }
            server.close();
        }
    };

    struct async_pair {
        tcp_socket client;
        tcp_socket server;
    };

    async_pair make_async_pair() {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback(ports{0}));
        const auto endpoint = acceptor.local_endpoint();
        EXPECT_TRUE(endpoint.has_value());
        tcp_socket client;
        client.open();
        EXPECT_TRUE(client.connect(ip_address::loopback(endpoint->port()), milliseconds{2000}));
        tcp_socket server = acceptor.accept();
        return {move(client), move(server)};
    }

    void send_text(tcp_socket& socket, const string_view text) {
        socket.send_all(memory_view<const char>(text.data(), text.size()));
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

    string as_text(const vector<char>& data) {
        return data.empty() ? string{} : string{string_view(data.data(), data.size())};
    }

    bool has_entry(const vector<ftp_client::entry>& entries, const string& name) {
        for (const auto& entry: entries) {
            if (entry.name == name) {
                return true;
            }
        }
        return false;
    }

    task<void> async_server_task(ftp_server& server, bool& done, string& error, int& noop_code) {
        auto session = co_await server.async_accept();
        if (!session) {
            error = "accept failed";
            done = true;
            co_return;
        }
        const auto greeting = co_await session->async_reply(220, "async server ready");
        if (!greeting) {
            error = "greeting failed";
            done = true;
            co_return;
        }
        const auto command = co_await session->async_read_command();
        if (!command) {
            error = "read command failed";
            done = true;
            co_return;
        }
        if (command->is("NOOP")) {
            noop_code = 200;
            const auto reply = co_await session->async_reply(200, "NOOP okay");
            if (!reply) {
                error = "NOOP reply failed";
            }
        }
        const auto quit = co_await session->async_read_command();
        if (quit && quit->is("QUIT")) {
            const auto reply = co_await session->async_reply(221, "Goodbye");
            if (!reply) {
                error = "QUIT reply failed";
            }
        }
        done = true;
    }
} // namespace


TEST(FtpAsync, ClientRoundTrip) {
    temporary_root root;
    async_server server{root.value, false, path{}, path{}};
    reactor ctx;

    ftp_client client;
    ASSERT_TRUE(::test::run(ctx, client.async_connect(ip_address::loopback(server.port))));
    ASSERT_TRUE(::test::run(ctx, client.async_login("alice", "secret")));

    const auto pwd = ::test::run(ctx, client.async_pwd());
    ASSERT_TRUE(pwd);
    EXPECT_EQ(*pwd, "/");
    const auto utf8 = ::test::run(ctx, client.async_set_utf8(true));
    ASSERT_TRUE(utf8) << utf8.error().message().data();

    const auto feat = ::test::run(ctx, client.async_feat());
    ASSERT_TRUE(feat);
    EXPECT_FALSE(feat->empty());

    const auto entries = ::test::run(ctx, client.async_list("/"));
    ASSERT_TRUE(entries);
    EXPECT_TRUE(has_entry(*entries, "hello.txt"));

    const auto names = ::test::run(ctx, client.async_nlst("/"));
    ASSERT_TRUE(names);
    EXPECT_FALSE(names->empty());

    const auto machine_entries = ::test::run(ctx, client.async_mlsd("/"));
    ASSERT_TRUE(machine_entries);
    EXPECT_TRUE(has_entry(*machine_entries, "hello.txt"));

    const auto syst = ::test::run(ctx, client.async_syst());
    ASSERT_TRUE(syst);
    EXPECT_FALSE(syst->empty());

    const auto single = ::test::run(ctx, client.async_mlst("hello.txt"));
    ASSERT_TRUE(single);
    EXPECT_TRUE(single->name.ends_with("hello.txt"));

    const auto size = ::test::run(ctx, client.async_file_size("hello.txt"));
    ASSERT_TRUE(size);
    EXPECT_EQ(*size, 5U);

    const auto modified = ::test::run(ctx, client.async_modified_time("hello.txt"));
    ASSERT_TRUE(modified);
    EXPECT_EQ(modified->size(), 14U);

    const auto download = ::test::run(ctx, client.async_download("hello.txt"));
    ASSERT_TRUE(download);
    EXPECT_EQ(as_text(*download), "hello");

    const auto resume = ::test::run(ctx, client.async_download_resume("hello.txt", 2));
    ASSERT_TRUE(resume);
    EXPECT_EQ(as_text(*resume), "llo");

    ASSERT_TRUE(::test::run(ctx, client.async_upload("file with space.txt", "x", 1)));
    const auto spaced = ::test::run(ctx, client.async_download("file with space.txt"));
    ASSERT_TRUE(spaced);
    EXPECT_EQ(as_text(*spaced), "x");
    ASSERT_TRUE(::test::run(ctx, client.async_remove("file with space.txt")));

    ASSERT_TRUE(::test::run(ctx, client.async_upload("upload.txt", "abc", 3)));
    const auto uploaded = ::test::run(ctx, client.async_download("upload.txt"));
    ASSERT_TRUE(uploaded);
    EXPECT_EQ(as_text(*uploaded), "abc");

    ASSERT_TRUE(::test::run(ctx, client.async_upload_resume("upload.txt", "bc", 2, 1)));
    const auto resumed = ::test::run(ctx, client.async_download("upload.txt"));
    ASSERT_TRUE(resumed);
    EXPECT_EQ(as_text(*resumed), "abc");

    ASSERT_TRUE(::test::run(ctx, client.async_append("upload.txt", "de", 2)));
    const auto appended = ::test::run(ctx, client.async_download("upload.txt"));
    ASSERT_TRUE(appended);
    EXPECT_EQ(as_text(*appended), "abcde");

    ASSERT_TRUE(::test::run(ctx, client.async_upload("empty.txt", "", 0)));
    const auto empty_download = ::test::run(ctx, client.async_download("empty.txt"));
    ASSERT_TRUE(empty_download);
    EXPECT_TRUE(empty_download->empty());
    ASSERT_TRUE(::test::run(ctx, client.async_mkdir("emptydir")));
    const auto empty_list = ::test::run(ctx, client.async_list("/emptydir"));
    ASSERT_TRUE(empty_list);
    EXPECT_TRUE(empty_list->empty());
    const auto empty_nlst = ::test::run(ctx, client.async_nlst("/emptydir"));
    ASSERT_TRUE(empty_nlst);
    EXPECT_TRUE(empty_nlst->empty());
    const auto empty_mlsd = ::test::run(ctx, client.async_mlsd("/emptydir"));
    ASSERT_TRUE(empty_mlsd);
    EXPECT_TRUE(empty_mlsd->empty());

    ASSERT_TRUE(::test::run(ctx, client.async_mkdir("newdir")));
    ASSERT_TRUE(::test::run(ctx, client.async_cwd("newdir")));
    const auto nested = ::test::run(ctx, client.async_pwd());
    ASSERT_TRUE(nested);
    EXPECT_EQ(*nested, "/newdir");
    ASSERT_TRUE(::test::run(ctx, client.async_cdup()));
    ASSERT_TRUE(::test::run(ctx, client.async_rmdir("newdir")));

    ASSERT_TRUE(::test::run(ctx, client.async_rename("upload.txt", "renamed.txt")));
    ASSERT_TRUE(::test::run(ctx, client.async_remove("renamed.txt")));
    ASSERT_TRUE(::test::run(ctx, client.async_noop()));

    client.set_data_connection_mode(data_connection_mode::active);
    const auto active_entries = ::test::run(ctx, client.async_list("/"));
    ASSERT_TRUE(active_entries);
    EXPECT_TRUE(has_entry(*active_entries, "hello.txt"));
    const auto active_download = ::test::run(ctx, client.async_download("hello.txt"));
    ASSERT_TRUE(active_download);
    EXPECT_EQ(as_text(*active_download), "hello");
    client.set_data_connection_mode(data_connection_mode::passive);

    ASSERT_TRUE(::test::run(ctx, client.async_set_transfer_mode(transfer_mode::ascii)));
    const auto ascii = ::test::run(ctx, client.async_download("text.txt"));
    ASSERT_TRUE(ascii);
#    ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(as_text(*ascii), "a\r\nb");
#    else
    EXPECT_EQ(as_text(*ascii), "a\nb");
#    endif
    ASSERT_TRUE(::test::run(ctx, client.async_set_transfer_mode(transfer_mode::binary)));

    ASSERT_TRUE(::test::run(ctx, client.async_disconnect()));
    if (server.worker.joinable()) {
        server.worker.join();
    }
    EXPECT_TRUE(server.error.empty()) << server.error.data();
}

TEST(FtpAsync, ClientErrorPaths) {
    temporary_root root;
    async_server server{root.value, false, path{}, path{}};
    reactor ctx;

    ftp_client client;
    const ip_address invalid;
    EXPECT_FALSE(::test::run(ctx, client.async_connect(invalid)));
    EXPECT_FALSE(
            ::test::run(ctx, client.async_connect(ip_address::loopback(server.port), tls_mode::explicit_, nullptr)));
    EXPECT_FALSE(::test::run(ctx, client.async_login("alice", "secret")));
    EXPECT_FALSE(::test::run(ctx, client.async_set_data_protection(data_protection::private_)));
    EXPECT_FALSE(::test::run(ctx, client.async_clear_command_channel()));
    EXPECT_FALSE(::test::run(ctx, client.async_set_transfer_mode(transfer_mode::ebcdic)));
    EXPECT_TRUE(::test::run(ctx, client.async_disconnect()));

    ASSERT_TRUE(::test::run(ctx, client.async_connect(ip_address::loopback(server.port))));
    ASSERT_TRUE(::test::run(ctx, client.async_login("alice", "secret")));

    ASSERT_TRUE(::test::run(ctx, client.async_set_transfer_mode(transfer_mode::ascii)));
    EXPECT_FALSE(::test::run(ctx, client.async_file_size("hello.txt")));
    EXPECT_FALSE(::test::run(ctx, client.async_download_resume("hello.txt", 1)));
    EXPECT_FALSE(::test::run(ctx, client.async_upload_resume("upload.txt", "x", 1, 1)));
    ASSERT_TRUE(::test::run(ctx, client.async_set_transfer_mode(transfer_mode::binary)));

    EXPECT_FALSE(::test::run(ctx, client.async_cwd("missing")));
    EXPECT_TRUE(::test::run(ctx, client.async_cdup()));
    EXPECT_FALSE(::test::run(ctx, client.async_rmdir("missing")));
    EXPECT_FALSE(::test::run(ctx, client.async_remove("missing")));
    EXPECT_FALSE(::test::run(ctx, client.async_rename("missing", "other")));
    EXPECT_FALSE(::test::run(ctx, client.async_file_size("missing")));
    EXPECT_FALSE(::test::run(ctx, client.async_modified_time("missing")));
    EXPECT_FALSE(::test::run(ctx, client.async_mlst("missing")));
    EXPECT_FALSE(::test::run(ctx, client.async_download("missing")));
    EXPECT_FALSE(::test::run(ctx, client.async_upload("missing/file", "x", 1)));

    EXPECT_TRUE(::test::run(ctx, client.async_disconnect()));
    if (server.worker.joinable()) {
        server.worker.join();
    }
    EXPECT_TRUE(server.error.empty()) << server.error.data();
}

TEST(FtpAsync, FtpsAndCcc) {
#    ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "FTPS CCC handshake is timing-sensitive on macOS runners";
#    endif
    const path certificate = resource_file("test-server.crt");
    const path key = resource_file("test-server.key");
    if (!certificate.exists() || !key.exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }

    temporary_root root;
    async_server server{root.value, true, certificate, key};
    reactor ctx;

    ssl_context client_tls{ssl_method::tls_client};
    client_tls.set_verify_mode(ssl_verify::none);

    ftp_client client;
    const auto connected = ::test::run(ctx, client.async_connect(ip_address::loopback(server.port), tls_mode::explicit_,
                                                                 &client_tls, "localhost"));
    ASSERT_TRUE(connected) << connected.error().message().data();
    ASSERT_TRUE(::test::run(ctx, client.async_login("alice", "secret")));
    ASSERT_TRUE(::test::run(ctx, client.async_set_data_protection(data_protection::private_)));

    const auto secure = ::test::run(ctx, client.async_download("hello.txt"));
    if (!secure) {
        client.disconnect();
        if (server.worker.joinable()) {
            server.worker.join();
        }
        FAIL() << secure.error().message().data() << " server=" << server.error.data();
    }
    EXPECT_EQ(as_text(*secure), "hello");

    ASSERT_TRUE(::test::run(ctx, client.async_upload("secure.txt", "secret", 6)));
    const auto uploaded = ::test::run(ctx, client.async_download("secure.txt"));
    ASSERT_TRUE(uploaded) << uploaded.error().message().data() << " server=" << server.error.data();
    EXPECT_EQ(as_text(*uploaded), "secret");

    ASSERT_TRUE(::test::run(ctx, client.async_clear_command_channel()));
    const auto plain = ::test::run(ctx, client.async_pwd());
    ASSERT_TRUE(plain) << plain.error().message().data();
    EXPECT_EQ(*plain, "/");
    const auto after_ccc = ::test::run(ctx, client.async_download("hello.txt"));
    ASSERT_TRUE(after_ccc);
    EXPECT_EQ(as_text(*after_ccc), "hello");

    ASSERT_TRUE(::test::run(ctx, client.async_disconnect()));
    if (server.worker.joinable()) {
        server.worker.join();
    }
    EXPECT_TRUE(server.error.empty()) << server.error.data();
}

TEST(FtpAsync, ServerAsyncPrimitives) {
    temporary_root root;
    ftp_server server;
    ftp_session::config config;
    config.root = root.value;
    config.hostname = "async.server";
    server.set_session_config(config);
    server.listen(ip_address::loopback(ports{0}));
    const ports port = server.local_endpoint()->port();

    reactor ctx;
    bool done = false;
    string error;
    int noop_code = 0;
    detach(spawn(any_executor(ctx.get_executor()), async_server_task(server, done, error, noop_code)));

    ftp_client client;
    const auto connected = ::test::run(ctx, client.async_connect(ip_address::loopback(port)));
    ASSERT_TRUE(connected) << connected.error().message().data();
    const auto noop = ::test::run(ctx, client.async_noop());
    ASSERT_TRUE(noop) << noop.error().message().data();
    ASSERT_TRUE(::test::run(ctx, client.async_disconnect()));

    const auto deadline = steady_clock::now() + milliseconds{2000};
    while (!done && steady_clock::now() < deadline) {
        ctx.run_one(50);
    }
    EXPECT_TRUE(done);
    EXPECT_EQ(noop_code, 200);
    EXPECT_TRUE(error.empty()) << error.data();
    server.close();
    ftp_server closed;
    EXPECT_FALSE(::test::run(ctx, closed.async_accept({})));
}

TEST(FtpAsync, SessionAsyncReadReplyAndErrors) {
    reactor ctx;
    auto pair = make_async_pair();
    ftp_session session{move(pair.server)};

    ASSERT_TRUE(::test::run(ctx, session.async_reply(200, "OK")));
    EXPECT_EQ(neforce::test::read_control_line(pair.client), "200 OK");
    EXPECT_FALSE(::test::run(ctx, session.async_reply(99, "bad")));
    EXPECT_FALSE(::test::run(ctx, session.async_reply(200, "bad\nline")));

    send_text(pair.client, "NOOP\r\n");
    const auto command = ::test::run(ctx, session.async_read_command());
    ASSERT_TRUE(command);
    EXPECT_TRUE(command->is("NOOP"));

    send_text(pair.client, "ABCDE x\r\n");
    EXPECT_FALSE(::test::run(ctx, session.async_read_command()));

    send_text(pair.client, "\r\n");
    EXPECT_FALSE(::test::run(ctx, session.async_read_command()));

    pair.client.close();
    EXPECT_FALSE(::test::run(ctx, session.async_read_command()));
}

TEST(FtpAsync, SessionAsyncDataSetupErrors) {
    reactor ctx;

    auto pair = make_async_pair();
    ftp_session session{move(pair.server)};
    EXPECT_FALSE(::test::run(ctx, session.async_accept_data()));

    ftp_session::config cfg;
    cfg.require_data_tls = true;
    session.set_config(cfg);
    session.enter_passive();
    EXPECT_FALSE(::test::run(ctx, session.async_accept_data()));

    auto active_pair = make_async_pair();
    ftp_session active{move(active_pair.server)};
    ftp_session::config active_cfg;
    active_cfg.allow_active = false;
    active.set_config(active_cfg);
    EXPECT_FALSE(::test::run(ctx, active.async_open_active("|1|127.0.0.1|21|", true)));

    active_cfg.allow_active = true;
    active_cfg.require_data_tls = true;
    active.set_config(active_cfg);
    EXPECT_FALSE(::test::run(ctx, active.async_open_active("|1|127.0.0.1|21|", true)));
    EXPECT_FALSE(::test::run(ctx, active.async_open_active("bad", true)));

    ftp_data_channel channel;
    EXPECT_FALSE(::test::run(ctx, active.async_start_data_tls(channel)));

    active_cfg.require_data_tls = false;
    active.set_config(active_cfg);
    ftp_data_listener listener;
    listener.open(ip_family::inet4);
    const auto port = listener.local_port();
    ASSERT_NE(port.value(), 0);
    const string argument = "|1|127.0.0.1|" + to_string(port.value()) + "|";
    auto opened = ::test::run(ctx, active.async_open_active(string_view(argument.data(), argument.size()), true));
    ASSERT_TRUE(opened) << opened.error().message().data();
    EXPECT_TRUE(opened->is_open());
    auto accepted = listener.accept(milliseconds{2000});
    ASSERT_TRUE(accepted.has_value());
    opened->close();
    accepted->close();
    listener.close();
}

TEST(FtpAsync, SessionAsyncImplicitTlsAndDataTls) {
    path cert;
    path key;
    if (!neforce::test::resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "TLS test certificate is not available";
    }
    ssl_context server_ctx{ssl_method::tls_server};
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    ssl_context client_ctx{ssl_method::tls_client};
    client_ctx.set_verify_mode(ssl_verify::none);

    reactor ctx;
    auto failed_pair = make_async_pair();
    failed_pair.client.close();
    ftp_session failed{move(failed_pair.server)};
    EXPECT_FALSE(::test::run(ctx, failed.async_accept_tls(server_ctx)));

    auto no_ctx_pair = make_async_pair();
    ftp_session no_ctx{move(no_ctx_pair.server)};
    EXPECT_FALSE(::test::run(ctx, no_ctx.async_start_implicit_tls()));

    auto tls_pair = make_async_pair();
    ftp_session tls_session{move(tls_pair.server)};
    tls_session.set_tls_context(server_ctx);
    bool client_ok = false;
    thread client_thread([&] {
        ssl_stream stream{client_ctx};
        stream.set_fd(tls_pair.client.release());
        stream.set_sni_hostname("localhost");
        client_ok = stream.connect();
        stream.close();
    });
    const auto handshake = ::test::run(ctx, tls_session.async_start_implicit_tls());
    ASSERT_TRUE(handshake) << handshake.error().message().data();
    client_thread.join();
    EXPECT_TRUE(client_ok);
    EXPECT_TRUE(tls_session.is_tls_active());

    tls_session.set_data_protection(data_protection::private_);
    const ports data_port = tls_session.enter_passive();
    bool data_client_ok = false;
    thread data_client([&] {
        tcp_socket socket;
        socket.open();
        if (!socket.connect(ip_address::loopback(data_port), milliseconds{2000})) {
            return;
        }
        ssl_stream stream{client_ctx};
        stream.set_fd(socket.release());
        stream.set_sni_hostname("localhost");
        data_client_ok = stream.connect();
        stream.close();
    });
    auto channel = ::test::run(ctx, tls_session.async_accept_data());
    data_client.join();
    ASSERT_TRUE(channel) << channel.error().message().data();
    EXPECT_TRUE(data_client_ok);
    EXPECT_TRUE(channel->is_tls_active());
    (*channel).close();

    tls_session.set_data_protection(data_protection::clear);
    const ports clear_port = tls_session.enter_passive();
    tcp_socket data_socket;
    data_socket.open();
    ASSERT_TRUE(data_socket.connect(ip_address::loopback(clear_port), milliseconds{2000}));
    auto clear_channel = ::test::run(ctx, tls_session.async_accept_data());
    ASSERT_TRUE(clear_channel) << clear_channel.error().message().data();
    EXPECT_FALSE(clear_channel->is_tls_active());
    (*clear_channel).close();
    data_socket.close();
}

TEST(FtpAsync, ServerSyncImplicitAccept) {
    path cert;
    path key;
    if (!neforce::test::resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "TLS test certificate is not available";
    }
    ssl_context server_ctx{ssl_method::tls_server};
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    ssl_context client_ctx{ssl_method::tls_client};
    client_ctx.set_verify_mode(ssl_verify::none);

    ftp_server server;
    server.set_tls_context(server_ctx);
    server.set_implicit_tls(true);
    server.listen(ip_address::loopback(ports{0}));
    const ports port = server.local_endpoint()->port();
    bool accepted = false;
    thread worker([&] {
        ftp_session session = server.accept();
        accepted = session.is_tls_active();
        session.close();
    });
    ssl_stream stream{client_ctx};
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(ip_address::loopback(port), milliseconds{2000}));
    stream.set_fd(socket.release());
    stream.set_sni_hostname("localhost");
    EXPECT_TRUE(stream.connect());
    stream.close();
    worker.join();
    EXPECT_TRUE(accepted);
    server.close();
}
#endif
