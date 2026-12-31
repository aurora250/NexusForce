#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/smtp/smtp_relay.hpp>
#include <NeForce/network/smtp/smtp_transport_policy.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <helper/network_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;
using namespace neforce::smtp;
using neforce::test::encode_name;
using neforce::test::make_temp_path;
using neforce::test::make_test_message;
using neforce::test::question_end;
using neforce::test::question_name;
using neforce::test::question_type;

namespace {
    byte_vector make_header(const byte_vector& query, const uint16_t flags, const uint16_t ancount) {
        byte_vector message;
        byte_writer writer(message);
        writer.write_be16(endian::read_be16(query.data()))
                .write_be16(static_cast<uint16_t>(flags | (endian::read_be16(query.data() + 2) & 0x0100)))
                .write_be16(1)
                .write_be16(ancount)
                .write_be16(0)
                .write_be16(0);
        const size_t end = question_end(query);
        writer.write_bytes(query.data() + 12, static_cast<size_t>(end - 12));
        return message;
    }

    void add_a_record(byte_vector& message, const string_view owner, const string_view address) {
        const auto parsed = ip_address::parse(string(address));
        const auto* bytes = reinterpret_cast<const byte_t*>(&parsed->address().get<::sockaddr_in>().sin_addr);
        byte_writer writer(message);
        writer.write_bytes(encode_name(owner)).write_be16(1).write_be16(1).write_be32(60).write_be16(4);
        writer.write_bytes(bytes, 4);
    }

    void add_mx_record(byte_vector& message, const string_view owner, const uint16_t preference,
                       const string_view exchange) {
        const auto encoded_owner = encode_name(owner);
        const auto exchange_encoded = encode_name(exchange);
        byte_writer writer(message);
        writer.write_bytes(encoded_owner)
                .write_be16(15)
                .write_be16(1)
                .write_be32(60)
                .write_be16(static_cast<uint16_t>(2 + exchange_encoded.size()))
                .write_be16(preference);
        writer.write_bytes(exchange_encoded);
    }

    class mock_dns_server {
    public:
        using handler = function<byte_vector(const byte_vector&)>;

        explicit mock_dns_server(handler respond) :
        respond_(move(respond)) {}

        ~mock_dns_server() { stop(); }

        bool start() {
            try {
                socket_.open();
                socket_.bind(*ip_address::parse("127.0.0.1", ports{0}));
                socket_.set_nonblocking(true);
                const auto local = socket_.local_endpoint();
                if (!local) {
                    return false;
                }
                port_ = local->port();
                running_.store(true);
                worker_ = thread([this] { run(); });
                return true;
            } catch (...) {
                socket_.close();
                return false;
            }
        }

        void stop() {
            running_.store(false);
            if (worker_.joinable()) {
                worker_.join();
            }
            socket_.close();
        }

        ports port() const { return port_; }

    private:
        void run() {
            byte_vector buffer(65535);
            const auto deadline = steady_clock::now() + seconds(30);
            while (running_.load() && steady_clock::now() < deadline) {
                try {
                    const auto received = socket_.receive_from(
                            memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                    if (received.first <= 0) {
                        this_thread::sleep_for(milliseconds(1));
                        continue;
                    }
                    const byte_vector query(buffer.begin(), buffer.begin() + received.first);
                    const byte_vector response = respond_(query);
                    if (!response.empty()) {
                        socket_.send_to(memory_view<const char>(reinterpret_cast<const char*>(response.data()),
                                                                response.size()),
                                        received.second);
                    }
                } catch (...) {
                    this_thread::sleep_for(milliseconds(1));
                }
            }
        }

        handler respond_;
        udp_socket socket_;
        ports port_{};
        thread worker_;
        atomic<bool> running_{false};
    };

    void send_line(tcp_socket& socket, const string_view text) {
        socket.send_all(memory_view<const char>(text.data(), text.size()));
    }

    bool read_line(tcp_socket& socket, string& line) {
        line.clear();
        char ch = 0;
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
    }

    string extract_path(const string& line) {
        const size_t open = line.find('<');
        const size_t close = line.find('>', open == string::npos ? 0 : open + 1);
        if (open == string::npos || close == string::npos || close <= open) {
            return {};
        }
        return line.substr(open + 1, close - open - 1);
    }

    struct captured_message {
        string mail_from;
        vector<string> recipients;
        string data;
    };

    class mock_smtp_server {
    public:
        ~mock_smtp_server() { stop(); }

        bool start() {
            const auto endpoint = ip_address::parse("127.0.0.1", ports{0});
            if (!endpoint) {
                return false;
            }
            try {
                acceptor_.open(*endpoint, 8);
            } catch (...) {
                return false;
            }
            acceptor_.set_nonblocking(true);
            const auto local = acceptor_.local_endpoint();
            if (!local) {
                return false;
            }
            port_ = local->port();
            running_.store(true);
            worker_ = thread([this] { run(); });
            return true;
        }

        void stop() {
            running_.store(false);
            if (worker_.joinable()) {
                worker_.join();
            }
            acceptor_.close();
        }

        ports port() const { return port_; }

        void set_reject(const bool reject) { reject_.store(reject); }

        void set_reject_auth(const bool reject) { reject_auth_.store(reject); }

        void set_hold(const bool hold) { hold_.store(hold); }

        void set_drop_quit(const bool drop) { drop_quit_.store(drop); }

        size_t active_handlers() const { return active_handlers_.load(); }

        vector<captured_message> messages() const {
            lock<mutex> guard(mutex_);
            return messages_;
        }

        vector<string> auth_commands() const {
            lock<mutex> guard(mutex_);
            return auth_commands_;
        }

    private:
        void run() {
            const auto deadline = steady_clock::now() + seconds(30);
            while (running_.load() && steady_clock::now() < deadline) {
                optional<tcp_socket> accepted = acceptor_.accept_nonblock();
                if (!accepted) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                try {
                    accepted->set_nonblocking(false);
                    handle(*accepted);
                } catch (...) {
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                }
            }
        }

        void store(captured_message message) {
            lock<mutex> guard(mutex_);
            messages_.push_back(move(message));
        }

