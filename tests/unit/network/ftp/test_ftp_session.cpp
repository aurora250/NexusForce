#include <NeForce/network/ftp/ftp_session.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/network/ftp/ftp_client.hpp>
#include <NeForce/network/ftp/ftp_server.hpp>
#include <helper/http_helpers.hpp>
#include <helper/network_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::read_control_line;
using namespace neforce::ftp;

namespace {
    void send_text(tcp_socket& socket, const string_view text) {
        socket.send_all(memory_view<const char>(text.data(), text.size()));
    }

    struct tcp_pair {
        tcp_socket client;
        tcp_socket server;
    };

    tcp_pair make_tcp_pair() {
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

    struct temp_root {
        path root;

        temp_root() :
        root{test::make_temp_path()} {
            filesystem::create_directories(root);
        }

        ~temp_root() { filesystem::remove_all(root); }
    };

    ftp_session::config make_session_config(const path& root) {
        ftp_session::config cfg;
        cfg.root = root;
        cfg.hostname = "testhost";
        cfg.data_timeout = milliseconds{500};
        return cfg;
    }

    string send_raw(tcp_socket& socket, const string& line) {
        const string payload = line + "\r\n";
        socket.send_all(memory_view<const char>(payload.data(), payload.size()));
        return read_control_line(socket);
    }

    string read_reply_block(tcp_socket& socket) {
        string first = read_control_line(socket);
        string result = first;
        if (first.size() >= 4 && first[3] == '-') {
            const string_view code{first.data(), 3};
            while (true) {
                string line = read_control_line(socket);
                result += '\n';
                result += line;
                if (line.size() >= 4 && line.starts_with(code) && line[3] == ' ') {
                    break;
                }
                if (line.empty()) {
                    break;
                }
            }
        }
        return result;
    }

    string send_and_read_reply(tcp_socket& socket, const string& line) {
        const string payload = line + "\r\n";
        socket.send_all(memory_view<const char>(payload.data(), payload.size()));
        return read_reply_block(socket);
    }

    struct raw_session {
        tcp_pair pair;
        ftp_session session;
        thread worker;
        string error;

        explicit raw_session(ftp_session::config cfg) :
        pair(make_tcp_pair()),
        session(move(pair.server)) {
            session.set_config(move(cfg));
        }

        void start() {
            worker = thread([this] {
                try {
                    session.run();
                } catch (const exception& e) {
                    error = e.what();
                }
            });
        }

        ~raw_session() {
            if (pair.client.is_open()) {
                pair.client.close();
            }
            if (worker.joinable()) {
                worker.join();
            }
        }
    };

    string collect_data(tcp_socket& socket) {
        string result;
        char buffer[256]{};
        while (true) {
            const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (received <= 0) {
                break;
            }
            result.append(buffer, static_cast<size_t>(received));
        }
        return result;
    }

    ftp_session::config make_client_config() {
        ftp_session::config cfg;
        cfg.hostname = "testhost";
        cfg.data_timeout = milliseconds{2000};
        return cfg;
    }

    struct client_server {
        temp_root dir;
        ftp_server server;
        thread worker;
        string error;
        atomic<bool> running{true};
        ports port{};
        bool started{false};

        explicit client_server(ftp_session::config cfg) {
            cfg.root = dir.root;
            server.set_session_config(move(cfg));
        }

        void start() {
            server.listen(ip_address::loopback(ports{0}));
            const auto endpoint = server.local_endpoint();
            EXPECT_TRUE(endpoint.has_value());
            port = endpoint->port();
            server.set_nonblocking(true);
            started = true;
            worker = thread([this] {
                try {
                    while (running.load()) {
                        auto session = server.accept_nonblock();
                        if (session) {
                            session->run();
                            break;
                        }
                        this_thread::sleep_for_ms(2);
                    }
                } catch (const exception& e) {
                    error = e.what();
                }
            });
        }

        void stop() {
            running.store(false);
            server.close();
            if (worker.joinable()) {
                worker.join();
            }
        }

        ~client_server() { stop(); }
    };

    void send_reply(tcp_socket& socket, const string& reply) {
        const string payload = reply + "\r\n";
        socket.send_all(memory_view<const char>(payload.data(), payload.size()));
    }

    void send_raw_text(tcp_socket& socket, const string& text) {
        socket.send_all(memory_view<const char>(text.data(), text.size()));
    }

    class fake_ftp_server {
    public:
        tcp_acceptor acceptor;
        ports port{};
        atomic<bool> running{true};
        string error;

        fake_ftp_server() {
            acceptor.open(ip_address::loopback(ports{0}));
            const auto endpoint = acceptor.local_endpoint();
            EXPECT_TRUE(endpoint.has_value());
            port = endpoint->port();
            acceptor.set_nonblocking(true);
        }

        template <typename Handler>
        void start(Handler handler) {
            worker_ = thread([this, handler]() mutable {
                try {
                    while (running.load()) {
                        auto socket = acceptor.accept_nonblock();
                        if (socket) {
                            socket->set_receive_timeout(milliseconds{3000});
                            socket->set_send_timeout(milliseconds{3000});
                            handler(*socket);
                            break;
                        }
                        this_thread::sleep_for_ms(2);
                    }
                } catch (const exception& e) {
                    error = e.what();
                }
            });
        }

        void stop() {
            running.store(false);
            acceptor.close();
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        ~fake_ftp_server() { stop(); }

    private:
        thread worker_;
    };

    string string_from_chars(const vector<char>& data) {
        return data.empty() ? string{} : string{string_view(data.data(), data.size())};
    }

    optional<tcp_socket> accept_within(tcp_acceptor& acceptor, const milliseconds timeout) {
        acceptor.set_nonblocking(true);
        const auto deadline = steady_clock::now() + timeout;
        while (true) {
            auto socket = acceptor.accept_nonblock();
            if (socket) {
                return socket;
            }
            if (steady_clock::now() >= deadline) {
                return {};
            }
            this_thread::sleep_for_ms(2);
        }
    }

    string pasv_reply_for(const ports port) {
        return "227 Entering Passive Mode (127,0,0,1," + to_string(port.value() >> 8) + "," +
               to_string(port.value() & 0xFF) + ")";
    }
} // namespace


TEST(FtpSession, PassiveModeRoundTrip) {
    auto pair = make_tcp_pair();
    ftp_session session{move(pair.server)};

    session.enter_passive(ip_family::inet4);
    session.reply_pasv();
    const string reply = read_control_line(pair.client);
    ASSERT_TRUE(reply.starts_with("227 "));

    const auto port = parse_pasv_port(reply.view());
    ASSERT_TRUE(port.has_value());

    tcp_socket data_client;
    data_client.open(ip_family::inet4);
    ASSERT_TRUE(data_client.connect(ip_address::loopback(*port), milliseconds{2000}));

    auto data = session.accept_data(milliseconds{2000});
    ASSERT_TRUE(data.has_value());
    data->write_all("payload", 7);

    char buffer[16]{};
    const ssize_t received = data_client.receive(memory_view<char>(buffer, sizeof(buffer)));
    EXPECT_EQ(received, 7);
    EXPECT_EQ(string_view(buffer, 7), "payload");
}

TEST(FtpSession, RejectsSpoofedActiveModeAddress) {
    auto pair = make_tcp_pair();
    ftp_session session{move(pair.server)};

    const auto spoofed = ip_address::parse("10.0.0.1", ports{2580});
    ASSERT_TRUE(spoofed.has_value());
    const string argument = format_port_argument(*spoofed, ports{2580});
    EXPECT_THROW(static_cast<void>(session.open_active(argument.view(), false)), ftp_exception);
}

TEST(FtpSession, PublicCommandSurface) {
    temp_root root;
    raw_session runner{make_session_config(root.root)};
    runner.start();

    EXPECT_EQ(read_control_line(runner.pair.client), "220 testhost FTP server ready");
    EXPECT_EQ(send_raw(runner.pair.client, "NOOP"), "200 NOOP okay");
    EXPECT_EQ(send_raw(runner.pair.client, "SYST"), "215 UNIX Type: L8");
    const string help = send_and_read_reply(runner.pair.client, "HELP");
    EXPECT_TRUE(help.starts_with("214-Commands:"));
    EXPECT_TRUE(help.contains("214 End"));
    EXPECT_EQ(send_raw(runner.pair.client, "CLNT test"), "200 CLNT accepted");
    EXPECT_EQ(send_raw(runner.pair.client, "HOST example"), "504 HOST is not supported");
    EXPECT_EQ(send_raw(runner.pair.client, "ALLO 100"), "202 ALLO is not required");
    EXPECT_EQ(send_raw(runner.pair.client, "ACCT x"), "332 Need account for login");
    EXPECT_EQ(send_raw(runner.pair.client, "USER"), "501 USER requires a user name");
    EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS guest@"), "230 Anonymous login okay");
    EXPECT_EQ(send_raw(runner.pair.client, "TYPE"), "501 TYPE requires an argument");
    EXPECT_EQ(send_raw(runner.pair.client, "TYPE E"), "504 Unsupported TYPE");
    EXPECT_EQ(send_raw(runner.pair.client, "TYPE A"), "200 Type set to A");
    EXPECT_EQ(send_raw(runner.pair.client, "TYPE a"), "200 Type set to A");
    EXPECT_EQ(send_raw(runner.pair.client, "TYPE I"), "200 Type set to I");
    EXPECT_EQ(send_raw(runner.pair.client, "TYPE i"), "200 Type set to I");
    EXPECT_EQ(send_raw(runner.pair.client, "MODE S"), "200 Mode set to Stream");
    EXPECT_EQ(send_raw(runner.pair.client, "MODE B"), "504 Only stream mode is supported");
    EXPECT_EQ(send_raw(runner.pair.client, "STRU F"), "200 Structure set to File");
    EXPECT_EQ(send_raw(runner.pair.client, "STRU R"), "504 Only file structure is supported");
    EXPECT_EQ(send_raw(runner.pair.client, "OPTS UTF8 ON"), "200 UTF8 mode enabled");
    EXPECT_EQ(send_raw(runner.pair.client, "OPTS UTF8 OFF"), "200 UTF8 mode disabled");
    EXPECT_EQ(send_raw(runner.pair.client, "OPTS MLST type;"), "200 MLST options accepted");
    EXPECT_EQ(send_raw(runner.pair.client, "OPTS NOPE"), "501 Unsupported OPTS parameter");
    EXPECT_EQ(send_raw(runner.pair.client, "PBSZ 0"), "200 PBSZ=0");
    EXPECT_EQ(send_raw(runner.pair.client, "PROT P"), "534 TLS required for PROT P");
    EXPECT_EQ(send_raw(runner.pair.client, "PROT C"), "200 Data protection level set to Clear");
    EXPECT_EQ(send_raw(runner.pair.client, "PROT X"), "504 Unsupported PROT level");
    EXPECT_EQ(send_raw(runner.pair.client, "ABOR"), "225 No transfer in progress");
    EXPECT_EQ(send_raw(runner.pair.client, "SITE CHMOD 644 x"), "502 SITE is not supported");
    EXPECT_EQ(send_raw(runner.pair.client, "SMNT /x"), "502 SMNT is not supported");
    EXPECT_EQ(send_raw(runner.pair.client, "STOU x"), "502 STOU is not supported");
    const string stat_reply = send_and_read_reply(runner.pair.client, "STAT");
    EXPECT_TRUE(stat_reply.starts_with("211-Status:"));
    EXPECT_TRUE(stat_reply.contains("Logged in as anonymous"));
    EXPECT_TRUE(stat_reply.contains("TYPE: I"));
    EXPECT_EQ(send_raw(runner.pair.client, "CWD /"), "250 Directory changed");
    const string feat_block = send_and_read_reply(runner.pair.client, "FEAT");
    EXPECT_TRUE(feat_block.starts_with("211-Features:"));
    EXPECT_TRUE(feat_block.contains(" UTF8"));
    EXPECT_TRUE(feat_block.contains(" MLSD"));
    EXPECT_FALSE(feat_block.contains(" AUTH TLS"));
    EXPECT_TRUE(feat_block.contains("211 End"));
    EXPECT_EQ(send_raw(runner.pair.client, "NOPE"), "502 Command not implemented");
    EXPECT_EQ(send_raw(runner.pair.client, "REIN"), "220 Service ready for new user");
    EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
    runner.worker.join();
    EXPECT_TRUE(runner.error.empty());
}

TEST(FtpSession, AuthenticationFlows) {
    temp_root root;
    auto cfg = make_session_config(root.root);
    raw_session runner{cfg};
    runner.session.set_authenticator([](const string_view username, const string_view password, string& reason) {
        if (username == "alice" && password == "secret") {
            return true;
        }
        if (username == "silent") {
            reason.clear();
            return false;
        }
        reason = "denied for " + string{username};
        return false;
    });
    runner.start();
    read_control_line(runner.pair.client);

    EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "503 Send USER first");
    EXPECT_EQ(send_raw(runner.pair.client, "USER alice"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS wrong"), "530 denied for alice");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS secret"), "230 User logged in");
    EXPECT_EQ(send_raw(runner.pair.client, "ACCT any"), "202 ACCT not required");
    EXPECT_EQ(send_raw(runner.pair.client, "PWD"), "257 \"/\"");
    EXPECT_EQ(send_raw(runner.pair.client, "USER silent"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "530 Login incorrect");
    EXPECT_EQ(send_raw(runner.pair.client, "USER bob"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS bob"), "530 denied for bob");
    EXPECT_EQ(send_raw(runner.pair.client, "PWD"), "530 Please log in first");
    EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS guest@"), "230 Anonymous login okay");
    EXPECT_EQ(send_raw(runner.pair.client, "REIN"), "220 Service ready for new user");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS again"), "503 Send USER first");
    EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
    runner.worker.join();
    EXPECT_TRUE(runner.error.empty());
}

TEST(FtpSession, AnonymousDisabledAndRequireTlsPolicy) {
    temp_root root;
    {
        auto cfg = make_session_config(root.root);
        cfg.allow_anonymous = false;
        raw_session runner{cfg};
        runner.start();
        read_control_line(runner.pair.client);
        EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
        EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "530 Login incorrect");
        EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
        runner.worker.join();
    }
    {
        auto cfg = make_session_config(root.root);
        cfg.require_tls = true;
        raw_session runner{cfg};
        runner.start();
        read_control_line(runner.pair.client);
        EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "534 Policy requires TLS before login");
        EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "503 Send USER first");
        EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
        runner.worker.join();
    }
    {
        auto cfg = make_session_config(root.root);
        cfg.enable_utf8 = false;
        raw_session runner{cfg};
        runner.start();
        read_control_line(runner.pair.client);
        EXPECT_EQ(send_raw(runner.pair.client, "OPTS UTF8 ON"), "502 UTF8 is disabled");
        EXPECT_EQ(send_raw(runner.pair.client, "OPTS UTF8 OFF"), "200 UTF8 mode disabled");
        EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
        runner.worker.join();
    }
}

TEST(FtpSession, DirectoryAndFileOperations) {
    temp_root root;
    filesystem::create_directories(root.root / "sub");
    ASSERT_TRUE(filesystem::create_and_write(root.root / "hello.txt", "hello-world"));
    ASSERT_TRUE(filesystem::create_and_write(root.root / "sub" / "inner.txt", "inner"));
    raw_session runner{make_session_config(root.root)};
    runner.start();
    read_control_line(runner.pair.client);
    EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS a@"), "230 Anonymous login okay");

    EXPECT_EQ(send_raw(runner.pair.client, "PWD"), "257 \"/\"");
    EXPECT_EQ(send_raw(runner.pair.client, "CWD /sub"), "250 Directory changed");
    EXPECT_EQ(send_raw(runner.pair.client, "PWD"), "257 \"/sub\"");
    EXPECT_EQ(send_raw(runner.pair.client, "CDUP"), "250 Directory changed");
    EXPECT_EQ(send_raw(runner.pair.client, "PWD"), "257 \"/\"");
    EXPECT_TRUE(send_raw(runner.pair.client, "CWD /missing").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "CWD /hello.txt").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "CWD /bad\\name").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "CWD \xC3").starts_with("550 "));
    EXPECT_EQ(send_raw(runner.pair.client, "OPTS UTF8 OFF"), "200 UTF8 mode disabled");
    string raw_invalid{"CWD \xC3"};
    EXPECT_TRUE(send_raw(runner.pair.client, raw_invalid).starts_with("550 "));
    EXPECT_EQ(send_raw(runner.pair.client, "CWD .."), "250 Directory changed");
    EXPECT_EQ(send_raw(runner.pair.client, "PWD"), "257 \"/\"");

    EXPECT_TRUE(send_raw(runner.pair.client, "MKD /newdir").starts_with("257 \"/newdir\" created"));
    EXPECT_EQ(send_raw(runner.pair.client, "MKD /newdir"), "550 Directory already exists");
    EXPECT_EQ(send_raw(runner.pair.client, "MKD /missing/child"), "550 Parent directory is invalid");
#ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(send_raw(runner.pair.client, "MKD /dir\"quote").starts_with("257 "));
    EXPECT_EQ(send_raw(runner.pair.client, "CWD /dir\"quote"), "250 Directory changed");
    EXPECT_EQ(send_raw(runner.pair.client, "PWD"), "257 \"/dir\"\"quote\"");
    EXPECT_EQ(send_raw(runner.pair.client, "CDUP"), "250 Directory changed");
#endif
    EXPECT_EQ(send_raw(runner.pair.client, "RMD /"), "550 Cannot remove the root directory");
    EXPECT_EQ(send_raw(runner.pair.client, "RMD /sub"), "550 Cannot remove directory (not empty or permission denied)");
#ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(send_raw(runner.pair.client, "RMD /dir\"quote"), "250 Directory removed");
#endif
    EXPECT_TRUE(send_raw(runner.pair.client, "RMD /newdir").starts_with("250 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "RMD /missing").starts_with("550 "));

    EXPECT_EQ(send_raw(runner.pair.client, "TYPE A"), "200 Type set to A");
    EXPECT_EQ(send_raw(runner.pair.client, "SIZE /hello.txt"), "550 SIZE requires binary transfer mode");
    EXPECT_EQ(send_raw(runner.pair.client, "TYPE I"), "200 Type set to I");
    EXPECT_EQ(send_raw(runner.pair.client, "SIZE /hello.txt"), "213 11");
    EXPECT_TRUE(send_raw(runner.pair.client, "SIZE /sub").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "SIZE /missing").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "MDTM /hello.txt").starts_with("213 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "MDTM /missing").starts_with("550 "));

    EXPECT_EQ(send_raw(runner.pair.client, "TYPE A"), "200 Type set to A");
    EXPECT_EQ(send_raw(runner.pair.client, "REST 1"), "550 REST requires binary transfer mode");
    EXPECT_EQ(send_raw(runner.pair.client, "TYPE I"), "200 Type set to I");
    EXPECT_EQ(send_raw(runner.pair.client, "REST abc"), "501 Invalid REST offset");
    EXPECT_EQ(send_raw(runner.pair.client, "REST"), "501 Invalid REST offset");
    EXPECT_EQ(send_raw(runner.pair.client, "REST 3"), "350 Restarting at 3");
    EXPECT_EQ(send_raw(runner.pair.client, "REST 0"), "350 Restarting at 0");

    const string mlst_file = send_and_read_reply(runner.pair.client, "MLST /hello.txt");
    EXPECT_TRUE(mlst_file.starts_with("250-Listing /hello.txt"));
    EXPECT_TRUE(mlst_file.contains("type=file;size=11;"));
    const string mlst_dir_reply = send_and_read_reply(runner.pair.client, "MLST /sub");
    EXPECT_TRUE(mlst_dir_reply.contains("type=dir;"));
    EXPECT_TRUE(send_raw(runner.pair.client, "MLST /missing").starts_with("550 "));
    const string stat_reply = send_and_read_reply(runner.pair.client, "STAT /hello.txt");
    EXPECT_TRUE(stat_reply.contains("type=file;size=11;"));
    const string stat_all = send_and_read_reply(runner.pair.client, "STAT");
    EXPECT_TRUE(stat_all.contains("Logged in as anonymous"));
    EXPECT_TRUE(stat_all.contains("TYPE: I"));
    EXPECT_TRUE(stat_all.contains("Connected from"));
    EXPECT_TRUE(send_raw(runner.pair.client, "STAT /missing").starts_with("550 "));

    EXPECT_TRUE(send_raw(runner.pair.client, "RNFR /").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "RNFR /missing").starts_with("550 "));
    EXPECT_EQ(send_raw(runner.pair.client, "RNFR /hello.txt"), "350 Ready for RNTO");
    EXPECT_EQ(send_raw(runner.pair.client, "RNTO /renamed.txt"), "250 Rename successful");
    EXPECT_EQ(send_raw(runner.pair.client, "RNTO /again.txt"), "503 RNTO requires RNFR");
    EXPECT_EQ(send_raw(runner.pair.client, "RNFR /renamed.txt"), "350 Ready for RNTO");
    EXPECT_EQ(send_raw(runner.pair.client, "RNTO /no_parent/file.txt"), "550 Target parent directory is invalid");
    EXPECT_EQ(send_raw(runner.pair.client, "RNTO /retry.txt"), "503 RNTO requires RNFR");
    EXPECT_EQ(send_raw(runner.pair.client, "RNFR /renamed.txt"), "350 Ready for RNTO");
    EXPECT_EQ(send_raw(runner.pair.client, "RNTO /sub/renamed.txt"), "250 Rename successful");
    EXPECT_TRUE(send_raw(runner.pair.client, "DELE /sub").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "DELE /missing").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "DELE /sub/renamed.txt").starts_with("250 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "DELE /sub/renamed.txt").starts_with("550 "));

    EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
    runner.worker.join();
    EXPECT_TRUE(runner.error.empty());
}

