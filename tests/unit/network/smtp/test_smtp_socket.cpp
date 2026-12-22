#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/time/duration.hpp>
#include <NeForce/core/utility/optional.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
#include <NeForce/network/smtp/smtp_mime.hpp>
#include <NeForce/network/smtp/smtp_server.hpp>
#include <NeForce/network/smtp/smtp_session.hpp>
#include <NeForce/network/smtp/smtp_socket.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <helper/async.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::smtp;

namespace {
    bool connect_socket_pair(tcp_socket& peer, tcp_socket& server_end) {
        try {
            tcp_acceptor acceptor;
            const auto endpoint = ip_address::parse("127.0.0.1", ports{0});
            if (!endpoint) {
                return false;
            }
            acceptor.open(*endpoint, 4);
            const auto bound = acceptor.local_endpoint();
            if (!bound) {
                return false;
            }
            peer.open();
            peer.connect(*bound, milliseconds(3000));
            server_end = acceptor.accept();
            static_cast<void>(peer.set_receive_timeout(milliseconds(3000)));
            static_cast<void>(peer.set_send_timeout(milliseconds(3000)));
            static_cast<void>(server_end.set_receive_timeout(milliseconds(3000)));
            static_cast<void>(server_end.set_send_timeout(milliseconds(3000)));
            return true;
        } catch (...) {
            return false;
        }
    }

    ports unused_local_port() {
        try {
            tcp_acceptor acceptor;
            const auto endpoint = ip_address::parse("127.0.0.1", ports{0});
            if (!endpoint) {
                return ports{0};
            }
            acceptor.open(*endpoint, 1);
            const auto bound = acceptor.local_endpoint();
            const ports result = bound ? bound->port() : ports{0};
            acceptor.close();
            return result;
        } catch (...) {
            return ports{0};
        }
    }

    bool write_text(tcp_socket& socket, const string& text) {
        try {
            socket.send_all(memory_view<const char>(text.data(), text.size()));
            return true;
        } catch (...) {
            return false;
        }
    }

    bool read_peer_line(tcp_socket& socket, string& line) {
        line.clear();
        char ch = 0;
        try {
            while (true) {
                const ssize_t received = socket.receive(memory_view<char>(&ch, 1));
                if (received <= 0) {
                    return false;
                }
                if (ch == '\n') {
                    if (!line.empty() && line.back() == '\r') {
                        line.pop_back();
                    }
                    return true;
                }
                line.push_back(ch);
                if (line.size() > 64 * 1024) {
                    return false;
                }
            }
        } catch (...) {
            return false;
        }
    }

    bool read_peer_response(tcp_socket& socket, int& code, string& message) {
        code = 0;
        message.clear();
        size_t lines = 0;
        while (true) {
            string line;
            if (!read_peer_line(socket, line)) {
                return false;
            }
            if (line.size() < 3) {
                return false;
            }
            int parsed = 0;
            for (size_t i = 0; i < 3; ++i) {
                if (line[i] < '0' || line[i] > '9') {
                    return false;
                }
                parsed = parsed * 10 + (line[i] - '0');
            }
            if (!message.empty()) {
                message += '\n';
            }
            if (line.size() > 4) {
                message += line.substr(4);
            }
            code = parsed;
            ++lines;
            if (lines > 128) {
                return false;
            }
            if (line.size() <= 3 || line[3] != '-') {
                return true;
            }
        }
    }

    struct smtp_exchange_result {
        bool ok{false};
        int code{0};
        string message;
    };

    smtp_exchange_result command_exchange(tcp_socket& peer, const string& command) {
        smtp_exchange_result result;
        if (!write_text(peer, command + "\r\n")) {
            return result;
        }
        result.ok = read_peer_response(peer, result.code, result.message);
        return result;
    }

    template <typename Predicate>
    bool wait_until(Predicate predicate, const milliseconds timeout = milliseconds(3000)) {
        const auto deadline = steady_clock::now() + timeout;
        while (steady_clock::now() < deadline) {
            if (predicate()) {
                return true;
            }
            this_thread::sleep_for(milliseconds(2));
        }
        return predicate();
    }

    string raw_bytes(const char* data, const size_t size) { return string(data, size); }

    byte_vector xor_vectors(const const_byte_view lhs, const const_byte_view rhs) {
        byte_vector output(lhs.size());
        for (size_t i = 0; i < lhs.size(); ++i) {
            output[i] = static_cast<byte_t>(lhs[i] ^ rhs[i]);
        }
        return output;
    }

    string scram_client_final(const string& client_first_bare, const string& server_first, const string& gs2_header,
                              const string& password, const string& client_final_without_proof,
                              string& expected_signature) {
        string nonce;
        string salt_text;
        string iterations_text;
        neforce::smtp::inner::scram_attribute(server_first.view(), "r", nonce);
        neforce::smtp::inner::scram_attribute(server_first.view(), "s", salt_text);
        neforce::smtp::inner::scram_attribute(server_first.view(), "i", iterations_text);
        uint32_t iterations = 0;
        for (const char c: iterations_text) {
            iterations = iterations * 10 + static_cast<uint32_t>(c - '0');
        }
        const byte_vector salt = base64::decode(salt_text.view());
        const byte_vector salted_password =
                neforce::smtp::inner::pbkdf2_sha256(password.view(), salt.view(), iterations);
        const string auth_message = client_first_bare + "," + server_first + "," + client_final_without_proof;
        const byte_vector client_key =
                neforce::smtp::inner::hmac_sha256(salted_password.view(), bytes_of(string_view("Client Key")));
        const byte_vector stored_key = SHA256::hash(client_key.view());
        const byte_vector client_signature =
                neforce::smtp::inner::hmac_sha256(stored_key.view(), bytes_of(string_view(auth_message.view())));
        const byte_vector proof = xor_vectors(client_key.view(), client_signature.view());
        const byte_vector server_key =
                neforce::smtp::inner::hmac_sha256(salted_password.view(), bytes_of(string_view("Server Key")));
        const byte_vector server_signature =
                neforce::smtp::inner::hmac_sha256(server_key.view(), bytes_of(string_view(auth_message.view())));
        expected_signature = base64_encode(server_signature);
        return base64_encode(
                string("c=" + base64_encode(string(gs2_header)) + ",r=" + nonce + ",p=" + base64_encode(proof)));
    }

    class smtp_socket_probe : public smtp_socket {
    public:
        explicit smtp_socket_probe(tcp_socket sock) :
        smtp_socket(move(sock)) {}

        using smtp_socket::async_accept_tls;
        using smtp_socket::async_read_exact;
        using smtp_socket::async_read_line;
        using smtp_socket::async_read_response;
        using smtp_socket::async_recv_raw;
        using smtp_socket::async_send_all;
        using smtp_socket::async_send_raw;
        using smtp_socket::read_char;
        using smtp_socket::read_exact;
        using smtp_socket::read_line;
        using smtp_socket::read_response;
        using smtp_socket::read_some;
        using smtp_socket::write_all;
        using smtp_socket::write_line;
        using smtp_socket::write_multiline_response;
        using smtp_socket::write_response;
    };

    class session_runner {
    public:
        explicit session_runner(smtp_session::config cfg = smtp_session::config()) {
            if (!connect_socket_pair(peer_, server_end_)) {
                NEFORCE_THROW_EXCEPTION(socket_exception("Unable to create local socket pair"));
            }
            session_ = make_unique<smtp_session>(move(server_end_), move(cfg));
        }

        ~session_runner() { shutdown(); }

        session_runner(const session_runner&) = delete;
        session_runner& operator=(const session_runner&) = delete;

        smtp_session& session() { return *session_; }

        tcp_socket& peer() { return peer_; }

        tcp_socket release_peer() { return move(peer_); }

        void start(const bool implicit_tls = false) {
            worker_ = thread([this, implicit_tls] {
                try {
                    if (implicit_tls) {
                        session_->start_implicit_tls();
                    }
                    session_->run();
                } catch (...) {
                    threw_.store(true);
                }
                done_.store(true);
            });
        }

        bool wait_done(const milliseconds timeout = milliseconds(3000)) {
            return wait_until([this] { return done_.load(); }, timeout);
        }

        bool done() const { return done_.load(); }

        bool threw() const { return threw_.load(); }

        void join() {
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        void shutdown() {
            peer_.close();
            join();
            if (session_) {
                session_->close();
            }
        }

    private:
        tcp_socket peer_;
        tcp_socket server_end_;
        unique_ptr<smtp_session> session_;
        thread worker_;
        atomic<bool> done_{false};
        atomic<bool> threw_{false};
    };

    class line_script_server {
    public:
        using responder = function<optional<string>(const string&, size_t)>;

        explicit line_script_server(responder respond, string greeting = "220 mock ESMTP\r\n") :
        responder_(move(respond)),
        greeting_(move(greeting)) {}

        ~line_script_server() { stop(); }

        line_script_server(const line_script_server&) = delete;
        line_script_server& operator=(const line_script_server&) = delete;

        bool start() {
            try {
                const auto endpoint = ip_address::parse("127.0.0.1", ports{0});
                if (!endpoint) {
                    return false;
                }
                acceptor_.open(*endpoint, 8);
                acceptor_.set_nonblocking(true);
                const auto local = acceptor_.local_endpoint();
                if (!local) {
                    return false;
                }
                port_ = local->port();
                running_.store(true);
                worker_ = thread([this] { run(); });
                return true;
            } catch (...) {
                acceptor_.close();
                return false;
            }
        }

        void stop() {
            running_.store(false);
            if (worker_.joinable()) {
                worker_.join();
            }
            acceptor_.close();
        }

        ports port() const { return port_; }

        vector<string> lines() const {
            lock<mutex> guard(mutex_);
            return lines_;
        }

    private:
        void run() {
            const auto deadline = steady_clock::now() + seconds(30);
            while (running_.load() && steady_clock::now() < deadline) {
                optional<tcp_socket> accepted = acceptor_.accept_nonblock();
                if (!accepted) {
                    this_thread::sleep_for(milliseconds(1));
                    continue;
                }
                try {
                    accepted->set_nonblocking(false);
                    static_cast<void>(accepted->set_receive_timeout(milliseconds(3000)));
                    static_cast<void>(accepted->set_send_timeout(milliseconds(3000)));
                    if (!greeting_.empty() && !write_text(*accepted, greeting_.view())) {
                        continue;
                    }
                    string line;
                    size_t index = 0;
                    while (running_.load() && read_peer_line(*accepted, line)) {
                        {
                            lock<mutex> guard(mutex_);
                            lines_.push_back(line);
                        }
                        const optional<string> reply = responder_(line, index++);
                        if (!reply) {
                            break;
                        }
                        if (!reply->empty() && !write_text(*accepted, reply->view())) {
                            break;
                        }
                        if (line.head(4).compare_ignore_case("QUIT") == 0) {
                            break;
                        }
                    }
                } catch (...) {
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                }
            }
        }

        responder responder_;
        string greeting_;
        tcp_acceptor acceptor_;
        ports port_{};
        thread worker_;
        atomic<bool> running_{false};
        mutable mutex mutex_;
        vector<string> lines_;
    };

    template <typename Setup, typename Script>
    result<void> drive_async_session(smtp_session::config cfg, Setup setup, Script script) {
        tcp_socket peer;
        tcp_socket server_end;
        if (!connect_socket_pair(peer, server_end)) {
            return neforce::unexpected(make_error_code(errc::io_error));
        }
        server_end.set_nonblocking(true);
        smtp_session session(move(server_end), move(cfg));
        setup(session);
        atomic<bool> script_ok{false};
        thread worker([&] {
            try {
                script(peer);
                script_ok.store(true);
            } catch (...) {
                // NOLINTNEXTLINE(bugprone-empty-catch)
            }
        });
        reactor ioc;
        auto outcome = ::test::run(ioc, session.run_async(), milliseconds(5000));
        if (worker.joinable()) {
            worker.join();
        }
        peer.close();
        EXPECT_TRUE(script_ok.load());
        return move(outcome);
    }
} // namespace


class SmtpSocketTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SmtpSocketTest, DefaultConstructorNotConnected) {
    smtp_client smtp;
    EXPECT_FALSE(smtp.is_connected());
    EXPECT_FALSE(smtp.is_tls_active());
}

TEST_F(SmtpSocketTest, ConnectInvalidAddressThrows) {
    smtp_client smtp;
    ip_address invalid;
    EXPECT_THROW(smtp.connect(invalid), value_exception);
}

TEST_F(SmtpSocketTest, SendWithoutConnectionThrows) {
    smtp_client smtp;
    smtp_message msg;
    msg.from = "test@test.com";
    msg.to = {"someone@test.com"};
    EXPECT_THROW(smtp.send(msg), smtp_exception);
}

TEST_F(SmtpSocketTest, SendWithEmptyFromThrows) {
    smtp_client smtp;
    smtp_message msg;
    EXPECT_THROW(smtp.send(msg), exception);
}

TEST_F(SmtpSocketTest, SendWithEmptyToThrows) {
    smtp_client smtp;
    smtp_message msg;
    msg.from = "test@test.com";
    EXPECT_THROW(smtp.send(msg), exception);
}

TEST_F(SmtpSocketTest, AuthenticateWithoutConnectionThrows) {
    smtp_client smtp;
    EXPECT_THROW(smtp.authenticate("user", "pass", auth_method::plain), smtp_exception);
}

TEST_F(SmtpSocketTest, StarttlsWithoutConnectionThrows) {
    smtp_client smtp;
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_THROW(smtp.starttls(ctx), smtp_exception);
}

TEST_F(SmtpSocketTest, DisconnectWithoutConnectionIsNoop) {
    smtp_client smtp;
    EXPECT_NO_THROW(smtp.disconnect());
}

TEST_F(SmtpSocketTest, NoopWithoutConnectionThrows) {
    smtp_client smtp;
    EXPECT_THROW(smtp.noop(), smtp_exception);
}

TEST_F(SmtpSocketTest, TlsInactiveByDefault) {
    smtp_client smtp;
    EXPECT_FALSE(smtp.is_tls_active());
}

TEST_F(SmtpSocketTest, VerifyPeerOnUnconnectedReturnsFalse) {
    smtp_client smtp;
    EXPECT_FALSE(smtp.verify_peer());
}

TEST_F(SmtpSocketTest, AsyncConnectInvalidAddressDeliversError) {
    reactor ioc;
    smtp_client smtp;
    ip_address invalid;
    const auto outcome = ::test::run(ioc, smtp.async_connect(invalid, "localhost", tls_mode::none, nullptr, ""));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
    EXPECT_FALSE(smtp.is_connected());
}

TEST_F(SmtpSocketTest, AsyncConnectRefusedPortDeliversError) {
    ports test_port(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    auto addr = ip_address::loopback(test_port, ip_family::inet4);

    bool probe_refused = false;
    {
        tcp_socket probe;
        probe.open();
        try {
            probe_refused = !probe.connect(addr, milliseconds(500));
        } catch (const socket_exception&) {
            probe_refused = true;
        }
    }
    if (!probe_refused) {
        GTEST_SKIP() << "Probe port is accepting connections; cannot test refusal";
    }

    reactor ioc;
    smtp_client smtp;
    const auto outcome =
            ::test::run(ioc, smtp.async_connect(addr, "localhost", tls_mode::none, nullptr, ""), seconds(3));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
    EXPECT_FALSE(smtp.is_connected());
}

TEST(SmtpSocketInternals, Utf8ValidationCoversBoundaries) {
    EXPECT_TRUE(neforce::smtp::inner::is_valid_utf8(string_view{}));
    EXPECT_TRUE(neforce::smtp::inner::is_valid_utf8(string_view("plain ascii")));
    EXPECT_TRUE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xC3\xA9", 2).view()));
    EXPECT_TRUE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xE4\xB8\xAD", 3).view()));
    EXPECT_TRUE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xF0\x9F\x98\x80", 4).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\x80", 1).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xF8", 1).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xC0\xAF", 2).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xC1\xBF", 2).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xC3", 1).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xC3\x28", 2).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xE0\x80\xAF", 3).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xED\xA0\x80", 3).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xF0\x80\x80\xAF", 4).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_utf8(raw_bytes("\xF4\x90\x80\x80", 4).view()));
}

TEST(SmtpSocketInternals, DsnOrcptValidationCoversBoundaries) {
    EXPECT_FALSE(neforce::smtp::inner::is_valid_dsn_orcpt(string_view("")));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_dsn_orcpt(string_view("rfc822;")));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_dsn_orcpt(string_view("RFC822")));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_dsn_orcpt(string_view("xmpp;user@example.com")));
    EXPECT_TRUE(neforce::smtp::inner::is_valid_dsn_orcpt(string_view("rfc822;user@example.com")));
    EXPECT_TRUE(neforce::smtp::inner::is_valid_dsn_orcpt(string_view("RFC822;user@example.com")));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_dsn_orcpt(string_view("rfc822;user name")));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_dsn_orcpt(raw_bytes("rfc822;user\x7F", 12).view()));
    EXPECT_FALSE(neforce::smtp::inner::is_valid_dsn_orcpt(raw_bytes("rfc822;user\x1F", 12).view()));
}

TEST(SmtpSocketInternals, CryptoHelpersMatchKnownVectors) {
    const auto key = bytes_of(string_view("key"));
    const auto data = bytes_of(string_view("The quick brown fox jumps over the lazy dog"));
    EXPECT_EQ(base64_encode(neforce::smtp::inner::hmac_sha256(key, data)),
              "97yD9DBThCSxMpjmqm+xQ+9NWaFJRhdZl0edvC0aPNg=");
    EXPECT_THROW(neforce::smtp::inner::pbkdf2_sha256("password", bytes_of(string_view("salt")), 0), value_exception);
    EXPECT_EQ(base64_encode(neforce::smtp::inner::pbkdf2_sha256("password", bytes_of(string_view("salt")), 1)),
              "Eg+2z/z4syxD5yJSVsT4N6hlSMkszDVICAWYfLcL4Xs=");
    EXPECT_EQ(base64_encode(neforce::smtp::inner::pbkdf2_sha256("password", bytes_of(string_view("salt")), 2)),
              "rk0Mla9rRtMtCt/5KPBt0CowP47zwlHf1uLYWpVHTEM=");
    byte_vector empty_salt;
    const auto empty_result = neforce::smtp::inner::pbkdf2_sha256("", empty_salt.view(), 1);
    EXPECT_EQ(empty_result.size(), static_cast<size_t>(32));
}