        void handle(tcp_socket& socket) {
            ignore = socket.set_receive_timeout(milliseconds(3000));
            ignore = socket.set_send_timeout(milliseconds(3000));
            if (hold_.load()) {
                active_handlers_.fetch_add(1);
                const auto deadline = steady_clock::now() + seconds(5);
                while (hold_.load() && steady_clock::now() < deadline) {
                    this_thread::sleep_for(milliseconds(1));
                }
                active_handlers_.fetch_sub(1);
            }
            send_line(socket, "220 mock ESMTP\r\n");

            string mail_from;
            vector<string> recipients;
            string line;
            while (read_line(socket, line)) {
                if (line.head(4).compare_ignore_case("EHLO") == 0 || line.head(4).compare_ignore_case("HELO") == 0) {
                    send_line(socket, "250 mock\r\n");
                } else if (line.head(4).compare_ignore_case("AUTH") == 0) {
                    {
                        lock<mutex> guard(mutex_);
                        auth_commands_.push_back(line);
                    }
                    if (reject_auth_.load()) {
                        send_line(socket, "535 authentication failed\r\n");
                    } else if (line.head(10).compare_ignore_case("AUTH PLAIN") == 0) {
                        send_line(socket, "235 authenticated\r\n");
                    } else if (line.head(10).compare_ignore_case("AUTH LOGIN") == 0) {
                        send_line(socket, "334 VXNlcm5hbWU6\r\n");
                        string credential;
                        if (!read_line(socket, credential)) {
                            return;
                        }
                        send_line(socket, "334 UGFzc3dvcmQ6\r\n");
                        if (!read_line(socket, credential)) {
                            return;
                        }
                        send_line(socket, "235 authenticated\r\n");
                    } else {
                        send_line(socket, "504 unrecognized\r\n");
                    }
                } else if (line.head(4).compare_ignore_case("MAIL") == 0) {
                    if (reject_.load()) {
                        send_line(socket, "550 rejected\r\n");
                    } else {
                        mail_from = extract_path(line);
                        send_line(socket, "250 OK\r\n");
                    }
                } else if (line.head(4).compare_ignore_case("RCPT") == 0) {
                    if (reject_.load()) {
                        send_line(socket, "550 rejected\r\n");
                    } else {
                        recipients.push_back(extract_path(line));
                        send_line(socket, "250 OK\r\n");
                    }
                } else if (line.head(4).compare_ignore_case("DATA") == 0) {
                    if (reject_.load()) {
                        send_line(socket, "550 rejected\r\n");
                        continue;
                    }
                    send_line(socket, "354 end with <CRLF>.<CRLF>\r\n");
                    string payload;
                    string data_line;
                    while (read_line(socket, data_line)) {
                        if (data_line == ".") {
                            break;
                        }
                        if (!data_line.empty() && data_line.front() == '.') {
                            data_line.erase(0, 1);
                        }
                        payload += data_line;
                        payload += "\r\n";
                    }
                    captured_message message;
                    message.mail_from = mail_from;
                    message.recipients = recipients;
                    message.data = payload;
                    store(move(message));
                    mail_from.clear();
                    recipients.clear();
                    send_line(socket, "250 OK\r\n");
                } else if (line.head(4).compare_ignore_case("QUIT") == 0) {
                    if (!drop_quit_.load()) {
                        send_line(socket, "221 bye\r\n");
                    }
                    return;
                } else if (line.head(4).compare_ignore_case("RSET") == 0 ||
                           line.head(4).compare_ignore_case("NOOP") == 0) {
                    send_line(socket, "250 OK\r\n");
                } else {
                    send_line(socket, "500 unknown\r\n");
                }
            }
        }

        tcp_acceptor acceptor_;
        ports port_{};
        thread worker_;
        atomic<bool> running_{false};
        atomic<bool> reject_{false};
        atomic<bool> reject_auth_{false};
        atomic<bool> hold_{false};
        atomic<bool> drop_quit_{false};
        atomic<size_t> active_handlers_{0};
        mutable mutex mutex_;
        vector<captured_message> messages_;
        vector<string> auth_commands_;
    };

    dns_resolver::config iterative_dns_config(const ports dns_port) {
        dns_resolver::config cfg;
        cfg.iterative = true;
        cfg.root_servers = {"127.0.0.1"};
        cfg.port = dns_port;
        cfg.timeout = milliseconds(2000);
        cfg.use_hosts = false;
        return cfg;
    }
} // namespace


class SmtpRelayTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(server_.start());
        directory_ = path(make_temp_path());
        ignore = filesystem::remove_all(directory_);
    }

    void TearDown() override {
        server_.stop();
        ignore = filesystem::remove_all(directory_);
    }

    smtp_relay::config relay_config() const {
        smtp_relay::config cfg;
        cfg.hostname = "relay.test";
        cfg.port = server_.port();
        cfg.timeout = milliseconds(5000);
        return cfg;
    }

    smtp_queue::config queue_config() const {
        smtp_queue::config cfg;
        cfg.directory = directory_;
        cfg.retry_interval = seconds(0);
        cfg.max_attempts = 5;
        return cfg;
    }

    mock_smtp_server server_;
    path directory_;
};

TEST_F(SmtpRelayTest, DeliverViaSmarthost) {
    smtp_relay::config cfg = relay_config();
    cfg.smarthost = "127.0.0.1";
    smtp_relay relay(cfg);

    EXPECT_TRUE(relay.deliver(make_test_message()));
    const auto captured = server_.messages();
    ASSERT_EQ(captured.size(), 1u);
    EXPECT_EQ(captured[0].mail_from, "alice@example.com");
    ASSERT_EQ(captured[0].recipients.size(), 4u);
    EXPECT_EQ(captured[0].recipients[0], "bob@example.org");
    EXPECT_EQ(captured[0].recipients[1], "carol@example.net");
    EXPECT_EQ(captured[0].recipients[2], "dave@example.org");
    EXPECT_EQ(captured[0].recipients[3], "eve@example.net");
    EXPECT_NE(captured[0].data.find("Subject: Hello from NeForce"), string::npos);
    EXPECT_NE(captured[0].data.find("Content-Type: text/html"), string::npos);
    EXPECT_NE(captured[0].data.find("X-NeForce-Relay-Hops: 1"), string::npos);
}

TEST_F(SmtpRelayTest, FailedDeliveryEnqueuesAndRetrySucceeds) {
    server_.set_reject(true);
    smtp_queue queue(queue_config());
    smtp_relay::config cfg = relay_config();
    cfg.smarthost = "127.0.0.1";
    cfg.queue = &queue;
    smtp_relay relay(cfg);

    EXPECT_FALSE(relay.deliver(make_test_message()));
    ASSERT_EQ(queue.size(), 1u);
    auto entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].attempts, 1u);
    EXPECT_FALSE(entries[0].last_error.empty());
    EXPECT_EQ(entries[0].message.subject, "Hello from NeForce");

    server_.set_reject(false);
    EXPECT_EQ(relay.retry_once(), 1u);
    EXPECT_EQ(queue.size(), 0u);
    const auto captured = server_.messages();
    ASSERT_EQ(captured.size(), 1u);
    EXPECT_EQ(captured[0].recipients.size(), 4u);
}