TEST(FtpSession, ReadOnlyAndDataModeErrors) {
    temp_root root;
    filesystem::create_directories(root.root / "dir");
    {
        auto cfg = make_session_config(root.root);
        cfg.read_only = true;
        raw_session runner{cfg};
        runner.start();
        read_control_line(runner.pair.client);
        EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
        EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "230 Anonymous login okay");
        EXPECT_EQ(send_raw(runner.pair.client, "MKD /x"), "550 Server is read-only");
        EXPECT_EQ(send_raw(runner.pair.client, "RMD /dir"), "550 Server is read-only");
        EXPECT_EQ(send_raw(runner.pair.client, "DELE /x"), "550 Server is read-only");
        EXPECT_EQ(send_raw(runner.pair.client, "RNFR /x"), "550 Server is read-only");
        EXPECT_EQ(send_raw(runner.pair.client, "RNTO /y"), "550 Server is read-only");
        EXPECT_EQ(send_raw(runner.pair.client, "STOR /x"), "550 Server is read-only");
        EXPECT_EQ(send_raw(runner.pair.client, "APPE /x"), "550 Server is read-only");
        EXPECT_EQ(send_raw(runner.pair.client, "LIST"), "425 Use PASV/EPSV/PORT/EPRT first");
        EXPECT_EQ(send_raw(runner.pair.client, "NLST"), "425 Use PASV/EPSV/PORT/EPRT first");
        EXPECT_EQ(send_raw(runner.pair.client, "MLSD"), "425 Use PASV/EPSV/PORT/EPRT first");
        EXPECT_EQ(send_raw(runner.pair.client, "RETR /x"), "425 Use PASV/EPSV/PORT/EPRT first");
        EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
        runner.worker.join();
    }
    {
        auto cfg = make_session_config(root.root);
        cfg.allow_passive = false;
        cfg.allow_active = false;
        raw_session runner{cfg};
        runner.start();
        read_control_line(runner.pair.client);
        EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
        EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "230 Anonymous login okay");
        EXPECT_EQ(send_raw(runner.pair.client, "PASV"), "502 Passive mode is disabled");
        EXPECT_EQ(send_raw(runner.pair.client, "EPSV"), "502 Passive mode is disabled");
        EXPECT_EQ(send_raw(runner.pair.client, "PORT 127,0,0,1,10,20"), "502 Active mode is disabled");
        EXPECT_EQ(send_raw(runner.pair.client, "EPRT |1|127.0.0.1|2580|"), "502 Active mode is disabled");
        EXPECT_EQ(send_raw(runner.pair.client, "PORT bad"), "502 Active mode is disabled");
        EXPECT_EQ(send_raw(runner.pair.client, "EPRT bad"), "502 Active mode is disabled");
        EXPECT_EQ(send_raw(runner.pair.client, "EPSV ALL"), "200 EPSV ALL accepted");
        EXPECT_EQ(send_raw(runner.pair.client, "PASV"), "501 EPSV ALL is active; use EPSV");
        EXPECT_EQ(send_raw(runner.pair.client, "PORT 127,0,0,1,10,20"), "501 EPSV ALL is active; use EPSV");
        EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
        runner.worker.join();
    }
}

TEST(FtpSession, PassiveModeTransferCommands) {
    temp_root root;
    filesystem::create_directories(root.root / "sub");
    ASSERT_TRUE(filesystem::create_and_write(root.root / "alpha.txt", "alpha-content"));
    ASSERT_TRUE(filesystem::create_and_write(root.root / "sub" / "beta.txt", "beta"));
    raw_session runner{make_session_config(root.root)};
    runner.start();
    read_control_line(runner.pair.client);
    EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "230 Anonymous login okay");

    auto open_passive = [&]() {
        send_text(runner.pair.client, "PASV\r\n");
        const string reply = read_control_line(runner.pair.client);
        EXPECT_TRUE(reply.starts_with("227 "));
        const auto port = parse_pasv_port(reply.view());
        EXPECT_TRUE(port.has_value());
        tcp_socket data;
        data.open(ip_family::inet4);
        EXPECT_TRUE(data.connect(ip_address::loopback(*port), milliseconds{2000}));
        return data;
    };

    auto transfer = [&](const string& command, const string& expected_start, const bool expect_data) {
        tcp_socket data = open_passive();
        string payload = command + "\r\n";
        runner.pair.client.send_all(memory_view<const char>(payload.data(), payload.size()));
        const string preliminary = read_control_line(runner.pair.client);
        EXPECT_EQ(preliminary, expected_start);
        string content;
        if (expect_data) {
            content = collect_data(data);
        }
        data.close();
        const string completion = read_control_line(runner.pair.client);
        EXPECT_EQ(completion, "226 Transfer complete");
        return content;
    };

    const string list_data = transfer("LIST", "150 Opening data connection for file list", true);
    EXPECT_TRUE(list_data.starts_with("total 2\r\n"));
    EXPECT_TRUE(list_data.contains("alpha.txt"));
    EXPECT_TRUE(list_data.contains("sub"));
    const string nlst_data = transfer("NLST /", "150 Opening data connection for file list", true);
    EXPECT_TRUE(nlst_data.contains("alpha.txt\r\n"));
    const string mlsd_data = transfer("MLSD /", "150 Opening data connection for MLSD", true);
    EXPECT_TRUE(mlsd_data.contains("type=file;size=13;"));
    EXPECT_TRUE(mlsd_data.contains("type=dir;"));
    const string retr_data = transfer("RETR /alpha.txt", "150 Opening data connection for RETR", true);
    EXPECT_EQ(retr_data, "alpha-content");

    send_text(runner.pair.client, "REST 6\r\n");
    EXPECT_EQ(read_control_line(runner.pair.client), "350 Restarting at 6");
    const string resumed = transfer("RETR /alpha.txt", "150 Opening data connection for RETR", true);
    EXPECT_EQ(resumed, "content");

    send_text(runner.pair.client, "REST 100\r\n");
    EXPECT_EQ(read_control_line(runner.pair.client), "350 Restarting at 100");
    send_text(runner.pair.client, "PASV\r\n");
    EXPECT_TRUE(read_control_line(runner.pair.client).starts_with("227 "));
    EXPECT_EQ(send_raw(runner.pair.client, "RETR /alpha.txt"), "554 Restart offset exceeds file size");

    send_text(runner.pair.client, "TYPE A\r\n");
    EXPECT_EQ(read_control_line(runner.pair.client), "200 Type set to A");
    const string ascii_data = transfer("RETR /alpha.txt", "150 Opening data connection for RETR", true);
    EXPECT_EQ(ascii_data, "alpha-content");

    tcp_socket store_data = open_passive();
    send_text(runner.pair.client, "STOR /stored.txt\r\n");
    EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for STOR");
    send_text(store_data, "new content");
    store_data.close();
    EXPECT_EQ(read_control_line(runner.pair.client), "226 Transfer complete");
    EXPECT_EQ(filesystem::size(root.root / "stored.txt").bytes(), 11U);

    tcp_socket append_data = open_passive();
    send_text(runner.pair.client, "APPE /stored.txt\r\n");
    EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for APPE");
    send_text(append_data, "!");
    append_data.close();
    EXPECT_EQ(read_control_line(runner.pair.client), "226 Transfer complete");
    EXPECT_EQ(filesystem::size(root.root / "stored.txt").bytes(), 12U);

    send_text(runner.pair.client, "TYPE I\r\n");
    EXPECT_EQ(read_control_line(runner.pair.client), "200 Type set to I");
    send_text(runner.pair.client, "REST 3\r\n");
    EXPECT_EQ(read_control_line(runner.pair.client), "350 Restarting at 3");
    tcp_socket resume_store = open_passive();
    send_text(runner.pair.client, "STOR /stored.txt\r\n");
    EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for STOR");
    send_text(resume_store, "XY");
    resume_store.close();
    EXPECT_EQ(read_control_line(runner.pair.client), "226 Transfer complete");
    const file check_file{root.root / "stored.txt"};
    EXPECT_EQ(check_file.read_binary(), "newXYontent!");

    tcp_socket empty_store = open_passive();
    send_text(runner.pair.client, "STOR /empty.txt\r\n");
    EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for STOR");
    empty_store.close();
    EXPECT_EQ(read_control_line(runner.pair.client), "226 Transfer complete");
    EXPECT_TRUE((root.root / "empty.txt").exists());

    EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
    runner.worker.join();
    EXPECT_TRUE(runner.error.empty());
}

