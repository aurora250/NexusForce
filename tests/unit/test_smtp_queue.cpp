#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/memory/memory_view.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/smtp/smtp_queue.hpp>
#include <NeForce/network/smtp/smtp_relay.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_exception.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <ws2tcpip.h>
#else
#    include <arpa/inet.h>
#endif
using namespace neforce;
using namespace neforce::dns;
using namespace neforce::smtp;

namespace {
    string make_temp_path() {
        static atomic<uint64_t> sequence{0};
        string result = filesystem::temp_directory().str();
        result += path::preferred_separator;
        result += "nexusforce-smtp-test-";
        result += to_string(static_cast<int64_t>(system_clock::now().since_epoch().count()));
        result += "-";
        result += to_string(static_cast<int64_t>(++sequence));
        return result;
    }

    smtp_message make_test_message() {
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.org", "carol@example.net"};
        message.cc = {"dave@example.org"};
        message.bcc = {"eve@example.net"};
        message.subject = "Hello from NeForce";
        message.body = "line one\r\nline two\n\n.dot line\r\n.\r\nend";
        message.is_html = true;
        message.extra_headers["X-Custom"] = "value%with\ttab";
        message.extra_headers["X-Newline"] = "line1\nline2";
        return message;
    }

    void put_u16(byte_vector& out, const uint16_t value) {
        const uint16_t encoded = endian::host_to_network(value);
        out.insert(out.end(), reinterpret_cast<const byte_t*>(&encoded), reinterpret_cast<const byte_t*>(&encoded) + 2);
    }

    void put_u32(byte_vector& out, const uint32_t value) {
        const uint32_t encoded = endian::host_to_network(value);
        out.insert(out.end(), reinterpret_cast<const byte_t*>(&encoded), reinterpret_cast<const byte_t*>(&encoded) + 4);
    }

    uint16_t read_u16(const byte_vector& data, const size_t offset) {
        return static_cast<uint16_t>((static_cast<uint16_t>(data[offset]) << 8) | data[offset + 1]);
    }

    byte_vector encode_name(const string_view name) {
        byte_vector encoded;
        string value(name);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        if (value.empty()) {
            encoded.push_back(0);
            return encoded;
        }
        size_t start = 0;
        while (start < value.size()) {
            const size_t dot = value.find('.', start);
            const size_t end = dot == string::npos ? value.size() : dot;
            encoded.push_back(static_cast<byte_t>(end - start));
            encoded.insert(encoded.end(), value.begin() + static_cast<ptrdiff_t>(start),
                           value.begin() + static_cast<ptrdiff_t>(end));
            if (dot == string::npos) {
                break;
            }
            start = dot + 1;
        }
        encoded.push_back(0);
        return encoded;
    }

    size_t question_end(const byte_vector& query) {
        size_t offset = 12;
        while (offset < query.size() && query[offset] != 0) {
            offset += static_cast<size_t>(query[offset]) + 1;
        }
        return offset + 1 + 4;
    }

    string question_name(const byte_vector& query) {
        string name;
        size_t offset = 12;
        while (offset < query.size() && query[offset] != 0) {
            const size_t length = query[offset];
            if (!name.empty()) {
                name += '.';
            }
            name.append(reinterpret_cast<const char*>(&query[offset + 1]), length);
            offset += length + 1;
        }
        for (char& ch: name) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        return name;
    }

    uint16_t question_type(const byte_vector& query) { return read_u16(query, question_end(query) - 4); }

    byte_vector make_header(const byte_vector& query, const uint16_t flags, const uint16_t ancount) {
        byte_vector message;
        put_u16(message, read_u16(query, 0));
        put_u16(message, static_cast<uint16_t>(flags | (read_u16(query, 2) & 0x0100)));
        put_u16(message, 1);
        put_u16(message, ancount);
        put_u16(message, 0);
        put_u16(message, 0);
        const size_t end = question_end(query);
        message.insert(message.end(), query.begin() + 12, query.begin() + static_cast<ptrdiff_t>(end));
        return message;
    }

    void add_a_record(byte_vector& message, const string_view owner, const string_view address) {
        const auto encoded = encode_name(owner);
        message.insert(message.end(), encoded.begin(), encoded.end());
        put_u16(message, 1);
        put_u16(message, 1);
        put_u32(message, 60);
        put_u16(message, 4);
        byte_t bytes[4]{};
        static_cast<void>(::inet_pton(AF_INET, string(address).data(), bytes));
        message.insert(message.end(), bytes, bytes + 4);
    }