TEST_F(SmtpRelayTest, RetrySkipsEntriesThatAreNotDue) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message());
    EXPECT_TRUE(queue.mark_attempt(id, "later", system_clock::now() + seconds(3600)));

    smtp_relay::config cfg = relay_config();
    cfg.smarthost = "127.0.0.1";
    cfg.queue = &queue;
    smtp_relay relay(cfg);

    EXPECT_EQ(relay.retry_once(), 0u);
    EXPECT_EQ(queue.size(), 1u);
}

TEST_F(SmtpRelayTest, RetryUsesQueuedNextHop) {
    smtp_queue queue(queue_config());
    smtp_relay::config cfg = relay_config();
    cfg.queue = &queue;
    smtp_relay relay(cfg);

    EXPECT_FALSE(queue.enqueue(make_test_message(), "127.0.0.1").empty());
    EXPECT_EQ(relay.retry_once(), 1u);
    EXPECT_EQ(queue.size(), 0u);
    EXPECT_EQ(server_.messages().size(), 1u);
}

TEST_F(SmtpRelayTest, HopLimitRejectsMessageWithoutQueueingLoop) {
    smtp_queue queue(queue_config());
    smtp_message message = make_test_message();
    message.extra_headers["X-NeForce-Relay-Hops"] = "5";

    smtp_relay::config cfg = relay_config();
    cfg.smarthost = "127.0.0.1";
    cfg.queue = &queue;
    cfg.max_hops = 5;
    smtp_relay relay(cfg);

    EXPECT_FALSE(relay.deliver(message));
    EXPECT_TRUE(server_.messages().empty());
    ASSERT_EQ(queue.size(), 1u);
    const auto entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_NE(entries[0].last_error.find("hop limit"), string::npos);
}

TEST_F(SmtpRelayTest, MxRoutingPrefersLowestPriority) {
    mutex query_mutex;
    vector<string> a_queries;
    mock_dns_server dns([&](const byte_vector& query) -> byte_vector {
        const string name = question_name(query);
        const uint16_t type = question_type(query);
        if (type == 1) {
            lock<mutex> guard(query_mutex);
            a_queries.push_back(name);
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.1");
            return response;
        }
        if (type == 15 && name == "example.test") {
            byte_vector response = make_header(query, 0x8400, 2);
            add_mx_record(response, name.view(), 20, "backup.example.test");
            add_mx_record(response, name.view(), 10, "mx.example.test");
            return response;
        }
        return make_header(query, 0x8403, 0);
    });
    ASSERT_TRUE(dns.start());

    dns_resolver::config dns_config;
    dns_config.iterative = true;
    dns_config.root_servers = {"127.0.0.1"};
    dns_config.port = dns.port();
    dns_config.timeout = milliseconds(2000);
    dns_config.use_hosts = false;
    dns_resolver resolver;
    resolver.set_config(dns_config);

    smtp_relay::config cfg = relay_config();
    cfg.dns = &resolver;
    smtp_relay relay(cfg);

    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"user@example.test"};
    message.subject = "mx routing";
    message.body = "hello mx";
    EXPECT_TRUE(relay.deliver(message));
    ASSERT_EQ(server_.messages().size(), 1u);
    EXPECT_EQ(server_.messages()[0].recipients[0], "user@example.test");

    {
        lock<mutex> guard(query_mutex);
        ASSERT_FALSE(a_queries.empty());
        EXPECT_EQ(a_queries[0], "mx.example.test");
    }
    dns.stop();
}

TEST_F(SmtpRelayTest, MxRoutingRotatesEqualPriorityHosts) {
    mutex query_mutex;
    vector<string> a_queries;
    mock_dns_server dns([&](const byte_vector& query) -> byte_vector {
        const string name = question_name(query);
        const uint16_t type = question_type(query);
        if (type == 1) {
            lock<mutex> guard(query_mutex);
            a_queries.push_back(name);
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.1");
            return response;
        }
        if (type == 15 && name == "rotate.test") {
            byte_vector response = make_header(query, 0x8400, 2);
            add_mx_record(response, name.view(), 10, "beta.rotate.test");
            add_mx_record(response, name.view(), 10, "alpha.rotate.test");
            return response;
        }
        return make_header(query, 0x8403, 0);
    });
    ASSERT_TRUE(dns.start());

    dns_resolver::config dns_config;
    dns_config.iterative = true;
    dns_config.root_servers = {"127.0.0.1"};
    dns_config.port = dns.port();
    dns_config.timeout = milliseconds(2000);
    dns_config.use_hosts = false;
    dns_resolver resolver;
    resolver.set_config(dns_config);

    smtp_relay::config cfg = relay_config();
    cfg.dns = &resolver;
    smtp_relay relay(cfg);

    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"user@rotate.test"};
    message.subject = "rotate";
    message.body = "hello";
    EXPECT_TRUE(relay.deliver(message));
    resolver.clear_cache();
    EXPECT_TRUE(relay.deliver(message));

    dns.stop();
    lock<mutex> guard(query_mutex);
    ASSERT_GE(a_queries.size(), 2u);
    EXPECT_EQ(a_queries[0], "alpha.rotate.test");
    EXPECT_EQ(a_queries[1], "beta.rotate.test");
}

TEST_F(SmtpRelayTest, PartialMxFailureQueuesOnlyFailedRecipients) {
    mock_dns_server dns([](const byte_vector& query) -> byte_vector {
        const string name = question_name(query);
        const uint16_t type = question_type(query);
        if (type == 1) {
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.1");
            return response;
        }
        if (type == 15 && name == "ok.test") {
            byte_vector response = make_header(query, 0x8400, 1);
            add_mx_record(response, name.view(), 10, "mx.ok.test");
            return response;
        }
        return make_header(query, 0x8403, 0);
    });
    ASSERT_TRUE(dns.start());

    dns_resolver::config dns_config;
    dns_config.iterative = true;
    dns_config.root_servers = {"127.0.0.1"};
    dns_config.port = dns.port();
    dns_config.timeout = milliseconds(2000);
    dns_config.use_hosts = false;
    dns_resolver resolver;
    resolver.set_config(dns_config);

    smtp_queue queue(queue_config());
    smtp_relay::config cfg = relay_config();
    cfg.dns = &resolver;
    cfg.queue = &queue;
    smtp_relay relay(cfg);

    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"a@bad.test", "b@ok.test"};
    message.subject = "partial";
    message.body = "hello";
    EXPECT_FALSE(relay.deliver(message));
    ASSERT_EQ(server_.messages().size(), 1u);
    ASSERT_EQ(server_.messages()[0].recipients.size(), 1u);
    EXPECT_EQ(server_.messages()[0].recipients[0], "b@ok.test");

    ASSERT_EQ(queue.size(), 1u);
    const auto entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    ASSERT_EQ(entries[0].message.to.size(), 1u);
    EXPECT_EQ(entries[0].message.to[0], "a@bad.test");
    EXPECT_EQ(entries[0].attempts, 1u);
    dns.stop();
}