TEST(SmtpSocketInternals, RandomNonceSaslnameAndScramAttribute) {
    const string default_nonce = neforce::smtp::inner::random_nonce();
    EXPECT_EQ(default_nonce.size(), static_cast<size_t>(24));
    EXPECT_EQ(default_nonce.find('='), string::npos);
    const string small_nonce = neforce::smtp::inner::random_nonce(3);
    EXPECT_EQ(small_nonce.size(), static_cast<size_t>(4));
    EXPECT_EQ(small_nonce.find('='), string::npos);
    const string large_nonce = neforce::smtp::inner::random_nonce(25);
    EXPECT_EQ(large_nonce.size(), static_cast<size_t>(34));
    EXPECT_EQ(large_nonce.find('='), string::npos);
    EXPECT_NE(default_nonce, neforce::smtp::inner::random_nonce());

    EXPECT_EQ(neforce::smtp::inner::saslname_encode("a,b=c"), "a=2Cb=3Dc");
    EXPECT_EQ(neforce::smtp::inner::saslname_encode("plain"), "plain");
    EXPECT_EQ(neforce::smtp::inner::saslname_decode("a=2Cb=3Dc"), "a,b=c");
    EXPECT_EQ(neforce::smtp::inner::saslname_decode("a=2cb=3dc"), "a,b=c");
    EXPECT_EQ(neforce::smtp::inner::saslname_decode("a=2"), "a=2");
    EXPECT_EQ(neforce::smtp::inner::saslname_decode("a=2Xb"), "a=2Xb");
    EXPECT_EQ(neforce::smtp::inner::saslname_decode("=3"), "=3");
    EXPECT_EQ(neforce::smtp::inner::saslname_decode("broken="), "broken=");
    EXPECT_EQ(neforce::smtp::inner::saslname_decode("=21"), "=21");

    string value;
    EXPECT_FALSE(neforce::smtp::inner::scram_attribute("n=user,r=nonce", "x", value));
    EXPECT_TRUE(neforce::smtp::inner::scram_attribute("n=user,r=nonce", "r", value));
    EXPECT_EQ(value, "nonce");
    EXPECT_FALSE(neforce::smtp::inner::scram_attribute("n=user", "r", value));
    EXPECT_FALSE(neforce::smtp::inner::scram_attribute("n", "n", value));
    EXPECT_FALSE(neforce::smtp::inner::scram_attribute("nn=user", "n", value));
    EXPECT_TRUE(neforce::smtp::inner::scram_attribute("n=", "n", value));
    EXPECT_TRUE(value.empty());
    EXPECT_TRUE(neforce::smtp::inner::scram_attribute("x=1,m=ext,n=u", "n", value));
    EXPECT_EQ(value, "u");
}

TEST(SmtpSocketInternals, LineProtocolReadsAndWritesMultiLineResponses) {
    tcp_socket peer;
    tcp_socket server_end;
    ASSERT_TRUE(connect_socket_pair(peer, server_end));
    smtp_socket_probe probe(move(server_end));

    ASSERT_TRUE(write_text(peer, "250-2.1.5 first\r\n250-2.1.5 second\r\n250 2.0.0 done\r\n"));
    auto response = probe.read_response();
    EXPECT_EQ(response.code, 250);
    EXPECT_EQ(response.message, "2.1.5 first\n2.1.5 second\n2.0.0 done");
    EXPECT_EQ(response.enhanced_status, "2.1.5");
    EXPECT_TRUE(response.is_success());

    const vector<string> status_lines = {
            "250 2.0.0 OK\r\n",
            "451 4.3.0 temp\r\n",
            "550 5.7.8 bad\r\n",
            "250 3.0.0 wrong class\r\n",
            "250 2.0 short\r\n",
            "250 2.0000.0 too many digits\r\n",
            "250 2.0.0000 too many digits\r\n",
            "250 2.0.0.0 extra part\r\n",
            "250 2..0 missing digit\r\n",
            "250 2.x.0 non digit\r\n",
            "250 2.0.x non digit\r\n",
            "250 2.1234567890 too long\r\n",
            "250 \r\n",
            "250\r\n",
    };
    for (const auto& wire: status_lines) {
        ASSERT_TRUE(write_text(peer, wire.view()));
        response = probe.read_response();
        if (wire == status_lines[0]) {
            EXPECT_EQ(response.enhanced_status, "2.0.0");
        } else if (wire == status_lines[1]) {
            EXPECT_EQ(response.enhanced_status, "4.3.0");
        } else if (wire == status_lines[2]) {
            EXPECT_EQ(response.enhanced_status, "5.7.8");
            EXPECT_FALSE(response.is_success());
        } else {
            EXPECT_TRUE(response.enhanced_status.empty());
        }
    }
    EXPECT_EQ(response.code, 250);
    EXPECT_TRUE(response.message.empty());

    probe.write_response(250, "hello\r\nworld");
    string line;
    ASSERT_TRUE(read_peer_line(peer, line));
    EXPECT_EQ(line, "250 helloworld");
    probe.write_multiline_response(250, {});
    ASSERT_TRUE(read_peer_line(peer, line));
    EXPECT_EQ(line, "250 ");
    probe.write_multiline_response(250, {"a\r\nb", "c\nd", "e"});
    ASSERT_TRUE(read_peer_line(peer, line));
    EXPECT_EQ(line, "250-ab");
    ASSERT_TRUE(read_peer_line(peer, line));
    EXPECT_EQ(line, "250-cd");
    ASSERT_TRUE(read_peer_line(peer, line));
    EXPECT_EQ(line, "250 e");
}

TEST(SmtpSocketInternals, LineProtocolLimitsAndMalformedInputs) {
    tcp_socket peer;
    tcp_socket server_end;
    ASSERT_TRUE(connect_socket_pair(peer, server_end));
    smtp_socket_probe probe(move(server_end));
    string line;
    ASSERT_TRUE(write_text(peer, "a\r\r\n"));
    EXPECT_TRUE(probe.read_line(line));
    EXPECT_EQ(line, "a");
    ASSERT_TRUE(write_text(peer, "abcd\r\n"));
    EXPECT_THROW(probe.read_line(line, 2), smtp_exception);
    peer.close();
    {
        tcp_socket eof_peer;
        tcp_socket eof_end;
        ASSERT_TRUE(connect_socket_pair(eof_peer, eof_end));
        smtp_socket_probe eof_probe(move(eof_end));
        eof_peer.close();
        EXPECT_FALSE(eof_probe.read_line(line));
    }

    const vector<string> malformed = {"2\r\n", "abc\r\n", "2x0 ok\r\n"};
    for (const auto& wire: malformed) {
        tcp_socket malformed_peer;
        tcp_socket malformed_end;
        ASSERT_TRUE(connect_socket_pair(malformed_peer, malformed_end));
        smtp_socket_probe malformed_probe(move(malformed_end));
        ASSERT_TRUE(write_text(malformed_peer, wire.view()));
        EXPECT_THROW(malformed_probe.read_response(), smtp_exception);
    }

    {
        tcp_socket limit_peer;
        tcp_socket limit_end;
        ASSERT_TRUE(connect_socket_pair(limit_peer, limit_end));
        smtp_socket_probe limit_probe(move(limit_end));
        ASSERT_TRUE(write_text(limit_peer, "250-first\r\n250 second\r\n"));
        EXPECT_THROW(limit_probe.read_response(1), smtp_exception);
    }
    {
        tcp_socket closed_peer;
        tcp_socket closed_end;
        ASSERT_TRUE(connect_socket_pair(closed_peer, closed_end));
        smtp_socket_probe closed_probe(move(closed_end));
        closed_peer.close();
        EXPECT_THROW(closed_probe.read_response(), smtp_exception);
    }
}

TEST(SmtpSocketInternals, BufferedAndExactReadsRefillFromSocket) {
    tcp_socket peer;
    tcp_socket server_end;
    ASSERT_TRUE(connect_socket_pair(peer, server_end));
    smtp_socket_probe probe(move(server_end));
    ASSERT_TRUE(write_text(peer, "hello world"));
    char buffer[8]{};
    ASSERT_TRUE(probe.read_exact(buffer, 5));
    EXPECT_EQ(string(buffer, 5), "hello");
    char ch = 0;
    ASSERT_TRUE(probe.read_char(ch));
    EXPECT_EQ(ch, ' ');
    ASSERT_EQ(probe.read_some(buffer, 2), static_cast<ssize_t>(2));
    EXPECT_EQ(string(buffer, 2), "wo");
    ASSERT_EQ(probe.read_some(buffer, 2), static_cast<ssize_t>(2));
    EXPECT_EQ(string(buffer, 2), "rl");
    ASSERT_TRUE(probe.read_char(ch));
    EXPECT_EQ(ch, 'd');
    ASSERT_TRUE(write_text(peer, "xyz"));
    char tail[3]{};
    ASSERT_EQ(probe.read_some(tail, 3), static_cast<ssize_t>(3));
    EXPECT_EQ(string(tail, 3), "xyz");
    peer.close();
    EXPECT_FALSE(probe.read_char(ch));
    EXPECT_LE(probe.read_some(tail, 3), static_cast<ssize_t>(0));
    EXPECT_FALSE(probe.read_exact(tail, 1));
}

TEST(SmtpSocketInternals, ConstructorsMovesAndTlsQueries) {
    tcp_socket peer;
    tcp_socket server_end;
    ASSERT_TRUE(connect_socket_pair(peer, server_end));
    smtp_socket first(move(server_end));
    EXPECT_FALSE(first.is_tls_active());
    EXPECT_FALSE(first.verify_peer());
    EXPECT_TRUE(first.cipher_name().empty());
    EXPECT_TRUE(first.tls_version().empty());
    smtp_socket second(move(first));
    EXPECT_FALSE(second.is_tls_active());
    smtp_socket third;
    third = move(second);
    EXPECT_FALSE(third.is_tls_active());
    third.close();

    tcp_socket raw;
    raw.open();
    const native_socket_type handle = raw.release();
    smtp_socket from_handle(handle);
    EXPECT_FALSE(from_handle.is_tls_active());
    from_handle.close();
}

TEST(SmtpSocketInternals, AsyncSocketPrimitivesHandleEmptyAndClosedPeers) {
    reactor ioc;
    {
        tcp_socket peer;
        tcp_socket server_end;
        ASSERT_TRUE(connect_socket_pair(peer, server_end));
        server_end.set_nonblocking(true);
        smtp_socket_probe probe(move(server_end));

        const auto empty_send =
                ::test::run(ioc, probe.async_send_raw(ioc, memory_view<const char>{}, cancellation_slot{}));
        ASSERT_TRUE(empty_send);
        EXPECT_EQ(*empty_send, static_cast<size_t>(0));
        const auto empty_recv = ::test::run(ioc, probe.async_recv_raw(ioc, memory_view<char>{}, cancellation_slot{}));
        ASSERT_TRUE(empty_recv);
        EXPECT_EQ(*empty_recv, static_cast<size_t>(0));
        const auto empty_batch = ::test::run(ioc, probe.async_send_all(ioc, string_view{}, cancellation_slot{}));
        EXPECT_TRUE(empty_batch);
        const auto accept_without_ctx = ::test::run(ioc, probe.async_accept_tls(cancellation_slot{}));
        EXPECT_FALSE(accept_without_ctx);
        EXPECT_TRUE(accept_without_ctx.error());
    }
    {
        tcp_socket peer;
        tcp_socket server_end;
        ASSERT_TRUE(connect_socket_pair(peer, server_end));
        server_end.set_nonblocking(true);
        smtp_socket_probe probe(move(server_end));
        ASSERT_TRUE(write_text(peer, "250-2.0.0 first\r\n250 2.0.0 second\r\n"));
        const auto response = ::test::run(ioc, probe.async_read_response(ioc, cancellation_slot{}));
        ASSERT_TRUE(response);
        EXPECT_EQ(response->code, 250);
        EXPECT_EQ(response->message, "2.0.0 first\n2.0.0 second");
        EXPECT_EQ(response->enhanced_status, "2.0.0");
    }
    {
        tcp_socket peer;
        tcp_socket server_end;
        ASSERT_TRUE(connect_socket_pair(peer, server_end));
        server_end.set_nonblocking(true);
        smtp_socket_probe probe(move(server_end));
        ASSERT_TRUE(write_text(peer, "abcd\r\n"));
        const auto too_long = ::test::run(ioc, probe.async_read_line(ioc, cancellation_slot{}, 2));
        EXPECT_FALSE(too_long);
        EXPECT_EQ(too_long.error(), make_error_code(errc::message_size));
    }
    {
        tcp_socket peer;
        tcp_socket server_end;
        ASSERT_TRUE(connect_socket_pair(peer, server_end));
        server_end.set_nonblocking(true);
        smtp_socket_probe probe(move(server_end));
        ASSERT_TRUE(write_text(peer, "12345"));
        const auto exact = ::test::run(ioc, probe.async_read_exact(5, cancellation_slot{}));
        ASSERT_TRUE(exact);
        ASSERT_EQ(exact->size(), static_cast<size_t>(5));
        EXPECT_EQ(string(reinterpret_cast<const char*>(exact->data()), 5), "12345");
    }
    {
        tcp_socket peer;
        tcp_socket server_end;
        ASSERT_TRUE(connect_socket_pair(peer, server_end));
        server_end.set_nonblocking(true);
        smtp_socket_probe probe(move(server_end));
        peer.shutdown_send();
        const auto closed = ::test::run(ioc, probe.async_read_response(ioc, cancellation_slot{}));
        EXPECT_FALSE(closed);
        EXPECT_TRUE(closed.error());
        const auto closed_exact = ::test::run(ioc, probe.async_read_exact(4, cancellation_slot{}));
        EXPECT_FALSE(closed_exact);
        EXPECT_TRUE(closed_exact.error());
    }
    {
        tcp_socket bad_peer;
        tcp_socket bad_end;
        ASSERT_TRUE(connect_socket_pair(bad_peer, bad_end));
        bad_end.set_nonblocking(true);
        smtp_socket_probe bad_probe(move(bad_end));
        ASSERT_TRUE(write_text(bad_peer, "xyz\r\n"));
        const auto bad_response = ::test::run(ioc, bad_probe.async_read_response(ioc, cancellation_slot{}));
        EXPECT_FALSE(bad_response);
        EXPECT_TRUE(bad_response.error());
    }
    {
        tcp_socket limit_peer;
        tcp_socket limit_end;
        ASSERT_TRUE(connect_socket_pair(limit_peer, limit_end));
        limit_end.set_nonblocking(true);
        smtp_socket_probe limit_probe(move(limit_end));
        string many_lines;
        for (size_t i = 0; i < 129; ++i) {
            many_lines += "250-x\r\n";
        }
        ASSERT_TRUE(write_text(limit_peer, many_lines.view()));
        const auto too_many = ::test::run(ioc, limit_probe.async_read_response(ioc, cancellation_slot{}));
        EXPECT_FALSE(too_many);
        EXPECT_TRUE(too_many.error());
    }
}