    void add_mx_record(byte_vector& message, const string_view owner, const uint16_t preference,
                       const string_view exchange) {
        const auto encoded = encode_name(owner);
        message.insert(message.end(), encoded.begin(), encoded.end());
        put_u16(message, 15);
        put_u16(message, 1);
        put_u32(message, 60);
        const auto exchange_encoded = encode_name(exchange);
        put_u16(message, static_cast<uint16_t>(2 + exchange_encoded.size()));
        put_u16(message, preference);
        message.insert(message.end(), exchange_encoded.begin(), exchange_encoded.end());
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
                    send_line(socket, "221 bye\r\n");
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
        mutable mutex mutex_;
        vector<captured_message> messages_;
        vector<string> auth_commands_;
    };

    class SmtpQueueTest : public ::testing::Test {
    protected:
        void SetUp() override {
            directory_ = path(make_temp_path());
            ignore = filesystem::remove_all(directory_);
        }

        void TearDown() override { ignore = filesystem::remove_all(directory_); }

        smtp_queue::config queue_config() const {
            smtp_queue::config cfg;
            cfg.directory = directory_;
            cfg.retry_interval = seconds(0);
            return cfg;
        }

        path directory_;
    };
} // namespace

TEST_F(SmtpQueueTest, EnqueueListLoadRoundTrip) {
    smtp_queue queue(queue_config());
    smtp_message message = make_test_message();
    message.smtp_utf8 = true;
    message.dsn_return_full = true;
    message.dsn_envid = "env-123";
    message.dsn_notify = "FAILURE,DELAY";
    message.raw_content = "From: sender@example.org\r\nContent-Type: multipart/mixed; boundary=b\r\n\r\n--b--\r\n";
    const string id = queue.enqueue(message, "relay.example.org");
    ASSERT_FALSE(id.empty());
    EXPECT_EQ(queue.size(), 1u);

    auto entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].id, id);
    EXPECT_EQ(entries[0].next_hop, "relay.example.org");
    EXPECT_EQ(entries[0].attempts, 0u);
    EXPECT_EQ(entries[0].message.from, message.from);
    ASSERT_EQ(entries[0].message.to.size(), 2u);
    EXPECT_EQ(entries[0].message.to[0], "bob@example.org");
    EXPECT_EQ(entries[0].message.to[1], "carol@example.net");
    ASSERT_EQ(entries[0].message.cc.size(), 1u);
    EXPECT_EQ(entries[0].message.cc[0], "dave@example.org");
    ASSERT_EQ(entries[0].message.bcc.size(), 1u);
    EXPECT_EQ(entries[0].message.bcc[0], "eve@example.net");
    EXPECT_EQ(entries[0].message.subject, message.subject);
    EXPECT_EQ(entries[0].message.body, message.body);
    EXPECT_TRUE(entries[0].message.is_html);
    EXPECT_EQ(entries[0].message.extra_headers["X-Custom"], "value%with\ttab");
    EXPECT_EQ(entries[0].message.extra_headers["X-Newline"], "line1\nline2");
    EXPECT_TRUE(entries[0].message.smtp_utf8);
    EXPECT_TRUE(entries[0].message.dsn_return_full);
    EXPECT_FALSE(entries[0].message.dsn_return_headers);
    EXPECT_EQ(entries[0].message.dsn_envid, "env-123");
    EXPECT_EQ(entries[0].message.dsn_notify, "FAILURE,DELAY");
    EXPECT_EQ(entries[0].message.raw_content, message.raw_content);

    auto loaded = queue.load(id);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->message.body, message.body);
    EXPECT_EQ(loaded->message.extra_headers["X-Newline"], "line1\nline2");
}

TEST_F(SmtpQueueTest, MarkAttemptUpdatesMetadata) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message());
    const auto next_retry = system_clock::now() + seconds(120);
    EXPECT_TRUE(queue.mark_attempt(id, "550 rejected", next_retry));

    auto loaded = queue.load(id);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->attempts, 1u);
    EXPECT_EQ(loaded->last_error, "550 rejected");
    EXPECT_EQ(system_clock::to_seconds(loaded->next_retry).count(), system_clock::to_seconds(next_retry).count());
    EXPECT_FALSE(queue.mark_attempt("missing-entry", "error", next_retry));
}

TEST_F(SmtpQueueTest, RemoveAndUpdateEntries) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message(), "", "custom-entry");
    EXPECT_EQ(id, "custom-entry");

    auto loaded = queue.load(id);
    ASSERT_TRUE(loaded.has_value());
    smtp_queue::entry updated = *loaded;
    updated.message.subject = "updated subject";
    updated.attempts = 3;
    EXPECT_TRUE(queue.update(updated));

    loaded = queue.load(id);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->message.subject, "updated subject");
    EXPECT_EQ(loaded->attempts, 3u);

    EXPECT_TRUE(queue.remove(id));
    EXPECT_FALSE(queue.remove(id));
    EXPECT_FALSE(queue.load(id).has_value());
    EXPECT_EQ(queue.size(), 0u);
}