TEST(FtpSession, PassiveTransferErrorBranches) {
    temp_root root;
    filesystem::create_directories(root.root / "dir");
    ASSERT_TRUE(filesystem::create_and_write(root.root / "data.txt", "payload"));
    auto cfg = make_session_config(root.root);
    cfg.max_file_size = byte_size{4};
    raw_session runner{cfg};
    runner.start();
    read_control_line(runner.pair.client);
    EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "230 Anonymous login okay");

    auto open_passive = [&]() {
        send_text(runner.pair.client, "PASV\r\n");
        const string reply = read_control_line(runner.pair.client);
        EXPECT_TRUE(reply.starts_with("227 "));
        const auto port = parse_pasv_port(reply.view());
        EXPECT_TRUE(port.has_value());
        tcp_socket data;
        data.open(ip_family::inet4);
        EXPECT_TRUE(data.connect(ip_address::loopback(*port), milliseconds{2000}));
        return data;
    };

    EXPECT_TRUE(send_raw(runner.pair.client, "PASV").starts_with("227 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "LIST /missing").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "MLSD /missing").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "LIST /sub-not-dir").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "RETR /missing").starts_with("550 "));
    EXPECT_TRUE(send_raw(runner.pair.client, "RETR /dir").starts_with("550 "));
    EXPECT_EQ(send_raw(runner.pair.client, "STOR /no_parent/x"), "550 Target parent directory is invalid");
    EXPECT_EQ(send_raw(runner.pair.client, "STOR /dir"), "550 Target is a directory");

    {
        tcp_socket data = open_passive();
        send_text(runner.pair.client, "STOR /exact.txt\r\n");
        EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for STOR");
        send_text(data, "1234");
        data.close();
        EXPECT_EQ(read_control_line(runner.pair.client), "226 Transfer complete");
        EXPECT_EQ(filesystem::size(root.root / "exact.txt").bytes(), 4U);
    }
    {
        tcp_socket data = open_passive();
        send_text(runner.pair.client, "STOR /big.txt\r\n");
        EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for STOR");
        send_text(data, "12345");
        data.close();
        EXPECT_EQ(read_control_line(runner.pair.client), "552 File exceeds the configured limit");
        EXPECT_FALSE((root.root / "big.txt").exists());
    }
    {
        tcp_socket data = open_passive();
        send_text(runner.pair.client, "STOR /big2.txt\r\n");
        EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for STOR");
        send_text(data, "too-large");
        data.close();
        EXPECT_EQ(read_control_line(runner.pair.client), "552 Transfer failed or file exceeds the configured limit");
        EXPECT_FALSE((root.root / "big2.txt").exists());
    }
    {
        send_text(runner.pair.client, "PASV\r\n");
        const string reply = read_control_line(runner.pair.client);
        const auto port = parse_pasv_port(reply.view());
        ASSERT_TRUE(port.has_value());
        send_text(runner.pair.client, "STOR /timeout.txt\r\n");
        EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for STOR");
        EXPECT_EQ(read_control_line(runner.pair.client), "552 Transfer failed or file exceeds the configured limit");
    }
    {
        send_text(runner.pair.client, "PASV\r\n");
        const string reply = read_control_line(runner.pair.client);
        const auto port = parse_pasv_port(reply.view());
        ASSERT_TRUE(port.has_value());
        send_text(runner.pair.client, "LIST\r\n");
        EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for file list");
        EXPECT_EQ(read_control_line(runner.pair.client), "425 Timed out waiting for data connection");
    }
    {
        send_text(runner.pair.client, "PASV\r\n");
        const string reply = read_control_line(runner.pair.client);
        const auto port = parse_pasv_port(reply.view());
        ASSERT_TRUE(port.has_value());
        send_text(runner.pair.client, "RETR /data.txt\r\n");
        EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for RETR");
        EXPECT_TRUE(read_control_line(runner.pair.client).starts_with("426 "));
    }
    {
        send_text(runner.pair.client, "EPSV\r\n");
        const string epsv_reply = read_control_line(runner.pair.client);
        EXPECT_TRUE(epsv_reply.starts_with("229 "))
                << "len=" << epsv_reply.size() << " first=" << static_cast<int>(epsv_reply.empty() ? 0 : epsv_reply[0]);
    }
    {
        auto require_cfg = make_session_config(root.root);
        require_cfg.require_data_tls = true;
        raw_session runner2{require_cfg};
        runner2.start();
        read_control_line(runner2.pair.client);
        EXPECT_EQ(send_raw(runner2.pair.client, "USER anonymous"), "331 User name okay, need password");
        EXPECT_EQ(send_raw(runner2.pair.client, "PASS x"), "230 Anonymous login okay");
        const string pasv_reply = send_raw(runner2.pair.client, "PASV");
        EXPECT_TRUE(pasv_reply.starts_with("227 "));
        send_text(runner2.pair.client, "LIST\r\n");
        EXPECT_EQ(read_control_line(runner2.pair.client), "150 Opening data connection for file list");
        EXPECT_EQ(read_control_line(runner2.pair.client), "425 TLS is required for data connections");
        EXPECT_EQ(send_raw(runner2.pair.client, "QUIT"), "221 Goodbye");
        runner2.worker.join();
    }
    EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
    runner.worker.join();
    EXPECT_TRUE(runner.error.empty());
}

TEST(FtpSession, ActiveModeCommandValidation) {
    temp_root root;
    ASSERT_TRUE(filesystem::create_and_write(root.root / "data.txt", "payload"));
    raw_session runner{make_session_config(root.root)};
    runner.start();
    read_control_line(runner.pair.client);
    EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "230 Anonymous login okay");
    EXPECT_EQ(send_raw(runner.pair.client, "PORT bad"), "501 Invalid PORT argument");
    EXPECT_EQ(send_raw(runner.pair.client, "EPRT bad"), "501 Invalid EPRT argument");
    EXPECT_EQ(send_raw(runner.pair.client, "PORT 10,0,0,1,10,20"), "501 PORT address does not match control peer");
    EXPECT_EQ(send_raw(runner.pair.client, "EPRT |1|10,0,0,1|2580|"), "501 Invalid EPRT argument");
    EXPECT_EQ(send_raw(runner.pair.client, "EPRT |1|10.0.0.1|2580|"), "501 EPRT address does not match control peer");
    EXPECT_EQ(send_raw(runner.pair.client, "PORT 127,0,0,1,10,20"), "200 PORT/EPRT command successful");
    EXPECT_EQ(send_raw(runner.pair.client, "EPRT |1|127.0.0.1|2580|"), "200 PORT/EPRT command successful");
    EXPECT_TRUE(send_raw(runner.pair.client, "PASV").starts_with("227 "));
    ports closed_port{};
    {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback(ports{0}));
        closed_port = acceptor.local_endpoint()->port();
    }
    const auto target = ip_address::parse("127.0.0.1", closed_port);
    ASSERT_TRUE(target.has_value());
    EXPECT_EQ(send_raw(runner.pair.client, "EPRT " + format_eprt_argument(*target, closed_port)),
              "200 PORT/EPRT command successful");
    send_text(runner.pair.client, "RETR /data.txt\r\n");
    EXPECT_EQ(read_control_line(runner.pair.client), "150 Opening data connection for RETR");
    EXPECT_TRUE(read_control_line(runner.pair.client).starts_with("426 "));
    EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
    runner.worker.join();
    EXPECT_TRUE(runner.error.empty());
}

TEST(FtpClient, LocalValidationAndState) {
    ftp_client client;
    EXPECT_FALSE(client.is_connected());
    EXPECT_FALSE(client.supports_feature("UTF8"));
    EXPECT_TRUE(client.features().empty());
    const auto default_info = client.get_tls_info();
    EXPECT_FALSE(default_info.active);
    EXPECT_FALSE(default_info.data_channel);
    EXPECT_FALSE(default_info.data_session_reused);

    ftp_client::config cfg;
    cfg.connect_timeout = milliseconds{1234};
    cfg.control_timeout = milliseconds{2345};
    cfg.data_timeout = milliseconds{3456};
    cfg.require_tls_session_reuse = true;
    client.set_config(cfg);
    EXPECT_EQ(client.get_config().connect_timeout.count(), 1234);
    EXPECT_EQ(client.get_config().control_timeout.count(), 2345);
    EXPECT_EQ(client.get_config().data_timeout.count(), 3456);
    EXPECT_TRUE(client.get_config().require_tls_session_reuse);

    ftp_client moved{move(client)};
    EXPECT_EQ(moved.get_config().control_timeout.count(), 2345);
    ftp_client assigned;
    assigned = move(moved);
    EXPECT_EQ(assigned.get_config().data_timeout.count(), 3456);

    EXPECT_THROW(assigned.connect(ip_address{}), value_exception);
    ssl_context client_ctx{ssl_method::tls_client};
    client_ctx.set_verify_mode(ssl_verify::none);
    EXPECT_THROW(assigned.connect(ip_address::loopback(ports{2121}), tls_mode::explicit_, nullptr), value_exception);
    EXPECT_THROW(assigned.connect(ip_address::loopback(ports{2121}), tls_mode::implicit, nullptr), value_exception);
    EXPECT_THROW(assigned.connect(string{}), value_exception);
    EXPECT_THROW(assigned.login("a", "b"), ftp_exception);
    EXPECT_THROW(assigned.upgrade_tls(client_ctx), ftp_exception);
    EXPECT_THROW(assigned.clear_command_channel(), ftp_exception);
    EXPECT_THROW(assigned.set_data_protection(data_protection::clear), ftp_exception);
    EXPECT_THROW(assigned.set_transfer_mode(transfer_mode::ebcdic), ftp_exception);
    EXPECT_THROW(assigned.cwd("bad\npath"), ftp_exception);
    assigned.set_data_connection_mode(data_connection_mode::active);
    assigned.disconnect();
    EXPECT_FALSE(assigned.is_connected());
}

TEST(FtpClient, ConnectFailurePaths) {
    {
        fake_ftp_server fake;
        fake.start([](tcp_socket& socket) { send_reply(socket, "421 Service not available"); });
        ftp_client client;
        EXPECT_THROW(client.connect("127.0.0.1", fake.port), ftp_exception);
        EXPECT_FALSE(client.is_connected());
        fake.stop();
        EXPECT_TRUE(fake.error.empty());
    }
    {
        fake_ftp_server fake;
        fake.start([](tcp_socket& socket) { (void) socket; });
        ftp_client client;
        EXPECT_THROW(client.connect("127.0.0.1", fake.port), ftp_exception);
        EXPECT_FALSE(client.is_connected());
        fake.stop();
        EXPECT_TRUE(fake.error.empty());
    }
    {
        ports closed_port{};
        {
            tcp_acceptor acceptor;
            acceptor.open(ip_address::loopback(ports{0}));
            closed_port = acceptor.local_endpoint()->port();
        }
        ftp_client client;
        EXPECT_THROW(client.connect("127.0.0.1", closed_port), socket_exception);
    }
}