TEST_F(SmtpSocketTest, SessionGreetingEhloHeloAndCommands) {
    smtp_session::config cfg;
    cfg.hostname = "mail.test";
    session_runner runner(cfg);
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 220);
    EXPECT_EQ(message, "mail.test ESMTP NeForce");

    auto result = command_exchange(runner.peer(), "EHLO client.example");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    EXPECT_NE(result.message.find("mail.test"), string::npos);
    EXPECT_NE(result.message.find("SIZE "), string::npos);
    EXPECT_NE(result.message.find("8BITMIME"), string::npos);
    EXPECT_NE(result.message.find("ENHANCEDSTATUSCODES"), string::npos);
    EXPECT_NE(result.message.find("PIPELINING"), string::npos);
    EXPECT_NE(result.message.find("CHUNKING"), string::npos);
    EXPECT_NE(result.message.find("DSN"), string::npos);
    EXPECT_NE(result.message.find("SMTPUTF8"), string::npos);
    EXPECT_EQ(result.message.find("STARTTLS"), string::npos);
    EXPECT_EQ(result.message.find("AUTH"), string::npos);

    result = command_exchange(runner.peer(), "ehlo");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.4 EHLO requires a domain");
    result = command_exchange(runner.peer(), "HELO   ");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.4 HELO requires a domain");
    result = command_exchange(runner.peer(), "helo client.example");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    EXPECT_EQ(result.message, "mail.test");
    result = command_exchange(runner.peer(), "noop");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    EXPECT_EQ(result.message, "OK");
    result = command_exchange(runner.peer(), "VRFY someone");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 252);
    result = command_exchange(runner.peer(), "HELP");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 214);
    EXPECT_NE(result.message.find("EHLO"), string::npos);
    result = command_exchange(runner.peer(), "RSET");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    result = command_exchange(runner.peer(), "");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 500);
    EXPECT_EQ(result.message, "5.5.2 Empty command");
    result = command_exchange(runner.peer(), "WAT");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 500);
    EXPECT_EQ(result.message, "5.5.2 Command unrecognized");
    result = command_exchange(runner.peer(), "QUIT");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 221);
    EXPECT_EQ(result.message, "mail.test closing connection");
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionEhloHonorsDisabledExtensions) {
    smtp_session::config cfg;
    cfg.hostname = "limited.test";
    cfg.enable_pipelining = false;
    cfg.enable_chunking = false;
    cfg.enable_dsn = false;
    cfg.enable_smtputf8 = false;
    session_runner runner(cfg);
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 220);
    auto result = command_exchange(runner.peer(), "EHLO client.example");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    EXPECT_EQ(result.message.find("PIPELINING"), string::npos);
    EXPECT_EQ(result.message.find("CHUNKING"), string::npos);
    EXPECT_EQ(result.message.find("DSN"), string::npos);
    EXPECT_EQ(result.message.find("SMTPUTF8"), string::npos);
    EXPECT_NE(result.message.find("SIZE "), string::npos);
    result = command_exchange(runner.peer(), "BDAT 5");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 502);
    EXPECT_EQ(result.message, "5.5.1 CHUNKING is not enabled");
    result = command_exchange(runner.peer(), "MAIL FROM:<a@b> SMTPUTF8");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 504);
    EXPECT_EQ(result.message, "5.5.4 SMTPUTF8 is not supported");
    result = command_exchange(runner.peer(), "QUIT");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionEhloAdvertisesTlsAndAuthMechanisms) {
    ssl_context tls_ctx(ssl_method::tls_server);
    smtp_session::config cfg;
    cfg.allow_plaintext_auth = true;
    session_runner runner(cfg);
    runner.session().set_tls_context(&tls_ctx);
    runner.session().set_authenticator_handler([](string_view, string_view) { return true; });
    runner.session().set_scram_credentials_provider([](string_view, smtp_scram_credentials&) { return false; });
    runner.session().set_oauth_validator([](string_view, string_view) { return true; });
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 220);
    auto result = command_exchange(runner.peer(), "EHLO client.example");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    EXPECT_NE(result.message.find("STARTTLS"), string::npos);
    EXPECT_NE(result.message.find("AUTH PLAIN LOGIN SCRAM-SHA-256 OAUTHBEARER XOAUTH2"), string::npos);
    result = command_exchange(runner.peer(), "QUIT");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionStarttlsUnavailableWithoutContext) {
    session_runner runner;
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    const auto result = command_exchange(runner.peer(), "STARTTLS");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 454);
    EXPECT_EQ(result.message, "4.7.0 TLS not available");
    EXPECT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionTransactionCollectsEnvelopeDataAndDsn) {
    smtp_session::config cfg;
    cfg.hostname = "mail.test";
    session_runner runner(cfg);
    vector<smtp_transaction> delivered;
    atomic<bool> filter_called{false};
    runner.session().set_message_handler(
            [&](const smtp_transaction& transaction) { delivered.push_back(transaction); });
    runner.session().set_message_filter([&](const smtp_transaction& transaction, string&) {
        filter_called.store(transaction.recipients.size() == 2);
        return true;
    });
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 220);
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    auto result = command_exchange(runner.peer(), "MAIL FROM:<alice@example.com> SMTPUTF8 RET=FULL ENVID=env123");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    EXPECT_EQ(result.message, "Sender OK");
    result = command_exchange(runner.peer(), "RCPT TO:<bob@example.com> NOTIFY=SUCCESS ORCPT=rfc822;bob@example.com");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    EXPECT_EQ(result.message, "Recipient OK");
    result = command_exchange(runner.peer(), "RCPT TO:<carol@example.com> ORCPT=rfc822;carol@example.com");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    result = command_exchange(runner.peer(), "DATA");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 354);
    ASSERT_TRUE(write_text(runner.peer(), "Subject: hi\r\n..leading dot\r\nbody line\r\n...two dots\r\n.\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 250);
    EXPECT_EQ(message, "Message accepted for delivery");
    result = command_exchange(runner.peer(), "RSET");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    result = command_exchange(runner.peer(), "RCPT TO:<dave@example.com>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 503);
    result = command_exchange(runner.peer(), "MAIL FROM:<alice@example.com> RET=HDRS");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    result = command_exchange(runner.peer(), "EHLO reset.example");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    result = command_exchange(runner.peer(), "RCPT TO:<dave@example.com>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 503);
    result = command_exchange(runner.peer(), "QUIT");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
    ASSERT_EQ(delivered.size(), static_cast<size_t>(1));
    const smtp_transaction& transaction = delivered[0];
    EXPECT_TRUE(filter_called.load());
    EXPECT_EQ(transaction.from, "alice@example.com");
    ASSERT_EQ(transaction.recipients.size(), static_cast<size_t>(2));
    EXPECT_EQ(transaction.recipients[0], "bob@example.com");
    EXPECT_EQ(transaction.recipients[1], "carol@example.com");
    EXPECT_EQ(transaction.helo_domain, "client.example");
    EXPECT_FALSE(transaction.remote_address.empty());
    EXPECT_TRUE(transaction.smtp_utf8);
    EXPECT_EQ(transaction.dsn_ret, "FULL");
    EXPECT_EQ(transaction.dsn_envid, "env123");
    EXPECT_EQ(transaction.dsn_orcpt, "rfc822;bob@example.com");
    ASSERT_EQ(transaction.dsn_notify.size(), static_cast<size_t>(2));
    EXPECT_EQ(transaction.dsn_notify[0], "SUCCESS");
    EXPECT_TRUE(transaction.dsn_notify[1].empty());
    EXPECT_NE(transaction.data.find("Received: from client.example ("), string::npos);
    EXPECT_NE(transaction.data.find("by mail.test with ESMTP;"), string::npos);
    EXPECT_NE(transaction.data.find("\r\nSubject: hi\r\n.leading dot\r\nbody line\r\n..two dots\r\n"), string::npos);
    EXPECT_EQ(runner.session().last_transaction().from, "alice@example.com");
    EXPECT_EQ(runner.session().last_transaction().dsn_ret, "FULL");
    EXPECT_FALSE(runner.session().is_authenticated());
}

TEST_F(SmtpSocketTest, SessionFilterAndHandlerOutcomes) {
    smtp_session::config cfg;
    cfg.hostname = "filter.test";
    session_runner runner(cfg);
    atomic<int> reject_mode{0};
    atomic<int> handler_mode{0};
    atomic<size_t> handler_calls{0};
    runner.session().set_message_filter([&](const smtp_transaction&, string& reason) {
        if (reject_mode.load() == 0) {
            return true;
        }
        if (reject_mode.load() == 1) {
            reason = "blocked by test";
        }
        return false;
    });
    runner.session().set_message_handler([&](const smtp_transaction&) {
        handler_calls.fetch_add(1);
        if (handler_mode.load() == 1) {
            NEFORCE_THROW_EXCEPTION(smtp_exception("handler failure"));
        }
    });
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    reject_mode.store(1);
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@example.com>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<b@example.com>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "DATA").code, 354);
    ASSERT_TRUE(write_text(runner.peer(), "body\r\n.\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 550);
    EXPECT_EQ(message, "5.7.1 blocked by test");
    reject_mode.store(2);
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@example.com>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<b@example.com>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "DATA").code, 354);
    ASSERT_TRUE(write_text(runner.peer(), "body\r\n.\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 550);
    EXPECT_EQ(message, "5.7.1 Message rejected by policy");
    reject_mode.store(0);
    handler_mode.store(1);
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@example.com>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<b@example.com>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "DATA").code, 354);
    ASSERT_TRUE(write_text(runner.peer(), "body\r\n.\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 451);
    EXPECT_EQ(message, "4.3.0 Requested action aborted: local error in processing");
    EXPECT_EQ(handler_calls.load(), static_cast<size_t>(1));
    EXPECT_EQ(command_exchange(runner.peer(), "NOOP").code, 250);
    handler_mode.store(0);
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@example.com>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<b@example.com>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "DATA").code, 354);
    ASSERT_TRUE(write_text(runner.peer(), "body\r\n.\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 250);
    EXPECT_EQ(handler_calls.load(), static_cast<size_t>(2));
    EXPECT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionFilterThrowsAndRunReplies451) {
    smtp_session::config cfg;
    session_runner runner(cfg);
    runner.session().set_message_filter([](const smtp_transaction&, string&) -> bool {
        NEFORCE_THROW_EXCEPTION(smtp_exception("filter failure"));
    });
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@example.com>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<b@example.com>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "DATA").code, 354);
    ASSERT_TRUE(write_text(runner.peer(), "body\r\n.\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 451);
    EXPECT_EQ(message, "4.3.0 Requested action aborted: local error");
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionMailValidationErrors) {
    smtp_session::config cfg;
    cfg.hostname = "mail.test";
    cfg.max_message_size = byte_size(64);
    session_runner runner(cfg);
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    auto result = command_exchange(runner.peer(), "MAIL FROM:<a@b>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 503);
    EXPECT_EQ(result.message, "5.5.1 Send EHLO/HELO first");
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    result = command_exchange(runner.peer(), "MAIL FROM:");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.1.7 Syntax: MAIL FROM:<address>");
    result = command_exchange(runner.peer(), "MAIL");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    result = command_exchange(runner.peer(), "MAIL FROM:<>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    result = command_exchange(runner.peer(), "MAIL FROM: <>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    result = command_exchange(runner.peer(), "MAIL FROM:<a@b> SIZE=");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.4 Invalid SIZE parameter");
    result = command_exchange(runner.peer(), "MAIL FROM:<a@b> SIZE=abc");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    result = command_exchange(runner.peer(), "MAIL FROM:<a@b> SIZE=65");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 552);
    EXPECT_EQ(result.message, "5.3.4 Message size exceeds fixed maximum message size");
    result = command_exchange(runner.peer(), "MAIL FROM:<a@b> SIZE=64");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    string invalid_sender = "MAIL FROM:<";
    invalid_sender += static_cast<char>(0xFF);
    invalid_sender += "@example.com> SMTPUTF8";
    result = command_exchange(runner.peer(), invalid_sender);
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.1.7 Sender address is not valid UTF-8");
    result = command_exchange(runner.peer(), "MAIL FROM:<a@b> ENVID=tail");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    result = command_exchange(runner.peer(), "MAIL FROM:bob@example.com");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    result = command_exchange(runner.peer(), "QUIT");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionMailPolicyRequirements) {
    {
        smtp_session::config cfg;
        cfg.require_starttls = true;
        session_runner runner(cfg);
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
        auto result = command_exchange(runner.peer(), "MAIL FROM:<a@b>");
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 530);
        EXPECT_EQ(result.message, "5.7.0 Must issue STARTTLS first");
        EXPECT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
    {
        smtp_session::config cfg;
        cfg.require_auth = true;
        session_runner runner(cfg);
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
        auto result = command_exchange(runner.peer(), "MAIL FROM:<a@b>");
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 530);
        EXPECT_EQ(result.message, "5.7.0 Authentication required");
        EXPECT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
}

TEST_F(SmtpSocketTest, SessionRcptValidationAndLimits) {
    smtp_session::config cfg;
    cfg.max_recipients = 1;
    session_runner runner(cfg);
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    auto result = command_exchange(runner.peer(), "RCPT TO:<a@b>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 503);
    EXPECT_EQ(result.message, "5.5.1 Need MAIL before RCPT");
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);
    result = command_exchange(runner.peer(), "RCPT TO:");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.1.3 Syntax: RCPT TO:<address>");
    result = command_exchange(runner.peer(), "RCPT TO:<>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    result = command_exchange(runner.peer(), "RCPT TO:<b@c>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    result = command_exchange(runner.peer(), "RCPT TO:<d@e>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 452);
    EXPECT_EQ(result.message, "4.5.3 Too many recipients");
    ASSERT_EQ(command_exchange(runner.peer(), "RSET").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b> SMTPUTF8").code, 250);
    string invalid_recipient = "RCPT TO:<";
    invalid_recipient += static_cast<char>(0xFF);
    invalid_recipient += "@example.com>";
    result = command_exchange(runner.peer(), invalid_recipient);
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 553);
    EXPECT_EQ(result.message, "5.1.3 Recipient address is not valid UTF-8");
    result = command_exchange(runner.peer(), "RCPT TO:<b@c> ORCPT=bad");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.4 Invalid ORCPT parameter");
    result = command_exchange(runner.peer(), "RCPT TO:<b@c> ORCPT=rfc822;");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    string invalid_orcpt = "RCPT TO:<b@c> ORCPT=rfc822;user";
    invalid_orcpt += static_cast<char>(0xFF);
    result = command_exchange(runner.peer(), invalid_orcpt);
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 553);
    EXPECT_EQ(result.message, "5.1.3 ORCPT parameter is not valid UTF-8");
    string control_orcpt = "RCPT TO:<b@c> ORCPT=rfc822;user";
    control_orcpt += static_cast<char>(0x7F);
    result = command_exchange(runner.peer(), control_orcpt);
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    result = command_exchange(runner.peer(), "RCPT TO:<b@c> ORCPT=rfc822;b@c");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "RSET").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<b@c>").code, 250);
    result = command_exchange(runner.peer(), "QUIT");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionDataSizeAndReset) {
    smtp_session::config cfg;
    cfg.max_message_size = byte_size(16);
    session_runner runner(cfg);
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    auto result = command_exchange(runner.peer(), "DATA");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 503);
    EXPECT_EQ(result.message, "5.5.1 Need MAIL and RCPT before DATA");
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);
    result = command_exchange(runner.peer(), "DATA");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 503);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<c@d>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "DATA").code, 354);
    ASSERT_TRUE(write_text(runner.peer(), "0123456789\r\n0123456789\r\n.\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 552);
    EXPECT_EQ(message, "5.3.4 Message size exceeds fixed maximum message size");
    result = command_exchange(runner.peer(), "RCPT TO:<c@d>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 503);
    ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionDataLineTooLongReplies451) {
    smtp_session::config cfg;
    cfg.max_data_line = 5;
    session_runner runner(cfg);
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<c@d>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "DATA").code, 354);
    ASSERT_TRUE(write_text(runner.peer(), "123456\r\n.\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 451);
    EXPECT_EQ(message, "4.3.0 Requested action aborted: local error");
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionDataClosedBeforeTerminatorReplies451) {
    session_runner runner;
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<c@d>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "DATA").code, 354);
    runner.peer().shutdown_send();
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 451);
    EXPECT_EQ(message, "4.3.0 Requested action aborted: local error");
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionCommandLineTooLongPropagates) {
    smtp_session::config cfg;
    cfg.max_command_line = 8;
    session_runner runner(cfg);
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    ASSERT_TRUE(write_text(runner.peer(), "EHLO overlong-domain\r\n"));
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_TRUE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionReadTimeoutEndsCleanly) {
    smtp_session::config cfg;
    cfg.timeout = milliseconds(100);
    session_runner runner(cfg);
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_TRUE(runner.wait_done(milliseconds(2000)));
    runner.join();
    EXPECT_FALSE(runner.threw());
}