TEST_F(SmtpRelayTest, RetryPartialFailureResendsOnlyFailedRecipients) {
    atomic<bool> bad_available{false};
    mock_dns_server dns([&](const byte_vector& query) -> byte_vector {
        const string name = question_name(query);
        const uint16_t type = question_type(query);
        if (type == 1) {
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.1");
            return response;
        }
        if (type == 15 && name == "ok.test") {
            byte_vector response = make_header(query, 0x8400, 1);
            add_mx_record(response, name.view(), 10, "mx.ok.test");
            return response;
        }
        if (type == 15 && name == "bad.test" && bad_available.load()) {
            byte_vector response = make_header(query, 0x8400, 1);
            add_mx_record(response, name.view(), 10, "mx.bad.test");
            return response;
        }
        return make_header(query, 0x8403, 0);
    });
    ASSERT_TRUE(dns.start());

    dns_resolver::config dns_config;
    dns_config.iterative = true;
    dns_config.root_servers = {"127.0.0.1"};
    dns_config.port = dns.port();
    dns_config.timeout = milliseconds(2000);
    dns_config.use_hosts = false;
    dns_resolver resolver;
    resolver.set_config(dns_config);

    smtp_queue queue(queue_config());
    smtp_relay::config cfg = relay_config();
    cfg.dns = &resolver;
    cfg.queue = &queue;
    smtp_relay relay(cfg);

    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"a@bad.test", "b@ok.test"};
    message.subject = "partial retry";
    message.body = "hello";
    EXPECT_FALSE(relay.deliver(message));
    ASSERT_EQ(server_.messages().size(), 1u);
    ASSERT_EQ(queue.size(), 1u);

    bad_available.store(true);
    resolver.clear_cache();
    EXPECT_EQ(relay.retry_once(), 1u);
    EXPECT_EQ(queue.size(), 0u);
    const auto captured = server_.messages();
    ASSERT_EQ(captured.size(), 2u);
    ASSERT_EQ(captured[1].recipients.size(), 1u);
    EXPECT_EQ(captured[1].recipients[0], "a@bad.test");
    dns.stop();
}

TEST_F(SmtpRelayTest, RetrySkipsExhaustedEntries) {
    smtp_queue::config cfg = queue_config();
    cfg.max_attempts = 2;
    smtp_queue queue(cfg);
    const string id = queue.enqueue(make_test_message());
    EXPECT_TRUE(queue.mark_attempt(id, "first", system_clock::now()));
    EXPECT_TRUE(queue.mark_attempt(id, "second", system_clock::now()));

    smtp_relay::config relay_cfg = relay_config();
    relay_cfg.smarthost = "127.0.0.1";
    relay_cfg.queue = &queue;
    smtp_relay relay(relay_cfg);
    EXPECT_EQ(relay.retry_once(), 0u);
    EXPECT_EQ(queue.size(), 1u);
}

TEST(SmtpRelayConfig, RejectsInvalidConfiguration) {
    smtp_relay::config cfg;
    cfg.hostname.clear();
    EXPECT_THROW(smtp_relay{cfg}, value_exception);

    cfg.hostname = "relay.test";
    cfg.max_hops = 0;
    EXPECT_THROW(smtp_relay{cfg}, value_exception);
}

TEST(SmtpRelayTls, TlsModeBuildsContext) {
    smtp_relay::config cfg;
    cfg.hostname = "relay.test";
    cfg.mode = tls_mode::starttls;
    smtp_relay relay(cfg);
    EXPECT_EQ(relay.get_config().mode, tls_mode::starttls);
}


TEST_F(SmtpRelayTest, SmarthostPlainAuthIsPerformed) {
    smtp_relay::config cfg = relay_config();
    cfg.smarthost = "127.0.0.1";
    cfg.auth = auth_method::plain;
    cfg.username = "alice";
    cfg.password = "secret";
    smtp_relay relay(cfg);

    EXPECT_TRUE(relay.deliver(make_test_message()));
    const auto commands = server_.auth_commands();
    ASSERT_EQ(commands.size(), 1u);
    EXPECT_EQ(commands[0], "AUTH PLAIN AGFsaWNlAHNlY3JldA==");
    EXPECT_EQ(server_.messages().size(), 1u);
}

TEST_F(SmtpRelayTest, SmarthostLoginAuthIsPerformed) {
    smtp_relay::config cfg = relay_config();
    cfg.smarthost = "127.0.0.1";
    cfg.auth = auth_method::login;
    cfg.username = "alice";
    cfg.password = "secret";
    smtp_relay relay(cfg);

    EXPECT_TRUE(relay.deliver(make_test_message()));
    const auto commands = server_.auth_commands();
    ASSERT_EQ(commands.size(), 1u);
    EXPECT_EQ(commands[0], "AUTH LOGIN");
    EXPECT_EQ(server_.messages().size(), 1u);
}

TEST_F(SmtpRelayTest, SmarthostAuthFailureQueuesMessage) {
    server_.set_reject_auth(true);
    smtp_queue queue(queue_config());
    smtp_relay::config cfg = relay_config();
    cfg.smarthost = "127.0.0.1";
    cfg.auth = auth_method::plain;
    cfg.username = "alice";
    cfg.password = "secret";
    cfg.queue = &queue;
    smtp_relay relay(cfg);

    EXPECT_FALSE(relay.deliver(make_test_message()));
    EXPECT_FALSE(server_.auth_commands().empty());
    ASSERT_EQ(queue.size(), 1u);
    const auto entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_NE(entries[0].last_error.find("535"), string::npos);
}

TEST_F(SmtpRelayTest, DeliveryResultReportsPermanentFailure) {
    server_.set_reject(true);
    smtp_relay::config cfg = relay_config();
    cfg.smarthost = "127.0.0.1";
    smtp_relay relay(cfg);

    const auto result = relay.deliver_with_result(make_test_message());
    EXPECT_EQ(result.status, smtp_relay::delivery_status::permfail);
    EXPECT_FALSE(result.succeeded());
    EXPECT_EQ(result.failed_recipients.size(), 4u);
    EXPECT_FALSE(result.error.empty());
}