TEST_F(SmtpQueueTest, EntriesSurviveReopen) {
    string id;
    {
        smtp_queue queue(queue_config());
        id = queue.enqueue(make_test_message());
    }
    {
        smtp_queue reopened(queue_config());
        const auto entries = reopened.list();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries[0].id, id);
        auto loaded = reopened.load(id);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(loaded->message.subject, "Hello from NeForce");
    }
}

TEST_F(SmtpQueueTest, DamagedFilesAreSkippedAndReported) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message());
    const path broken = directory_ / "broken.msg";
    ASSERT_TRUE(filesystem::create_and_write(broken, "garbage without a separator"));

    vector<smtp_queue::damage> damaged;
    const auto entries = queue.list(&damaged);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].id, id);
    ASSERT_EQ(damaged.size(), 1u);
    EXPECT_NE(damaged[0].file.find("broken.msg"), string::npos);
    EXPECT_EQ(queue.size(), 1u);
}

TEST_F(SmtpQueueTest, RejectsInvalidIdAndOversizedMessage) {
    smtp_queue queue(queue_config());
    EXPECT_THROW(queue.enqueue(make_test_message(), "", "../escape"), value_exception);
    EXPECT_THROW(static_cast<void>(queue.load("../escape")), value_exception);

    smtp_queue::config cfg = queue_config();
    cfg.max_message_size = 32_B;
    smtp_queue limited(cfg);
    EXPECT_THROW(limited.enqueue(make_test_message()), value_exception);
}

TEST_F(SmtpQueueTest, UnconfiguredQueueRejectsOperations) {
    smtp_queue queue;
    EXPECT_THROW(queue.enqueue(make_test_message()), value_exception);
    EXPECT_THROW(static_cast<void>(queue.list()), value_exception);
}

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

TEST_F(SmtpQueueTest, DueReturnsEntriesInRetryOrder) {
    smtp_queue queue(queue_config());
    const string first = queue.enqueue(make_test_message(), "", "due-a");
    const string second = queue.enqueue(make_test_message(), "", "due-b");
    const string third = queue.enqueue(make_test_message(), "", "due-c");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.mark_attempt(second, "retry later", now + seconds(5)));
    EXPECT_TRUE(queue.mark_attempt(first, "retry now", now));
    EXPECT_TRUE(queue.mark_attempt(third, "retry much later", now + seconds(600)));

    const auto entries = queue.due(now, 0);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].id, first);

    const auto later = queue.due(now + seconds(10), 0);
    ASSERT_EQ(later.size(), 2u);
    EXPECT_EQ(later[0].id, first);
    EXPECT_EQ(later[1].id, second);

    const auto limited = queue.due(now + seconds(10), 1);
    ASSERT_EQ(limited.size(), 1u);
    EXPECT_EQ(limited[0].id, first);

    EXPECT_EQ(queue.due(now + seconds(1), 0).size(), 1u);
    EXPECT_EQ(queue.due(now + seconds(600), 0).size(), 3u);
}

TEST_F(SmtpQueueTest, DueSkipsEntriesUnderLease) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message(), "", "leased-due");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.due(now, 0).size() == 1u);
    EXPECT_TRUE(queue.claim(id, seconds(30), now));
    EXPECT_TRUE(queue.due(now, 0).empty());
    EXPECT_EQ(queue.due(now + seconds(31), 0).size(), 1u);
    EXPECT_FALSE(queue.release(id));
}

TEST_F(SmtpQueueTest, ClaimAndReleaseAreExclusive) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message(), "", "claimed-entry");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.claim(id, seconds(30), now));
    EXPECT_FALSE(queue.claim(id, seconds(30), now));
    EXPECT_TRUE(queue.release(id));
    EXPECT_TRUE(queue.claim(id, seconds(30), now));
    EXPECT_TRUE(queue.release(id));
    EXPECT_FALSE(queue.release(id));
    EXPECT_FALSE(queue.claim("missing-entry", seconds(30), now));
}

TEST_F(SmtpQueueTest, ClaimLeaseExpires) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message(), "", "expiring-entry");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.claim(id, seconds(10), now));
    EXPECT_FALSE(queue.claim(id, seconds(10), now + seconds(5)));
    EXPECT_TRUE(queue.claim(id, seconds(10), now + seconds(11)));
    EXPECT_TRUE(queue.release(id));
}

TEST_F(SmtpQueueTest, ConcurrentClaimsAreExclusive) {
    smtp_queue setup(queue_config());
    const string id = setup.enqueue(make_test_message(), "", "contended-entry");
    const auto now = system_clock::now();
    atomic<int> wins{0};
    vector<thread> workers;
    for (int index = 0; index < 8; ++index) {
        workers.emplace_back([this, &wins, &id, now] {
            smtp_queue queue(queue_config());
            if (queue.claim(id, seconds(60), now)) {
                ++wins;
            }
        });
    }
    for (auto& worker: workers) {
        worker.join();
    }
    EXPECT_EQ(wins.load(), 1);
}