TEST_F(SmtpSocketTest, SessionBdatChunksAndEmptyLastChunk) {
    smtp_session::config cfg;
    cfg.hostname = "bdat.test";
    session_runner runner(cfg);
    vector<smtp_transaction> delivered;
    runner.session().set_message_handler(
            [&](const smtp_transaction& transaction) { delivered.push_back(transaction); });
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    auto result = command_exchange(runner.peer(), "BDAT 5");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 503);
    EXPECT_EQ(result.message, "5.5.1 Need MAIL and RCPT before BDAT");
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);
    result = command_exchange(runner.peer(), "BDAT 5");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 503);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<c@d>").code, 250);
    result = command_exchange(runner.peer(), "BDAT");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.4 BDAT requires a chunk size");
    result = command_exchange(runner.peer(), "BDAT abc");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.4 Invalid BDAT chunk size");
    ASSERT_TRUE(write_text(runner.peer(), "BDAT 5\r\nhello"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 250);
    EXPECT_EQ(message, "BDAT chunk accepted");
    ASSERT_TRUE(write_text(runner.peer(), "BDAT 6 LAST\r\n world"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 250);
    EXPECT_EQ(message, "Message accepted for delivery");
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<c@d>").code, 250);
    ASSERT_TRUE(write_text(runner.peer(), "BDAT 0 last\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 250);
    EXPECT_EQ(message, "Message accepted for delivery");
    ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
    ASSERT_EQ(delivered.size(), static_cast<size_t>(2));
    EXPECT_TRUE(delivered[0].data.ends_with("hello world"));
    EXPECT_NE(delivered[0].data.find("by bdat.test with ESMTP;"), string::npos);
    EXPECT_NE(delivered[1].data.find("by bdat.test with ESMTP;"), string::npos);
}

TEST_F(SmtpSocketTest, SessionBdatOverLimitAndDisconnect) {
    {
        smtp_session::config cfg;
        cfg.max_message_size = byte_size(8);
        session_runner runner(cfg);
        atomic<size_t> delivered{0};
        runner.session().set_message_handler([&](const smtp_transaction&) { delivered.fetch_add(1); });
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
        ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);
        ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<c@d>").code, 250);
        ASSERT_TRUE(write_text(runner.peer(), "BDAT 5\r\n12345"));
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        EXPECT_EQ(code, 250);
        ASSERT_TRUE(write_text(runner.peer(), "BDAT 5 LAST\r\n67890"));
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        EXPECT_EQ(code, 552);
        EXPECT_EQ(message, "5.3.4 Message size exceeds fixed maximum message size");
        EXPECT_EQ(delivered.load(), static_cast<size_t>(0));
        auto result = command_exchange(runner.peer(), "RCPT TO:<c@d>");
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 503);
        ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
    {
        smtp_session::config cfg;
        cfg.max_message_size = byte_size(4);
        session_runner runner(cfg);
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
        ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);
        ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<c@d>").code, 250);
        ASSERT_TRUE(write_text(runner.peer(), "BDAT 999\r\n"));
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        EXPECT_EQ(code, 552);
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
    {
        session_runner runner;
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
        ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);
        ASSERT_EQ(command_exchange(runner.peer(), "RCPT TO:<c@d>").code, 250);
        ASSERT_TRUE(write_text(runner.peer(), "BDAT 5\r\n"));
        runner.peer().shutdown_send();
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        EXPECT_EQ(code, 451);
        EXPECT_EQ(message, "4.3.0 Requested action aborted: local error");
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
}

TEST_F(SmtpSocketTest, SessionAuthPlainAndLogin) {
    smtp_session::config cfg;
    cfg.allow_plaintext_auth = true;
    cfg.require_auth = true;
    session_runner runner(cfg);
    atomic<size_t> failures{0};
    runner.session().set_auth_failure_handler([&] { failures.fetch_add(1); });
    runner.session().set_authenticator_handler([](string_view username, string_view password) {
        return username == string_view("alice") && password == string_view("secret");
    });
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    auto result = command_exchange(runner.peer(), "EHLO client.example");
    ASSERT_TRUE(result.ok);
    EXPECT_NE(result.message.find("AUTH PLAIN LOGIN"), string::npos);
    EXPECT_EQ(result.message.find("SCRAM"), string::npos);

    string plain = string(1, '\0');
    plain += "alice";
    plain += static_cast<char>(0);
    plain += "secret";
    result = command_exchange(runner.peer(), "AUTH PLAIN " + base64_encode(plain));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 235);
    EXPECT_EQ(result.message, "Authentication successful");
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);

    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    result = command_exchange(runner.peer(), "MAIL FROM:<a@b>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 530);
    EXPECT_EQ(result.message, "5.7.0 Authentication required");

    result = command_exchange(runner.peer(), "AUTH PLAIN");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 334);
    EXPECT_TRUE(result.message.empty());
    ASSERT_TRUE(write_text(runner.peer(), base64_encode(plain) + "\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 235);

    result = command_exchange(runner.peer(), "AUTH PLAIN !!!notbase64");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.2 Invalid AUTH PLAIN payload");
    result = command_exchange(runner.peer(), "AUTH PLAIN " + base64_encode(string("userpass")));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    result = command_exchange(runner.peer(), "AUTH PLAIN " + base64_encode(string("\0user", 5)));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);

    result = command_exchange(runner.peer(), "AUTH LOGIN");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 334);
    EXPECT_EQ(result.message, base64_encode(string("Username:")));
    ASSERT_TRUE(write_text(runner.peer(), base64_encode(string("alice")) + "\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 334);
    EXPECT_EQ(message, base64_encode(string("Password:")));
    ASSERT_TRUE(write_text(runner.peer(), base64_encode(string("secret")) + "\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 235);

    result = command_exchange(runner.peer(), "AUTH LOGIN");
    ASSERT_EQ(result.code, 334);
    ASSERT_TRUE(write_text(runner.peer(), "!!!\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 501);
    EXPECT_EQ(message, "5.5.2 Invalid AUTH LOGIN payload");
    result = command_exchange(runner.peer(), "AUTH LOGIN");
    ASSERT_EQ(result.code, 334);
    ASSERT_TRUE(write_text(runner.peer(), base64_encode(string("alice")) + "\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 334);
    ASSERT_TRUE(write_text(runner.peer(), "!!!\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 501);
    EXPECT_EQ(message, "5.5.2 Invalid AUTH LOGIN payload");

    result = command_exchange(runner.peer(), "AUTH LOGIN");
    ASSERT_EQ(result.code, 334);
    ASSERT_TRUE(write_text(runner.peer(), base64_encode(string("alice")) + "\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    ASSERT_EQ(code, 334);
    ASSERT_TRUE(write_text(runner.peer(), base64_encode(string("wrong")) + "\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 535);
    EXPECT_EQ(message, "5.7.8 Authentication credentials invalid");

    string wrong_plain = string(1, '\0');
    wrong_plain += "alice";
    wrong_plain += static_cast<char>(0);
    wrong_plain += "wrong";
    result = command_exchange(runner.peer(), "AUTH PLAIN " + base64_encode(wrong_plain));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 535);
    EXPECT_EQ(result.message, "5.7.8 Authentication credentials invalid");

    result = command_exchange(runner.peer(), "AUTH CRAM-MD5");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 504);
    EXPECT_EQ(result.message, "5.5.4 Unrecognized authentication mechanism");
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO reset.example").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
    EXPECT_EQ(failures.load(), static_cast<size_t>(2));
    EXPECT_FALSE(runner.session().is_authenticated());
}

TEST_F(SmtpSocketTest, SessionAuthUnavailableAndPlaintextRestriction) {
    {
        session_runner runner;
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        auto result = command_exchange(runner.peer(), "EHLO client.example");
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.message.find("AUTH"), string::npos);
        result = command_exchange(runner.peer(), "AUTH PLAIN " + base64_encode(string("\0u\0p", 5)));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 503);
        EXPECT_EQ(result.message, "5.5.1 Authentication not available");
        ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
    {
        smtp_session::config cfg;
        cfg.allow_plaintext_auth = false;
        session_runner runner(cfg);
        runner.session().set_authenticator_handler([](string_view, string_view) { return true; });
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        auto result = command_exchange(runner.peer(), "EHLO client.example");
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.message.find("AUTH"), string::npos);
        result = command_exchange(runner.peer(), "AUTH PLAIN " + base64_encode(string("\0u\0p", 5)));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 538);
        EXPECT_EQ(result.message, "5.7.11 Encryption required for requested authentication mechanism");
        ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
    {
        smtp_session::config cfg;
        cfg.allow_plaintext_auth = true;
        session_runner runner(cfg);
        runner.session().set_authenticator_handler(
                [](string_view, string_view password) { return password == string_view("p"); });
        runner.session().set_scram_credentials_provider([](string_view, smtp_scram_credentials&) { return false; });
        runner.session().set_oauth_validator([](string_view, string_view) { return true; });
        runner.session().set_auth_failure_handler([] { NEFORCE_THROW_EXCEPTION(smtp_exception("callback failure")); });
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
        auto result = command_exchange(runner.peer(), "AUTH PLAIN " + base64_encode(string("\0u\0bad", 6)));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 535);
        ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
    {
        smtp_session::config cfg;
        cfg.allow_plaintext_auth = true;
        session_runner runner(cfg);
        runner.session().set_scram_credentials_provider([](string_view, smtp_scram_credentials&) { return false; });
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
        auto result = command_exchange(runner.peer(), "AUTH PLAIN " + base64_encode(string("\0u\0p", 5)));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 503);
        EXPECT_EQ(result.message, "5.5.1 Authentication not available");
        ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
    {
        smtp_session::config cfg;
        cfg.allow_plaintext_auth = true;
        session_runner runner(cfg);
        runner.session().set_authenticator_handler([](string_view, string_view) -> bool {
            NEFORCE_THROW_EXCEPTION(smtp_exception("authenticator failure"));
            return false;
        });
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
        auto result = command_exchange(runner.peer(), "AUTH PLAIN " + base64_encode(string("\0u\0p", 5)));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 451);
        EXPECT_EQ(result.message, "4.3.0 Requested action aborted: local error");
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
}

TEST_F(SmtpSocketTest, SessionAuthOauthBearerAndXoauth2) {
    smtp_session::config cfg;
    cfg.hostname = "oauth.test";
    cfg.allow_plaintext_auth = true;
    session_runner runner(cfg);
    atomic<size_t> failures{0};
    runner.session().set_auth_failure_handler([&] { failures.fetch_add(1); });
    runner.session().set_oauth_validator([](string_view username, string_view token) {
        return username == string_view("alice") && token == string_view("tok");
    });
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    auto result = command_exchange(runner.peer(), "EHLO client.example");
    ASSERT_TRUE(result.ok);
    EXPECT_NE(result.message.find("AUTH OAUTHBEARER XOAUTH2"), string::npos);
    EXPECT_EQ(result.message.find("PLAIN"), string::npos);

    const char sep = static_cast<char>(1);
    string oauth_payload = "n,a=alice,";
    oauth_payload += sep;
    oauth_payload += "host=oauth.test";
    oauth_payload += sep;
    oauth_payload += "auth=Bearer tok";
    oauth_payload += sep;
    oauth_payload += sep;
    result = command_exchange(runner.peer(), "AUTH OAUTHBEARER " + base64_encode(oauth_payload));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 235);
    EXPECT_EQ(result.message, "Authentication successful");

    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    string wrong_payload = "n,a=alice,";
    wrong_payload += sep;
    wrong_payload += "auth=Bearer wrong";
    wrong_payload += sep;
    result = command_exchange(runner.peer(), "AUTH OAUTHBEARER " + base64_encode(wrong_payload));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 535);
    EXPECT_EQ(result.message, "5.7.8 Authentication credentials invalid");

    string xoauth_payload = "user=alice";
    xoauth_payload += sep;
    xoauth_payload += "auth=Bearer tok";
    xoauth_payload += sep;
    xoauth_payload += sep;
    result = command_exchange(runner.peer(), "AUTH XOAUTH2 " + base64_encode(xoauth_payload));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 235);

    result = command_exchange(runner.peer(), "AUTH XOAUTH2");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 334);
    EXPECT_TRUE(result.message.empty());
    ASSERT_TRUE(write_text(runner.peer(), base64_encode(xoauth_payload) + "\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 235);

    result = command_exchange(runner.peer(), "AUTH OAUTHBEARER !!!");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.2 Invalid AUTH payload");
    string missing_auth = "n,a=alice,";
    missing_auth += sep;
    result = command_exchange(runner.peer(), "AUTH OAUTHBEARER " + base64_encode(missing_auth));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    string empty_token = "a=alice,";
    empty_token += sep;
    empty_token += "auth=Bearer ";
    empty_token += sep;
    result = command_exchange(runner.peer(), "AUTH OAUTHBEARER " + base64_encode(empty_token));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    string no_user = "auth=Bearer tok";
    no_user += sep;
    result = command_exchange(runner.peer(), "AUTH XOAUTH2 " + base64_encode(no_user));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    result = command_exchange(runner.peer(), "AUTH OAUTHBEARER " + base64_encode(no_user));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    string empty_user_oauth = "a=,";
    empty_user_oauth += sep;
    empty_user_oauth += "auth=Bearer tok";
    empty_user_oauth += sep;
    result = command_exchange(runner.peer(), "AUTH OAUTHBEARER " + base64_encode(empty_user_oauth));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    string empty_user_xoauth = "user=";
    empty_user_xoauth += sep;
    empty_user_xoauth += "auth=Bearer tok";
    empty_user_xoauth += sep;
    result = command_exchange(runner.peer(), "AUTH XOAUTH2 " + base64_encode(empty_user_xoauth));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
    EXPECT_EQ(failures.load(), static_cast<size_t>(1));
}

TEST_F(SmtpSocketTest, SessionAuthScramUnavailableAndMechanismSelection) {
    {
        smtp_session::config cfg;
        cfg.allow_plaintext_auth = true;
        session_runner runner(cfg);
        runner.session().set_authenticator_handler([](string_view, string_view) { return true; });
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
        auto result =
                command_exchange(runner.peer(), "AUTH SCRAM-SHA-256 " + base64_encode(string("n,,n=alice,r=abc")));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 504);
        EXPECT_EQ(result.message, "5.5.4 Unrecognized authentication mechanism");
        result = command_exchange(runner.peer(), "AUTH OAUTHBEARER " + base64_encode(string("auth=Bearer t")));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 504);
        ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
    {
        smtp_session::config cfg;
        cfg.allow_plaintext_auth = true;
        session_runner runner(cfg);
        runner.session().set_scram_credentials_provider([](string_view, smtp_scram_credentials&) { return false; });
        runner.session().set_oauth_validator([](string_view, string_view) { return true; });
        runner.start();
        int code = 0;
        string message;
        ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
        ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
        auto result = command_exchange(runner.peer(), "AUTH PLAIN " + base64_encode(string("\0u\0p", 5)));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 503);
        EXPECT_EQ(result.message, "5.5.1 Authentication not available");
        ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
        EXPECT_TRUE(runner.wait_done());
        runner.join();
        EXPECT_FALSE(runner.threw());
    }
}

TEST_F(SmtpSocketTest, SessionAuthScramSha256StateMachine) {
    smtp_session::config cfg;
    cfg.hostname = "scram.test";
    cfg.allow_plaintext_auth = true;
    cfg.require_auth = true;
    session_runner runner(cfg);
    atomic<size_t> failures{0};
    runner.session().set_auth_failure_handler([&] { failures.fetch_add(1); });
    runner.session().set_scram_credentials_provider([](string_view username, smtp_scram_credentials& credentials) {
        if (username == string_view("alice") || username == string_view("al,ice=1")) {
            credentials.password = "pencil";
            credentials.salt = base64_encode(string("salt"));
            credentials.iterations = 1;
            return true;
        }
        if (username == string_view("badsalt")) {
            credentials.password = "p";
            credentials.salt = "!!!";
            credentials.iterations = 1;
            return true;
        }
        if (username == string_view("zeroiter")) {
            credentials.password = "p";
            credentials.salt = base64_encode(string("salt"));
            credentials.iterations = 0;
            return true;
        }
        return false;
    });
    runner.start();
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    auto ehlo = command_exchange(runner.peer(), "EHLO client.example");
    ASSERT_TRUE(ehlo.ok);
    EXPECT_NE(ehlo.message.find("AUTH SCRAM-SHA-256"), string::npos);

    auto send_first = [&](const string& username, const string& nonce, const string& gs2) {
        const string bare = "n=" + neforce::smtp::inner::saslname_encode(username.view()) + ",r=" + nonce;
        return command_exchange(runner.peer(), "AUTH SCRAM-SHA-256 " + base64_encode(gs2 + bare));
    };
    auto result = command_exchange(runner.peer(),
                                   "AUTH SCRAM-SHA-256 " + base64_encode(string("p=tls-unique,,n=alice,r=abc")));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.4 Unsupported SCRAM channel binding");
    result = command_exchange(runner.peer(), "AUTH SCRAM-SHA-256 " + base64_encode(string("n,,r=abc")));
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.2 Malformed SCRAM client-first message");
    result = command_exchange(runner.peer(), "AUTH SCRAM-SHA-256 " + base64_encode(string("n,,n=alice")));
    ASSERT_EQ(result.code, 501);
    result = command_exchange(runner.peer(), "AUTH SCRAM-SHA-256 " + base64_encode(string("n,,n=,r=abc")));
    ASSERT_EQ(result.code, 501);
    result = command_exchange(runner.peer(), "AUTH SCRAM-SHA-256 " + base64_encode(string("n,,n=alice,r=")));
    ASSERT_EQ(result.code, 501);
    result = command_exchange(runner.peer(), "AUTH SCRAM-SHA-256 !!!notbase64");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 501);
    EXPECT_EQ(result.message, "5.5.2 Invalid SCRAM payload");
    result = command_exchange(runner.peer(), "AUTH SCRAM-SHA-256");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 334);
    EXPECT_TRUE(result.message.empty());
    ASSERT_TRUE(write_text(runner.peer(), "!!!\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 501);
    EXPECT_EQ(message, "5.5.2 Invalid SCRAM payload");
    result = send_first("bob", "nonce1", "n,,");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 535);
    EXPECT_EQ(result.message, "5.7.8 Authentication credentials invalid");
    result = send_first("badsalt", "nonce2", "n,,");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 454);
    EXPECT_EQ(result.message, "4.7.0 Temporary authentication failure");
    result = send_first("zeroiter", "nonce3", "n,,");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 454);

    const string client_nonce = "clientnonce1";
    const string gs2 = "n,,";
    const string bare = "n=alice,r=" + client_nonce;
    result = command_exchange(runner.peer(), "AUTH SCRAM-SHA-256 " + base64_encode(gs2 + bare));
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.code, 334);
    const string server_first = base64_decode(result.message);
    string server_nonce;
    string salt_text;
    string iterations_text;
    EXPECT_TRUE(neforce::smtp::inner::scram_attribute(server_first.view(), "r", server_nonce));
    EXPECT_TRUE(neforce::smtp::inner::scram_attribute(server_first.view(), "s", salt_text));
    EXPECT_TRUE(neforce::smtp::inner::scram_attribute(server_first.view(), "i", iterations_text));
    EXPECT_TRUE(server_nonce.starts_with(client_nonce));
    EXPECT_GT(server_nonce.size(), client_nonce.size());
    EXPECT_EQ(salt_text, base64_encode(string("salt")));
    EXPECT_EQ(iterations_text, "1");
    const string without_proof = "c=" + base64_encode(gs2) + ",r=" + server_nonce;
    string expected_signature;
    const string final_message =
            scram_client_final(bare, server_first, gs2, "pencil", without_proof, expected_signature);
    ASSERT_TRUE(write_text(runner.peer(), final_message + "\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 235);
    EXPECT_EQ(message, base64_encode(string("v=") + expected_signature));
    ASSERT_EQ(command_exchange(runner.peer(), "MAIL FROM:<a@b>").code, 250);

    ASSERT_EQ(command_exchange(runner.peer(), "EHLO client.example").code, 250);
    result = command_exchange(runner.peer(), "MAIL FROM:<a@b>");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 530);
    const string encoded_user = "al,ice=1";
    const string encoded_bare = "n=" + neforce::smtp::inner::saslname_encode(encoded_user.view()) + ",r=clientnonce2";
    result = command_exchange(runner.peer(), "AUTH SCRAM-SHA-256 " + base64_encode(string("y,,") + encoded_bare));
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.code, 334);
    const string second_server_first = base64_decode(result.message);
    string second_nonce;
    EXPECT_TRUE(neforce::smtp::inner::scram_attribute(second_server_first.view(), "r", second_nonce));
    const string second_gs2 = "y,,";
    const string second_without_proof = "c=" + base64_encode(second_gs2) + ",r=" + second_nonce;
    string second_signature;
    const string second_final = scram_client_final(encoded_bare, second_server_first, second_gs2, "pencil",
                                                   second_without_proof, second_signature);
    ASSERT_TRUE(write_text(runner.peer(), second_final + "\r\n"));
    ASSERT_TRUE(read_peer_response(runner.peer(), code, message));
    EXPECT_EQ(code, 235);
    EXPECT_EQ(message, base64_encode(string("v=") + second_signature));

    auto start_auth = [&](const string& nonce) {
        const string auth_bare = "n=alice,r=" + nonce;
        auto first = command_exchange(runner.peer(), "AUTH SCRAM-SHA-256 " + base64_encode(string("n,,") + auth_bare));
        string sf;
        if (first.code == 334) {
            sf = base64_decode(first.message);
        }
        return sf;
    };
    {
        const string sf = start_auth("badfinal1");
        EXPECT_FALSE(sf.empty());
        result = command_exchange(runner.peer(), "!!!");
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 501);
        EXPECT_EQ(result.message, "5.5.2 Invalid SCRAM payload");
    }
    {
        const string sf = start_auth("badfinal2");
        EXPECT_FALSE(sf.empty());
        result = command_exchange(runner.peer(), base64_encode(string("nonsense")));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 501);
        EXPECT_EQ(result.message, "5.5.2 Malformed SCRAM client-final message");
    }
    {
        const string sf = start_auth("badfinal3");
        EXPECT_FALSE(sf.empty());
        result = command_exchange(runner.peer(), base64_encode(string("r=abc,p=AAAA")));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 501);
        EXPECT_EQ(result.message, "5.5.2 Malformed SCRAM client-final message");
    }
    {
        const string sf = start_auth("badfinal4");
        EXPECT_FALSE(sf.empty());
        result = command_exchange(runner.peer(), base64_encode(string("c=eA==,p=AAAA")));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 501);
        EXPECT_EQ(result.message, "5.5.2 Malformed SCRAM client-final message");
    }
    {
        const string sf = start_auth("badfinal5");
        EXPECT_FALSE(sf.empty());
        string wrong_nonce_final = "c=" + base64_encode(string("n,,")) + ",r=wrong,p=AAAA";
        result = command_exchange(runner.peer(), base64_encode(wrong_nonce_final));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 535);
        EXPECT_EQ(result.message, "5.7.8 Authentication credentials invalid");
    }
    {
        const string sf = start_auth("badfinal6");
        EXPECT_FALSE(sf.empty());
        string nonce;
        EXPECT_TRUE(neforce::smtp::inner::scram_attribute(sf.view(), "r", nonce));
        string bad_binding = "c=" + base64_encode(string("y,,")) + ",r=" + nonce + ",p=AAAA";
        result = command_exchange(runner.peer(), base64_encode(bad_binding));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 501);
        EXPECT_EQ(result.message, "5.5.4 Invalid SCRAM channel binding");
    }
    {
        const string sf = start_auth("badfinal7");
        EXPECT_FALSE(sf.empty());
        string nonce;
        EXPECT_TRUE(neforce::smtp::inner::scram_attribute(sf.view(), "r", nonce));
        string bad_proof = "c=" + base64_encode(string("n,,")) + ",r=" + nonce + ",p=!!!";
        result = command_exchange(runner.peer(), base64_encode(bad_proof));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 535);
    }
    {
        const string sf = start_auth("badfinal8");
        EXPECT_FALSE(sf.empty());
        string nonce;
        EXPECT_TRUE(neforce::smtp::inner::scram_attribute(sf.view(), "r", nonce));
        string wrong_proof = "c=" + base64_encode(string("n,,")) + ",r=" + nonce + ",p=AAAA";
        result = command_exchange(runner.peer(), base64_encode(wrong_proof));
        ASSERT_TRUE(result.ok);
        EXPECT_EQ(result.code, 535);
    }
    ASSERT_EQ(command_exchange(runner.peer(), "EHLO reset.example").code, 250);
    ASSERT_EQ(command_exchange(runner.peer(), "QUIT").code, 221);
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
    EXPECT_EQ(failures.load(), static_cast<size_t>(4));
    EXPECT_FALSE(runner.session().is_authenticated());
}

TEST_F(SmtpSocketTest, SessionImplicitTlsServesEsmtpsAndRejectsStarttls) {
    path cert;
    path key;
    ASSERT_TRUE(neforce::test::resolve_test_certificate(cert, key));
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    ssl_context client_ctx(ssl_method::tls_client);
    ASSERT_TRUE(client_ctx.load_verify_locations(cert, path{}));
    smtp_session::config cfg;
    cfg.hostname = "tls.test";
    cfg.allow_plaintext_auth = true;
    session_runner runner(cfg);
    runner.session().set_tls_context(&server_ctx);
    runner.session().set_authenticator_handler([](string_view username, string_view password) {
        return username == string_view("u") && password == string_view("p");
    });
    runner.start(true);
    ssl_socket secure(runner.release_peer());
    secure.set_receive_timeout(milliseconds(3000));
    secure.set_send_timeout(milliseconds(3000));
    secure.init_client_ssl(client_ctx, "localhost");
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(secure, code, message));
    EXPECT_EQ(code, 220);
    auto result = command_exchange(secure, "EHLO client.example");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 250);
    EXPECT_EQ(result.message.find("STARTTLS"), string::npos);
    EXPECT_NE(result.message.find("AUTH PLAIN LOGIN"), string::npos);
    result = command_exchange(secure, "STARTTLS");
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.code, 503);
    EXPECT_EQ(result.message, "5.5.1 TLS already active");
    ASSERT_EQ(command_exchange(secure, "MAIL FROM:<a@b>").code, 250);
    ASSERT_EQ(command_exchange(secure, "RCPT TO:<c@d>").code, 250);
    ASSERT_EQ(command_exchange(secure, "DATA").code, 354);
    ASSERT_TRUE(write_text(secure, "secure body\r\n.\r\n"));
    ASSERT_TRUE(read_peer_response(secure, code, message));
    EXPECT_EQ(code, 250);
    ASSERT_EQ(command_exchange(secure, "QUIT").code, 221);
    secure.close();
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_FALSE(runner.threw());
    EXPECT_NE(runner.session().last_transaction().data.find("with ESMTPS;"), string::npos);
}