TEST_F(SmtpRelayTest, DeliveryResultReportsPartialFailure) {
    mock_dns_server dns([](const byte_vector& query) -> byte_vector {
        const string name = question_name(query);
        const uint16_t type = question_type(query);
        if (type == 1) {
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.1");
            return response;
        }
        if (type == 15 && name == "ok.test") {
            byte_vector response = make_header(query, 0x8400, 1);
            add_mx_record(response, name.view(), 10, "mx.ok.test");
            return response;
        }
        return make_header(query, 0x8403, 0);
    });
    ASSERT_TRUE(dns.start());

    dns_resolver::config dns_config;
    dns_config.iterative = true;
    dns_config.root_servers = {"127.0.0.1"};
    dns_config.port = dns.port();
    dns_config.timeout = milliseconds(2000);
    dns_config.use_hosts = false;
    dns_resolver resolver;
    resolver.set_config(dns_config);

    smtp_relay::config cfg = relay_config();
    cfg.dns = &resolver;
    smtp_relay relay(cfg);

    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"a@bad.test", "b@ok.test"};
    message.subject = "partial result";
    message.body = "hello";
    const auto result = relay.deliver_with_result(message);
    EXPECT_EQ(result.status, smtp_relay::delivery_status::partial);
    ASSERT_EQ(result.failed_recipients.size(), 1u);
    EXPECT_EQ(result.failed_recipients[0], "a@bad.test");
    EXPECT_FALSE(result.error.empty());
    dns.stop();
}

TEST_F(SmtpRelayTest, RetryDueCreatesBounceAtMaxAttempts) {
    server_.set_reject(true);
    smtp_queue::config queue_cfg = queue_config();
    queue_cfg.max_attempts = 2;
    smtp_queue queue(queue_cfg);
    const string id = queue.enqueue(make_test_message());

    smtp_relay::config cfg = relay_config();
    cfg.smarthost = "127.0.0.1";
    cfg.queue = &queue;
    smtp_relay relay(cfg);

    EXPECT_EQ(relay.retry_due(0), 1u);
    auto entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].id, id);
    EXPECT_EQ(entries[0].attempts, 1u);

    EXPECT_EQ(relay.retry_due(0), 1u);
    entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_NE(entries[0].id, id);
    ASSERT_TRUE(entries[0].bounce.has_value());
    EXPECT_EQ(entries[0].bounce->status, 550);
    EXPECT_EQ(entries[0].bounce->original_from, "alice@example.com");
    EXPECT_EQ(entries[0].bounce->recipients.size(), 4u);
    ASSERT_EQ(entries[0].message.to.size(), 1u);
    EXPECT_EQ(entries[0].message.to[0], "alice@example.com");

    server_.set_reject(false);
    EXPECT_EQ(relay.retry_due(0), 1u);
    EXPECT_EQ(queue.size(), 0u);
    const auto captured = server_.messages();
    ASSERT_EQ(captured.size(), 1u);
    ASSERT_EQ(captured[0].recipients.size(), 1u);
    EXPECT_EQ(captured[0].recipients[0], "alice@example.com");
}

TEST_F(SmtpRelayTest, RetryDueBouncesExhaustedEntries) {
    smtp_queue::config queue_cfg = queue_config();
    queue_cfg.max_attempts = 1;
    smtp_queue queue(queue_cfg);
    const string id = queue.enqueue(make_test_message());
    EXPECT_TRUE(queue.mark_attempt(id, "550 rejected", system_clock::now()));

    smtp_relay::config cfg = relay_config();
    cfg.smarthost = "127.0.0.1";
    cfg.queue = &queue;
    smtp_relay relay(cfg);

    EXPECT_EQ(relay.retry_due(0), 1u);
    const auto entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    ASSERT_TRUE(entries[0].bounce.has_value());
    EXPECT_EQ(entries[0].bounce->status, 550);
}

TEST(SmtpRelayConfig, StoresDomainLimitAndLease) {
    smtp_relay::config cfg;
    cfg.hostname = "relay.test";
    cfg.max_per_domain = 2;
    cfg.retry_lease = milliseconds(1500);
    cfg.auth = auth_method::plain;
    cfg.username = "user";
    cfg.password = "pass";
    smtp_relay relay(cfg);
    EXPECT_EQ(relay.get_config().max_per_domain, 2u);
    EXPECT_EQ(relay.get_config().retry_lease.count(), 1500);
    EXPECT_EQ(relay.get_config().username, "user");
    EXPECT_EQ(relay.get_config().auth, auth_method::plain);

    cfg.retry_lease = milliseconds(0);
    EXPECT_THROW(smtp_relay{cfg}, value_exception);
    cfg.retry_lease = milliseconds(100);
    cfg.username.clear();
    EXPECT_THROW(smtp_relay{cfg}, value_exception);
}

TEST(SmtpRelayTls, ExternalContextAndCaOptions) {
    ssl_context context(ssl_method::tls_client);
    smtp_relay::config cfg;
    cfg.hostname = "relay.test";
    cfg.mode = tls_mode::starttls;
    cfg.tls_context = &context;
    cfg.verify_peer = false;
    smtp_relay relay(cfg);
    EXPECT_EQ(relay.get_config().tls_context, &context);

    cfg.tls_context = nullptr;
    smtp_relay internal(cfg);
    EXPECT_EQ(internal.get_config().tls_context, nullptr);

    cfg.ca_file = path(make_temp_path() + ".pem");
    EXPECT_THROW(smtp_relay{cfg}, ssl_exception);
}

TEST(SmtpRelayConfig, RejectsInvalidPortAndSupportsDefaultConstructor) {
    smtp_relay defaults;
    EXPECT_EQ(defaults.get_config().hostname, "localhost");
    EXPECT_EQ(defaults.get_config().max_hops, 5u);
    EXPECT_EQ(defaults.get_config().mode, tls_mode::none);

    smtp_relay::config cfg;
    cfg.hostname = "relay.test";
    cfg.port = ports{0};
    EXPECT_THROW(smtp_relay{cfg}, value_exception);
}