TEST_F(SmtpQueueTest, BounceEntryRoundTripsAcrossReopen) {
    const smtp_message original = make_test_message();
    string id;
    {
        smtp_queue queue(queue_config());
        id = queue.enqueue_bounce(original, "550 mailbox unavailable", 550);
        ASSERT_FALSE(id.empty());
        const auto entries = queue.list();
        ASSERT_EQ(entries.size(), 1u);
        ASSERT_TRUE(entries[0].bounce.has_value());
        EXPECT_EQ(entries[0].bounce->original_from, original.from);
        ASSERT_EQ(entries[0].bounce->recipients.size(), 4u);
        EXPECT_EQ(entries[0].bounce->status, 550);
        EXPECT_EQ(entries[0].bounce->reason, "550 mailbox unavailable");
        ASSERT_EQ(entries[0].message.to.size(), 1u);
        EXPECT_EQ(entries[0].message.to[0], original.from);
        EXPECT_NE(entries[0].message.subject.find("Delivery Status"), string::npos);
    }

    smtp_queue reopened(queue_config());
    const auto loaded = reopened.load(id);
    ASSERT_TRUE(loaded.has_value());
    ASSERT_TRUE(loaded->bounce.has_value());
    EXPECT_EQ(loaded->bounce->original_from, original.from);
    ASSERT_EQ(loaded->bounce->recipients.size(), 4u);
    EXPECT_EQ(loaded->bounce->status, 550);
    EXPECT_EQ(loaded->message.to[0], original.from);

    smtp_message anonymous = make_test_message();
    anonymous.from.clear();
    EXPECT_TRUE(reopened.enqueue_bounce(anonymous, "no sender", 550).empty());
}

TEST_F(SmtpQueueTest, StatisticsAggregateQueueState) {
    smtp_queue queue(queue_config());
    const string first = queue.enqueue(make_test_message(), "", "stats-a");
    ignore = queue.enqueue(make_test_message(), "", "stats-b");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.mark_attempt(first, "451 temporary", now));

    auto snapshot = queue.stats();
    EXPECT_EQ(snapshot.pending, 2u);
    EXPECT_EQ(snapshot.attempts, 1u);
    EXPECT_EQ(snapshot.failures, 1u);
    EXPECT_EQ(snapshot.last_error, "451 temporary");

    EXPECT_TRUE(queue.mark_attempt("stats-b", "550 permanent", now));
    snapshot = queue.stats();
    EXPECT_EQ(snapshot.pending, 2u);
    EXPECT_EQ(snapshot.attempts, 2u);
    EXPECT_EQ(snapshot.failures, 2u);
    EXPECT_EQ(snapshot.last_error, "550 permanent");
}

TEST_F(SmtpQueueTest, RejectsInvalidLease) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message());
    EXPECT_THROW(static_cast<void>(queue.claim(id, milliseconds(0))), value_exception);
    EXPECT_THROW(static_cast<void>(queue.claim(id, milliseconds(-1))), value_exception);
    EXPECT_FALSE(queue.release("missing-entry"));
}

TEST_F(SmtpQueueTest, LegacySpoolFileStillLoads) {
    string legacy = "NEFORCE-SMTP-SPOOL 1\n";
    legacy += "id=legacy-entry\n";
    legacy += "next_hop=\n";
    legacy += "attempts=2\n";
    legacy += "created=1700000000\n";
    legacy += "next_retry=1700000100\n";
    legacy += "last_error=451 try later\n";
    legacy += "from=alice@example.com\n";
    legacy += "to=bob@example.org\n";
    legacy += "subject=legacy\n";
    legacy += "is_html=0\n";
    legacy += "smtp_utf8=0\n";
    legacy += "dsn_full=0\n";
    legacy += "dsn_headers=0\n";
    legacy += "dsn_envid=\n";
    legacy += "dsn_notify=\n";
    legacy += "body_length=5\n";
    legacy += "\nhello";
    ASSERT_TRUE(filesystem::create_and_write(directory_ / "legacy-entry.msg", legacy));

    smtp_queue queue(queue_config());
    const auto entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].id, "legacy-entry");
    EXPECT_EQ(entries[0].attempts, 2u);
    EXPECT_EQ(entries[0].last_error, "451 try later");
    EXPECT_EQ(entries[0].message.body, "hello");
    EXPECT_FALSE(entries[0].bounce.has_value());
    EXPECT_EQ(system_clock::to_seconds(entries[0].next_retry).count(), 1700000100);

    const auto loaded = queue.load("legacy-entry");
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->message.from, "alice@example.com");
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