TEST_F(SmtpSocketTest, SessionImplicitTlsRejectsMissingClientCertificate) {
    path cert;
    path key;
    ASSERT_TRUE(neforce::test::resolve_test_certificate(cert, key));
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    server_ctx.set_verify_mode(ssl_verify::peer | ssl_verify::fail_if_no_peer_cert);
    ssl_context client_ctx(ssl_method::tls_client);
    ASSERT_TRUE(client_ctx.load_verify_locations(cert, path{}));
    smtp_session::config cfg;
    cfg.require_client_certificate = true;
    session_runner runner(cfg);
    runner.session().set_tls_context(&server_ctx);
    runner.start(true);
    ssl_socket secure(runner.release_peer());
    secure.set_receive_timeout(milliseconds(3000));
    secure.set_send_timeout(milliseconds(3000));
    try {
        secure.init_client_ssl(client_ctx, "localhost");
    } catch (const exception&) {
        // NOLINTNEXTLINE(bugprone-empty-catch)
    }
    secure.close();
    EXPECT_TRUE(runner.wait_done());
    runner.join();
    EXPECT_TRUE(runner.threw());
}

TEST_F(SmtpSocketTest, ServerConfigAndLifecycle) {
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "server.test";
    EXPECT_TRUE(server.set_config(cfg));
    EXPECT_TRUE(server.set_implicit_tls(false));
    ssl_context tls(ssl_method::tls_server);
    EXPECT_TRUE(server.set_tls_context(move(tls)));
    EXPECT_FALSE(server.is_running());
    EXPECT_EQ(server.active_sessions(), static_cast<size_t>(0));
    EXPECT_EQ(server.metrics().sessions, static_cast<size_t>(0));
    ASSERT_TRUE(server.start());
    EXPECT_TRUE(server.is_running());
    EXPECT_GT(server.port().value(), 0u);
    EXPECT_FALSE(server.set_config(cfg));
    EXPECT_FALSE(server.set_tls_context(ssl_context(ssl_method::tls_server)));
    EXPECT_FALSE(server.set_implicit_tls(true));
    server.stop();
    EXPECT_FALSE(server.is_running());

    reactor invalid_ctx_reactor;
    smtp_server invalid_tls_server(ports{0u}, invalid_ctx_reactor, 1);
    ssl_context invalid(ssl_method::tls_server);
    ssl_context moved_invalid = move(invalid);
    static_cast<void>(moved_invalid);
    EXPECT_FALSE(invalid.is_valid());
    EXPECT_TRUE(invalid_tls_server.set_tls_context(move(invalid)));
    EXPECT_TRUE(invalid_tls_server.set_implicit_tls(true));
    EXPECT_FALSE(invalid_tls_server.start());
    EXPECT_FALSE(invalid_tls_server.is_running());

    reactor client_cert_reactor;
    smtp_server client_cert_server(ports{0u}, client_cert_reactor, 1);
    smtp_server::config client_cert_cfg;
    client_cert_cfg.session.require_client_certificate = true;
    EXPECT_TRUE(client_cert_server.set_config(client_cert_cfg));
    ssl_context client_cert_tls(ssl_method::tls_server);
    EXPECT_TRUE(client_cert_server.set_tls_context(move(client_cert_tls)));
    ASSERT_TRUE(client_cert_server.start());
    EXPECT_TRUE(client_cert_server.is_running());
    client_cert_server.stop();
}

TEST_F(SmtpSocketTest, ServerDeliversAndReportsMetrics) {
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "server.test";
    cfg.session.allow_plaintext_auth = true;
    EXPECT_TRUE(server.set_config(cfg));
    atomic<size_t> filter_calls{0};
    atomic<size_t> metrics_calls{0};
    mutex mutex_guard;
    smtp_transaction captured;
    smtp_server_metrics last_metrics;
    server.set_authenticator([](string_view username, string_view password) {
        return username == string_view("user") && password == string_view("pass");
    });
    server.set_message_filter([&](const smtp_transaction&, string&) {
        filter_calls.fetch_add(1);
        return true;
    });
    server.set_message_handler([&](const smtp_transaction& transaction) {
        lock<mutex> guard(mutex_guard);
        captured = transaction;
    });
    server.set_metrics_handler([&](const smtp_server_metrics& metrics) {
        lock<mutex> guard(mutex_guard);
        last_metrics = metrics;
        metrics_calls.fetch_add(1);
    });
    ASSERT_TRUE(server.start());
    smtp_client client;
    client.connect(ip_address::loopback(server.port()), "client.test");
    EXPECT_TRUE(client.is_connected());
    EXPECT_TRUE(client.has_capability("SIZE"));
    EXPECT_TRUE(client.has_capability("PIPELINING"));
    EXPECT_TRUE(client.has_capability("CHUNKING"));
    EXPECT_TRUE(client.has_capability("DSN"));
    EXPECT_TRUE(client.has_capability("SMTPUTF8"));
    EXPECT_TRUE(client.has_capability("AUTH"));
    EXPECT_TRUE(client.has_capability("PLAIN"));
    EXPECT_TRUE(client.has_capability("LOGIN"));
    client.authenticate("user", "pass", auth_method::plain);
    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"bob@example.com"};
    message.subject = "server delivery";
    message.body = "hello server";
    client.send(message);
    client.noop();
    client.disconnect();
    EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
    server.stop();
    const smtp_server_metrics metrics = server.metrics();
    EXPECT_EQ(metrics.sessions, static_cast<size_t>(1));
    EXPECT_EQ(metrics.accepted, static_cast<size_t>(1));
    EXPECT_EQ(metrics.rejected, static_cast<size_t>(0));
    EXPECT_EQ(metrics.active, static_cast<size_t>(0));
    EXPECT_EQ(metrics.auth_failures, static_cast<size_t>(0));
    EXPECT_EQ(filter_calls.load(), static_cast<size_t>(1));
    EXPECT_GE(metrics_calls.load(), static_cast<size_t>(1));
    lock<mutex> guard(mutex_guard);
    EXPECT_EQ(captured.from, "alice@example.com");
    ASSERT_EQ(captured.recipients.size(), static_cast<size_t>(1));
    EXPECT_EQ(captured.recipients[0], "bob@example.com");
    EXPECT_NE(captured.data.find("Subject: server delivery"), string::npos);
    EXPECT_EQ(last_metrics.accepted, static_cast<size_t>(1));
}

TEST_F(SmtpSocketTest, ServerRejectsFilterAuthFailureAndMetricsException) {
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 1);
    smtp_server::config cfg;
    cfg.session.allow_plaintext_auth = true;
    EXPECT_TRUE(server.set_config(cfg));
    server.set_authenticator([](string_view, string_view) { return false; });
    server.set_message_filter([](const smtp_transaction&, string& reason) {
        reason = "policy reject";
        return false;
    });
    server.set_metrics_handler(
            [](const smtp_server_metrics&) { NEFORCE_THROW_EXCEPTION(value_exception("metrics observer failure")); });
    ASSERT_TRUE(server.start());
    smtp_client client;
    client.connect(ip_address::loopback(server.port()), "client.test");
    EXPECT_THROW(client.authenticate("user", "wrong", auth_method::plain), smtp_exception);
    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"bob@example.com"};
    message.subject = "rejected";
    message.body = "body";
    EXPECT_THROW(client.send(message), smtp_exception);
    EXPECT_TRUE(client.is_connected());
    client.disconnect();
    EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
    server.stop();
    const smtp_server_metrics metrics = server.metrics();
    EXPECT_EQ(metrics.sessions, static_cast<size_t>(1));
    EXPECT_EQ(metrics.accepted, static_cast<size_t>(0));
    EXPECT_EQ(metrics.rejected, static_cast<size_t>(1));
    EXPECT_EQ(metrics.active, static_cast<size_t>(0));
    EXPECT_EQ(metrics.auth_failures, static_cast<size_t>(1));
}

TEST_F(SmtpSocketTest, ServerMaxSessionsRejectsWith421) {
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 2);
    smtp_server::config cfg;
    cfg.max_sessions = 1;
    cfg.session.timeout = milliseconds(3000);
    EXPECT_TRUE(server.set_config(cfg));
    ASSERT_TRUE(server.start());
    const auto endpoint = ip_address::parse("127.0.0.1", server.port());
    ASSERT_TRUE(endpoint);
    tcp_socket first;
    first.open();
    first.connect(*endpoint, milliseconds(3000));
    first.set_receive_timeout(milliseconds(3000));
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(first, code, message));
    EXPECT_EQ(code, 220);
    EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 1; }));
    tcp_socket second;
    second.open();
    second.connect(*endpoint, milliseconds(3000));
    second.set_receive_timeout(milliseconds(3000));
    ASSERT_TRUE(read_peer_response(second, code, message));
    EXPECT_EQ(code, 421);
    EXPECT_EQ(message, "4.3.2 Too many connections, try again later");
    EXPECT_EQ(server.active_sessions(), static_cast<size_t>(1));
    second.close();
    first.close();
    EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
    server.stop();
    const smtp_server_metrics metrics = server.metrics();
    EXPECT_EQ(metrics.sessions, static_cast<size_t>(1));
    EXPECT_EQ(metrics.active, static_cast<size_t>(0));
}

TEST_F(SmtpSocketTest, ServerExceptionHandlerReceivesSessionFailure) {
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 1);
    smtp_server::config cfg;
    cfg.session.max_command_line = 8;
    cfg.session.timeout = milliseconds(1000);
    EXPECT_TRUE(server.set_config(cfg));
    atomic<size_t> errors{0};
    mutex mutex_guard;
    string error_text;
    EXPECT_TRUE(server.set_exception_handler([&](const exception& error) {
        lock<mutex> guard(mutex_guard);
        error_text = error.what();
        errors.fetch_add(1);
    }));
    ASSERT_TRUE(server.start());
    const auto endpoint = ip_address::parse("127.0.0.1", server.port());
    ASSERT_TRUE(endpoint);
    tcp_socket peer;
    peer.open();
    peer.connect(*endpoint, milliseconds(3000));
    peer.set_receive_timeout(milliseconds(3000));
    int code = 0;
    string message;
    ASSERT_TRUE(read_peer_response(peer, code, message));
    EXPECT_EQ(code, 220);
    ASSERT_TRUE(write_text(peer, "EHLO overlong-domain\r\n"));
    EXPECT_TRUE(wait_until([&] { return errors.load() >= 1 && server.active_sessions() == 0; }));
    peer.close();
    server.stop();
    EXPECT_EQ(errors.load(), static_cast<size_t>(1));
    lock<mutex> guard(mutex_guard);
    EXPECT_NE(error_text.find("exceeds"), string::npos);
}

TEST_F(SmtpSocketTest, ServerStarttlsUpgradesSessionAndMetadata) {
    path cert;
    path key;
    ASSERT_TRUE(neforce::test::resolve_test_certificate(cert, key));
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 1);
    ssl_context server_tls(ssl_method::tls_server);
    ASSERT_TRUE(server_tls.load_certificate(cert, key));
    EXPECT_TRUE(server.set_tls_context(move(server_tls)));
    smtp_server::config cfg;
    cfg.session.hostname = "tls.server";
    cfg.session.allow_plaintext_auth = false;
    EXPECT_TRUE(server.set_config(cfg));
    atomic<size_t> delivered{0};
    mutex mutex_guard;
    smtp_transaction captured;
    server.set_authenticator([](string_view username, string_view password) {
        return username == string_view("tlsuser") && password == string_view("tlspass");
    });
    server.set_message_handler([&](const smtp_transaction& transaction) {
        lock<mutex> guard(mutex_guard);
        captured = transaction;
        delivered.fetch_add(1);
    });
    ASSERT_TRUE(server.start());
    smtp_client client;
    client.connect(ip_address::loopback(server.port()), "client.test");
    EXPECT_TRUE(client.has_capability("STARTTLS"));
    EXPECT_FALSE(client.has_capability("AUTH"));
    ssl_context client_tls(ssl_method::tls_client);
    ASSERT_TRUE(client_tls.load_verify_locations(cert, path{}));
    const starttls_result upgraded = client.starttls(client_tls, "localhost");
    EXPECT_TRUE(upgraded.upgraded);
    EXPECT_FALSE(upgraded.cipher_name.empty());
    EXPECT_FALSE(upgraded.tls_version.empty());
    EXPECT_TRUE(upgraded.peer_verified);
    EXPECT_TRUE(client.is_tls_active());
    EXPECT_TRUE(client.has_capability("AUTH"));
    EXPECT_TRUE(client.has_capability("PLAIN"));
    client.authenticate("tlsuser", "tlspass", auth_method::plain);
    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"bob@example.com"};
    message.subject = "encrypted";
    message.body = "secure body";
    client.send(message);
    client.disconnect();
    EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
    server.stop();
    EXPECT_EQ(delivered.load(), static_cast<size_t>(1));
    lock<mutex> guard(mutex_guard);
    EXPECT_NE(captured.data.find("with ESMTPS;"), string::npos);
}

TEST_F(SmtpSocketTest, ServerImplicitTlsServesMessage) {
    path cert;
    path key;
    ASSERT_TRUE(neforce::test::resolve_test_certificate(cert, key));
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 1);
    ssl_context server_tls(ssl_method::tls_server);
    ASSERT_TRUE(server_tls.load_certificate(cert, key));
    EXPECT_TRUE(server.set_tls_context(move(server_tls)));
    smtp_server::config cfg;
    cfg.session.hostname = "implicit.server";
    EXPECT_TRUE(server.set_config(cfg));
    atomic<size_t> delivered{0};
    mutex mutex_guard;
    smtp_transaction captured;
    server.set_message_handler([&](const smtp_transaction& transaction) {
        lock<mutex> guard(mutex_guard);
        captured = transaction;
        delivered.fetch_add(1);
    });
    EXPECT_TRUE(server.set_implicit_tls(true));
    ASSERT_TRUE(server.start());
    ssl_context client_tls(ssl_method::tls_client);
    ASSERT_TRUE(client_tls.load_verify_locations(cert, path{}));
    smtp_client client;
    client.connect(ip_address::loopback(server.port()), "client.test", tls_mode::implicit, &client_tls, "localhost");
    EXPECT_TRUE(client.is_connected());
    EXPECT_TRUE(client.is_tls_active());
    EXPECT_TRUE(client.verify_peer());
    ssl_context extra_tls(ssl_method::tls_client);
    EXPECT_THROW(client.starttls(extra_tls), smtp_exception);
    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"bob@example.com"};
    message.subject = "implicit";
    message.body = "secure body";
    client.send(message);
    client.disconnect();
    EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
    server.stop();
    EXPECT_EQ(delivered.load(), static_cast<size_t>(1));
    lock<mutex> guard(mutex_guard);
    EXPECT_NE(captured.data.find("with ESMTPS;"), string::npos);
}

TEST_F(SmtpSocketTest, ClientFormatsMessageHeadersAndMimeEnvelopes) {
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "format.server";
    EXPECT_TRUE(server.set_config(cfg));
    mutex mutex_guard;
    vector<smtp_transaction> delivered;
    server.set_message_handler([&](const smtp_transaction& transaction) {
        lock<mutex> guard(mutex_guard);
        delivered.push_back(transaction);
    });
    ASSERT_TRUE(server.start());
    smtp_client client;
    client.connect(ip_address::loopback(server.port()), "client.test");
    EXPECT_TRUE(client.has_capability("PIPELINING"));
    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"bob@example.com", "carol@example.com"};
    message.cc = {"dave@example.com", "erin@example.com"};
    message.bcc = {"frank@example.com"};
    message.subject = "Hello client";
    message.body = "line1\r\n.dot\r\n..two dots\r\nend";
    message.is_html = false;
    message.extra_headers["Date"] = "ignored-date";
    message.extra_headers["MESSAGE-ID"] = "ignored-msgid";
    message.extra_headers["X-Custom"] = "custom value";
    client.send(message);
    EXPECT_EQ(client.last_response().code, 250);

    smtp_message raw;
    raw.from = "alice@example.com";
    raw.to = {"raw@example.com"};
    raw.raw_content = "Subject: raw\r\n\r\nraw body";
    client.send(raw);

    smtp_message html;
    html.from = "alice@example.com";
    html.to = {"solo@example.com"};
    html.subject = "HTML only";
    html.body = "<p>hi</p>";
    html.is_html = true;
    client.send(html);

    smtp_mime_message mime;
    mime.from.address = "alice@example.com";
    smtp_mailbox bob;
    bob.name = "Bob";
    bob.address = "bob@example.com";
    smtp_mailbox carol;
    carol.address = "carol@example.com";
    mime.to.push_back(bob);
    mime.cc.push_back(carol);
    mime.subject = "MIME message";
    mime.text_body = "hello mime";
    client.send(mime);

    smtp_mime_message utf8_mime;
    utf8_mime.from.address = "alice@example.com";
    smtp_mailbox jose;
    jose.address = "jos\xC3\xA9@example.com";
    utf8_mime.to.push_back(jose);
    utf8_mime.subject = "UTF8 mailbox";
    utf8_mime.text_body = "utf8 body";
    client.send(utf8_mime);

    client.disconnect();
    EXPECT_FALSE(client.is_connected());
    EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
    server.stop();
    ASSERT_EQ(delivered.size(), static_cast<size_t>(5));
    const smtp_transaction& first = delivered[0];
    EXPECT_EQ(first.from, "alice@example.com");
    ASSERT_EQ(first.recipients.size(), static_cast<size_t>(5));
    EXPECT_EQ(first.recipients[0], "bob@example.com");
    EXPECT_EQ(first.recipients[1], "carol@example.com");
    EXPECT_EQ(first.recipients[2], "dave@example.com");
    EXPECT_EQ(first.recipients[3], "erin@example.com");
    EXPECT_EQ(first.recipients[4], "frank@example.com");
    EXPECT_NE(first.data.find("Date: "), string::npos);
    EXPECT_EQ(first.data.find("ignored-date"), string::npos);
    EXPECT_EQ(first.data.find("ignored-msgid"), string::npos);
    EXPECT_NE(first.data.find("Message-ID: <"), string::npos);
    EXPECT_NE(first.data.find("From: alice@example.com\r\n"), string::npos);
    EXPECT_NE(first.data.find("To: bob@example.com, carol@example.com\r\n"), string::npos);
    EXPECT_NE(first.data.find("Cc: dave@example.com, erin@example.com\r\n"), string::npos);
    EXPECT_NE(first.data.find("Subject: Hello client\r\n"), string::npos);
    EXPECT_NE(first.data.find("Content-Type: text/plain; charset=utf-8\r\n"), string::npos);
    EXPECT_NE(first.data.find("MIME-Version: 1.0\r\n"), string::npos);
    EXPECT_NE(first.data.find("X-Custom: custom value\r\n"), string::npos);
    EXPECT_NE(first.data.find("\r\nline1\r\n.dot\r\n..two dots\r\nend\r\n"), string::npos);

    const smtp_transaction& second = delivered[1];
    EXPECT_EQ(second.from, "alice@example.com");
    ASSERT_EQ(second.recipients.size(), static_cast<size_t>(1));
    EXPECT_EQ(second.recipients[0], "raw@example.com");
    EXPECT_TRUE(second.data.ends_with("Subject: raw\r\n\r\nraw body\r\n"));
    EXPECT_EQ(second.data.find("Content-Type:"), string::npos);

    const smtp_transaction& third = delivered[2];
    EXPECT_NE(third.data.find("To: solo@example.com\r\n"), string::npos);
    EXPECT_EQ(third.data.find("\r\nCc:"), string::npos);
    EXPECT_NE(third.data.find("Content-Type: text/html; charset=utf-8\r\n"), string::npos);
    EXPECT_NE(third.data.find("Subject: HTML only\r\n"), string::npos);

    const smtp_transaction& fourth = delivered[3];
    ASSERT_EQ(fourth.recipients.size(), static_cast<size_t>(2));
    EXPECT_EQ(fourth.recipients[0], "bob@example.com");
    EXPECT_EQ(fourth.recipients[1], "carol@example.com");
    EXPECT_NE(fourth.data.find("Subject: MIME message"), string::npos);
    EXPECT_NE(fourth.data.find("hello mime"), string::npos);
    EXPECT_FALSE(fourth.smtp_utf8);

    const smtp_transaction& fifth = delivered[4];
    EXPECT_TRUE(fifth.smtp_utf8);
    ASSERT_EQ(fifth.recipients.size(), static_cast<size_t>(1));
    EXPECT_EQ(fifth.recipients[0], "jos\xC3\xA9@example.com");
    EXPECT_NE(fifth.data.find("utf8 body"), string::npos);
}