TEST_F(SmtpRelayTest, DeliveryResultEnvelopeAndHopValidation) {
    {
        smtp_relay::config cfg = relay_config();
        smtp_relay relay(cfg);
        const auto result = relay.deliver_with_result(make_test_message());
        EXPECT_EQ(result.status, smtp_relay::delivery_status::tempfail);
        EXPECT_NE(result.error.find("DNS resolver required for MX delivery"), string::npos);
        EXPECT_EQ(result.failed_recipients.size(), 4u);
    }
    {
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "127.0.0.1";
        smtp_relay relay(cfg);
        smtp_message message = make_test_message();
        message.from.clear();
        const auto no_sender = relay.deliver_with_result(message);
        EXPECT_EQ(no_sender.status, smtp_relay::delivery_status::permfail);
        EXPECT_EQ(no_sender.error, "empty envelope sender");
        EXPECT_EQ(no_sender.failed_recipients.size(), 4u);

        smtp_message no_recipients;
        no_recipients.from = "alice@example.com";
        no_recipients.subject = "empty";
        no_recipients.body = "body";
        const auto empty = relay.deliver_with_result(no_recipients);
        EXPECT_EQ(empty.status, smtp_relay::delivery_status::permfail);
        EXPECT_EQ(empty.error, "no recipients");
        EXPECT_TRUE(empty.failed_recipients.empty());

        smtp_message hop_message = make_test_message();
        hop_message.extra_headers["X-NeForce-Relay-Hops"] = "5";
        const auto hop = relay.deliver_with_result(hop_message);
        EXPECT_EQ(hop.status, smtp_relay::delivery_status::permfail);
        EXPECT_EQ(hop.error, "SMTP relay hop limit reached");
    }
    {
        dns_resolver resolver;
        smtp_relay::config cfg = relay_config();
        cfg.dns = &resolver;
        smtp_relay relay(cfg);
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"user@"};
        message.subject = "no domain";
        message.body = "body";
        const auto result = relay.deliver_with_result(message);
        EXPECT_EQ(result.status, smtp_relay::delivery_status::permfail);
        EXPECT_NE(result.error.find("recipient without domain"), string::npos);
        ASSERT_EQ(result.failed_recipients.size(), 1u);
        EXPECT_EQ(result.failed_recipients[0], "user@");
    }
    {
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "127.0.0.1";
        smtp_relay relay(cfg);
        smtp_message bad = make_test_message();
        bad.extra_headers["X-NeForce-Relay-Hops"] = "not-a-number";
        EXPECT_TRUE(relay.deliver(bad));
        smtp_message partial = make_test_message();
        partial.extra_headers["x-neforce-relay-hops"] = "3x";
        EXPECT_TRUE(relay.deliver(partial));
        smtp_message existing = make_test_message();
        existing.extra_headers["x-neforce-relay-hops"] = "1";
        EXPECT_TRUE(relay.deliver(existing));
        const auto captured = server_.messages();
        ASSERT_EQ(captured.size(), 3u);
        EXPECT_NE(captured[0].data.find("X-NeForce-Relay-Hops: 1"), string::npos);
        EXPECT_NE(captured[1].data.find("x-neforce-relay-hops: 1"), string::npos);
        EXPECT_NE(captured[2].data.find("x-neforce-relay-hops: 2"), string::npos);
    }
}

TEST_F(SmtpRelayTest, SmarthostResolutionFailures) {
    {
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "mail.host.test";
        smtp_relay relay(cfg);
        const auto result = relay.deliver_with_result(make_test_message());
        EXPECT_EQ(result.status, smtp_relay::delivery_status::tempfail);
        EXPECT_NE(result.error.find("DNS resolver required to resolve mail.host.test"), string::npos);
    }
    {
        mock_dns_server dns([](const byte_vector& query) -> byte_vector { return make_header(query, 0x8400, 1); });
        ASSERT_TRUE(dns.start());
        dns_resolver resolver;
        resolver.set_config(iterative_dns_config(dns.port()));
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "mail.host.test";
        cfg.dns = &resolver;
        smtp_relay relay(cfg);
        const auto result = relay.deliver_with_result(make_test_message());
        EXPECT_EQ(result.status, smtp_relay::delivery_status::tempfail);
        EXPECT_NE(result.error.find("DNS lookup failed for mail.host.test"), string::npos);
        dns.stop();
    }
    {
        mock_dns_server dns([](const byte_vector& query) -> byte_vector {
            const string name = question_name(query);
            const uint16_t type = question_type(query);
            if (type == 15 && name == "nomx.test") {
                byte_vector response = make_header(query, 0x8400, 1);
                add_mx_record(response, name.view(), 10, "mx.nomx.test");
                return response;
            }
            if (type == 1) {
                return make_header(query, 0x8400, 0);
            }
            return make_header(query, 0x8403, 0);
        });
        ASSERT_TRUE(dns.start());
        dns_resolver resolver;
        resolver.set_config(iterative_dns_config(dns.port()));
        smtp_relay::config cfg = relay_config();
        cfg.dns = &resolver;
        smtp_relay relay(cfg);
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"user@nomx.test"};
        message.subject = "no address";
        message.body = "body";
        const auto result = relay.deliver_with_result(message);
        EXPECT_EQ(result.status, smtp_relay::delivery_status::tempfail);
        EXPECT_NE(result.error.find("no address resolved for mx.nomx.test"), string::npos);
        dns.stop();
    }
}