TEST(FtpClient, LoginAndAccountFlows) {
    fake_ftp_server fake;
    fake.start([](tcp_socket& socket) {
        send_reply(socket, "220 Fake FTP ready");
        int noop_count = 0;
        int acct_count = 0;
        int cwd_count = 0;
        while (true) {
            const string command = read_control_line(socket);
            if (command.empty()) {
                break;
            }
            if (command == "QUIT") {
                send_reply(socket, "221 Bye");
                break;
            }
            if (command.starts_with("USER alice")) {
                send_reply(socket, "331 Password required");
            } else if (command == "PASS bad") {
                send_reply(socket, "530 Login failed custom");
            } else if (command == "USER bob") {
                send_reply(socket, "230 Logged in directly");
            } else if (command == "USER u") {
                send_reply(socket, "331 Password required");
            } else if (command == "PASS p") {
                send_reply(socket, "332 Need account");
            } else if (command == "ACCT acc") {
                ++acct_count;
                if (acct_count <= 2) {
                    send_reply(socket, "230 Account accepted");
                } else if (acct_count == 3) {
                    send_reply(socket, "202 ACCT not implemented");
                } else {
                    send_reply(socket, "530 Account rejected");
                }
            } else if (command == "ACCT bad") {
                send_reply(socket, "530 Account rejected");
            } else if (command == "TYPE I") {
                send_reply(socket, "200 Binary");
            } else if (command == "NOOP") {
                ++noop_count;
                send_reply(socket, noop_count == 1 ? "332 Need account" : "200 NOOP");
            } else if (command == "CWD /y") {
                ++cwd_count;
                send_reply(socket, cwd_count == 1 ? "332 Need account" : "250 Changed");
            } else if (command == "CWD /x") {
                send_reply(socket, "332 Need account");
            } else {
                send_reply(socket, "502 Unknown");
            }
        }
    });

    ftp_client client;
    client.connect("127.0.0.1", fake.port);
    EXPECT_TRUE(client.is_connected());
    EXPECT_THROW(client.login("alice", "bad"), ftp_exception);
    EXPECT_THROW(client.login("u", "p"), ftp_exception);
    client.login("bob", "");
    client.login("u", "p", "acc");
    client.noop();
    client.cwd("/y");
    EXPECT_THROW(client.cwd("/x"), ftp_exception);
    client.disconnect();
    EXPECT_FALSE(client.is_connected());
    fake.stop();
    EXPECT_TRUE(fake.error.empty());
}

TEST(FtpClient, HostnameResolutionConnect) {
    temp_root root;
    client_server server{make_client_config()};
    server.server.set_session_config([&] {
        auto cfg = make_client_config();
        cfg.root = root.root;
        return cfg;
    }());
    server.start();
    ftp_client client;
    client.connect("localhost", server.port);
    EXPECT_TRUE(client.is_connected());
    client.login_anonymous();
    client.noop();
    client.disconnect();
    server.stop();
    EXPECT_TRUE(server.error.empty());
}

TEST(FtpClient, CommandErrorBranches) {
    fake_ftp_server fake;
    fake.start([](tcp_socket& socket) {
        send_reply(socket, "220 Fake FTP ready");
        int feat_count = 0;
        int syst_count = 0;
        int pwd_count = 0;
        int cwd_count = 0;
        int cdup_count = 0;
        int noop_count = 0;
        int opts_count = 0;
        while (true) {
            const string command = read_control_line(socket);
            if (command.empty()) {
                break;
            }
            if (command == "QUIT") {
                send_reply(socket, "221 Bye");
                break;
            }
            if (command == "FEAT") {
                ++feat_count;
                if (feat_count == 1) {
                    send_raw_text(socket,
                                  "211-Features:\r\n UTF8   \r\n\r\n MLSD\r\nFeatures:\r\nEnd  \r\n211 End\r\n");
                } else if (feat_count == 2 || feat_count == 3) {
                    send_reply(socket, feat_count == 2 ? "500 Not supported" : "502 Not implemented");
                } else if (feat_count == 4) {
                    send_reply(socket, "550 Denied");
                } else {
                    send_raw_text(socket, "211-Features:\r\n SIZE\r\n211 End\r\n");
                }
            } else if (command == "SYST") {
                ++syst_count;
                send_reply(socket, syst_count == 1 ? "215 UNIX Type: L8" : "502 No SYST");
            } else if (command == "PWD") {
                ++pwd_count;
                if (pwd_count == 1) {
                    send_reply(socket, "257 \"/quoted\"");
                } else if (pwd_count == 2) {
                    send_reply(socket, "257 \"/a\tb\"");
                } else {
                    send_reply(socket, "550 No PWD");
                }
            } else if (command == "CWD /ok") {
                send_reply(socket, "250 Changed");
            } else if (command == "CWD /bad") {
                send_reply(socket, "550 Denied");
            } else if (command.starts_with("CWD ")) {
                ++cwd_count;
                send_reply(socket, cwd_count == 1 ? "201 odd" : "250 Changed");
            } else if (command == "CDUP") {
                ++cdup_count;
                send_reply(socket, cdup_count == 1 ? "250 Up" : "550 Denied");
            } else if (command == "MKD /ok") {
                send_reply(socket, "257 \"/ok\" created");
            } else if (command == "MKD /bad") {
                send_reply(socket, "550 Denied");
            } else if (command == "RMD /ok") {
                send_reply(socket, "250 Removed");
            } else if (command == "RMD /bad") {
                send_reply(socket, "550 Denied");
            } else if (command == "DELE /ok") {
                send_reply(socket, "250 Deleted");
            } else if (command == "DELE /bad") {
                send_reply(socket, "550 Denied");
            } else if (command == "NOOP") {
                ++noop_count;
                send_reply(socket, noop_count == 1 ? "200 NOOP" : "500 Broken");
            } else if (command == "TYPE A") {
                send_reply(socket, "200 Ascii");
            } else if (command == "TYPE I") {
                send_reply(socket, "200 Binary");
            } else if (command == "SIZE good") {
                send_reply(socket, "213 123");
            } else if (command == "SIZE bad") {
                send_reply(socket, "213 not-a-number");
            } else if (command == "SIZE err") {
                send_reply(socket, "550 Denied");
            } else if (command == "MDTM good") {
                send_reply(socket, "213 20240101120000");
            } else if (command == "MDTM bad") {
                send_reply(socket, "550 Denied");
            } else if (command == "MLST good") {
                send_raw_text(socket, "250-Listing /good\r\n type=file;size=5; /good\r\n250 End\r\n");
            } else if (command == "MLST nofact") {
                send_reply(socket, "250 Listing /nofact");
            } else if (command == "MLST bad") {
                send_reply(socket, "550 Denied");
            } else if (command == "RNFR good") {
                send_reply(socket, "350 Ready");
            } else if (command == "RNFR bad") {
                send_reply(socket, "550 Denied");
            } else if (command == "RNTO ok") {
                send_reply(socket, "250 Renamed");
            } else if (command == "RNTO bad") {
                send_reply(socket, "550 Denied");
            } else if (command.starts_with("OPTS UTF8")) {
                ++opts_count;
                send_reply(socket, opts_count == 1 ? "200 UTF8 on" : "502 Denied");
            } else {
                send_reply(socket, "502 Unknown");
            }
        }
    });

    ftp_client client;
    client.connect("127.0.0.1", fake.port);
    auto features = client.feat();
    ASSERT_EQ(features.size(), 2U);
    EXPECT_EQ(features[0], "UTF8");
    EXPECT_EQ(features[1], "MLSD");
    EXPECT_TRUE(client.supports_feature("utf8"));
    EXPECT_FALSE(client.supports_feature("SIZE"));
    EXPECT_TRUE(client.feat().empty());
    EXPECT_FALSE(client.supports_feature("UTF8"));
    EXPECT_TRUE(client.feat().empty());
    EXPECT_THROW(client.feat(), ftp_exception);
    EXPECT_FALSE(client.supports_feature("UTF8"));
    features = client.feat();
    ASSERT_EQ(features.size(), 1U);
    EXPECT_EQ(features[0], "SIZE");

    EXPECT_EQ(client.syst(), "UNIX Type: L8");
    EXPECT_THROW(ignore = client.syst(), ftp_exception);
    EXPECT_EQ(client.pwd(), "/quoted");
    EXPECT_THROW(ignore = client.pwd(), ftp_exception);
    EXPECT_THROW(ignore = client.pwd(), ftp_exception);

    client.cwd("/ok");
    EXPECT_THROW(client.cwd("/bad"), ftp_exception);
    EXPECT_THROW(client.cwd("/weird"), ftp_exception);
    client.cwd("/x");
    client.cdup();
    EXPECT_THROW(client.cdup(), ftp_exception);
    client.mkdir("/ok");
    EXPECT_THROW(client.mkdir("/bad"), ftp_exception);
    client.rmdir("/ok");
    EXPECT_THROW(client.rmdir("/bad"), ftp_exception);
    client.remove("/ok");
    EXPECT_THROW(client.remove("/bad"), ftp_exception);
    client.noop();
    EXPECT_THROW(client.noop(), ftp_exception);

    EXPECT_EQ(client.file_size("good"), 123U);
    EXPECT_THROW(ignore = client.file_size("bad"), ftp_exception);
    EXPECT_THROW(ignore = client.file_size("err"), ftp_exception);
    EXPECT_EQ(client.modified_time("good"), "20240101120000");
    EXPECT_THROW(ignore = client.modified_time("bad"), ftp_exception);

    const auto mlst_entry = client.mlst("good");
    EXPECT_EQ(mlst_entry.name, "/good");
    EXPECT_EQ(mlst_entry.size, 5_B);
    EXPECT_THROW(ignore = client.mlst("nofact"), ftp_exception);
    EXPECT_THROW(ignore = client.mlst("bad"), ftp_exception);

    client.set_utf8(true);
    EXPECT_THROW(client.set_utf8(false), ftp_exception);

    client.rename("good", "ok");
    EXPECT_THROW(client.rename("bad", "ok"), ftp_exception);
    EXPECT_THROW(client.rename("good", "bad"), ftp_exception);

    client.set_transfer_mode(transfer_mode::ascii);
    EXPECT_THROW(ignore = client.file_size("good"), ftp_exception);
    EXPECT_THROW(ignore = client.download_resume("good", 1), ftp_exception);
    EXPECT_THROW(client.upload_resume("good", "x", 1, 1), ftp_exception);
    EXPECT_THROW(client.append("good", "x", 1), ftp_exception);
    client.set_transfer_mode(transfer_mode::binary);
    client.disconnect();
    fake.stop();
    EXPECT_TRUE(fake.error.empty());
}