TEST_F(SmtpSocketTest, ClientRejectsInvalidOutgoingMessages) {
    const string invalid_byte = string(1, static_cast<char>(0xFF));
    {
        reactor ctx;
        smtp_server server(ports{0u}, ctx, 1);
        smtp_server::config cfg;
        cfg.session.enable_smtputf8 = false;
        EXPECT_TRUE(server.set_config(cfg));
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.com"};
        message.smtp_utf8 = true;
        EXPECT_THROW(client.send(message), smtp_exception);
        EXPECT_THROW(client.send_bdat(message), smtp_exception);
        client.disconnect();
        EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
        server.stop();
    }
    {
        reactor ctx;
        smtp_server server(ports{0u}, ctx, 1);
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        smtp_message valid;
        valid.from = "alice@example.com";
        valid.to = {"bob@example.com"};
        valid.subject = "ok";
        valid.body = "body";
        smtp_message bad_orcpt = valid;
        bad_orcpt.dsn_orcpt = "bad-orcpt";
        EXPECT_THROW(client.send(bad_orcpt), value_exception);
        EXPECT_THROW(client.send_bdat(bad_orcpt), value_exception);
        smtp_message bad_from = valid;
        bad_from.smtp_utf8 = true;
        bad_from.from = "bad" + invalid_byte + "@example.com";
        EXPECT_THROW(client.send(bad_from), value_exception);
        smtp_message bad_subject = valid;
        bad_subject.smtp_utf8 = true;
        bad_subject.subject = "bad" + invalid_byte;
        EXPECT_THROW(client.send(bad_subject), value_exception);
        smtp_message bad_to = valid;
        bad_to.smtp_utf8 = true;
        bad_to.to = {"bad" + invalid_byte + "@example.com"};
        EXPECT_THROW(client.send(bad_to), value_exception);
        smtp_message bad_cc = valid;
        bad_cc.smtp_utf8 = true;
        bad_cc.cc = {"bad" + invalid_byte + "@example.com"};
        EXPECT_THROW(client.send(bad_cc), value_exception);
        smtp_message bad_bcc = valid;
        bad_bcc.smtp_utf8 = true;
        bad_bcc.bcc = {"bad" + invalid_byte + "@example.com"};
        EXPECT_THROW(client.send(bad_bcc), value_exception);
        smtp_message empty_rcpt = valid;
        empty_rcpt.to.clear();
        EXPECT_THROW(client.send(empty_rcpt), value_exception);

        smtp_mime_message empty_address;
        empty_address.from.address = "alice@example.com";
        smtp_mailbox mailbox;
        empty_address.to.push_back(mailbox);
        EXPECT_THROW(client.send(empty_address), value_exception);

        smtp_mime_message invalid_mailbox;
        invalid_mailbox.from.address = "alice@example.com";
        mailbox.address = "bad" + invalid_byte + "@example.com";
        invalid_mailbox.to.push_back(mailbox);
        EXPECT_THROW(client.send(invalid_mailbox), value_exception);

        smtp_mime_message no_recipients;
        no_recipients.from.address = "alice@example.com";
        no_recipients.text_body = "body";
        EXPECT_THROW(client.send(no_recipients), value_exception);
        EXPECT_THROW(client.send_bdat(no_recipients), value_exception);
        client.disconnect();
        EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
        server.stop();
    }
}

TEST_F(SmtpSocketTest, ClientSendWithoutPipeliningAndBdatChunking) {
    {
        reactor ctx;
        smtp_server server(ports{0u}, ctx, 1);
        smtp_server::config cfg;
        cfg.session.enable_pipelining = false;
        EXPECT_TRUE(server.set_config(cfg));
        atomic<size_t> delivered{0};
        server.set_message_handler([&](const smtp_transaction&) { delivered.fetch_add(1); });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        EXPECT_FALSE(client.has_capability("PIPELINING"));
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.com", "carol@example.com"};
        message.cc = {"dave@example.com"};
        message.subject = "sequential";
        message.body = "sequential body";
        client.send(message);
        client.disconnect();
        EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
        server.stop();
        EXPECT_EQ(delivered.load(), static_cast<size_t>(1));
    }
    {
        reactor ctx;
        smtp_server server(ports{0u}, ctx, 1);
        smtp_server::config cfg;
        cfg.session.hostname = "bdat.server";
        EXPECT_TRUE(server.set_config(cfg));
        mutex mutex_guard;
        vector<smtp_transaction> delivered;
        server.set_message_handler([&](const smtp_transaction& transaction) {
            lock<mutex> guard(mutex_guard);
            delivered.push_back(transaction);
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        EXPECT_TRUE(client.has_capability("CHUNKING"));
        smtp_message raw;
        raw.from = "alice@example.com";
        raw.to = {"bob@example.com"};
        raw.subject = "bdat raw";
        raw.raw_content = "Subject: bdat\r\n\r\nbdat body\r\nsecond line";
        client.send_bdat(raw, 7);
        smtp_message generated;
        generated.from = "alice@example.com";
        generated.to = {"carol@example.com"};
        generated.subject = "bdat generated";
        generated.body = "generated body";
        client.send_bdat(generated, 100000);
        smtp_mime_message mime;
        mime.from.address = "alice@example.com";
        smtp_mailbox mailbox;
        mailbox.address = "dave@example.com";
        mime.to.push_back(mailbox);
        mime.subject = "bdat mime";
        mime.text_body = "mime bdat body";
        client.send_bdat(mime, 16);
        EXPECT_THROW(client.send_bdat(raw, 0), value_exception);
        EXPECT_THROW(client.send_bdat(mime, 0), value_exception);
        client.disconnect();
        EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
        server.stop();
        ASSERT_EQ(delivered.size(), static_cast<size_t>(3));
        EXPECT_TRUE(delivered[0].data.ends_with("Subject: bdat\r\n\r\nbdat body\r\nsecond line"));
        EXPECT_NE(delivered[1].data.find("Subject: bdat generated\r\n"), string::npos);
        EXPECT_TRUE(delivered[1].data.ends_with("generated body\r\n"));
        ASSERT_EQ(delivered[2].recipients.size(), static_cast<size_t>(1));
        EXPECT_EQ(delivered[2].recipients[0], "dave@example.com");
        EXPECT_NE(delivered[2].data.find("Subject: bdat mime"), string::npos);
        EXPECT_NE(delivered[2].data.find("mime bdat body"), string::npos);
    }
    {
        reactor ctx;
        smtp_server server(ports{0u}, ctx, 1);
        smtp_server::config cfg;
        cfg.session.enable_chunking = false;
        EXPECT_TRUE(server.set_config(cfg));
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        EXPECT_FALSE(client.has_capability("CHUNKING"));
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.com"};
        message.subject = "no chunking";
        message.body = "body";
        EXPECT_THROW(client.send_bdat(message), smtp_exception);
        smtp_mime_message mime;
        mime.from.address = "alice@example.com";
        smtp_mailbox mailbox;
        mailbox.address = "bob@example.com";
        mime.to.push_back(mailbox);
        mime.subject = "no chunking mime";
        mime.text_body = "body";
        EXPECT_THROW(client.send_bdat(mime), smtp_exception);
        client.disconnect();
        EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
        server.stop();
    }
    {
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.com"};
        smtp_mime_message mime;
        mime.from.address = "alice@example.com";
        smtp_mailbox mailbox;
        mailbox.address = "bob@example.com";
        mime.to.push_back(mailbox);
        smtp_client disconnected;
        EXPECT_THROW(disconnected.send_bdat(message), smtp_exception);
        EXPECT_THROW(disconnected.send_bdat(mime), smtp_exception);
        EXPECT_THROW(disconnected.send(mime), smtp_exception);
    }
}

TEST_F(SmtpSocketTest, ClientPipelineAndCommandFailures) {
    const auto reply = [](const char* text) { return optional<string>(string(text)); };
    {
        int rcpt_count = 0;
        line_script_server server([&](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250-mock\r\n250 PIPELINING\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            if (line.head(4).compare_ignore_case("MAIL") == 0) {
                return reply("250 OK\r\n");
            }
            if (line.head(4).compare_ignore_case("RCPT") == 0) {
                const int index = rcpt_count++;
                return reply(index == 0 ? "550 bad rcpt\r\n" : "250 OK\r\n");
            }
            if (line.head(4).compare_ignore_case("DATA") == 0) {
                return reply("354 go\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.com", "carol@example.com"};
        message.subject = "pipeline";
        message.body = "body";
        try {
            client.send(message);
            FAIL() << "pipelined send should fail";
        } catch (const smtp_exception& error) {
            const string text(error.what());
            EXPECT_NE(text.find("SMTP pipelined command failed: 550: bad rcpt"), string::npos);
        }
        client.disconnect();
        const vector<string> lines = server.lines();
        size_t rcpt_lines = 0;
        size_t mail_lines = 0;
        for (const auto& line: lines) {
            rcpt_lines += line.head(4).compare_ignore_case("RCPT") == 0 ? 1 : 0;
            mail_lines += line.head(4).compare_ignore_case("MAIL") == 0 ? 1 : 0;
        }
        EXPECT_EQ(mail_lines, static_cast<size_t>(1));
        EXPECT_EQ(rcpt_lines, static_cast<size_t>(2));
    }
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250 mock\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            if (line.head(4).compare_ignore_case("MAIL") == 0) {
                return reply("550 denied\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        EXPECT_FALSE(client.has_capability("PIPELINING"));
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.com"};
        message.subject = "reject mail";
        message.body = "body";
        try {
            client.send(message);
            FAIL() << "mail rejection should fail";
        } catch (const smtp_exception& error) {
            const string text(error.what());
            EXPECT_NE(text.find("SMTP command failed: MAIL expected 250 got 550: denied"), string::npos);
        }
        client.disconnect();
    }
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250 mock\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            if (line.head(4).compare_ignore_case("MAIL") == 0 || line.head(4).compare_ignore_case("RCPT") == 0) {
                return reply("250 OK\r\n");
            }
            if (line.head(4).compare_ignore_case("DATA") == 0) {
                return reply("554 no data\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.com"};
        message.subject = "reject data";
        message.body = "body";
        try {
            client.send(message);
            FAIL() << "data rejection should fail";
        } catch (const smtp_exception& error) {
            const string text(error.what());
            EXPECT_NE(text.find("SMTP command failed: DATA expected 354 got 554: no data"), string::npos);
        }
        client.disconnect();
    }
    {
        bool in_data = false;
        line_script_server server([&](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250 mock\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            if (in_data) {
                if (line == ".") {
                    in_data = false;
                    return reply("554 message rejected\r\n");
                }
                return optional<string>(string());
            }
            if (line.head(4).compare_ignore_case("MAIL") == 0 || line.head(4).compare_ignore_case("RCPT") == 0) {
                return reply("250 OK\r\n");
            }
            if (line.head(4).compare_ignore_case("DATA") == 0) {
                in_data = true;
                return reply("354 go\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.com"};
        message.subject = "end data reject";
        message.body = "body";
        try {
            client.send(message);
            FAIL() << "end-of-data rejection should fail";
        } catch (const smtp_exception& error) {
            const string text(error.what());
            EXPECT_NE(text.find("SMTP message delivery failed"), string::npos);
        }
        client.disconnect();
    }
    {
        bool in_chunk = false;
        line_script_server server([&](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250-mock\r\n250 CHUNKING\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            if (in_chunk) {
                return optional<string>(string());
            }
            if (line.head(4).compare_ignore_case("MAIL") == 0 || line.head(4).compare_ignore_case("RCPT") == 0) {
                return reply("250 OK\r\n");
            }
            if (line.head(4).compare_ignore_case("BDAT") == 0) {
                in_chunk = true;
                return reply("550 chunk rejected\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        EXPECT_TRUE(client.has_capability("CHUNKING"));
        smtp_message raw;
        raw.from = "alice@example.com";
        raw.to = {"bob@example.com"};
        raw.raw_content = "ab\r\ncd";
        try {
            client.send_bdat(raw, 4);
            FAIL() << "bdat rejection should fail";
        } catch (const smtp_exception& error) {
            const string text(error.what());
            EXPECT_NE(text.find("SMTP command failed: BDAT expected 250 got 550: chunk rejected"), string::npos);
        }
        client.disconnect();
    }
}

TEST_F(SmtpSocketTest, ClientConnectErrorsAndDisconnectFallbacks) {
    const auto reply = [](const char* text) { return optional<string>(string(text)); };
    {
        line_script_server server([](const string&, size_t) { return optional<string>(); },
                                  "554 service unavailable\r\n");
        ASSERT_TRUE(server.start());
        smtp_client client;
        EXPECT_THROW(client.connect(ip_address::loopback(server.port()), "client.test"), smtp_exception);
        EXPECT_FALSE(client.is_connected());
    }
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250 mock\r\n");
            }
            if (line.head(8).compare_ignore_case("STARTTLS") == 0) {
                return reply("454 TLS unavailable\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect("127.0.0.1", server.port(), "client.test");
        EXPECT_TRUE(client.is_connected());
        ssl_context tls_ctx(ssl_method::tls_client);
        EXPECT_THROW(client.starttls(tls_ctx), smtp_exception);
        client.disconnect();
        EXPECT_FALSE(client.is_connected());
    }
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250 mock\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return optional<string>();
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        EXPECT_NO_THROW(client.disconnect());
        EXPECT_FALSE(client.is_connected());
    }
    {
        smtp_client client;
        EXPECT_THROW(client.connect(string{}, ports{25}), value_exception);
        line_script_server implicit_server([](const string&, size_t) { return optional<string>(); });
        ASSERT_TRUE(implicit_server.start());
        EXPECT_THROW(
                client.connect(ip_address::loopback(implicit_server.port()), "localhost", tls_mode::implicit, nullptr),
                value_exception);
        line_script_server starttls_server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250 mock\r\n");
            }
            return optional<string>(string());
        });
        ASSERT_TRUE(starttls_server.start());
        EXPECT_THROW(
                client.connect(ip_address::loopback(starttls_server.port()), "localhost", tls_mode::starttls, nullptr),
                value_exception);
    }
    {
        const ports closed_port = unused_local_port();
        ASSERT_NE(closed_port.value(), 0u);
        smtp_client client;
        EXPECT_THROW(client.connect(ip_address::loopback(closed_port), "client.test"), socket_exception);
    }
}

TEST_F(SmtpSocketTest, ClientAuthenticateAllMechanisms) {
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 1);
    smtp_server::config cfg;
    cfg.session.allow_plaintext_auth = true;
    EXPECT_TRUE(server.set_config(cfg));
    server.set_authenticator([](string_view username, string_view password) {
        return username == string_view("alice") && password == string_view("secret");
    });
    server.set_scram_credentials_provider([](string_view username, smtp_scram_credentials& credentials) {
        if (username != string_view("alice")) {
            return false;
        }
        credentials.password = "pencil";
        credentials.salt = base64_encode(string("salt"));
        credentials.iterations = 4096;
        return true;
    });
    server.set_oauth_validator([](string_view username, string_view token) {
        return username == string_view("alice") && token == string_view("tok");
    });
    ASSERT_TRUE(server.start());
    smtp_client client;
    client.connect(ip_address::loopback(server.port()), "client.test");
    EXPECT_NO_THROW(client.authenticate("alice", "secret", auth_method::plain));
    EXPECT_NO_THROW(client.authenticate("alice", "secret", auth_method::login));
    EXPECT_NO_THROW(client.authenticate("alice", "pencil", auth_method::scram_sha256));
    EXPECT_NO_THROW(client.authenticate("alice", "tok", auth_method::oauthbearer));
    EXPECT_NO_THROW(client.authenticate("alice", "tok", auth_method::xoauth2));
    EXPECT_NO_THROW(client.authenticate("alice", "secret", auth_method::none));
    EXPECT_THROW(client.authenticate("alice", "wrong", auth_method::plain), smtp_exception);
    EXPECT_THROW(client.authenticate("alice", "wrong", auth_method::login), smtp_exception);
    EXPECT_THROW(client.authenticate("bob", "pencil", auth_method::scram_sha256), smtp_exception);
    EXPECT_THROW(client.authenticate("alice", "wrong", auth_method::oauthbearer), smtp_exception);
    EXPECT_THROW(client.authenticate("alice", "wrong", auth_method::xoauth2), smtp_exception);
    client.disconnect();
    EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
    server.stop();
    EXPECT_EQ(server.metrics().auth_failures, static_cast<size_t>(5));
}

TEST_F(SmtpSocketTest, ClientUnsupportedAuthMechanisms) {
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 1);
    smtp_server::config cfg;
    cfg.session.allow_plaintext_auth = true;
    EXPECT_TRUE(server.set_config(cfg));
    server.set_authenticator([](string_view, string_view) { return true; });
    ASSERT_TRUE(server.start());
    smtp_client client;
    client.connect(ip_address::loopback(server.port()), "client.test");
    EXPECT_FALSE(client.has_capability("SCRAM-SHA-256"));
    EXPECT_FALSE(client.has_capability("OAUTHBEARER"));
    EXPECT_FALSE(client.has_capability("XOAUTH2"));
    EXPECT_THROW(client.authenticate("alice", "password", auth_method::scram_sha256), smtp_exception);
    EXPECT_THROW(client.authenticate("alice", "token", auth_method::oauthbearer), smtp_exception);
    EXPECT_THROW(client.authenticate("alice", "token", auth_method::xoauth2), smtp_exception);
    client.disconnect();
    EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
    server.stop();
}

TEST_F(SmtpSocketTest, ClientOauthPayloadAndLoginHandshakeFailures) {
    const auto reply = [](const char* text) { return optional<string>(string(text)); };
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250-mock\r\n250 AUTH OAUTHBEARER XOAUTH2\r\n");
            }
            if (line.starts_with("AUTH ")) {
                return reply("235 authenticated\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "payload.test");
        client.authenticate("alice", "token123", auth_method::oauthbearer);
        client.authenticate("alice", "token123", auth_method::xoauth2);
        client.disconnect();
        const vector<string> lines = server.lines();
        string expected_oauth = "n,a=alice,";
        expected_oauth += static_cast<char>(1);
        expected_oauth += "host=payload.test";
        expected_oauth += static_cast<char>(1);
        expected_oauth += "auth=Bearer token123";
        expected_oauth += static_cast<char>(1);
        expected_oauth += static_cast<char>(1);
        string expected_xoauth = "user=alice";
        expected_xoauth += static_cast<char>(1);
        expected_xoauth += "auth=Bearer token123";
        expected_xoauth += static_cast<char>(1);
        expected_xoauth += static_cast<char>(1);
        bool saw_oauth = false;
        bool saw_xoauth = false;
        for (const auto& line: lines) {
            if (line == "AUTH OAUTHBEARER " + base64_encode(expected_oauth)) {
                saw_oauth = true;
            }
            if (line == "AUTH XOAUTH2 " + base64_encode(expected_xoauth)) {
                saw_xoauth = true;
            }
        }
        EXPECT_TRUE(saw_oauth);
        EXPECT_TRUE(saw_xoauth);
    }
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250-mock\r\n250 AUTH LOGIN\r\n");
            }
            if (line.head(4).compare_ignore_case("AUTH") == 0) {
                return reply("504 login disabled\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        try {
            client.authenticate("alice", "secret", auth_method::login);
            FAIL() << "login handshake should fail";
        } catch (const smtp_exception& error) {
            const string text(error.what());
            EXPECT_NE(text.find("AUTH LOGIN failed at handshake"), string::npos);
        }
        client.disconnect();
    }
    {
        const string encoded_user = base64_encode(string("alice"));
        line_script_server server([&](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250-mock\r\n250 AUTH LOGIN\r\n");
            }
            if (line.head(4).compare_ignore_case("AUTH") == 0) {
                return reply("334 VXNlcm5hbWU6\r\n");
            }
            if (line == encoded_user) {
                return reply("535 bad user\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        try {
            client.authenticate("alice", "secret", auth_method::login);
            FAIL() << "login username should fail";
        } catch (const smtp_exception& error) {
            const string text(error.what());
            EXPECT_NE(text.find("expected 334 got 535"), string::npos);
        }
        client.disconnect();
    }
}

TEST_F(SmtpSocketTest, ClientScramRejectsMalformedServerMessages) {
    struct scram_case {
        int kind;
        const char* expected;
    };
    const vector<scram_case> cases = {
            {0, "SCRAM-SHA-256 client-first rejected"},
            {1, "Malformed SCRAM server-first message"},
            {2, "Invalid base64 payload in AUTH exchange"},
            {3, "Malformed SCRAM server-first message"},
            {4, "Unsupported mandatory SCRAM extension"},
            {5, "SCRAM server nonce does not extend the client nonce"},
            {6, "SCRAM server nonce does not extend the client nonce"},
            {7, "SCRAM iteration count is outside the supported range"},
            {8, "SCRAM iteration count is outside the supported range"},
            {9, "SCRAM iteration count is outside the supported range"},
            {10, "SCRAM iteration count is outside the supported range"},
            {11, "SCRAM iteration count is outside the supported range"},
            {12, "SCRAM salt is empty"},
            {13, "Invalid base64 payload in AUTH exchange"},
            {14, "SCRAM-SHA-256 client-final rejected"},
            {15, "SCRAM server-final message is missing"},
            {16, "SCRAM server signature verification failed"},
            {17, "SCRAM server-final message is missing"},
            {18, "SCRAM server-final message does not contain a verifier"},
            {19, "SMTP command failed: AUTH SCRAM-SHA-256 expected 235 got 535"},
            {20, "SCRAM server signature verification failed"},
    };
    const auto reply = [](const string& text) { return optional<string>(text + "\r\n"); };
    for (const auto& item: cases) {
        string client_nonce;
        string server_first_value;
        int state = 0;
        const int kind = item.kind;
        line_script_server server([&, kind](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250-mock\r\n250 AUTH SCRAM-SHA-256");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye");
            }
            if (line.starts_with("AUTH SCRAM-SHA-256")) {
                const string prefix = "AUTH SCRAM-SHA-256 ";
                const string encoded = line.size() > prefix.size() ? line.substr(prefix.size()).trim() : string();
                const string first = base64_decode(encoded);
                const string bare = first.starts_with("n,,") ? first.substr(3) : first;
                string nonce;
                neforce::smtp::inner::scram_attribute(bare.view(), "r", nonce);
                client_nonce = nonce;
                const string valid = "r=" + nonce + "srv,s=c2FsdA==,i=4096";
                if (kind == 0) {
                    state = 0;
                    return reply("454 4.7.0 tempfail");
                }
                if (kind == 1) {
                    state = 0;
                    return optional<string>(string("334\r\n"));
                }
                if (kind == 2) {
                    state = 0;
                    return reply("334 !!!");
                }
                if (kind == 3) {
                    server_first_value = "r=" + nonce + "srv,s=c2FsdA==";
                } else if (kind == 4) {
                    server_first_value = valid + ",m=reserved";
                } else if (kind == 5) {
                    server_first_value = "r=wrong,s=c2FsdA==,i=4096";
                } else if (kind == 6) {
                    server_first_value = "r=" + nonce + ",s=c2FsdA==,i=4096";
                } else if (kind == 7) {
                    server_first_value = "r=" + nonce + "srv,s=c2FsdA==,i=4095";
                } else if (kind == 8) {
                    server_first_value = "r=" + nonce + "srv,s=c2FsdA==,i=1000001";
                } else if (kind == 9) {
                    server_first_value = "r=" + nonce + "srv,s=c2FsdA==,i=abc";
                } else if (kind == 10) {
                    server_first_value = "r=" + nonce + "srv,s=c2FsdA==,i=";
                } else if (kind == 11) {
                    server_first_value = "r=" + nonce + "srv,s=c2FsdA==,i=100000001";
                } else if (kind == 12) {
                    server_first_value = "r=" + nonce + "srv,s=,i=4096";
                } else if (kind == 13) {
                    server_first_value = "r=" + nonce + "srv,s=!!!,i=4096";
                } else {
                    server_first_value = valid;
                }
                state = 1;
                return reply("334 " + base64_encode(server_first_value));
            }
            if (state == 2) {
                state = 0;
                if (kind == 19) {
                    return reply("535 failed");
                }
                return reply("235 OK");
            }
            if (state == 1) {
                state = 0;
                if (kind == 14) {
                    return reply("535 5.7.8 failed");
                }
                if (kind == 15) {
                    return reply("235 " + base64_encode(string("x=1")));
                }
                if (kind == 16) {
                    return reply("235 " + base64_encode(string("v=AAAA")));
                }
                if (kind == 17) {
                    return reply("235 !!!");
                }
                if (kind == 18 || kind == 19) {
                    state = 2;
                    return reply("334 " + base64_encode(string("x=1")));
                }
                if (kind == 20) {
                    return reply("235 junk " + base64_encode(string("v=AAAA")));
                }
                return reply("500 unexpected");
            }
            return reply("500 unknown");
        });
        ASSERT_TRUE(server.start());
        smtp_client client;
        client.connect(ip_address::loopback(server.port()), "client.test");
        try {
            client.authenticate("alice", "pencil", auth_method::scram_sha256);
            FAIL() << "scram case " << item.kind << " should fail";
        } catch (const smtp_exception& error) {
            const string text(error.what());
            EXPECT_NE(text.find(item.expected), string::npos) << "scram case " << item.kind;
        }
        client.disconnect();
        server.stop();
    }
}

TEST_F(SmtpSocketTest, AsyncSessionCommandsDataAndBdat) {
    smtp_session::config cfg;
    cfg.hostname = "async.test";
    mutex mutex_guard;
    vector<smtp_transaction> delivered;
    const auto outcome = drive_async_session(
            cfg,
            [&](smtp_session& session) {
                session.set_message_handler([&](const smtp_transaction& transaction) {
                    lock<mutex> guard(mutex_guard);
                    delivered.push_back(transaction);
                });
            },
            [&](tcp_socket& peer) {
                int code = 0;
                string message;
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 220);
                EXPECT_EQ(message, "async.test ESMTP NeForce");
                auto result = command_exchange(peer, "EHLO client.example");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 250);
                EXPECT_NE(result.message.find("CHUNKING"), string::npos);
                EXPECT_EQ(command_exchange(peer, "NOOP").code, 250);
                EXPECT_EQ(command_exchange(peer, "HELP").code, 214);
                EXPECT_EQ(command_exchange(peer, "VRFY x").code, 252);
                EXPECT_EQ(command_exchange(peer, "RSET").code, 250);
                result = command_exchange(peer, "");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 500);
                EXPECT_EQ(result.message, "5.5.2 Empty command");
                result = command_exchange(peer, "WAT");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 500);
                EXPECT_EQ(result.message, "5.5.2 Command unrecognized");
                result = command_exchange(peer, "DATA");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 503);
                result = command_exchange(peer, "BDAT 5");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 503);
                ASSERT_EQ(command_exchange(peer, "MAIL FROM:<a@b>").code, 250);
                ASSERT_EQ(command_exchange(peer, "RCPT TO:<c@d>").code, 250);
                ASSERT_EQ(command_exchange(peer, "BDAT").code, 501);
                result = command_exchange(peer, "BDAT abc");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 501);
                ASSERT_EQ(command_exchange(peer, "DATA").code, 354);
                ASSERT_TRUE(write_text(peer, "body\r\n..dot\r\n.\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 250);
                EXPECT_EQ(message, "Message accepted for delivery");
                ASSERT_EQ(command_exchange(peer, "MAIL FROM:<a@b>").code, 250);
                ASSERT_EQ(command_exchange(peer, "RCPT TO:<c@d>").code, 250);
                ASSERT_TRUE(write_text(peer, "BDAT 5\r\nhello"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 250);
                EXPECT_EQ(message, "BDAT chunk accepted");
                ASSERT_TRUE(write_text(peer, "BDAT 6 LAST\r\n world"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 250);
                EXPECT_EQ(message, "Message accepted for delivery");
                ASSERT_EQ(command_exchange(peer, "QUIT").code, 221);
            });
    ASSERT_TRUE(outcome);
    ASSERT_EQ(delivered.size(), static_cast<size_t>(2));
    EXPECT_NE(delivered[0].data.find("body\r\n.dot\r\n"), string::npos);
    EXPECT_TRUE(delivered[1].data.ends_with("hello world"));
}

TEST_F(SmtpSocketTest, AsyncSessionDataSizeAndLineErrors) {
    {
        smtp_session::config cfg;
        cfg.hostname = "async.size";
        cfg.max_message_size = byte_size(16);
        atomic<size_t> delivered{0};
        const auto outcome = drive_async_session(
                cfg,
                [&](smtp_session& session) {
                    session.set_message_handler([&](const smtp_transaction&) { delivered.fetch_add(1); });
                },
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                    ASSERT_EQ(command_exchange(peer, "MAIL FROM:<a@b>").code, 250);
                    ASSERT_EQ(command_exchange(peer, "RCPT TO:<c@d>").code, 250);
                    ASSERT_EQ(command_exchange(peer, "DATA").code, 354);
                    ASSERT_TRUE(write_text(peer, "0123456789\r\n0123456789\r\n.\r\n"));
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    EXPECT_EQ(code, 552);
                    EXPECT_EQ(message, "5.3.4 Message size exceeds fixed maximum message size");
                    auto result = command_exchange(peer, "RCPT TO:<c@d>");
                    ASSERT_TRUE(result.ok);
                    EXPECT_EQ(result.code, 503);
                    ASSERT_EQ(command_exchange(peer, "QUIT").code, 221);
                });
        ASSERT_TRUE(outcome);
        EXPECT_EQ(delivered.load(), static_cast<size_t>(0));
    }
    {
        smtp_session::config cfg;
        cfg.max_data_line = 4;
        const auto outcome = drive_async_session(
                cfg, [](smtp_session&) {},
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                    ASSERT_EQ(command_exchange(peer, "MAIL FROM:<a@b>").code, 250);
                    ASSERT_EQ(command_exchange(peer, "RCPT TO:<c@d>").code, 250);
                    ASSERT_EQ(command_exchange(peer, "DATA").code, 354);
                    ASSERT_TRUE(write_text(peer, "longdata\r\n.\r\n"));
                });
        EXPECT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::message_size));
    }
}