TEST_F(SmtpRelayTest, MxGroupingPromotionAndMixedFailures) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "MX failure fallback test requires Linux loopback alias 127.0.0.2";
#endif
    mock_dns_server dns([](const byte_vector& query) -> byte_vector {
        const string name = question_name(query);
        const uint16_t type = question_type(query);
        if (type == 15 && (name == "ok.test" || name == "ok2.test")) {
            byte_vector response = make_header(query, 0x8400, 1);
            add_mx_record(response, name.view(), 10, ("mx." + name).view());
            return response;
        }
        if (type == 1 && (name == "mx.ok.test" || name == "mx.ok2.test")) {
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.1");
            return response;
        }
        if (type == 1 && (name == "down.test" || name == "fail.test")) {
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.2");
            return response;
        }
        if (type == 1 && name == "up.test") {
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.1");
            return response;
        }
        if (type == 15 && name == "tier.test") {
            byte_vector response = make_header(query, 0x8400, 2);
            add_mx_record(response, name.view(), 10, "down.test");
            add_mx_record(response, name.view(), 20, "up.test");
            return response;
        }
        if (type == 15 && name == "fail.test") {
            byte_vector response = make_header(query, 0x8400, 1);
            add_mx_record(response, name.view(), 10, "down.test");
            return response;
        }
        if (type == 15 && name == "nullmx.test") {
            byte_vector response = make_header(query, 0x8400, 1);
            add_mx_record(response, name.view(), 0, ".");
            return response;
        }
        return make_header(query, 0x8400, 0);
    });
    ASSERT_TRUE(dns.start());
    dns_resolver resolver;
    resolver.set_config(iterative_dns_config(dns.port()));
    {
        smtp_relay::config cfg = relay_config();
        cfg.dns = &resolver;
        cfg.max_per_domain = 1;
        smtp_relay relay(cfg);
        smtp_message message;
        message.from = "alice@example.com";
        message.cc = {"cc@ok.test"};
        message.bcc = {"bcc@ok2.test"};
        message.subject = "promote";
        message.body = "body";
        const auto result = relay.deliver_with_result(message);
        EXPECT_TRUE(result.succeeded());
        const auto captured = server_.messages();
        ASSERT_EQ(captured.size(), 2u);
        ASSERT_EQ(captured[0].recipients.size(), 1u);
        EXPECT_EQ(captured[0].recipients[0], "cc@ok.test");
        ASSERT_EQ(captured[1].recipients.size(), 1u);
        EXPECT_EQ(captured[1].recipients[0], "bcc@ok2.test");
    }
    {
        smtp_relay::config cfg = relay_config();
        cfg.dns = &resolver;
        smtp_relay relay(cfg);
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"a@bad1.test"};
        message.cc = {"b@bad2.test"};
        message.bcc = {"c@bad3.test"};
        message.subject = "all fail";
        message.body = "body";
        const auto result = relay.deliver_with_result(message);
        EXPECT_EQ(result.status, smtp_relay::delivery_status::permfail);
        EXPECT_NE(result.error.find("no MX record for bad1.test"), string::npos);
        EXPECT_NE(result.error.find("; no MX record for bad2.test"), string::npos);
        EXPECT_NE(result.error.find("; no MX record for bad3.test"), string::npos);
        EXPECT_EQ(result.failed_recipients.size(), 3u);
        EXPECT_EQ(result.failed_recipients[0], "a@bad1.test");
        EXPECT_EQ(result.failed_recipients[1], "b@bad2.test");
        EXPECT_EQ(result.failed_recipients[2], "c@bad3.test");
    }
    {
        smtp_relay::config cfg = relay_config();
        cfg.dns = &resolver;
        cfg.timeout = milliseconds(1000);
        smtp_relay relay(cfg);
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"user@tier.test"};
        message.subject = "tier fallback";
        message.body = "body";
        const auto result = relay.deliver_with_result(message);
        EXPECT_TRUE(result.succeeded());
        const auto captured = server_.messages();
        ASSERT_GE(captured.size(), 1u);
        EXPECT_EQ(captured.back().recipients[0], "user@tier.test");

        smtp_message failing;
        failing.from = "alice@example.com";
        failing.to = {"user@fail.test"};
        failing.subject = "all mx fail";
        failing.body = "body";
        const auto failed_result = relay.deliver_with_result(failing);
        EXPECT_EQ(failed_result.status, smtp_relay::delivery_status::tempfail);
        EXPECT_NE(failed_result.error.find("MX delivery failed for fail.test"), string::npos);
        ASSERT_EQ(failed_result.failed_recipients.size(), 1u);
        EXPECT_EQ(failed_result.failed_recipients[0], "user@fail.test");

        smtp_message null_mx;
        null_mx.from = "alice@example.com";
        null_mx.to = {"user@nullmx.test"};
        null_mx.subject = "null mx";
        null_mx.body = "body";
        const auto null_result = relay.deliver_with_result(null_mx);
        EXPECT_EQ(null_result.status, smtp_relay::delivery_status::permfail);
        EXPECT_NE(null_result.error.find("no MX record for nullmx.test"), string::npos);
    }
    {
        mock_dns_server broken([](const byte_vector& query) -> byte_vector {
            if (question_type(query) == 15) {
                return make_header(query, 0x8400, 1);
            }
            return make_header(query, 0x8403, 0);
        });
        ASSERT_TRUE(broken.start());
        dns_resolver broken_resolver;
        broken_resolver.set_config(iterative_dns_config(broken.port()));
        smtp_relay::config cfg = relay_config();
        cfg.dns = &broken_resolver;
        smtp_relay relay(cfg);
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"user@broken.test"};
        message.subject = "broken dns";
        message.body = "body";
        const auto result = relay.deliver_with_result(message);
        EXPECT_NE(result.error.find("MX lookup failed for broken.test"), string::npos);
        broken.stop();
    }
    dns.stop();
}

TEST_F(SmtpRelayTest, MtaStsPolicyEnforcement) {
    mock_dns_server dns([](const byte_vector& query) -> byte_vector {
        const string name = question_name(query);
        const uint16_t type = question_type(query);
        if (type == 15) {
            byte_vector response = make_header(query, 0x8400, 1);
            add_mx_record(response, name.view(), 10, ("mx." + name).view());
            return response;
        }
        if (type == 1) {
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.1");
            return response;
        }
        return make_header(query, 0x8403, 0);
    });
    ASSERT_TRUE(dns.start());
    dns_resolver resolver;
    resolver.set_config(iterative_dns_config(dns.port()));
    bool txt_available = true;
    string policy_mode = "enforce";
    string policy_mx = "mx.example.test";
    mta_sts_resolver sts(
            resolver,
            [&](string_view) {
                if (!txt_available) {
                    return vector<string>{};
                }
                return vector<string>{"v=STSv1; id=1"};
            },
            [&](string_view) {
                mta_sts_http_response response;
                response.status_code = 200;
                response.body =
                        "version: STSv1\r\nmode: " + policy_mode + "\r\nmx: " + policy_mx + "\r\nmax_age: 86400\r\n";
                return response;
            });

    auto make_message = [](const string& domain) {
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"user@" + domain};
        message.subject = "sts";
        message.body = "body";
        return message;
    };
    {
        smtp_relay::config cfg = relay_config();
        cfg.dns = &resolver;
        cfg.mta_sts = &sts;
        cfg.timeout = milliseconds(2000);
        smtp_relay relay(cfg);
        sts.clear_cache();
        txt_available = true;
        policy_mode = "enforce";
        policy_mx = "mx.enforce.test";
        const auto allowed = relay.deliver_with_result(make_message("enforce.test"));
        EXPECT_TRUE(allowed.succeeded());

        sts.clear_cache();
        policy_mode = "enforce";
        policy_mx = "mx.allowed.test";
        const auto blocked = relay.deliver_with_result(make_message("blocked.test"));
        EXPECT_EQ(blocked.status, smtp_relay::delivery_status::tempfail);
        EXPECT_NE(blocked.error.find("MTA-STS policy permits no MX for blocked.test"), string::npos);

        sts.clear_cache();
        policy_mode = "testing";
        policy_mx = "mx.unrelated.test";
        const auto testing = relay.deliver_with_result(make_message("testing.test"));
        EXPECT_TRUE(testing.succeeded());

        sts.clear_cache();
        txt_available = false;
        const auto optional = relay.deliver_with_result(make_message("optional.test"));
        EXPECT_TRUE(optional.succeeded());
    }
    {
        smtp_relay::config cfg = relay_config();
        cfg.dns = &resolver;
        cfg.mta_sts = &sts;
        cfg.require_mta_sts = true;
        smtp_relay relay(cfg);
        sts.clear_cache();
        txt_available = false;
        const auto result = relay.deliver_with_result(make_message("required.test"));
        EXPECT_FALSE(result.succeeded());
        EXPECT_NE(result.error.find("MTA-STS policy unavailable for required.test"), string::npos);
    }
    dns.stop();
}