TEST(FtpClient, ServerRoundTripBinaryAndAscii) {
    client_server server{make_client_config()};
    server.start();
    ftp_client client;
    client.connect("127.0.0.1", server.port);
    EXPECT_TRUE(client.is_connected());
    client.login_anonymous();
    EXPECT_EQ(client.pwd(), "/");
    EXPECT_EQ(client.syst(), "UNIX Type: L8");
    const auto features = client.feat();
    EXPECT_FALSE(features.empty());
    EXPECT_TRUE(client.supports_feature("UTF8"));
    EXPECT_TRUE(client.supports_feature("MLSD"));
    EXPECT_FALSE(client.supports_feature("SITE"));
    client.noop();
    client.set_utf8(false);
    client.set_utf8(true);

    client.mkdir("/dir");
    client.cwd("/dir");
    EXPECT_EQ(client.pwd(), "/dir");
    client.cdup();
    EXPECT_EQ(client.pwd(), "/");

    const string content = "hello\nworld";
    client.upload("/dir/a.txt", content.data(), content.size());
    EXPECT_EQ(client.file_size("/dir/a.txt"), content.size());
    EXPECT_EQ(client.modified_time("/dir/a.txt").size(), 14U);
    vector<char> downloaded = client.download("/dir/a.txt");
    EXPECT_EQ(string_from_chars(downloaded), content);
    client.append("/dir/a.txt", "!", 1);
    EXPECT_EQ(client.file_size("/dir/a.txt"), 12U);
    client.upload_resume("/dir/a.txt", "XY", 2, 2);
    downloaded = client.download("/dir/a.txt");
    EXPECT_EQ(string_from_chars(downloaded), "heXYo\nworld!");
    downloaded = client.download_resume("/dir/a.txt", 4);
    EXPECT_EQ(string_from_chars(downloaded), "o\nworld!");
    client.rename("/dir/a.txt", "/dir/b.txt");

    const auto entries = client.list("/dir");
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries[0].name, "b.txt");
    EXPECT_EQ(entries[0].size, 12_B);
    const auto names = client.nlst("/dir");
    ASSERT_EQ(names.size(), 1U);
    EXPECT_EQ(names[0], "b.txt");
    const auto mlsd_entries = client.mlsd("/dir");
    ASSERT_EQ(mlsd_entries.size(), 1U);
    EXPECT_EQ(mlsd_entries[0].name, "b.txt");
    EXPECT_FALSE(mlsd_entries[0].is_directory);
    EXPECT_EQ(client.mlst("/dir/b.txt").size, 12_B);
    EXPECT_TRUE(client.mlst("/dir").is_directory);
    const auto root_entries = client.list();
    EXPECT_TRUE(root_entries.size() >= 1U);
    const auto root_nlst = client.nlst();
    EXPECT_TRUE(root_nlst.size() >= 1U);
    const auto root_mlsd = client.mlsd();
    EXPECT_TRUE(root_mlsd.size() >= 1U);

    client.set_transfer_mode(transfer_mode::ascii);
    client.upload("/dir/ascii.txt", "a\nb", 3);
    downloaded = client.download("/dir/ascii.txt");
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(string_from_chars(downloaded), "a\r\nb");
#else
    EXPECT_EQ(string_from_chars(downloaded), "a\nb");
#endif
    EXPECT_THROW(ignore = client.file_size("/dir/ascii.txt"), ftp_exception);
    client.set_transfer_mode(transfer_mode::binary);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(client.file_size("/dir/ascii.txt"), 4U);
#else
    EXPECT_EQ(client.file_size("/dir/ascii.txt"), 3U);
#endif

    client.remove("/dir/b.txt");
    client.remove("/dir/ascii.txt");
    client.rmdir("/dir");
    EXPECT_TRUE(client.is_connected());
    client.disconnect();
    EXPECT_FALSE(client.is_connected());
    server.stop();
    EXPECT_TRUE(server.error.empty());
}

TEST(FtpClient, DisconnectIgnoresQuitFailure) {
    fake_ftp_server fake;
    fake.start([](tcp_socket& socket) {
        send_reply(socket, "220 Ready");
        (void) read_control_line(socket);
    });
    ftp_client client;
    client.connect("127.0.0.1", fake.port);
    EXPECT_TRUE(client.is_connected());
    EXPECT_NO_THROW(client.disconnect());
    EXPECT_FALSE(client.is_connected());
    fake.stop();
    EXPECT_TRUE(fake.error.empty());
}

TEST(FtpClient, ActiveModeRoundTrip) {
    client_server server{make_client_config()};
    server.start();
    ftp_client client;
    client.connect("127.0.0.1", server.port);
    client.login_anonymous();
    client.set_data_connection_mode(data_connection_mode::active);
    client.upload("/active.txt", "active-data", 11);
    const auto downloaded = client.download("/active.txt");
    EXPECT_EQ(string_from_chars(downloaded), "active-data");
    const auto names = client.nlst("/");
    ASSERT_EQ(names.size(), 1U);
    EXPECT_EQ(names[0], "active.txt");
    client.disconnect();
    server.stop();
    EXPECT_TRUE(server.error.empty());
}

TEST(FtpSession, StandalonePublicApi) {
    auto pair = make_tcp_pair();
    ftp_session session{move(pair.server)};
    EXPECT_FALSE(session.is_authenticated());
    EXPECT_EQ(session.current_directory(), "/");
    EXPECT_FALSE(session.requires_data_tls());
    EXPECT_FALSE(session.data_session_reused());
    EXPECT_EQ(session.get_config().hostname, "localhost");

    ftp_session::config cfg;
    cfg.hostname = "standalone";
    cfg.require_data_tls = true;
    session.set_config(cfg);
    EXPECT_EQ(session.get_config().hostname, "standalone");
    EXPECT_TRUE(session.requires_data_tls());

    EXPECT_THROW(session.start_implicit_tls(), ftp_exception);
    EXPECT_THROW(session.set_data_protection(data_protection::private_), ftp_exception);
    EXPECT_THROW(session.reply_pasv(), ftp_exception);
    EXPECT_THROW(session.reply_epsv(), ftp_exception);
    EXPECT_THROW(ignore = session.accept_data(milliseconds{10}), ftp_exception);
    EXPECT_THROW(ignore = session.open_active("127,0,0,1,10,20", false), ftp_exception);
    EXPECT_THROW(ignore = session.open_active("|1|127.0.0.1|2580|", true), ftp_exception);

    auto active_cfg = cfg;
    active_cfg.require_data_tls = false;
    active_cfg.allow_active = false;
    session.set_config(active_cfg);
    EXPECT_THROW(ignore = session.open_active("127,0,0,1,10,20", false), ftp_exception);
    EXPECT_THROW(ignore = session.open_active("|1|127.0.0.1|2580|", true), ftp_exception);
    auto invalid_cfg = active_cfg;
    invalid_cfg.allow_active = true;
    session.set_config(invalid_cfg);
    EXPECT_THROW(ignore = session.open_active("bad", false), ftp_exception);
    EXPECT_THROW(ignore = session.open_active("bad", true), ftp_exception);
    EXPECT_THROW(ignore = session.open_active("127,0,0,1,0,0", false), ftp_exception);

    auto passive_cfg = active_cfg;
    passive_cfg.allow_passive = false;
    session.set_config(passive_cfg);
    EXPECT_THROW(static_cast<void>(session.enter_passive(ip_family::inet4)), ftp_exception);

    auto good_cfg = active_cfg;
    good_cfg.allow_passive = true;
    session.set_config(good_cfg);
    const ports passive_port = session.enter_passive(ip_family::inet4);
    ASSERT_NE(passive_port.value(), 0);
    session.reply_pasv();
    const string pasv_reply = read_control_line(pair.client);
    ASSERT_TRUE(pasv_reply.starts_with("227 "));
    const auto parsed = parse_pasv_port(pasv_reply.view());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->value(), passive_port.value());
    auto tls_cfg = good_cfg;
    tls_cfg.require_data_tls = true;
    session.set_config(tls_cfg);
    EXPECT_THROW(ignore = session.accept_data(milliseconds{0}), ftp_exception);
    session.set_config(good_cfg);
    session.reply_epsv();
    const string epsv_reply = read_control_line(pair.client);
    ASSERT_TRUE(epsv_reply.starts_with("229 "));
    const auto parsed_epsv = parse_epsv_port(epsv_reply.view());
    ASSERT_TRUE(parsed_epsv.has_value());
    EXPECT_EQ(parsed_epsv->value(), passive_port.value());
    EXPECT_FALSE(session.accept_data(milliseconds{0}).has_value());

    session.reply(200, "Hello");
    EXPECT_EQ(read_control_line(pair.client), "200 Hello");
    ftp_response response;
    response.code = 250;
    response.message = "Done";
    session.reply(response);
    EXPECT_EQ(read_control_line(pair.client), "250 Done");
    session.reply_multiline(211, {"First", "Last"});
    EXPECT_EQ(read_control_line(pair.client), "211-First");
    EXPECT_EQ(read_control_line(pair.client), "211 Last");

    send_text(pair.client, "NOOP\r\n");
    const auto command = session.read_command();
    EXPECT_TRUE(command.is("noop"));
    send_text(pair.client, "\r\n");
    EXPECT_THROW(static_cast<void>(session.read_command()), ftp_exception);
    send_text(pair.client, "BAD!\n");
    EXPECT_THROW(static_cast<void>(session.read_command()), ftp_exception);
    pair.client.close();
    EXPECT_THROW(static_cast<void>(session.read_command()), ftp_exception);

    auto move_pair = make_tcp_pair();
    ftp_session other{move(move_pair.server)};
    other.set_config(cfg);
    ftp_session moved{move(other)};
    EXPECT_EQ(moved.get_config().hostname, "standalone");
    EXPECT_TRUE(moved.requires_data_tls());
    auto assign_pair = make_tcp_pair();
    ftp_session assigned{move(assign_pair.server)};
    assigned = move(moved);
    EXPECT_EQ(assigned.get_config().hostname, "standalone");
    move_pair.client.close();
    assign_pair.client.close();
}

TEST(FtpSession, RunRejectsInvalidRootAndMalformedInput) {
    {
        temp_root root;
        auto pair = make_tcp_pair();
        ftp_session session{move(pair.server)};
        auto cfg = make_session_config(root.root / "missing-root");
        session.set_config(cfg);
        EXPECT_THROW(session.run(), ftp_exception);
        pair.client.close();
    }
    {
        temp_root root;
        const path file_path = root.root / "not-a-dir";
        ASSERT_TRUE(filesystem::create_and_write(file_path, "x"));
        auto pair = make_tcp_pair();
        ftp_session session{move(pair.server)};
        session.set_config(make_session_config(file_path));
        EXPECT_THROW(session.run(), ftp_exception);
        pair.client.close();
    }
    {
        temp_root root;
        raw_session runner{make_session_config(root.root)};
        runner.start();
        read_control_line(runner.pair.client);
        EXPECT_EQ(send_raw(runner.pair.client, ""), "500 Empty command");
        EXPECT_TRUE(send_raw(runner.pair.client, " USER x").starts_with("500 "));
        EXPECT_TRUE(send_raw(runner.pair.client, "1234 x").starts_with("500 "));
        string overlong(ftp_limits::max_command_line.bytes() + 16, 'A');
        overlong += "\r\n";
        runner.pair.client.send_all(memory_view<const char>(overlong.data(), overlong.size()));
        EXPECT_TRUE(read_control_line(runner.pair.client).starts_with("500 "));
        runner.worker.join();
        EXPECT_TRUE(runner.error.empty());
    }
}