TEST_F(SmtpSocketTest, AsyncSessionBdatLimitsAndDisconnects) {
    {
        smtp_session::config cfg;
        cfg.enable_chunking = false;
        const auto outcome = drive_async_session(
                cfg, [](smtp_session&) {},
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                    auto result = command_exchange(peer, "BDAT 5");
                    ASSERT_TRUE(result.ok);
                    EXPECT_EQ(result.code, 502);
                    EXPECT_EQ(result.message, "5.5.1 CHUNKING is not enabled");
                    ASSERT_EQ(command_exchange(peer, "QUIT").code, 221);
                });
        ASSERT_TRUE(outcome);
    }
    {
        smtp_session::config cfg;
        cfg.max_message_size = byte_size(8);
        atomic<size_t> delivered{0};
        const auto outcome = drive_async_session(
                cfg,
                [&](smtp_session& session) {
                    session.set_message_handler([&](const smtp_transaction&) { delivered.fetch_add(1); });
                },
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                    ASSERT_EQ(command_exchange(peer, "MAIL FROM:<a@b>").code, 250);
                    ASSERT_EQ(command_exchange(peer, "RCPT TO:<c@d>").code, 250);
                    ASSERT_TRUE(write_text(peer, "BDAT 5\r\n12345"));
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    EXPECT_EQ(code, 250);
                    ASSERT_TRUE(write_text(peer, "BDAT 5 LAST\r\n67890"));
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    EXPECT_EQ(code, 552);
                    ASSERT_EQ(command_exchange(peer, "MAIL FROM:<a@b>").code, 250);
                    ASSERT_EQ(command_exchange(peer, "RCPT TO:<c@d>").code, 250);
                    string payload(99, 'x');
                    ASSERT_TRUE(write_text(peer, "BDAT 99 LAST\r\n" + payload));
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    EXPECT_EQ(code, 552);
                    ASSERT_EQ(command_exchange(peer, "MAIL FROM:<a@b>").code, 250);
                    ASSERT_EQ(command_exchange(peer, "RCPT TO:<c@d>").code, 250);
                    string single(9, 'y');
                    ASSERT_TRUE(write_text(peer, "BDAT 9 LAST\r\n" + single));
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    EXPECT_EQ(code, 552);
                    auto result = command_exchange(peer, "RCPT TO:<c@d>");
                    ASSERT_TRUE(result.ok);
                    EXPECT_EQ(result.code, 503);
                    ASSERT_EQ(command_exchange(peer, "QUIT").code, 221);
                });
        ASSERT_TRUE(outcome);
        EXPECT_EQ(delivered.load(), static_cast<size_t>(0));
    }
    {
        const auto outcome = drive_async_session(
                smtp_session::config(), [](smtp_session&) {},
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                    ASSERT_EQ(command_exchange(peer, "MAIL FROM:<a@b>").code, 250);
                    ASSERT_EQ(command_exchange(peer, "RCPT TO:<c@d>").code, 250);
                    ASSERT_TRUE(write_text(peer, "BDAT 5\r\n"));
                    peer.shutdown_send();
                });
        EXPECT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::connection_reset));
    }
}

TEST_F(SmtpSocketTest, AsyncSessionAuthPlainLoginAndOauth) {
    smtp_session::config cfg;
    cfg.allow_plaintext_auth = true;
    cfg.hostname = "async.auth";
    atomic<size_t> failures{0};
    const auto outcome = drive_async_session(
            cfg,
            [&](smtp_session& session) {
                session.set_auth_failure_handler([&] { failures.fetch_add(1); });
                session.set_authenticator_handler([](string_view username, string_view password) {
                    return username == string_view("alice") && password == string_view("secret");
                });
                session.set_oauth_validator([](string_view username, string_view token) {
                    return username == string_view("alice") && token == string_view("tok");
                });
            },
            [&](tcp_socket& peer) {
                int code = 0;
                string message;
                ASSERT_TRUE(read_peer_response(peer, code, message));
                auto result = command_exchange(peer, "EHLO client.example");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 250);
                EXPECT_NE(result.message.find("AUTH PLAIN LOGIN OAUTHBEARER XOAUTH2"), string::npos);
                result = command_exchange(peer, "STARTTLS");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 454);
                EXPECT_EQ(result.message, "4.7.0 TLS not available");
                result = command_exchange(peer, "AUTH CRAM-MD5");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 504);
                const string plain = string("\0alice\0secret", 13);
                const string wrong_plain = string("\0alice\0wrong", 12);
                result = command_exchange(peer, "AUTH PLAIN");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 334);
                EXPECT_TRUE(result.message.empty());
                ASSERT_TRUE(write_text(peer, base64_encode(plain) + "\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 235);
                result = command_exchange(peer, "AUTH PLAIN " + base64_encode(plain));
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 235);
                result = command_exchange(peer, "AUTH PLAIN !!!");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 501);
                result = command_exchange(peer, "AUTH PLAIN " + base64_encode(string("invalid")));
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 501);
                result = command_exchange(peer, "AUTH PLAIN " + base64_encode(wrong_plain));
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 535);
                result = command_exchange(peer, "AUTH LOGIN");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 334);
                ASSERT_TRUE(write_text(peer, "!!!\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 501);
                result = command_exchange(peer, "AUTH LOGIN");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 334);
                ASSERT_TRUE(write_text(peer, base64_encode(string("alice")) + "\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                ASSERT_EQ(code, 334);
                ASSERT_TRUE(write_text(peer, "!!!\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 501);
                result = command_exchange(peer, "AUTH LOGIN");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 334);
                ASSERT_TRUE(write_text(peer, base64_encode(string("alice")) + "\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                ASSERT_EQ(code, 334);
                ASSERT_TRUE(write_text(peer, base64_encode(string("wrong")) + "\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 535);
                result = command_exchange(peer, "AUTH LOGIN");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 334);
                ASSERT_TRUE(write_text(peer, base64_encode(string("alice")) + "\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                ASSERT_EQ(code, 334);
                ASSERT_TRUE(write_text(peer, base64_encode(string("secret")) + "\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 235);
                const char sep = static_cast<char>(1);
                string oauth = "n,a=alice,";
                oauth += sep;
                oauth += "host=async.auth";
                oauth += sep;
                oauth += "auth=Bearer tok";
                oauth += sep;
                oauth += sep;
                result = command_exchange(peer, "AUTH OAUTHBEARER " + base64_encode(oauth));
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 235);
                result = command_exchange(peer, "AUTH OAUTHBEARER !!!");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 501);
                string wrong_oauth = "n,a=alice,";
                wrong_oauth += sep;
                wrong_oauth += "auth=Bearer bad";
                wrong_oauth += sep;
                result = command_exchange(peer, "AUTH OAUTHBEARER " + base64_encode(wrong_oauth));
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 535);
                result = command_exchange(peer, "AUTH OAUTHBEARER");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 334);
                ASSERT_TRUE(write_text(peer, base64_encode(oauth) + "\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 235);
                string xoauth = "user=alice";
                xoauth += sep;
                xoauth += "auth=Bearer tok";
                xoauth += sep;
                xoauth += sep;
                result = command_exchange(peer, "AUTH XOAUTH2 " + base64_encode(xoauth));
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 235);
                string bad_xoauth = "user=alice";
                bad_xoauth += sep;
                bad_xoauth += "auth=Bearer bad";
                bad_xoauth += sep;
                result = command_exchange(peer, "AUTH XOAUTH2 " + base64_encode(bad_xoauth));
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 535);
                ASSERT_EQ(command_exchange(peer, "QUIT").code, 221);
            });
    ASSERT_TRUE(outcome);
    EXPECT_EQ(failures.load(), static_cast<size_t>(4));
}

TEST_F(SmtpSocketTest, AsyncSessionAuthUnavailableAndPolicies) {
    {
        const auto outcome = drive_async_session(
                smtp_session::config(), [](smtp_session&) {},
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                    auto result = command_exchange(peer, "AUTH PLAIN " + base64_encode(string("\0u\0p", 5)));
                    ASSERT_TRUE(result.ok);
                    EXPECT_EQ(result.code, 503);
                    EXPECT_EQ(result.message, "5.5.1 Authentication not available");
                    ASSERT_EQ(command_exchange(peer, "QUIT").code, 221);
                });
        ASSERT_TRUE(outcome);
    }
    {
        smtp_session::config cfg;
        cfg.allow_plaintext_auth = false;
        const auto outcome = drive_async_session(
                cfg,
                [](smtp_session& session) {
                    session.set_authenticator_handler([](string_view, string_view) { return true; });
                },
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                    auto result = command_exchange(peer, "AUTH PLAIN " + base64_encode(string("\0u\0p", 5)));
                    ASSERT_TRUE(result.ok);
                    EXPECT_EQ(result.code, 538);
                    EXPECT_EQ(result.message, "5.7.11 Encryption required for requested authentication mechanism");
                    ASSERT_EQ(command_exchange(peer, "QUIT").code, 221);
                });
        ASSERT_TRUE(outcome);
    }
    {
        smtp_session::config cfg;
        cfg.allow_plaintext_auth = true;
        const auto outcome = drive_async_session(
                cfg,
                [](smtp_session& session) {
                    session.set_authenticator_handler([](string_view, string_view) { return true; });
                    session.set_oauth_validator([](string_view, string_view) { return true; });
                },
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                    auto result = command_exchange(peer, "AUTH SCRAM-SHA-256 " + base64_encode(string("n,,n=u,r=abc")));
                    ASSERT_TRUE(result.ok);
                    EXPECT_EQ(result.code, 504);
                    result = command_exchange(peer, "AUTH XOAUTH2 !!!");
                    ASSERT_TRUE(result.ok);
                    EXPECT_EQ(result.code, 501);
                    ASSERT_EQ(command_exchange(peer, "QUIT").code, 221);
                });
        ASSERT_TRUE(outcome);
    }
    {
        smtp_session::config cfg;
        cfg.allow_plaintext_auth = true;
        const auto outcome = drive_async_session(
                cfg,
                [](smtp_session& session) {
                    session.set_scram_credentials_provider([](string_view, smtp_scram_credentials&) { return false; });
                },
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                    auto result = command_exchange(peer, "AUTH PLAIN " + base64_encode(string("\0u\0p", 5)));
                    ASSERT_TRUE(result.ok);
                    EXPECT_EQ(result.code, 503);
                    EXPECT_EQ(result.message, "5.5.1 Authentication not available");
                    result = command_exchange(peer,
                                              "AUTH OAUTHBEARER " + base64_encode(string("a=u,\x01auth=Bearer t")));
                    ASSERT_TRUE(result.ok);
                    EXPECT_EQ(result.code, 504);
                    ASSERT_EQ(command_exchange(peer, "QUIT").code, 221);
                });
        ASSERT_TRUE(outcome);
    }
}