TEST_F(SmtpRelayTest, RetryFallbackBouncesAndDisconnectHandling) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "retry fallback test requires Linux loopback aliases 127.0.0.2 and 127.0.0.3";
#endif
    const auto retry_queue_config = [this](const char* name) {
        smtp_queue::config cfg = queue_config();
        cfg.directory = directory_ / name;
        return cfg;
    };
    {
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "127.0.0.1";
        smtp_relay relay(cfg);
        EXPECT_EQ(relay.retry_once(), 0u);
        EXPECT_EQ(relay.retry_due(0), 0u);
    }
    {
        smtp_queue queue(retry_queue_config("retry-success"));
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "127.0.0.1";
        cfg.queue = &queue;
        cfg.timeout = milliseconds(1000);
        smtp_relay relay(cfg);
        EXPECT_FALSE(queue.enqueue(make_test_message(), "127.0.0.2").empty());
        EXPECT_EQ(relay.retry_once(), 1u);
        EXPECT_EQ(queue.size(), 0u);
        ASSERT_EQ(server_.messages().size(), 1u);
    }
    {
        smtp_queue queue(retry_queue_config("retry-fallback"));
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "127.0.0.3";
        cfg.queue = &queue;
        cfg.timeout = milliseconds(1000);
        smtp_relay relay(cfg);
        EXPECT_FALSE(queue.enqueue(make_test_message(), "127.0.0.2").empty());
        EXPECT_EQ(relay.retry_once(), 1u);
        ASSERT_EQ(queue.size(), 1u);
        auto entries = queue.list();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_NE(entries[0].last_error.find("; smarthost fallback failed: "), string::npos);
    }
    {
        smtp_queue queue(retry_queue_config("retry-both-fail"));
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "127.0.0.2";
        cfg.queue = &queue;
        cfg.timeout = milliseconds(1000);
        smtp_relay relay(cfg);
        EXPECT_FALSE(queue.enqueue(make_test_message(), "127.0.0.2").empty());
        EXPECT_EQ(relay.retry_once(), 1u);
        auto entries = queue.list();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries[0].last_error.find("smarthost fallback failed"), string::npos);
    }
    {
        smtp_queue queue(retry_queue_config("retry-hops"));
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "127.0.0.1";
        cfg.max_hops = 3;
        cfg.queue = &queue;
        cfg.timeout = milliseconds(1000);
        smtp_relay relay(cfg);
        smtp_message message = make_test_message();
        message.extra_headers["X-NeForce-Relay-Hops"] = "2";
        EXPECT_FALSE(queue.enqueue(message, "127.0.0.2").empty());
        EXPECT_EQ(relay.retry_once(), 1u);
        auto entries = queue.list();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries[0].last_error.find("smarthost fallback failed"), string::npos);
    }
    {
        smtp_queue::config queue_cfg = retry_queue_config("retry-bounce");
        queue_cfg.max_attempts = 1;
        smtp_queue queue(queue_cfg);
        const string id = queue.enqueue(make_test_message());
        const string long_error = "550 " + string(1500, 'x');
        EXPECT_TRUE(queue.mark_attempt(id, long_error, system_clock::now()));
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "127.0.0.1";
        cfg.queue = &queue;
        smtp_relay relay(cfg);
        EXPECT_EQ(relay.retry_due(0), 1u);
        const auto entries = queue.list();
        ASSERT_EQ(entries.size(), 1u);
        ASSERT_TRUE(entries[0].bounce.has_value());
        EXPECT_EQ(entries[0].bounce->reason.size(), static_cast<size_t>(1024));
        EXPECT_EQ(entries[0].bounce->status, 550);
    }
    {
        server_.set_drop_quit(true);
        smtp_relay::config cfg = relay_config();
        cfg.smarthost = "127.0.0.1";
        smtp_relay relay(cfg);
        const size_t messages_before = server_.messages().size();
        EXPECT_TRUE(relay.deliver(make_test_message()));
        EXPECT_EQ(server_.messages().size(), messages_before + 1u);
        server_.set_drop_quit(false);
    }
}

TEST_F(SmtpRelayTest, DomainConcurrencyLimitAndRelease) {
    server_.set_hold(true);
    mock_dns_server dns([](const byte_vector& query) -> byte_vector {
        const string name = question_name(query);
        const uint16_t type = question_type(query);
        if (type == 15 && name == "same.test") {
            byte_vector response = make_header(query, 0x8400, 1);
            add_mx_record(response, name.view(), 10, "mx.same.test");
            return response;
        }
        if (type == 1 && name == "mx.same.test") {
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.1");
            return response;
        }
        return make_header(query, 0x8403, 0);
    });
    ASSERT_TRUE(dns.start());
    dns_resolver resolver;
    resolver.set_config(iterative_dns_config(dns.port()));
    smtp_relay::config cfg = relay_config();
    cfg.dns = &resolver;
    cfg.max_per_domain = 1;
    cfg.timeout = milliseconds(3000);
    smtp_relay relay(cfg);
    smtp_message message;
    message.from = "alice@example.com";
    message.to = {"user@same.test"};
    message.subject = "concurrent";
    message.body = "body";
    atomic<bool> first_result{false};
    thread worker([&] { first_result.store(relay.deliver(message)); });
    const auto deadline = steady_clock::now() + seconds(3);
    while (server_.active_handlers() == 0 && steady_clock::now() < deadline) {
        this_thread::sleep_for(milliseconds(1));
    }
    const bool handler_started = server_.active_handlers() > 0;
    const auto second = relay.deliver_with_result(message);
    server_.set_hold(false);
    worker.join();
    EXPECT_TRUE(handler_started);
    EXPECT_FALSE(second.succeeded());
    EXPECT_NE(second.error.find("domain concurrency limit reached for same.test"), string::npos);
    EXPECT_EQ(second.failed_recipients.size(), 1u);
    EXPECT_TRUE(first_result.load());
    EXPECT_EQ(server_.messages().size(), 1u);
    dns.stop();
}

TEST_F(SmtpRelayTest, ClientConnectsThroughDnsWithAddressFallback) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "address fallback test requires Linux loopback alias 127.0.0.2";
#endif
    mock_dns_server dns([](const byte_vector& query) -> byte_vector {
        const string name = question_name(query);
        const uint16_t type = question_type(query);
        if (type == 1 && name == "client.test") {
            byte_vector response = make_header(query, 0x8400, 2);
            add_a_record(response, name.view(), "127.0.0.2");
            add_a_record(response, name.view(), "127.0.0.1");
            return response;
        }
        if (type == 1 && name == "unreachable.test") {
            byte_vector response = make_header(query, 0x8400, 1);
            add_a_record(response, name.view(), "127.0.0.2");
            return response;
        }
        return make_header(query, 0x8400, 0);
    });
    ASSERT_TRUE(dns.start());
    dns_resolver resolver;
    resolver.set_config(iterative_dns_config(dns.port()));
    smtp_client client;
    EXPECT_NO_THROW(client.connect("client.test", server_.port(), "client.test", tls_mode::none, &resolver));
    EXPECT_TRUE(client.is_connected());
    client.disconnect();
    EXPECT_THROW(client.connect("empty.test", server_.port(), "client.test", tls_mode::none, &resolver),
                 smtp_exception);
    EXPECT_THROW(client.connect("unreachable.test", server_.port(), "client.test", tls_mode::none, &resolver),
                 socket_exception);
    dns.stop();
}