TEST(FtpSession, ExtraCommandErrorReplies) {
    temp_root root;
    ASSERT_TRUE(filesystem::create_and_write(root.root / "hello.txt", "hello"));
    {
        auto cfg = make_session_config(root.root);
        cfg.require_tls = true;
        raw_session runner{cfg};
        runner.start();
        read_control_line(runner.pair.client);
        EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "503 Send USER first");
        EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
        runner.worker.join();
    }
    {
        raw_session runner{make_session_config(root.root)};
        runner.start();
        read_control_line(runner.pair.client);
        EXPECT_EQ(send_raw(runner.pair.client, "REIN"), "220 Service ready for new user");
        EXPECT_EQ(send_raw(runner.pair.client, "PASS"), "503 Send USER first");
        EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
        EXPECT_EQ(send_raw(runner.pair.client, "PASS"), "230 Anonymous login okay");
        const string bare_mlst = send_and_read_reply(runner.pair.client, "MLST");
        EXPECT_TRUE(bare_mlst.starts_with("250-"));
        EXPECT_TRUE(send_raw(runner.pair.client, "PASV").starts_with("227 "));
        EXPECT_TRUE(send_raw(runner.pair.client, "NLST /missing").starts_with("550 "));
        EXPECT_TRUE(send_raw(runner.pair.client, "LIST /hello.txt").starts_with("550 "));
        EXPECT_TRUE(send_raw(runner.pair.client, "MLSD /hello.txt").starts_with("550 "));
        EXPECT_TRUE(send_raw(runner.pair.client, "NLST /hello.txt").starts_with("550 "));
        EXPECT_TRUE(send_raw(runner.pair.client, "MDTM /").starts_with("550 "));
        EXPECT_TRUE(send_raw(runner.pair.client, "RMD /hello.txt").starts_with("550 "));
        EXPECT_TRUE(send_raw(runner.pair.client, "DELE /").starts_with("550 "));
        EXPECT_TRUE(send_raw(runner.pair.client, "RNFR /hello.txt").starts_with("350 "));
        EXPECT_TRUE(send_raw(runner.pair.client, "RNTO /missing/renamed.txt").starts_with("550 "));
        EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
        runner.worker.join();
        EXPECT_TRUE(runner.error.empty());
    }
}

TEST(FtpSession, TlsContextFeaturesAndAuthErrors) {
    temp_root root;
    ssl_context ctx{ssl_method::tls_server};
    raw_session runner{make_session_config(root.root)};
    runner.session.set_tls_context(ctx);
    runner.start();
    read_control_line(runner.pair.client);
    const string feat = send_and_read_reply(runner.pair.client, "FEAT");
    EXPECT_TRUE(feat.contains(" AUTH TLS"));
    EXPECT_TRUE(feat.contains(" PBSZ"));
    EXPECT_TRUE(feat.contains(" PROT"));
    EXPECT_EQ(send_raw(runner.pair.client, "AUTH FOO"), "504 Only TLS is supported");
    EXPECT_EQ(send_raw(runner.pair.client, "PBSZ 0"), "200 PBSZ=0");
    EXPECT_EQ(send_raw(runner.pair.client, "PROT P"), "534 TLS required for PROT P");
    EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "230 Anonymous login okay");
    EXPECT_EQ(send_raw(runner.pair.client, "CCC"), "503 CCC requires an active TLS control channel");
    EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
    runner.worker.join();
    EXPECT_TRUE(runner.error.empty());
}

TEST(FtpSession, AuthWithoutTlsConfigured) {
    temp_root root;
    raw_session runner{make_session_config(root.root)};
    runner.start();
    read_control_line(runner.pair.client);
    EXPECT_EQ(send_raw(runner.pair.client, "AUTH TLS"), "502 TLS is not configured");
    EXPECT_EQ(send_raw(runner.pair.client, "AUTH SSL"), "502 TLS is not configured");
    EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
    runner.worker.join();
}

TEST(FtpServer, AcceptAndConfigInjection) {
    {
        ftp_server server;
        EXPECT_FALSE(server.is_listening());
        EXPECT_FALSE(server.local_endpoint().has_value());
        EXPECT_FALSE(server.accept_nonblock().has_value());
        server.set_implicit_tls(false);
        server.set_session_config(make_client_config());
        server.listen(ip_address::loopback(ports{0}), 4);
        EXPECT_TRUE(server.is_listening());
        EXPECT_TRUE(server.set_nonblocking(true));
        const auto endpoint = server.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        EXPECT_FALSE(server.accept_nonblock().has_value());

        tcp_socket client;
        client.open();
        ASSERT_TRUE(client.connect(ip_address::loopback(endpoint->port()), milliseconds{2000}));
        optional<ftp_session> accepted;
        for (int i = 0; i < 500 && !accepted; ++i) {
            accepted = server.accept_nonblock();
            if (!accepted) {
                this_thread::sleep_for_ms(2);
            }
        }
        ASSERT_TRUE(accepted.has_value());
        EXPECT_EQ(accepted->get_config().hostname, "testhost");
        EXPECT_FALSE(accepted->is_authenticated());
        EXPECT_EQ(accepted->current_directory(), "/");
        send_text(client, "NOOP\r\n");
        const auto command = accepted->read_command();
        EXPECT_TRUE(command.is("noop"));
        accepted->reply(200, "OK");
        EXPECT_EQ(read_control_line(client), "200 OK");
        accepted.reset();
        client.close();
        server.close();
        EXPECT_FALSE(server.is_listening());
    }
    {
        temp_root root;
        ftp_server server;
        auto cfg = make_client_config();
        cfg.root = root.root;
        cfg.allow_anonymous = false;
        server.set_session_config(cfg);
        server.set_authenticator([](const string_view username, const string_view password, string& reason) {
            if (username == "srv" && password == "pw") {
                return true;
            }
            reason = "bad credentials";
            return false;
        });
        server.listen(ip_address::loopback(ports{0}));
        const auto endpoint = server.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        tcp_socket client;
        client.open();
        ASSERT_TRUE(client.connect(ip_address::loopback(endpoint->port()), milliseconds{2000}));
        ftp_session session = server.accept();
        thread worker([&session] { session.run(); });
        EXPECT_EQ(read_control_line(client), "220 testhost FTP server ready");
        EXPECT_EQ(send_raw(client, "USER srv"), "331 User name okay, need password");
        EXPECT_EQ(send_raw(client, "PASS wrong"), "530 bad credentials");
        EXPECT_EQ(send_raw(client, "PASS pw"), "230 User logged in");
        EXPECT_EQ(send_raw(client, "QUIT"), "221 Goodbye");
        worker.join();
        client.close();
        server.close();
    }
    {
        temp_root root;
        ftp_server server;
        auto cfg = make_client_config();
        cfg.root = root.root;
        server.set_session_config(cfg);
        server.listen(ip_address::loopback(ports{0}));
        EXPECT_TRUE(server.set_nonblocking(true));
        ftp_server moved{move(server)};
        EXPECT_TRUE(moved.is_listening());
        EXPECT_FALSE(server.is_listening());
        moved.close();
        ftp_server assigned;
        assigned = move(moved);
        EXPECT_FALSE(assigned.is_listening());
    }
}

TEST(FtpClient, PassiveFallbackAndActiveFallback) {
    tcp_acceptor data_acceptor;
    data_acceptor.open(ip_address::loopback(ports{0}));
    const ports data_port = data_acceptor.local_endpoint()->port();
    fake_ftp_server fake;
    fake.start([&](tcp_socket& socket) {
        send_reply(socket, "220 Ready");
        ip_address active_target;
        bool have_active = false;
        while (true) {
            const string command = read_control_line(socket);
            if (command.empty()) {
                break;
            }
            if (command == "QUIT") {
                send_reply(socket, "221 Bye");
                break;
            }
            if (command == "USER anonymous") {
                send_reply(socket, "331 Password please");
            } else if (command == "PASS anonymous@") {
                send_reply(socket, "230 Logged in");
            } else if (command == "TYPE I") {
                send_reply(socket, "200 Binary");
            } else if (command == "PASV") {
                send_reply(socket, "227 malformed");
            } else if (command == "EPSV") {
                send_reply(socket, "229 Entering Extended Passive Mode (|||" + to_string(data_port.value()) + "|)");
            } else if (command == "RETR /eps.bin") {
                auto data = accept_within(data_acceptor, milliseconds{2000});
                if (data) {
                    send_reply(socket, "125 Opening");
                    send_text(*data, "eps-content");
                    data->close();
                    send_reply(socket, "250 Complete");
                } else {
                    send_reply(socket, "425 No data");
                }
            } else if (command.starts_with("EPRT ")) {
                send_reply(socket, "502 EPRT not supported");
            } else if (command.starts_with("PORT ")) {
                if (parse_port_argument(string_view(command.data() + 5, command.size() - 5), active_target)) {
                    have_active = true;
                    send_reply(socket, "200 PORT ok");
                } else {
                    send_reply(socket, "501 Bad PORT");
                }
            } else if (command == "STOR /active.bin") {
                tcp_socket data;
                data.open(ip_family::inet4);
                if (have_active && data.connect(active_target, milliseconds{2000})) {
                    send_reply(socket, "150 Opening");
                    const string received = collect_data(data);
                    data.close();
                    EXPECT_EQ(received, "active-data");
                    send_reply(socket, "226 Complete");
                } else {
                    send_reply(socket, "425 Active connect failed");
                }
            } else if (command == "RETR /active.bin") {
                tcp_socket data;
                data.open(ip_family::inet4);
                if (have_active && data.connect(active_target, milliseconds{2000})) {
                    send_reply(socket, "150 Opening");
                    send_text(data, "from-active");
                    data.close();
                    send_reply(socket, "226 Complete");
                } else {
                    send_reply(socket, "425 Active connect failed");
                }
            } else {
                send_reply(socket, "502 Unknown");
            }
        }
    });

    ftp_client client;
    client.connect("127.0.0.1", fake.port);
    client.login_anonymous();
    const auto eps_data = client.download("/eps.bin");
    EXPECT_EQ(string_from_chars(eps_data), "eps-content");
    client.set_data_connection_mode(data_connection_mode::active);
    client.upload("/active.bin", "active-data", 11);
    const auto active_data = client.download("/active.bin");
    EXPECT_EQ(string_from_chars(active_data), "from-active");
    client.disconnect();
    fake.stop();
    EXPECT_TRUE(fake.error.empty());
}