TEST_F(SmtpSocketTest, AsyncSessionScramSha256) {
    smtp_session::config cfg;
    cfg.allow_plaintext_auth = true;
    cfg.hostname = "async.scram";
    atomic<size_t> failures{0};
    const auto outcome = drive_async_session(
            cfg,
            [&](smtp_session& session) {
                session.set_auth_failure_handler([&] { failures.fetch_add(1); });
                session.set_scram_credentials_provider([](string_view username, smtp_scram_credentials& credentials) {
                    if (username != string_view("alice")) {
                        return false;
                    }
                    credentials.password = "pencil";
                    credentials.salt = base64_encode(string("salt"));
                    credentials.iterations = 1;
                    return true;
                });
            },
            [&](tcp_socket& peer) {
                int code = 0;
                string message;
                ASSERT_TRUE(read_peer_response(peer, code, message));
                ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                auto result = command_exchange(peer, "AUTH SCRAM-SHA-256 !!!");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 501);
                result = command_exchange(peer, "AUTH SCRAM-SHA-256");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 334);
                ASSERT_TRUE(write_text(peer, "!!!\r\n"));
                ASSERT_TRUE(read_peer_response(peer, code, message));
                EXPECT_EQ(code, 501);
                result = command_exchange(peer, "AUTH SCRAM-SHA-256 " + base64_encode(string("n,,n=bob,r=abc")));
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 535);
                const string gs2 = "n,,";
                const string bare = "n=alice,r=nonce-async";
                result = command_exchange(peer, "AUTH SCRAM-SHA-256");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 334);
                result = command_exchange(peer, base64_encode(gs2 + bare));
                ASSERT_TRUE(result.ok);
                ASSERT_EQ(result.code, 334);
                const string server_first = base64_decode(result.message);
                string nonce;
                EXPECT_TRUE(neforce::smtp::inner::scram_attribute(server_first.view(), "r", nonce));
                EXPECT_TRUE(nonce.starts_with("nonce-async"));
                const string without_proof = "c=" + base64_encode(gs2) + ",r=" + nonce;
                string expected_signature;
                const string final_message =
                        scram_client_final(bare, server_first, gs2, "pencil", without_proof, expected_signature);
                result = command_exchange(peer, final_message);
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 235);
                EXPECT_EQ(result.message, base64_encode(string("v=") + expected_signature));
                result = command_exchange(peer, "AUTH SCRAM-SHA-256 " + base64_encode(gs2 + bare));
                ASSERT_TRUE(result.ok);
                ASSERT_EQ(result.code, 334);
                result = command_exchange(peer, base64_encode(string("nonsense")));
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 501);
                ASSERT_EQ(command_exchange(peer, "QUIT").code, 221);
            });
    ASSERT_TRUE(outcome);
    EXPECT_EQ(failures.load(), static_cast<size_t>(1));
}

TEST_F(SmtpSocketTest, AsyncSessionStarttlsHandshakeAndRepeatRejection) {
    path cert;
    path key;
    ASSERT_TRUE(neforce::test::resolve_test_certificate(cert, key));
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    ssl_context client_ctx(ssl_method::tls_client);
    ASSERT_TRUE(client_ctx.load_verify_locations(cert, path{}));
    smtp_session::config cfg;
    cfg.hostname = "async.tls";
    tcp_socket peer;
    tcp_socket server_end;
    ASSERT_TRUE(connect_socket_pair(peer, server_end));
    server_end.set_nonblocking(true);
    smtp_session session(move(server_end), cfg);
    session.set_tls_context(&server_ctx);
    session.set_authenticator_handler([](string_view username, string_view password) {
        return username == string_view("u") && password == string_view("p");
    });
    atomic<bool> failed{false};
    thread worker([&] {
        try {
            ssl_socket secure(move(peer));
            secure.set_receive_timeout(milliseconds(3000));
            secure.set_send_timeout(milliseconds(3000));
            int code = 0;
            string message;
            ASSERT_TRUE(read_peer_response(secure, code, message));
            EXPECT_EQ(code, 220);
            auto result = command_exchange(secure, "EHLO client.example");
            ASSERT_TRUE(result.ok);
            EXPECT_EQ(result.code, 250);
            EXPECT_NE(result.message.find("STARTTLS"), string::npos);
            EXPECT_EQ(result.message.find("AUTH"), string::npos);
            result = command_exchange(secure, "STARTTLS");
            ASSERT_TRUE(result.ok);
            EXPECT_EQ(result.code, 220);
            EXPECT_EQ(result.message, "Ready to start TLS");
            secure.init_client_ssl(client_ctx, "localhost");
            result = command_exchange(secure, "EHLO client.example");
            ASSERT_TRUE(result.ok);
            EXPECT_EQ(result.code, 250);
            EXPECT_EQ(result.message.find("STARTTLS"), string::npos);
            EXPECT_NE(result.message.find("AUTH PLAIN LOGIN"), string::npos);
            result = command_exchange(secure, "STARTTLS");
            ASSERT_TRUE(result.ok);
            EXPECT_EQ(result.code, 503);
            EXPECT_EQ(result.message, "5.5.1 TLS already active");
            ASSERT_EQ(command_exchange(secure, "QUIT").code, 221);
            secure.close();
        } catch (...) {
            failed.store(true);
        }
    });
    reactor ioc;
    const auto outcome = ::test::run(ioc, session.run_async(), seconds(5));
    worker.join();
    EXPECT_FALSE(failed.load());
    ASSERT_TRUE(outcome);
}

TEST_F(SmtpSocketTest, AsyncSessionStarttlsInvalidContext) {
    ssl_context invalid(ssl_method::tls_server);
    ssl_context moved = move(invalid);
    static_cast<void>(moved);
    smtp_session::config cfg;
    const auto outcome = drive_async_session(
            cfg, [&](smtp_session& session) { session.set_tls_context(&invalid); },
            [&](tcp_socket& peer) {
                int code = 0;
                string message;
                ASSERT_TRUE(read_peer_response(peer, code, message));
                ASSERT_EQ(command_exchange(peer, "EHLO client.example").code, 250);
                auto result = command_exchange(peer, "STARTTLS");
                ASSERT_TRUE(result.ok);
                EXPECT_EQ(result.code, 220);
            });
    EXPECT_FALSE(outcome);
    EXPECT_EQ(outcome.error(), make_error_code(errc::invalid_argument));
}

TEST_F(SmtpSocketTest, AsyncSessionConnectionResetAndCommandLimit) {
    {
        const auto outcome = drive_async_session(
                smtp_session::config(), [](smtp_session&) {},
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(code, 220);
                    peer.close();
                });
        ASSERT_TRUE(outcome);
    }
    {
        smtp_session::config cfg;
        cfg.max_command_line = 4;
        const auto outcome = drive_async_session(
                cfg, [](smtp_session&) {},
                [&](tcp_socket& peer) {
                    int code = 0;
                    string message;
                    ASSERT_TRUE(read_peer_response(peer, code, message));
                    ASSERT_EQ(code, 220);
                    ASSERT_TRUE(write_text(peer, "OVERLONG\r\n"));
                });
        EXPECT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::message_size));
    }
}

TEST_F(SmtpSocketTest, AsyncClientConnectPlainAndHeloFallback) {
    const auto reply = [](const char* text) { return optional<string>(string(text)); };
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250 mock\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::none, nullptr, ""));
        ASSERT_TRUE(outcome);
        EXPECT_TRUE(client.is_connected());
        EXPECT_FALSE(client.is_tls_active());
        EXPECT_TRUE(client.capabilities().empty());
        client.close();
        const vector<string> lines = server.lines();
        ASSERT_GE(lines.size(), static_cast<size_t>(1));
        EXPECT_EQ(lines[0], "EHLO client.test");
        server.stop();
    }
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("502 no ehlo\r\n");
            }
            if (line.head(4).compare_ignore_case("HELO") == 0) {
                return reply("250 mock\r\n");
            }
            if (line.head(4).compare_ignore_case("QUIT") == 0) {
                return reply("221 bye\r\n");
            }
            return reply("500 unknown\r\n");
        });
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::none, nullptr, ""));
        ASSERT_TRUE(outcome);
        EXPECT_TRUE(client.is_connected());
        client.close();
        const vector<string> lines = server.lines();
        ASSERT_GE(lines.size(), static_cast<size_t>(2));
        EXPECT_EQ(lines[0], "EHLO client.test");
        EXPECT_EQ(lines[1], "HELO client.test");
        server.stop();
    }
}

TEST_F(SmtpSocketTest, AsyncClientConnectErrors) {
    const auto reply = [](const char* text) { return optional<string>(string(text)); };
    {
        line_script_server server([](const string&, size_t) { return optional<string>(); }, "554 no service\r\n");
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::none, nullptr, ""));
        ASSERT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::protocol_error));
        EXPECT_FALSE(client.is_connected());
    }
    {
        line_script_server server([](const string&, size_t) { return optional<string>(); }, "bad\r\n");
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::none, nullptr, ""));
        ASSERT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::protocol_error));
    }
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("bad\r\n");
            }
            return optional<string>(string());
        });
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::none, nullptr, ""));
        ASSERT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::protocol_error));
    }
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("502 no ehlo\r\n");
            }
            if (line.head(4).compare_ignore_case("HELO") == 0) {
                return reply("550 no helo\r\n");
            }
            return optional<string>(string());
        });
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::none, nullptr, ""));
        ASSERT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::protocol_error));
    }
    {
        line_script_server server([](const string&, size_t) { return optional<string>(); });
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::implicit, nullptr, ""));
        ASSERT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::invalid_argument));
    }
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250 mock\r\n");
            }
            return optional<string>(string());
        });
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::starttls, nullptr, ""));
        ASSERT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::invalid_argument));
    }
    {
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250 mock\r\n");
            }
            if (line.head(8).compare_ignore_case("STARTTLS") == 0) {
                return reply("454 unavailable\r\n");
            }
            return optional<string>(string());
        });
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        ssl_context tls_ctx(ssl_method::tls_client);
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::starttls, &tls_ctx, ""));
        ASSERT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::protocol_error));
    }
    {
        ssl_context invalid(ssl_method::tls_client);
        ssl_context moved = move(invalid);
        static_cast<void>(moved);
        line_script_server server([](const string&, size_t) { return optional<string>(); });
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::implicit, &invalid, ""));
        ASSERT_FALSE(outcome);
        EXPECT_EQ(outcome.error().value(), 0);
        EXPECT_EQ(string(outcome.error().category().name()), "ssl");
    }
    {
        ssl_context invalid(ssl_method::tls_client);
        ssl_context moved = move(invalid);
        static_cast<void>(moved);
        line_script_server server([&reply](const string& line, size_t) -> optional<string> {
            if (line.head(4).compare_ignore_case("EHLO") == 0) {
                return reply("250 mock\r\n");
            }
            if (line.head(8).compare_ignore_case("STARTTLS") == 0) {
                return reply("220 ready\r\n");
            }
            return optional<string>(string());
        });
        ASSERT_TRUE(server.start());
        reactor ioc;
        smtp_client client;
        const auto outcome = ::test::run(ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                                   tls_mode::starttls, &invalid, ""));
        ASSERT_FALSE(outcome);
        EXPECT_EQ(outcome.error(), make_error_code(errc::invalid_argument));
    }
}

TEST_F(SmtpSocketTest, AsyncClientConnectImplicitAndStarttlsTls) {
    path cert;
    path key;
    ASSERT_TRUE(neforce::test::resolve_test_certificate(cert, key));
    ssl_context client_tls(ssl_method::tls_client);
    ASSERT_TRUE(client_tls.load_verify_locations(cert, path{}));
    {
        reactor server_ioc;
        smtp_server server(ports{0u}, server_ioc, 1);
        ssl_context server_tls(ssl_method::tls_server);
        ASSERT_TRUE(server_tls.load_certificate(cert, key));
        EXPECT_TRUE(server.set_tls_context(move(server_tls)));
        smtp_server::config cfg;
        cfg.session.hostname = "async.implicit";
        EXPECT_TRUE(server.set_config(cfg));
        EXPECT_TRUE(server.set_implicit_tls(true));
        ASSERT_TRUE(server.start());
        reactor client_ioc;
        smtp_client client;
        const auto outcome =
                ::test::run(client_ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                             tls_mode::implicit, &client_tls, "localhost"));
        ASSERT_TRUE(outcome);
        EXPECT_TRUE(client.is_connected());
        EXPECT_TRUE(client.is_tls_active());
        client.close();
        EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
        server.stop();
    }
    {
        reactor server_ioc;
        smtp_server server(ports{0u}, server_ioc, 1);
        ssl_context server_tls(ssl_method::tls_server);
        ASSERT_TRUE(server_tls.load_certificate(cert, key));
        EXPECT_TRUE(server.set_tls_context(move(server_tls)));
        smtp_server::config cfg;
        cfg.session.hostname = "async.starttls";
        EXPECT_TRUE(server.set_config(cfg));
        ASSERT_TRUE(server.start());
        reactor client_ioc;
        smtp_client client;
        const auto outcome =
                ::test::run(client_ioc, client.async_connect(ip_address::loopback(server.port()), "client.test",
                                                             tls_mode::starttls, &client_tls, "localhost"));
        ASSERT_TRUE(outcome);
        EXPECT_TRUE(client.is_connected());
        EXPECT_TRUE(client.is_tls_active());
        client.close();
        EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
        server.stop();
    }
}

TEST_F(SmtpSocketTest, ClientExpandsMailGroupsInEnvelope) {
    reactor ctx;
    smtp_server server(ports{0u}, ctx, 1);
    mutex mutex_guard;
    vector<smtp_transaction> delivered;
    server.set_message_handler([&](const smtp_transaction& transaction) {
        lock<mutex> guard(mutex_guard);
        delivered.push_back(transaction);
    });
    ASSERT_TRUE(server.start());
    smtp_client client;
    client.connect(ip_address::loopback(server.port()), "client.test");

    smtp_mime_message mime;
    mime.from.address = "alice@example.com";
    smtp_mail_group to_group;
    to_group.name = "Team";
    to_group.members.push_back({"", "bob@example.com"});
    to_group.members.push_back({"", "carol@example.com"});
    mime.to_groups.push_back(to_group);
    smtp_mail_group cc_group;
    cc_group.name = "CcTeam";
    cc_group.members.push_back({"", "dave@example.com"});
    mime.cc_groups.push_back(cc_group);
    smtp_mail_group bcc_group;
    bcc_group.name = "BccTeam";
    bcc_group.members.push_back({"", "erin@example.com"});
    mime.bcc_groups.push_back(bcc_group);
    mime.subject = "group send";
    mime.text_body = "group body";

    smtp_mime_message bad_member;
    bad_member.from.address = "alice@example.com";
    smtp_mail_group bad_member_group;
    bad_member_group.name = "Team";
    bad_member_group.members.push_back({"", ""});
    bad_member.to_groups.push_back(bad_member_group);
    EXPECT_THROW(client.send(bad_member), value_exception);
    EXPECT_THROW(client.send_bdat(bad_member, 32), value_exception);

    smtp_mime_message unnamed_group;
    unnamed_group.from.address = "alice@example.com";
    smtp_mail_group unnamed;
    unnamed.members.push_back({"", "bob@example.com"});
    unnamed_group.to_groups.push_back(unnamed);
    EXPECT_THROW(client.send(unnamed_group), value_exception);

    client.send(mime);
    client.send_bdat(mime, 32);
    client.disconnect();
    EXPECT_TRUE(wait_until([&] { return server.active_sessions() == 0; }));
    server.stop();

    ASSERT_EQ(delivered.size(), static_cast<size_t>(2));
    for (const auto& transaction: delivered) {
        ASSERT_EQ(transaction.recipients.size(), static_cast<size_t>(4));
        EXPECT_EQ(transaction.recipients[0], "bob@example.com");
        EXPECT_EQ(transaction.recipients[1], "carol@example.com");
        EXPECT_EQ(transaction.recipients[2], "dave@example.com");
        EXPECT_EQ(transaction.recipients[3], "erin@example.com");
        EXPECT_NE(transaction.data.find("To: Team: bob@example.com, carol@example.com;\r\n"), string::npos);
        EXPECT_NE(transaction.data.find("Cc: CcTeam: dave@example.com;\r\n"), string::npos);
        EXPECT_EQ(transaction.data.find("BccTeam"), string::npos);
        EXPECT_EQ(transaction.data.find("erin@example.com"), string::npos);
    }
}
