#include <gtest/gtest.h>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/ftp/ftp_client.hpp>
#include <NeForce/network/ftp/ftp_server.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include "../helper/async.hpp"
using namespace neforce;
using namespace neforce::ftp;

namespace {
    struct temporary_root {
        path value;

        temporary_root() {
            value = filesystem::temp_directory() / path{"nexusforce_ftp_async_test"};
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
} // namespace

TEST(FtpAsync, ClientRoundTrip) {
    temporary_root root;
    async_server server{root.value, false, path{}, path{}};
    reactor ctx;

    ftp_client client;
    ASSERT_TRUE(test::run(ctx, client.async_connect(ip_address::loopback(server.port))));
    ASSERT_TRUE(test::run(ctx, client.async_login("alice", "secret")));

    const auto pwd = test::run(ctx, client.async_pwd());
    ASSERT_TRUE(pwd);
    EXPECT_EQ(*pwd, "/");
    const auto utf8 = test::run(ctx, client.async_set_utf8(true));
    ASSERT_TRUE(utf8) << utf8.error().message().data();

    const auto feat = test::run(ctx, client.async_feat());
    ASSERT_TRUE(feat);
    EXPECT_FALSE(feat->empty());

    const auto entries = test::run(ctx, client.async_list("/"));
    ASSERT_TRUE(entries);
    EXPECT_TRUE(has_entry(*entries, "hello.txt"));

    const auto names = test::run(ctx, client.async_nlst("/"));
    ASSERT_TRUE(names);
    EXPECT_FALSE(names->empty());

    const auto machine_entries = test::run(ctx, client.async_mlsd("/"));
    ASSERT_TRUE(machine_entries);
    EXPECT_TRUE(has_entry(*machine_entries, "hello.txt"));

    const auto size = test::run(ctx, client.async_file_size("hello.txt"));
    ASSERT_TRUE(size);
    EXPECT_EQ(*size, 5U);

    const auto modified = test::run(ctx, client.async_modified_time("hello.txt"));
    ASSERT_TRUE(modified);
    EXPECT_EQ(modified->size(), 14U);

    const auto download = test::run(ctx, client.async_download("hello.txt"));
    ASSERT_TRUE(download);
    EXPECT_EQ(as_text(*download), "hello");

    const auto resume = test::run(ctx, client.async_download_resume("hello.txt", 2));
    ASSERT_TRUE(resume);
    EXPECT_EQ(as_text(*resume), "llo");

    ASSERT_TRUE(test::run(ctx, client.async_upload("file with space.txt", "x", 1)));
    const auto spaced = test::run(ctx, client.async_download("file with space.txt"));
    ASSERT_TRUE(spaced);
    EXPECT_EQ(as_text(*spaced), "x");
    ASSERT_TRUE(test::run(ctx, client.async_remove("file with space.txt")));

    ASSERT_TRUE(test::run(ctx, client.async_upload("upload.txt", "abc", 3)));
    const auto uploaded = test::run(ctx, client.async_download("upload.txt"));
    ASSERT_TRUE(uploaded);
    EXPECT_EQ(as_text(*uploaded), "abc");

    ASSERT_TRUE(test::run(ctx, client.async_append("upload.txt", "de", 2)));
    const auto appended = test::run(ctx, client.async_download("upload.txt"));
    ASSERT_TRUE(appended);
    EXPECT_EQ(as_text(*appended), "abcde");

    ASSERT_TRUE(test::run(ctx, client.async_mkdir("newdir")));
    ASSERT_TRUE(test::run(ctx, client.async_cwd("newdir")));
    const auto nested = test::run(ctx, client.async_pwd());
    ASSERT_TRUE(nested);
    EXPECT_EQ(*nested, "/newdir");
    ASSERT_TRUE(test::run(ctx, client.async_cdup()));
    ASSERT_TRUE(test::run(ctx, client.async_rmdir("newdir")));

    ASSERT_TRUE(test::run(ctx, client.async_rename("upload.txt", "renamed.txt")));
    ASSERT_TRUE(test::run(ctx, client.async_remove("renamed.txt")));
    ASSERT_TRUE(test::run(ctx, client.async_noop()));

    client.set_data_connection_mode(data_connection_mode::active);
    const auto active_entries = test::run(ctx, client.async_list("/"));
    ASSERT_TRUE(active_entries);
    EXPECT_TRUE(has_entry(*active_entries, "hello.txt"));
    const auto active_download = test::run(ctx, client.async_download("hello.txt"));
    ASSERT_TRUE(active_download);
    EXPECT_EQ(as_text(*active_download), "hello");
    client.set_data_connection_mode(data_connection_mode::passive);

    ASSERT_TRUE(test::run(ctx, client.async_set_transfer_mode(transfer_mode::ascii)));
    const auto ascii = test::run(ctx, client.async_download("text.txt"));
    ASSERT_TRUE(ascii);
    EXPECT_EQ(as_text(*ascii), "a\nb");
    ASSERT_TRUE(test::run(ctx, client.async_set_transfer_mode(transfer_mode::binary)));

    ASSERT_TRUE(test::run(ctx, client.async_disconnect()));
    if (server.worker.joinable()) {
        server.worker.join();
    }
    EXPECT_TRUE(server.error.empty()) << server.error.data();
}

TEST(FtpAsync, FtpsAndCcc) {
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
    const auto connected = test::run(ctx, client.async_connect(ip_address::loopback(server.port), tls_mode::explicit_,
                                                               &client_tls, "localhost"));
    ASSERT_TRUE(connected) << connected.error().message().data();
    ASSERT_TRUE(test::run(ctx, client.async_login("alice", "secret")));
    ASSERT_TRUE(test::run(ctx, client.async_set_data_protection(data_protection::private_)));

    const auto secure = test::run(ctx, client.async_download("hello.txt"));
    if (!secure) {
        client.disconnect();
        if (server.worker.joinable()) {
            server.worker.join();
        }
        FAIL() << secure.error().message().data() << " server=" << server.error.data();
    }
    EXPECT_EQ(as_text(*secure), "hello");

    ASSERT_TRUE(test::run(ctx, client.async_upload("secure.txt", "secret", 6)));
    const auto uploaded = test::run(ctx, client.async_download("secure.txt"));
    ASSERT_TRUE(uploaded);
    EXPECT_EQ(as_text(*uploaded), "secret");

    ASSERT_TRUE(test::run(ctx, client.async_clear_command_channel()));
    const auto plain = test::run(ctx, client.async_pwd());
    ASSERT_TRUE(plain);
    EXPECT_EQ(*plain, "/");
    const auto after_ccc = test::run(ctx, client.async_download("hello.txt"));
    ASSERT_TRUE(after_ccc);
    EXPECT_EQ(as_text(*after_ccc), "hello");

    ASSERT_TRUE(test::run(ctx, client.async_disconnect()));
    if (server.worker.joinable()) {
        server.worker.join();
    }
    EXPECT_TRUE(server.error.empty()) << server.error.data();
}

namespace {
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
    const auto connected = test::run(ctx, client.async_connect(ip_address::loopback(port)));
    ASSERT_TRUE(connected) << connected.error().message().data();
    const auto noop = test::run(ctx, client.async_noop());
    ASSERT_TRUE(noop) << noop.error().message().data();
    ASSERT_TRUE(test::run(ctx, client.async_disconnect()));

    const auto deadline = steady_clock::now() + milliseconds{2000};
    while (!done && steady_clock::now() < deadline) {
        ctx.run_one(50);
    }
    EXPECT_TRUE(done);
    EXPECT_EQ(noop_code, 200);
    EXPECT_TRUE(error.empty()) << error.data();
    server.close();
}