TEST(FtpClient, PassiveAndActiveSetupFailures) {
    fake_ftp_server fake;
    fake.start([](tcp_socket& socket) {
        send_reply(socket, "220 Ready");
        while (true) {
            const string command = read_control_line(socket);
            if (command.empty()) {
                break;
            }
            if (command == "QUIT") {
                send_reply(socket, "221 Bye");
                break;
            }
            if (command == "USER anonymous") {
                send_reply(socket, "331 Password");
            } else if (command == "PASS anonymous@") {
                send_reply(socket, "230 In");
            } else if (command == "TYPE I") {
                send_reply(socket, "200 Binary");
            } else if (command == "PASV" || command == "EPSV") {
                send_reply(socket, "500 Not supported");
            } else if (command == "EPRT |1|127.0.0.1|21|" || command.starts_with("EPRT ")) {
                send_reply(socket, "502 Not supported");
            } else if (command.starts_with("PORT ")) {
                send_reply(socket, "502 Not supported");
            } else if (command == "REST 5") {
                send_reply(socket, "550 Rest denied");
            } else {
                send_reply(socket, "502 Unknown");
            }
        }
    });
    ftp_client client;
    client.connect("127.0.0.1", fake.port);
    client.login_anonymous();
    EXPECT_THROW(ignore = client.list(), ftp_exception);
    EXPECT_THROW(ignore = client.download_resume("/x", 5), ftp_exception);
    client.set_data_connection_mode(data_connection_mode::active);
    EXPECT_THROW(client.upload("/x", "data", 4), ftp_exception);
    client.disconnect();
    fake.stop();
    EXPECT_TRUE(fake.error.empty());
}

TEST(FtpClient, PassiveDataConnectFailureAndTransferErrors) {
    {
        tcp_acceptor temp_acceptor;
        temp_acceptor.open(ip_address::loopback(ports{0}));
        const ports closed_port = temp_acceptor.local_endpoint()->port();
        temp_acceptor.close();
        fake_ftp_server fake;
        fake.start([&](tcp_socket& socket) {
            send_reply(socket, "220 Ready");
            while (true) {
                const string command = read_control_line(socket);
                if (command.empty()) {
                    break;
                }
                if (command == "QUIT") {
                    send_reply(socket, "221 Bye");
                    break;
                }
                if (command == "USER anonymous") {
                    send_reply(socket, "331 Password");
                } else if (command == "PASS anonymous@") {
                    send_reply(socket, "230 In");
                } else if (command == "TYPE I") {
                    send_reply(socket, "200 Binary");
                } else if (command == "PASV") {
                    send_reply(socket, pasv_reply_for(closed_port));
                } else {
                    send_reply(socket, "502 Unknown");
                }
            }
        });
        ftp_client client;
        client.connect("127.0.0.1", fake.port);
        client.login_anonymous();
        EXPECT_THROW(ignore = client.list(), socket_exception);
        client.disconnect();
        fake.stop();
        EXPECT_TRUE(fake.error.empty()) << fake.error.data();
    }
    {
        tcp_acceptor data_acceptor;
        data_acceptor.open(ip_address::loopback(ports{0}));
        const ports data_port = data_acceptor.local_endpoint()->port();
        fake_ftp_server fake;
        fake.start([&](tcp_socket& socket) {
            send_reply(socket, "220 Ready");
            optional<tcp_socket> pending_data;
            while (true) {
                const string command = read_control_line(socket);
                if (command.empty()) {
                    break;
                }
                if (command == "QUIT") {
                    send_reply(socket, "221 Bye");
                    break;
                }
                if (command == "USER anonymous") {
                    send_reply(socket, "331 Password");
                } else if (command == "PASS anonymous@") {
                    send_reply(socket, "230 In");
                } else if (command == "TYPE I") {
                    send_reply(socket, "200 Binary");
                } else if (command == "PASV") {
                    send_reply(socket, pasv_reply_for(data_port));
                    pending_data = accept_within(data_acceptor, milliseconds{2000});
                } else if (command == "RETR /bad") {
                    send_reply(socket, "550 Not allowed");
                } else if (command == "RETR /finishfail") {
                    send_reply(socket, "150 Opening");
                    if (pending_data) {
                        send_text(*pending_data, "payload");
                        pending_data->close();
                        pending_data.reset();
                    }
                    send_reply(socket, "550 Final failed");
                } else if (command == "STOR /x") {
                    send_reply(socket, "150 Opening");
                    if (pending_data) {
                        const string data = collect_data(*pending_data);
                        EXPECT_EQ(data, "u");
                        pending_data->close();
                        pending_data.reset();
                    }
                    send_reply(socket, "550 Final failed");
                } else if (command == "REST 5") {
                    send_reply(socket, "550 Rest denied");
                } else {
                    send_reply(socket, "502 Unknown");
                }
            }
        });
        ftp_client client;
        client.connect("127.0.0.1", fake.port);
        client.login_anonymous();
        EXPECT_THROW(ignore = client.download("/bad"), ftp_exception);
        EXPECT_THROW(ignore = client.download("/finishfail"), ftp_exception);
        EXPECT_THROW(client.upload("/x", "u", 1), ftp_exception);
        EXPECT_THROW(ignore = client.download_resume("/x", 5), ftp_exception);
        client.disconnect();
        fake.stop();
        EXPECT_TRUE(fake.error.empty());
    }
}

TEST(FtpClient, ExplicitTlsSessionAndProtection) {
    path cert;
    path key;
    if (!test::resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "TLS test certificate is not available";
    }
    ssl_context server_ctx{ssl_method::tls_server};
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    ssl_context client_ctx{ssl_method::tls_client};
    client_ctx.set_verify_mode(ssl_verify::none);

    client_server server{make_client_config()};
    server.server.set_tls_context(server_ctx);
    server.start();
    ftp_client client;
    client.connect("127.0.0.1", server.port, tls_mode::explicit_, nullptr, &client_ctx, "localhost");
    EXPECT_TRUE(client.is_connected());
    const auto info = client.get_tls_info();
    EXPECT_TRUE(info.active);
    EXPECT_FALSE(info.cipher_name.empty());
    EXPECT_FALSE(info.tls_version.empty());
    EXPECT_FALSE(info.data_channel);

    const auto features = client.feat();
    EXPECT_TRUE(client.supports_feature("AUTH"));
    EXPECT_FALSE(features.empty());
    client.login_anonymous();
    client.set_data_protection(data_protection::private_);
    client.upload("/secure.txt", "secure-data", 11);
    const auto downloaded = client.download("/secure.txt");
    EXPECT_EQ(string_from_chars(downloaded), "secure-data");
    EXPECT_TRUE(client.get_tls_info().data_channel);
    client.set_data_protection(data_protection::clear);
    EXPECT_FALSE(client.get_tls_info().data_channel);
    const auto second = client.download("/secure.txt");
    EXPECT_EQ(string_from_chars(second), "secure-data");
    client.clear_command_channel();
    EXPECT_FALSE(client.get_tls_info().active);
    client.close();
    EXPECT_FALSE(client.is_connected());
    server.stop();
    EXPECT_TRUE(server.error.empty());
}

TEST(FtpClient, ImplicitTlsConnection) {
    path cert;
    path key;
    if (!test::resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "TLS test certificate is not available";
    }
    ssl_context server_ctx{ssl_method::tls_server};
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    ssl_context client_ctx{ssl_method::tls_client};
    client_ctx.set_verify_mode(ssl_verify::none);

    client_server server{make_client_config()};
    server.server.set_tls_context(server_ctx);
    server.server.set_implicit_tls(true);
    server.start();
    ftp_client client;
    client.connect(ip_address::loopback(server.port), tls_mode::implicit, &client_ctx, "localhost");
    EXPECT_TRUE(client.is_connected());
    EXPECT_TRUE(client.get_tls_info().active);
    client.login_anonymous();
    client.noop();
    client.disconnect();
    server.stop();
    EXPECT_TRUE(server.error.empty());
}

TEST(FtpClient, UpgradeTlsOnPlainConnection) {
    path cert;
    path key;
    if (!test::resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "TLS test certificate is not available";
    }
    ssl_context server_ctx{ssl_method::tls_server};
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    ssl_context client_ctx{ssl_method::tls_client};
    client_ctx.set_verify_mode(ssl_verify::none);

    client_server server{make_client_config()};
    server.server.set_tls_context(server_ctx);
    server.start();
    ftp_client client;
    client.connect("127.0.0.1", server.port);
    EXPECT_FALSE(client.get_tls_info().active);
    const auto info = client.upgrade_tls(client_ctx, "localhost");
    EXPECT_TRUE(info.active);
    EXPECT_TRUE(client.is_connected());
    EXPECT_THROW(client.upgrade_tls(client_ctx), ftp_exception);
    client.login_anonymous();
    client.noop();
    client.disconnect();
    server.stop();
    EXPECT_TRUE(server.error.empty());
}

TEST(FtpSession, RelativePathResolution) {
    temp_root root;
    filesystem::create_directories(root.root / "child");
    ASSERT_TRUE(filesystem::create_and_write(root.root / "child" / "nested.txt", "abc"));
    auto cfg = make_session_config(root.root);
    string root_text = root.root.str();
    root_text += path::preferred_separator;
    cfg.root = path{root_text};
    raw_session runner{move(cfg)};
    runner.start();
    read_control_line(runner.pair.client);
    EXPECT_EQ(send_raw(runner.pair.client, "USER anonymous"), "331 User name okay, need password");
    EXPECT_EQ(send_raw(runner.pair.client, "PASS x"), "230 Anonymous login okay");
    EXPECT_EQ(send_raw(runner.pair.client, "CWD child"), "250 Directory changed");
    EXPECT_EQ(send_raw(runner.pair.client, "PWD"), "257 \"/child\"");
    EXPECT_EQ(send_raw(runner.pair.client, "SIZE nested.txt"), "213 3");
    const string mlst = send_and_read_reply(runner.pair.client, "MLST nested.txt");
    EXPECT_TRUE(mlst.starts_with("250-Listing /child/nested.txt"));
    EXPECT_TRUE(mlst.contains("type=file;size=3;"));
    EXPECT_EQ(send_raw(runner.pair.client, "CWD .."), "250 Directory changed");
    EXPECT_EQ(send_raw(runner.pair.client, "PWD"), "257 \"/\"");
    EXPECT_EQ(send_raw(runner.pair.client, "CWD /child/../child"), "250 Directory changed");
    EXPECT_EQ(send_raw(runner.pair.client, "PWD"), "257 \"/child\"");
    EXPECT_EQ(send_raw(runner.pair.client, "CWD /child/missing"), "550 Path does not exist");
    EXPECT_EQ(send_raw(runner.pair.client, "QUIT"), "221 Goodbye");
    runner.worker.join();
    EXPECT_TRUE(runner.error.empty());
}
