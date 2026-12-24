#include <NeForce/core/async/coroutine/task.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
#include <NeForce/network/smtp/smtp_mime.hpp>
#include <NeForce/network/smtp/smtp_security.hpp>
#include <NeForce/network/smtp/smtp_server.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <helper/async.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::smtp;

namespace {
    string python_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "python";
#else
        return "python3";
#endif
    }

    ports allocate_port() {
        tcp_acceptor probe;
        probe.open(ip_address::loopback(ports(0u)), 1);
        const ports port = probe.local_endpoint()->port();
        probe.close();
        return port;
    }

    bool wait_ready(const path& file, const process& child, const int timeout_ms = 5000) {
        const auto deadline = steady_clock::now() + milliseconds(timeout_ms);
        while (steady_clock::now() < deadline) {
            if (file.exists()) {
                return true;
            }
            if (!child.is_running()) {
                return false;
            }
            this_thread::sleep_for(milliseconds(50));
        }
        return false;
    }

    class SmtpServerTest : public ::testing::Test {
    protected:
        void SetUp() override {
            server_ = make_unique<smtp_server>(ports(0), ctx_, 2);
            smtp_server::config cfg;
            cfg.session.hostname = "nexus.test";
            cfg.session.allow_plaintext_auth = true;
            cfg.session.timeout = milliseconds(5000);
            ASSERT_TRUE(server_->set_config(cfg));
            server_->set_authenticator([](const string_view user, const string_view password) {
                return user == "user" && password == "pass";
            });
            server_->set_exception_handler([this](const exception& e) {
                lock<mutex> lk(mutex_);
                error_ = e.what();
            });
            server_->set_message_handler([this](const smtp_transaction& transaction) {
                lock<mutex> lk(mutex_);
                last_ = transaction;
                ++messages_;
            });
            ASSERT_TRUE(server_->start());
            port_ = server_->port();
        }

        void TearDown() override {
            if (server_) {
                server_->stop();
            }
        }

        smtp_transaction last_message() {
            lock<mutex> lk(mutex_);
            return last_;
        }

        int message_count() {
            lock<mutex> lk(mutex_);
            return messages_;
        }

        reactor ctx_;
        unique_ptr<smtp_server> server_;
        ports port_{};
        mutex mutex_;
        smtp_transaction last_;
        int messages_{0};
        string error_;
    };
} // namespace

TEST_F(SmtpServerTest, ClientSendsMessageThroughServer) {
    try {
        smtp_client client;
        client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);

        smtp_message message;
        message.from = "sender@example.com";
        message.to = {"to@example.com"};
        message.subject = "hello";
        message.body = "body";
        client.send(message);
        client.disconnect();
    } catch (const exception& e) {
        FAIL() << "client error: " << e.what() << " server error: " << error_.data();
    } catch (...) {
        FAIL() << "unknown error; server error: " << error_.data();
    }

    const auto received = last_message();
    EXPECT_EQ(received.from, "sender@example.com");
    ASSERT_EQ(received.recipients.size(), 1U);
    EXPECT_EQ(received.recipients[0], "to@example.com");
    EXPECT_TRUE(received.data.starts_with("Received:"));
    EXPECT_TRUE(received.data.contains("Subject: hello"));
    EXPECT_TRUE(received.data.contains("body"));
}

TEST_F(SmtpServerTest, RequiresAuthenticationWhenConfigured) {
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.require_auth = true;
    cfg.session.allow_plaintext_auth = true;
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    ASSERT_TRUE(server_->set_config(cfg));
    server_->set_authenticator(
            [](const string_view user, const string_view password) { return user == "user" && password == "pass"; });
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    smtp_message message;
    message.from = "sender@example.com";
    message.to = {"to@example.com"};
    EXPECT_THROW(client.send(message), smtp_exception);
    client.authenticate("user", "pass", auth_method::plain);
    client.send(message);
    client.disconnect();
    EXPECT_EQ(last_message().from, "sender@example.com");
}

TEST_F(SmtpServerTest, StartTlsAndImplicitTls) {
    if (!path(server_cert).exists() || !path(server_key).exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }
    ssl_context server_tls(ssl_method::tls_server);
    ASSERT_TRUE(server_tls.load_certificate(server_cert, server_key));
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    ASSERT_TRUE(server_->set_config(cfg));
    ASSERT_TRUE(server_->set_tls_context(move(server_tls)));
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    ssl_context client_tls(ssl_method::tls_client);
    client_tls.set_verify_mode(ssl_verify::none);
    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    const auto upgraded = client.starttls(client_tls, "localhost");
    EXPECT_TRUE(upgraded.upgraded);
    EXPECT_TRUE(client.is_tls_active());
    smtp_message message;
    message.from = "tls@example.com";
    message.to = {"to@example.com"};
    client.send(message);
    client.disconnect();
    EXPECT_EQ(last_message().from, "tls@example.com");
}

TEST_F(SmtpServerTest, ImplicitTlsHandshake) {
    if (!path(server_cert).exists() || !path(server_key).exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }
    ssl_context server_tls(ssl_method::tls_server);
    ASSERT_TRUE(server_tls.load_certificate(server_cert, server_key));
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    ASSERT_TRUE(server_->set_config(cfg));
    ASSERT_TRUE(server_->set_tls_context(move(server_tls)));
    ASSERT_TRUE(server_->set_implicit_tls(true));
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    ssl_context client_tls(ssl_method::tls_client);
    client_tls.set_verify_mode(ssl_verify::none);
    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::implicit, &client_tls, "localhost");
    EXPECT_TRUE(client.is_tls_active());
    smtp_message message;
    message.from = "implicit@example.com";
    message.to = {"to@example.com"};
    client.send(message);
    client.disconnect();
    EXPECT_EQ(last_message().from, "implicit@example.com");
}

TEST_F(SmtpServerTest, AutoStartTlsOnConnect) {
    if (!path(server_cert).exists() || !path(server_key).exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }
    ssl_context server_tls(ssl_method::tls_server);
    ASSERT_TRUE(server_tls.load_certificate(server_cert, server_key));
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    ASSERT_TRUE(server_->set_config(cfg));
    ASSERT_TRUE(server_->set_tls_context(move(server_tls)));
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    ssl_context client_tls(ssl_method::tls_client);
    client_tls.set_verify_mode(ssl_verify::none);
    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::starttls, &client_tls, "localhost");
    EXPECT_TRUE(client.is_tls_active());
    smtp_message message;
    message.from = "auto-starttls@example.com";
    message.to = {"to@example.com"};
    client.send(message);
    client.disconnect();
    EXPECT_EQ(last_message().from, "auto-starttls@example.com");
}

TEST_F(SmtpServerTest, RequiresStartTlsBeforeMail) {
    if (!path(server_cert).exists() || !path(server_key).exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }
    ssl_context server_tls(ssl_method::tls_server);
    ASSERT_TRUE(server_tls.load_certificate(server_cert, server_key));
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.require_starttls = true;
    ASSERT_TRUE(server_->set_config(cfg));
    ASSERT_TRUE(server_->set_tls_context(move(server_tls)));
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    ssl_context client_tls(ssl_method::tls_client);
    client_tls.set_verify_mode(ssl_verify::none);
    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    smtp_message message;
    message.from = "plain@example.com";
    message.to = {"to@example.com"};
    EXPECT_THROW(client.send(message), smtp_exception);
    client.starttls(client_tls, "localhost");
    client.send(message);
    client.disconnect();
    EXPECT_EQ(last_message().from, "plain@example.com");
}

TEST_F(SmtpServerTest, RejectsOversizedDeclaredMessage) {
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.max_message_size = 128_B;
    ASSERT_TRUE(server_->set_config(cfg));
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    smtp_message message;
    message.from = "big@example.com";
    message.to = {"to@example.com"};
    message.body = string(4096, 'x');
    EXPECT_THROW(client.send(message), smtp_exception);
}

TEST_F(SmtpServerTest, EnforcesRecipientLimitAndDotStuffing) {
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.max_recipients = 1;
    ASSERT_TRUE(server_->set_config(cfg));
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    smtp_message too_many;
    too_many.from = "sender@example.com";
    too_many.to = {"a@example.com", "b@example.com"};
    EXPECT_THROW(client.send(too_many), smtp_exception);
    client.disconnect();

    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    ASSERT_TRUE(server_->set_config(cfg));
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    smtp_client second;
    second.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    smtp_message dot_message;
    dot_message.from = "sender@example.com";
    dot_message.to = {"a@example.com"};
    dot_message.body = ".leading-dot\r\nsecond";
    second.send(dot_message);
    second.disconnect();
    EXPECT_TRUE(last_message().data.contains("\r\n.leading-dot\r\nsecond"));
    EXPECT_FALSE(last_message().data.contains("\r\n..leading-dot"));
}

TEST_F(SmtpServerTest, PipelinesAndUsesBdatChunking) {
    smtp_client client;
    client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);
    EXPECT_TRUE(client.has_capability("PIPELINING"));
    EXPECT_TRUE(client.has_capability("CHUNKING"));

    smtp_message message;
    message.from = "bdat@example.com";
    message.to = {"a@example.com", "b@example.com"};
    message.subject = "bdat";
    message.body = "chunked-body";
    client.send_bdat(message, 17);
    client.disconnect();

    const auto received = last_message();
    EXPECT_EQ(received.from, "bdat@example.com");
    ASSERT_EQ(received.recipients.size(), 2U);
    EXPECT_TRUE(received.data.contains("chunked-body"));
}

TEST_F(SmtpServerTest, DsnAndSmtpUtf8ParametersArePropagated) {
    smtp_client client;
    client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);
    EXPECT_TRUE(client.has_capability("SMTPUTF8"));
    EXPECT_TRUE(client.has_capability("DSN"));

    smtp_message message;
    message.from = "utf8@example.com";
    message.to = {"dest@example.com"};
    message.smtp_utf8 = true;
    message.dsn_return_full = true;
    message.dsn_envid = "ENV123";
    message.dsn_notify = "SUCCESS,FAILURE";
    client.send(message);
    client.disconnect();

    const auto received = last_message();
    EXPECT_TRUE(received.smtp_utf8);
    EXPECT_EQ(received.dsn_ret, "FULL");
    EXPECT_EQ(received.dsn_envid, "ENV123");
    ASSERT_EQ(received.dsn_notify.size(), 1U);
    EXPECT_EQ(received.dsn_notify[0], "SUCCESS,FAILURE");
}

TEST_F(SmtpServerTest, RequiresClientCertificateForTls) {
    if (!path(server_cert).exists() || !path(server_key).exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }
    ssl_context server_tls(ssl_method::tls_server);
    ASSERT_TRUE(server_tls.load_certificate(server_cert, server_key));
    server_tls.load_verify_locations(server_cert);
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.require_client_certificate = true;
    ASSERT_TRUE(server_->set_config(cfg));
    ASSERT_TRUE(server_->set_tls_context(move(server_tls)));
    ASSERT_TRUE(server_->set_implicit_tls(true));
    ASSERT_TRUE(server_->start());

    ssl_context no_cert(ssl_method::tls_client);
    no_cert.set_verify_mode(ssl_verify::none);
    smtp_client anonymous;
    EXPECT_THROW(anonymous.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::implicit, &no_cert,
                                   "localhost"),
                 smtp_exception);

    ssl_context with_cert(ssl_method::tls_client);
    ASSERT_TRUE(with_cert.load_certificate(server_cert, server_key));
    with_cert.set_verify_mode(ssl_verify::none);
    smtp_client authenticated;
    try {
        authenticated.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::implicit, &with_cert,
                              "localhost");
    } catch (const exception& e) {
        GTEST_SKIP() << "test certificate is not usable as a client certificate: " << e.what();
    }
    authenticated.disconnect();
}

TEST_F(SmtpServerTest, SecurityFilterRejectsSpam) {
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    ASSERT_TRUE(server_->set_config(cfg));
    spam_filter filter([] {
        spam_filter::config options;
        options.spam_threshold = 1;
        options.keywords = {"viagra"};
        return options;
    }());
    server_->set_message_filter([&filter](const smtp_transaction& transaction, string& reason) {
        if (filter.is_spam(transaction)) {
            reason = "Message rejected as spam";
            return false;
        }
        return true;
    });
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    smtp_message spam;
    spam.from = "spam@example.com";
    spam.to = {"to@example.com"};
    spam.subject = "viagra";
    EXPECT_THROW(client.send(spam), smtp_exception);

    smtp_message normal;
    normal.from = "ok@example.com";
    normal.to = {"to@example.com"};
    normal.subject = "hello";
    client.send(normal);
    client.disconnect();
    EXPECT_EQ(last_message().from, "ok@example.com");
}

TEST_F(SmtpServerTest, SendsMimeMessageWithAttachment) {
    smtp_client client;
    client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);

    smtp_mime_message mime;
    mime.from = {"发送者", "sender@example.com"};
    mime.to.push_back({"收件人", "to@example.com"});
    mime.subject = "MIME 附件测试";
    mime.text_body = "纯文本内容";
    smtp_attachment attachment;
    attachment.filename = "报告.txt";
    attachment.content_type = "text/plain";
    attachment.data = {'a', 't', 't', 'a', 'c', 'h'};
    mime.attachments.push_back(attachment);
    client.send(mime);
    client.disconnect();

    const auto received = last_message();
    ASSERT_FALSE(received.data.empty());
    const auto parsed = smtp_mime_message::parse(received.data.view());
    EXPECT_EQ(parsed.subject, "MIME 附件测试");
    ASSERT_EQ(parsed.attachments.size(), 1U);
    EXPECT_EQ(parsed.attachments[0].filename, "报告.txt");
    ASSERT_EQ(parsed.attachments[0].data.size(), 6U);
    EXPECT_EQ(static_cast<char>(parsed.attachments[0].data[0]), 'a');
    EXPECT_EQ(static_cast<char>(parsed.attachments[0].data[5]), 'h');
}

TEST_F(SmtpServerTest, SendsMimeMessageThroughBdat) {
    smtp_client client;
    client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);
    ASSERT_TRUE(client.has_capability("CHUNKING"));

    smtp_mime_message mime;
    mime.from = {"", "sender@example.com"};
    mime.to.push_back({"", "to@example.com"});
    mime.subject = "BDAT MIME";
    mime.text_body = "chunked mime body";
    client.send_bdat(mime, 23);
    client.disconnect();

    const auto parsed = smtp_mime_message::parse(last_message().data.view());
    EXPECT_EQ(parsed.subject, "BDAT MIME");
    EXPECT_EQ(parsed.text_body, "chunked mime body");
}

TEST_F(SmtpServerTest, PipelinedHundredRecipients) {
    smtp_client client;
    client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);
    smtp_message message;
    message.from = "sender@example.com";
    for (int i = 0; i < 100; ++i) {
        message.to.push_back("recipient" + to_string(i) + "@example.com");
    }
    message.subject = "pipeline recipients";
    message.body = "pipeline stress";
    client.send(message);
    client.disconnect();

    const auto received = last_message();
    ASSERT_EQ(received.recipients.size(), 100U);
    EXPECT_EQ(received.recipients.front(), "recipient0@example.com");
    EXPECT_EQ(received.recipients.back(), "recipient99@example.com");
}

TEST(SmtpStressTest, ConcurrentClientsDeliverMessages) {
    reactor ctx;
    smtp_server server(ports(0), ctx, 4);
    smtp_server::config cfg;
    cfg.session.hostname = "stress.test";
    cfg.session.timeout = milliseconds(30000);
    cfg.session.max_message_size = 2_MB;
    cfg.max_sessions = 128;
    ASSERT_TRUE(server.set_config(cfg));
    atomic<int> messages{0};
    atomic<int> errors{0};
    server.set_message_handler([&messages](const smtp_transaction&) { ++messages; });
    ASSERT_TRUE(server.start());

    constexpr int client_count = 8;
    constexpr int messages_per_client = 8;
    vector<thread> clients;
    clients.reserve(client_count);
    for (int client_index = 0; client_index < client_count; ++client_index) {
        clients.push_back(thread([&, client_index] {
            for (int message_index = 0; message_index < messages_per_client; ++message_index) {
                try {
                    smtp_client client;
                    client.connect(ip_address::loopback(server.port()), "client.test", tls_mode::none);
                    smtp_message message;
                    message.from = "sender" + to_string(client_index) + "@example.com";
                    message.to = {"dest@example.com"};
                    message.subject = "stress " + to_string(client_index) + "-" + to_string(message_index);
                    message.body = "concurrent body " + to_string(message_index);
                    client.send(message);
                    client.disconnect();
                } catch (...) {
                    ++errors;
                }
            }
        }));
    }
    for (auto& client: clients) {
        client.join();
    }
    EXPECT_EQ(errors.load(), 0);
    EXPECT_EQ(messages.load(), client_count * messages_per_client);
}

TEST(SmtpStressTest, LargeMessagesThroughDataAndBdat) {
    reactor ctx;
    smtp_server server(ports(0), ctx, 2);
    smtp_server::config cfg;
    cfg.session.hostname = "large.test";
    cfg.session.timeout = milliseconds(30000);
    cfg.session.max_message_size = 2_MB;
    ASSERT_TRUE(server.set_config(cfg));
    atomic<int> messages{0};
    atomic<size_t> total_bytes{0};
    server.set_message_handler([&](const smtp_transaction& transaction) {
        ++messages;
        total_bytes += transaction.data.size();
    });
    ASSERT_TRUE(server.start());

    string line(900, 'x');
    string body;
    body.reserve(1200 * 902);
    for (int i = 0; i < 1200; ++i) {
        body += line;
        body += "\r\n";
    }

    smtp_client client;
    client.connect(ip_address::loopback(server.port()), "client.test", tls_mode::none);
    smtp_message data_message;
    data_message.from = "large@example.com";
    data_message.to = {"dest@example.com"};
    data_message.subject = "large data";
    data_message.body = body;
    client.send(data_message);

    smtp_message bdat_message = data_message;
    bdat_message.subject = "large bdat";
    client.send_bdat(bdat_message, 32768);
    client.disconnect();

    ASSERT_EQ(messages.load(), 2);
    EXPECT_GT(total_bytes.load(), 2 * 1024 * 1024);
}

TEST_F(SmtpServerTest, PythonSmtplibConcurrentStress) {
    const string script = R"PY(
import smtplib, sys, threading
port = int(sys.argv[1])
errors = []

def worker(index):
    try:
        for message_index in range(8):
            client = smtplib.SMTP('127.0.0.1', port, timeout=20)
            client.sendmail(f'worker{index}@example.com', ['dest@example.com'],
                            f'Subject: py-stress-{index}-{message_index}\r\n\r\nbody')
            client.quit()
    except Exception as error:
        errors.append(repr(error))

threads = [threading.Thread(target=worker, args=(index,)) for index in range(8)]
for thread in threads:
    thread.start()
for thread in threads:
    thread.join()
if errors:
    sys.stderr.write('\n'.join(errors))
    sys.exit(1)
)PY";
    process child;
    child.set_capture_stdout(true).set_capture_stderr(true);
    try {
        child.start(python_executable(), {"-u", "-c", script, to_string(port_.value())});
    } catch (const exception&) {
        GTEST_SKIP() << "python is not available";
    }
    const int rc = child.wait(120000);
    EXPECT_EQ(rc, 0) << child.stderr_output().data();
    EXPECT_EQ(message_count(), 64);
}

TEST_F(SmtpServerTest, PythonSmtplibMimeAndDsnOptions) {
    const string script = R"PY(
import smtplib, sys
from email.message import EmailMessage
message = EmailMessage()
message['Subject'] = 'Python 附件'
message['From'] = 'py@example.com'
message['To'] = 'dest@example.com'
message.set_content('python text body')
message.add_attachment(b'python-attachment', maintype='application', subtype='octet-stream', filename='py.bin')
client = smtplib.SMTP('127.0.0.1', int(sys.argv[1]), timeout=10)
client.send_message(message, mail_options=('SMTPUTF8', 'RET=HDRS', 'ENVID=PYENV'),
                    rcpt_options=('NOTIFY=SUCCESS,FAILURE', 'ORCPT=rfc822;dest@example.com'))
client.quit()
)PY";
    process child;
    child.set_capture_stdout(true).set_capture_stderr(true);
    try {
        child.start(python_executable(), {"-u", "-c", script, to_string(port_.value())});
    } catch (const exception&) {
        GTEST_SKIP() << "python is not available";
    }
    const int rc = child.wait(30000);
    EXPECT_EQ(rc, 0) << child.stderr_output().data();
    const auto received = last_message();
    EXPECT_TRUE(received.smtp_utf8);
    EXPECT_EQ(received.dsn_ret, "HDRS");
    EXPECT_EQ(received.dsn_envid, "PYENV");
    ASSERT_FALSE(received.dsn_notify.empty());
    EXPECT_EQ(received.dsn_notify[0], "SUCCESS,FAILURE");
    EXPECT_EQ(received.dsn_orcpt, "rfc822;dest@example.com");
    const auto parsed = smtp_mime_message::parse(received.data.view());
    EXPECT_EQ(parsed.subject, "Python 附件");
    ASSERT_EQ(parsed.attachments.size(), 1U);
    EXPECT_EQ(parsed.attachments[0].filename, "py.bin");
}

TEST_F(SmtpServerTest, PythonSmtplibAuthAndStartTls) {
    if (!path(server_cert).exists() || !path(server_key).exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }
    ssl_context tls(ssl_method::tls_server);
    ASSERT_TRUE(tls.load_certificate(server_cert, server_key));
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 2);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.allow_plaintext_auth = true;
    cfg.session.timeout = milliseconds(10000);
    ASSERT_TRUE(server_->set_config(cfg));
    ASSERT_TRUE(server_->set_tls_context(move(tls)));
    server_->set_authenticator(
            [](const string_view user, const string_view password) { return user == "user" && password == "pass"; });
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());
    port_ = server_->port();

    const string script = R"PY(
import smtplib, ssl, sys
context = ssl._create_unverified_context()
client = smtplib.SMTP('127.0.0.1', int(sys.argv[1]), timeout=15)
client.ehlo()
client.starttls(context=context)
client.ehlo()
client.login('user', 'pass')
client.sendmail('py@example.com', ['dest@example.com'], 'Subject: starttls\r\n\r\nsecure')
client.quit()
)PY";
    process child;
    child.set_capture_stdout(true).set_capture_stderr(true);
    try {
        child.start(python_executable(), {"-u", "-c", script, to_string(port_.value())});
    } catch (const exception&) {
        GTEST_SKIP() << "python is not available";
    }
    const int rc = child.wait(30000);
    EXPECT_EQ(rc, 0) << child.stderr_output().data();
    EXPECT_EQ(last_message().from, "py@example.com");
}

TEST_F(SmtpServerTest, PythonSmtplibClientSendsMessage) {
    const auto start = steady_clock::now();
    const string script = R"PY(
import smtplib, sys
client = smtplib.SMTP('127.0.0.1', int(sys.argv[1]), timeout=5)
client.sendmail('py@example.com', ['dest@example.com'], 'Subject: python\r\n\r\nfrom-python')
client.quit()
)PY";
    process child;
    child.set_capture_stdout(true).set_capture_stderr(true);
    try {
        child.start(python_executable(), {"-u", "-c", script, to_string(port_.value())});
    } catch (const exception&) {
        GTEST_SKIP() << "python is not available";
    }
    const int rc = child.wait(10000);
    EXPECT_EQ(rc, 0) << child.stderr_output().data();
    EXPECT_LT(steady_clock::now() - start, seconds(10));
    const auto received = last_message();
    EXPECT_EQ(received.from, "py@example.com");
    ASSERT_EQ(received.recipients.size(), 1U);
    EXPECT_EQ(received.recipients[0], "dest@example.com");
    EXPECT_TRUE(received.data.contains("from-python"));
}

TEST(SmtpExternalTest, ClientAgainstPythonServer) {
    const ports port = allocate_port();
    const string name = "smtp_python_ready_" + to_string(port.value()) + ".tmp";
    const path ready_file = path::current_path() / name.view();
    filesystem::remove(ready_file);
    const string script = R"PY(
import socket, sys
port, ready = int(sys.argv[1]), sys.argv[2]
server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(('127.0.0.1', port))
server.listen(1)
open(ready, 'w').write('ready')
conn, _ = server.accept()
f = conn.makefile('rb')

def send(line):
    conn.sendall((line + '\r\n').encode())

send('220 py.local ESMTP')
try:
    while True:
        line = f.readline()
        if not line:
            break
        text = line.decode('ascii', 'replace').strip()
        upper = text.upper()
        if upper.startswith('EHLO'):
            send('250-py.local')
            send('250 OK')
        elif upper.startswith('HELO'):
            send('250 py.local')
        elif upper.startswith('MAIL') or upper.startswith('RCPT'):
            send('250 OK')
        elif upper == 'DATA':
            send('354 End data')
            while True:
                data = f.readline()
                if not data or data.strip() == b'.':
                    break
            send('250 OK')
        elif upper == 'QUIT':
            send('221 Bye')
            break
        else:
            send('250 OK')
finally:
    conn.close()
    server.close()
)PY";
    process child;
    child.set_capture_stdout(true).set_capture_stderr(true);
    try {
        child.start(python_executable(), {"-u", "-c", script, to_string(port.value()), ready_file.str()});
    } catch (const exception&) {
        GTEST_SKIP() << "python is not available";
    }
    if (!wait_ready(ready_file, child)) {
        child.terminate();
        filesystem::remove(ready_file);
        GTEST_SKIP() << "python SMTP server did not start: " << child.stderr_output().data();
    }

    smtp_client client;
    client.connect(ip_address::loopback(port), "client.test", tls_mode::none);
    smtp_message message;
    message.from = "sender@example.com";
    message.to = {"dest@example.com"};
    message.subject = "python-server";
    message.body = "ok";
    client.send(message);
    client.disconnect();

    const int rc = child.wait(10000);
    ::remove(ready_file.data());
    EXPECT_EQ(rc, 0) << child.stderr_output().data();
}

TEST(SmtpExternalTest, PythonParsesNeForceMimeMessage) {
    const ports port = allocate_port();
    const string ready_name = "smtp_python_mime_ready_" + to_string(port.value()) + ".tmp";
    const path ready_file = path::current_path() / ready_name.view();
    filesystem::remove(ready_file);
    const string script = R"PY(
import email, email.parser, email.policy, socket, sys
port, ready = int(sys.argv[1]), sys.argv[2]
server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(('127.0.0.1', port))
server.listen(1)
open(ready, 'w').write('ready')
conn, _ = server.accept()
f = conn.makefile('rb')

def send(line):
    conn.sendall((line + '\r\n').encode())

send('220 py.local ESMTP')
raw = b''
ok = False
try:
    while True:
        line = f.readline()
        if not line:
            break
        text = line.decode('ascii', 'replace').strip()
        upper = text.upper()
        if upper.startswith('EHLO'):
            send('250-py.local')
            send('250 OK')
        elif upper.startswith('HELO'):
            send('250 py.local')
        elif upper.startswith('MAIL') or upper.startswith('RCPT'):
            send('250 OK')
        elif upper == 'DATA':
            send('354 End data')
            while True:
                data = f.readline()
                if not data or data.strip() == b'.':
                    break
                if data.startswith(b'..'):
                    data = data[1:]
                raw += data
            send('250 OK')
            parsed = email.parser.BytesParser(policy=email.policy.default).parsebytes(raw)
            attachments = [part for part in parsed.walk() if part.get_filename() == 'external.txt']
            ok = (parsed['Subject'] == 'External MIME' and len(attachments) == 1 and
                  attachments[0].get_payload(decode=True) == b'external bytes')
        elif upper == 'QUIT':
            send('221 Bye')
            break
        else:
            send('250 OK')
finally:
    conn.close()
    server.close()
sys.exit(0 if ok else 1)
)PY";
    process child;
    child.set_capture_stdout(true).set_capture_stderr(true);
    try {
        child.start(python_executable(), {"-u", "-c", script, to_string(port.value()), ready_file.str()});
    } catch (const exception&) {
        GTEST_SKIP() << "python is not available";
    }
    if (!wait_ready(ready_file, child)) {
        child.terminate();
        filesystem::remove(ready_file);
        GTEST_SKIP() << "python MIME parser did not start: " << child.stderr_output().data();
    }

    smtp_mime_message mime;
    mime.from = {"", "sender@example.com"};
    mime.to.push_back({"", "dest@example.com"});
    mime.subject = "External MIME";
    mime.text_body = "external body";
    smtp_attachment attachment;
    attachment.filename = "external.txt";
    attachment.content_type = "text/plain";
    attachment.data.assign({'e', 'x', 't', 'e', 'r', 'n', 'a', 'l', ' ', 'b', 'y', 't', 'e', 's'});
    mime.attachments.push_back(attachment);

    smtp_client client;
    client.connect(ip_address::loopback(port), "client.test", tls_mode::none);
    client.send(mime);
    client.disconnect();

    const int rc = child.wait(30000);
    filesystem::remove(ready_file);
    EXPECT_EQ(rc, 0) << child.stderr_output().data();
}

#ifdef NEFORCE_STANDARD_20
namespace {
    struct async_session_capture {
        mutex mutex_;
        int messages{0};
        smtp_transaction last;

        void record(const smtp_transaction& transaction) {
            lock<mutex> guard(mutex_);
            last = transaction;
            ++messages;
        }

        int count() {
            lock<mutex> guard(mutex_);
            return messages;
        }

        smtp_transaction message() {
            lock<mutex> guard(mutex_);
            return last;
        }
    };

    struct async_session_report {
        bool served{false};
        bool succeeded{false};
        error_code server_error{};
        string client_error;
        int messages{0};
        smtp_transaction message;
    };

    struct async_session_setup {
        smtp_session::config config;
        const ssl_context* tls{nullptr};
        smtp_session::authenticator_handler authenticator;
    };

    task<result<void>> serve_smtp_session_once(tcp_acceptor& acceptor, reactor& ctx, async_session_setup setup,
                                               shared_ptr<async_session_capture> capture, cancellation_slot slot) {
        auto accepted = co_await acceptor.async_accept();
        if (!accepted) {
            co_return neforce::unexpected(accepted.error());
        }
        smtp_session session(_NEFORCE move(*accepted), _NEFORCE move(setup.config), &ctx);
        if (setup.tls != nullptr) {
            session.set_tls_context(setup.tls);
        }
        if (setup.authenticator) {
            session.set_authenticator_handler(_NEFORCE move(setup.authenticator));
        }
        session.set_message_handler([capture](const smtp_transaction& transaction) { capture->record(transaction); });
        auto served = co_await session.run_async(slot);
        co_return served;
    }

    template <typename ClientFn>
    async_session_report drive_async_session(async_session_setup setup, ClientFn&& client_fn,
                                             cancellation_slot slot = {}) {
        reactor ctx;
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback(ports(0u)), 8);
        const ports port = acceptor.local_endpoint()->port();
        auto capture = make_shared<async_session_capture>();
        auto body = serve_smtp_session_once(acceptor, ctx, _NEFORCE move(setup), capture, slot);

        string client_error;
        thread client_thread([&] {
            try {
                client_fn(port);
            } catch (const exception& e) {
                client_error = e.what();
            } catch (...) {
                client_error = "unknown client failure";
            }
        });

        const auto outcome = test::run(ctx, _NEFORCE move(body), seconds(10));
        client_thread.join();
        acceptor.close();

        async_session_report report;
        report.served = true;
        report.succeeded = static_cast<bool>(outcome);
        if (!outcome) {
            report.server_error = outcome.error();
        }
        report.client_error = client_error;
        report.messages = capture->count();
        report.message = capture->message();
        return report;
    }
} // namespace

TEST(SmtpAsyncSessionTest, DeliversMessageThroughAsyncSession) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }
    async_session_setup setup;
    setup.config.hostname = "nexus.test";
    setup.config.timeout = milliseconds(5000);

    const auto report = drive_async_session(setup, [](ports port) {
        smtp_client client;
        client.connect(ip_address::loopback(port), "client.test", tls_mode::none);
        smtp_message message;
        message.from = "async@example.com";
        message.to = {"dest@example.com"};
        message.subject = "async-hello";
        message.body = "async-body";
        client.send(message);
        client.disconnect();
    });

    ASSERT_TRUE(report.client_error.empty()) << report.client_error.data();
    ASSERT_TRUE(report.served);
    ASSERT_TRUE(report.succeeded) << report.server_error.message().data();
    EXPECT_EQ(report.messages, 1);
    EXPECT_EQ(report.message.from, "async@example.com");
    ASSERT_EQ(report.message.recipients.size(), 1U);
    EXPECT_EQ(report.message.recipients[0], "dest@example.com");
    EXPECT_EQ(report.message.helo_domain, "client.test");
    EXPECT_TRUE(report.message.data.contains("Subject: async-hello"));
    EXPECT_TRUE(report.message.data.contains("async-body"));
}

TEST(SmtpAsyncSessionTest, DeliversChunkedMessageThroughBdat) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }
    async_session_setup setup;
    setup.config.hostname = "nexus.test";
    setup.config.timeout = milliseconds(5000);

    const auto report = drive_async_session(setup, [](ports port) {
        smtp_client client;
        client.connect(ip_address::loopback(port), "client.test", tls_mode::none);
        smtp_message message;
        message.from = "bdat-async@example.com";
        message.to = {"dest@example.com"};
        message.subject = "async-bdat";
        message.body = "chunked-async-body";
        client.send_bdat(message, 16);
        client.disconnect();
    });

    ASSERT_TRUE(report.client_error.empty()) << report.client_error.data();
    ASSERT_TRUE(report.served);
    ASSERT_TRUE(report.succeeded) << report.server_error.message().data();
    EXPECT_EQ(report.messages, 1);
    EXPECT_EQ(report.message.from, "bdat-async@example.com");
    EXPECT_TRUE(report.message.data.contains("chunked-async-body"));
}

TEST(SmtpAsyncSessionTest, PropagatesSmtpUtf8AndDsnRet) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }
    async_session_setup setup;
    setup.config.hostname = "nexus.test";
    setup.config.timeout = milliseconds(5000);

    const auto report = drive_async_session(setup, [](ports port) {
        smtp_client client;
        client.connect(ip_address::loopback(port), "client.test", tls_mode::none);
        smtp_message message;
        message.from = "utf8-async@example.com";
        message.to = {"dest@example.com"};
        message.smtp_utf8 = true;
        message.dsn_return_full = true;
        message.subject = "async-dsn";
        message.body = "dsn-body";
        client.send(message);
        client.disconnect();
    });

    ASSERT_TRUE(report.client_error.empty()) << report.client_error.data();
    ASSERT_TRUE(report.served);
    ASSERT_TRUE(report.succeeded) << report.server_error.message().data();
    EXPECT_EQ(report.messages, 1);
    EXPECT_TRUE(report.message.smtp_utf8);
    EXPECT_EQ(report.message.dsn_ret, "FULL");
}

TEST(SmtpAsyncSessionTest, AuthenticatesThenDeliversMessage) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }
    async_session_setup setup;
    setup.config.hostname = "nexus.test";
    setup.config.timeout = milliseconds(5000);
    setup.config.require_auth = true;
    setup.config.allow_plaintext_auth = true;
    setup.authenticator = [](const string_view user, const string_view password) {
        return user == "async-user" && password == "async-pass";
    };

    const auto report = drive_async_session(setup, [](ports port) {
        smtp_client client;
        client.connect(ip_address::loopback(port), "client.test", tls_mode::none);
        client.authenticate("async-user", "async-pass", auth_method::login);
        smtp_message message;
        message.from = "auth@example.com";
        message.to = {"dest@example.com"};
        message.subject = "async-auth";
        message.body = "authenticated-body";
        client.send(message);
        client.disconnect();
    });

    ASSERT_TRUE(report.client_error.empty()) << report.client_error.data();
    ASSERT_TRUE(report.served);
    ASSERT_TRUE(report.succeeded) << report.server_error.message().data();
    EXPECT_EQ(report.messages, 1);
    EXPECT_EQ(report.message.from, "auth@example.com");
    EXPECT_TRUE(report.message.data.contains("authenticated-body"));
}

TEST(SmtpAsyncSessionTest, UpgradesToTlsThenDeliversMessage) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }
    if (!path(server_cert).exists() || !path(server_key).exists()) {
        GTEST_SKIP() << "test TLS certificate is missing";
    }
    ssl_context server_tls(ssl_method::tls_server);
    ASSERT_TRUE(server_tls.load_certificate(server_cert, server_key));

    async_session_setup setup;
    setup.config.hostname = "nexus.test";
    setup.config.timeout = milliseconds(5000);
    setup.tls = &server_tls;

    bool upgraded = false;
    const auto report = drive_async_session(setup, [&upgraded](ports port) {
        ssl_context client_tls(ssl_method::tls_client);
        client_tls.set_verify_mode(ssl_verify::none);
        smtp_client client;
        client.connect(ip_address::loopback(port), "client.test", tls_mode::none);
        const auto upgrade = client.starttls(client_tls, "localhost");
        upgraded = upgrade.upgraded;
        smtp_message message;
        message.from = "tls-async@example.com";
        message.to = {"dest@example.com"};
        message.subject = "async-starttls";
        message.body = "encrypted-body";
        client.send(message);
        client.disconnect();
    });

    EXPECT_TRUE(upgraded);
    ASSERT_TRUE(report.client_error.empty()) << report.client_error.data();
    ASSERT_TRUE(report.served);
    ASSERT_TRUE(report.succeeded) << report.server_error.message().data();
    EXPECT_EQ(report.messages, 1);
    EXPECT_EQ(report.message.from, "tls-async@example.com");
    EXPECT_TRUE(report.message.data.contains("encrypted-body"));
}

TEST(SmtpAsyncSessionTest, CancelledSessionReturnsError) {
    if (!network_available()) {
        GTEST_SKIP() << "No network connectivity";
    }
    async_session_setup setup;
    setup.config.hostname = "nexus.test";
    setup.config.timeout = milliseconds(5000);

    cancellation_source source;
    const cancellation_slot slot(source.signal());

    thread canceller([&source] {
        this_thread::sleep_for(milliseconds(300));
        source.cancel();
    });
    const auto report = drive_async_session(
            setup,
            [](ports port) {
                smtp_client client;
                client.connect(ip_address::loopback(port), "client.test", tls_mode::none);
                this_thread::sleep_for(milliseconds(800));
                client.disconnect();
            },
            slot);
    canceller.join();

    ASSERT_TRUE(report.served);
    EXPECT_FALSE(report.succeeded);
    EXPECT_NE(report.server_error.value(), 0);
}
#endif

namespace {
    class raw_smtp_client {
    public:
        explicit raw_smtp_client(ports port) {
            socket_.open(ip_family::inet4);
            if (!socket_.connect(ip_address::loopback(port), milliseconds(3000))) {
                NEFORCE_THROW_EXCEPTION(value_exception("raw SMTP client connect failed"));
            }
            socket_.set_receive_timeout(milliseconds(5000));
        }

        raw_smtp_client(const raw_smtp_client&) = delete;
        raw_smtp_client& operator=(const raw_smtp_client&) = delete;

        struct reply {
            int code{0};
            string text;
        };

        string read_line() {
            string line;
            char ch = 0;
            while (true) {
                const ssize_t received = socket_.receive(memory_view<char>(&ch, 1));
                if (received <= 0) {
                    return line;
                }
                if (ch == '\n') {
                    return line;
                }
                if (ch != '\r') {
                    line += ch;
                }
            }
        }

        reply read_reply() {
            reply result;
            while (true) {
                const string line = read_line();
                if (line.size() < 3) {
                    return result;
                }
                result.code = (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');
                if (!result.text.empty()) {
                    result.text += '\n';
                }
                if (line.size() > 4) {
                    result.text += line.tail(4);
                }
                if (line.size() < 4 || line[3] != '-') {
                    return result;
                }
            }
        }

        void send_line(string_view line) {
            const string data = string(line) + "\r\n";
            socket_.send_all(memory_view<const char>(data.data(), data.size()));
        }

        void close() { socket_.close(); }

    private:
        tcp_socket socket_;
    };

    string scram_salt() { return base64_encode(string("scram-test-salt-0123456789")); }

    void install_scram_provider(smtp_server& server) {
        const string salt = scram_salt();
        server.set_scram_credentials_provider([salt](const string_view user, smtp_scram_credentials& credentials) {
            if (user != "scram-user") {
                return false;
            }
            credentials.password = "correct horse battery staple";
            credentials.salt = salt;
            credentials.iterations = 4096;
            return true;
        });
    }

    void install_oauth_validator(smtp_server& server) {
        server.set_oauth_validator([](const string_view user, const string_view token) {
            return user == "oauth-user" && token == "good-token";
        });
    }

    const string scram_bad_nonce_script = R"PY(
import base64, socket, sys
port, ready = int(sys.argv[1]), sys.argv[2]
server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(('127.0.0.1', port))
server.listen(1)
open(ready, 'w').write('ready')
conn, _ = server.accept()
f = conn.makefile('rb')

def send(line):
    conn.sendall((line + '\r\n').encode())

def decode(text):
    return base64.b64decode(text.encode()).decode()

def encode(text):
    return base64.b64encode(text.encode()).decode()

send('220 py.local ESMTP')
try:
    while True:
        raw = f.readline()
        if not raw:
            break
        text = raw.decode('utf-8', 'replace').strip()
        upper = text.upper()
        if upper.startswith('QUIT'):
            send('221 bye')
            break
        if upper.startswith('EHLO'):
            send('250-py.local')
            send('250 AUTH SCRAM-SHA-256')
        elif upper.startswith('AUTH SCRAM-SHA-256'):
            first = decode(text.split(' ', 2)[2])
            nonce = first.split('r=')[1]
            server_first = 'r=WRONG' + nonce + ',s=' + encode('salt-0123456789') + ',i=4096'
            send('334 ' + encode(server_first))
        else:
            send('250 ok')
finally:
    conn.close()
    server.close()
)PY";

    const string scram_bad_signature_script = R"PY(
import base64, socket, sys
port, ready = int(sys.argv[1]), sys.argv[2]
server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(('127.0.0.1', port))
server.listen(1)
open(ready, 'w').write('ready')
conn, _ = server.accept()
f = conn.makefile('rb')

def send(line):
    conn.sendall((line + '\r\n').encode())

def decode(text):
    return base64.b64decode(text.encode()).decode()

def encode(text):
    return base64.b64encode(text.encode()).decode()

send('220 py.local ESMTP')
state = 0
try:
    while True:
        raw = f.readline()
        if not raw:
            break
        text = raw.decode('utf-8', 'replace').strip()
        upper = text.upper()
        if upper.startswith('QUIT'):
            send('221 bye')
            break
        if upper.startswith('EHLO'):
            send('250-py.local')
            send('250 AUTH SCRAM-SHA-256')
            continue
        if state == 0 and upper.startswith('AUTH SCRAM-SHA-256'):
            first = decode(text.split(' ', 2)[2])
            nonce = first.split('r=')[1]
            server_first = 'r=' + nonce + 'SERVER,s=' + encode('salt-0123456789') + ',i=4096'
            send('334 ' + encode(server_first))
            state = 1
            continue
        if state == 1:
            send('235 ' + encode('v=' + base64.b64encode(b'\x00' * 32).decode()))
            state = 2
            continue
        send('250 ok')
finally:
    conn.close()
    server.close()
)PY";
} // namespace

TEST_F(SmtpServerTest, ScramSha256AuthenticatesAndDelivers) {
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 2);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.allow_plaintext_auth = true;
    cfg.session.timeout = milliseconds(5000);
    ASSERT_TRUE(server_->set_config(cfg));
    install_scram_provider(*server_);
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> guard(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    EXPECT_TRUE(client.has_capability("SCRAM-SHA-256"));
    client.authenticate("scram-user", "correct horse battery staple", auth_method::scram_sha256);

    smtp_message message;
    message.from = "scram@example.com";
    message.to = {"dest@example.com"};
    message.subject = "scram";
    message.body = "scram-body";
    client.send(message);
    client.disconnect();

    EXPECT_EQ(last_message().from, "scram@example.com");
    EXPECT_TRUE(last_message().data.contains("scram-body"));
}

TEST_F(SmtpServerTest, ScramSha256RejectsWrongPassword) {
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.allow_plaintext_auth = true;
    cfg.session.timeout = milliseconds(5000);
    ASSERT_TRUE(server_->set_config(cfg));
    install_scram_provider(*server_);
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    EXPECT_THROW(client.authenticate("scram-user", "wrong password", auth_method::scram_sha256), smtp_exception);
    EXPECT_EQ(client.last_response().code, 535);
    EXPECT_EQ(client.last_response().enhanced_status, "5.7.8");
    client.disconnect();
}

TEST_F(SmtpServerTest, ScramSha256RejectsMismatchedServerNonce) {
    const ports port = allocate_port();
    const string name = "smtp_scram_nonce_" + to_string(port.value()) + ".tmp";
    const path ready_file = path::current_path() / name.view();
    filesystem::remove(ready_file);
    process child;
    child.set_capture_stdout(true).set_capture_stderr(true);
    try {
        child.start(python_executable(),
                    {"-u", "-c", scram_bad_nonce_script, to_string(port.value()), ready_file.str()});
    } catch (const exception&) {
        GTEST_SKIP() << "python is not available";
    }
    if (!wait_ready(ready_file, child)) {
        child.terminate();
        filesystem::remove(ready_file);
        GTEST_SKIP() << "python SCRAM server did not start: " << child.stderr_output().data();
    }

    smtp_client client;
    client.connect(ip_address::loopback(port), "client.test", tls_mode::none);
    EXPECT_THROW(client.authenticate("scram-user", "whatever", auth_method::scram_sha256), smtp_exception);
    client.disconnect();

    const int rc = child.wait(10000);
    filesystem::remove(ready_file);
    EXPECT_EQ(rc, 0) << child.stderr_output().data();
}

TEST_F(SmtpServerTest, ScramSha256RejectsWrongServerSignature) {
    const ports port = allocate_port();
    const string name = "/smtp_scram_signature_" + to_string(port.value()) + ".tmp";
    const path ready_file = path::current_path() / name.view();
    filesystem::remove(ready_file);
    process child;
    child.set_capture_stdout(true).set_capture_stderr(true);
    try {
        child.start(python_executable(),
                    {"-u", "-c", scram_bad_signature_script, to_string(port.value()), ready_file.str()});
    } catch (const exception&) {
        GTEST_SKIP() << "python is not available";
    }
    if (!wait_ready(ready_file, child)) {
        child.terminate();
        filesystem::remove(ready_file);
        GTEST_SKIP() << "python SCRAM server did not start: " << child.stderr_output().data();
    }

    smtp_client client;
    client.connect(ip_address::loopback(port), "client.test", tls_mode::none);
    EXPECT_THROW(client.authenticate("scram-user", "whatever", auth_method::scram_sha256), smtp_exception);
    client.disconnect();

    const int rc = child.wait(10000);
    filesystem::remove(ready_file);
    EXPECT_EQ(rc, 0) << child.stderr_output().data();
}

TEST_F(SmtpServerTest, OauthBearerAuthenticatesAndDelivers) {
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.allow_plaintext_auth = true;
    cfg.session.timeout = milliseconds(5000);
    ASSERT_TRUE(server_->set_config(cfg));
    install_oauth_validator(*server_);
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> guard(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    EXPECT_TRUE(client.has_capability("OAUTHBEARER"));
    EXPECT_TRUE(client.has_capability("XOAUTH2"));
    client.authenticate("oauth-user", "good-token", auth_method::oauthbearer);

    smtp_message message;
    message.from = "oauth@example.com";
    message.to = {"dest@example.com"};
    message.subject = "oauth";
    client.send(message);
    client.disconnect();

    EXPECT_EQ(last_message().from, "oauth@example.com");
}

TEST_F(SmtpServerTest, OauthBearerRejectsInvalidToken) {
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.allow_plaintext_auth = true;
    cfg.session.timeout = milliseconds(5000);
    ASSERT_TRUE(server_->set_config(cfg));
    install_oauth_validator(*server_);
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    EXPECT_THROW(client.authenticate("oauth-user", "bad-token", auth_method::oauthbearer), smtp_exception);
    EXPECT_EQ(client.last_response().code, 535);
    EXPECT_EQ(client.last_response().enhanced_status, "5.7.8");
    client.disconnect();
}

TEST_F(SmtpServerTest, Xoauth2Authenticates) {
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.allow_plaintext_auth = true;
    cfg.session.timeout = milliseconds(5000);
    ASSERT_TRUE(server_->set_config(cfg));
    install_oauth_validator(*server_);
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> guard(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    client.authenticate("oauth-user", "good-token", auth_method::xoauth2);

    smtp_message message;
    message.from = "xoauth2@example.com";
    message.to = {"dest@example.com"};
    client.send(message);
    client.disconnect();

    EXPECT_EQ(last_message().from, "xoauth2@example.com");
}

TEST_F(SmtpServerTest, SmtpUtf8AcceptsUnicodeMessage) {
    smtp_client client;
    client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);

    smtp_message message;
    message.from = "用户@例子.com";
    message.to = {"收件人@例子.com"};
    message.subject = "你好，世界";
    message.body = "UTF-8 正文";
    message.smtp_utf8 = true;
    client.send(message);
    client.disconnect();

    const auto received = last_message();
    EXPECT_EQ(received.from, "用户@例子.com");
    ASSERT_EQ(received.recipients.size(), 1U);
    EXPECT_EQ(received.recipients[0], "收件人@例子.com");
    EXPECT_TRUE(received.smtp_utf8);
    EXPECT_TRUE(received.data.contains("你好，世界"));
    EXPECT_TRUE(received.data.contains("UTF-8 正文"));
}

TEST_F(SmtpServerTest, SmtpUtf8RejectsInvalidClientAddress) {
    smtp_client client;
    client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);

    smtp_message bad_sender;
    bad_sender.from = "bad\xC3\x28@example.com";
    bad_sender.to = {"dest@example.com"};
    bad_sender.smtp_utf8 = true;
    EXPECT_THROW(client.send(bad_sender), value_exception);

    smtp_message bad_subject;
    bad_subject.from = "sender@example.com";
    bad_subject.to = {"dest@example.com"};
    bad_subject.subject = "bad\xFF\xFE";
    bad_subject.smtp_utf8 = true;
    EXPECT_THROW(client.send(bad_subject), value_exception);
    client.disconnect();
}

TEST_F(SmtpServerTest, SmtpUtf8ServerRejectsInvalidRecipient) {
    raw_smtp_client client(port_);
    ASSERT_EQ(client.read_reply().code, 220);
    client.send_line("EHLO raw.test");
    ASSERT_EQ(client.read_reply().code, 250);
    client.send_line("MAIL FROM:<sender@example.com> SMTPUTF8");
    ASSERT_EQ(client.read_reply().code, 250);
    client.send_line("RCPT TO:<bad\xC3\x28@example.com>");
    const auto rejected = client.read_reply();
    EXPECT_EQ(rejected.code, 553);
    EXPECT_TRUE(rejected.text.contains("5.1.3"));
    client.send_line("QUIT");
    client.read_reply();
    client.close();
}

TEST_F(SmtpServerTest, OrcptIsPropagatedToTransaction) {
    smtp_client client;
    client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);

    smtp_message message;
    message.from = "sender@example.com";
    message.to = {"dest@example.com"};
    message.dsn_orcpt = "rfc822;original@example.com";
    message.dsn_notify = "SUCCESS,FAILURE";
    client.send(message);
    client.disconnect();

    const auto received = last_message();
    EXPECT_EQ(received.dsn_orcpt, "rfc822;original@example.com");
    ASSERT_EQ(received.dsn_notify.size(), 1U);
    EXPECT_EQ(received.dsn_notify[0], "SUCCESS,FAILURE");
}

TEST_F(SmtpServerTest, OrcptInvalidClientFormatIsRejected) {
    smtp_client client;
    client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);

    smtp_message message;
    message.from = "sender@example.com";
    message.to = {"dest@example.com"};
    message.dsn_orcpt = "bogus;value";
    EXPECT_THROW(client.send(message), value_exception);
    client.disconnect();
}

TEST_F(SmtpServerTest, OrcptInvalidServerParameterIsRejected) {
    raw_smtp_client client(port_);
    ASSERT_EQ(client.read_reply().code, 220);
    client.send_line("EHLO raw.test");
    ASSERT_EQ(client.read_reply().code, 250);
    client.send_line("MAIL FROM:<sender@example.com>");
    ASSERT_EQ(client.read_reply().code, 250);
    client.send_line("RCPT TO:<dest@example.com> ORCPT=bogus;value");
    const auto rejected = client.read_reply();
    EXPECT_EQ(rejected.code, 501);
    EXPECT_TRUE(rejected.text.contains("5.5.4"));
    client.send_line("QUIT");
    client.read_reply();
    client.close();
}

TEST_F(SmtpServerTest, EnhancedStatusCodeIsParsedByClient) {
    smtp_client client;
    client.connect(ip_address::loopback(port_), "client.test", tls_mode::none);
    EXPECT_THROW(client.authenticate("user", "wrong", auth_method::plain), smtp_exception);
    EXPECT_EQ(client.last_response().code, 535);
    EXPECT_EQ(client.last_response().enhanced_status, "5.7.8");
    client.disconnect();
}

TEST_F(SmtpServerTest, MetricsHandlerReportsCounters) {
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.allow_plaintext_auth = true;
    cfg.session.timeout = milliseconds(5000);
    ASSERT_TRUE(server_->set_config(cfg));
    server_->set_authenticator(
            [](const string_view user, const string_view password) { return user == "user" && password == "pass"; });
    server_->set_message_filter([](const smtp_transaction& transaction, string& reason) {
        if (transaction.data.contains("Subject: blocked")) {
            reason = "blocked by test policy";
            return false;
        }
        return true;
    });
    const auto metrics = make_shared<smtp_server_metrics>();
    const auto calls = make_shared<atomic<int>>(0);
    server_->set_metrics_handler([metrics, calls](const smtp_server_metrics& snapshot) {
        *metrics = snapshot;
        calls->fetch_add(1);
    });
    server_->set_message_handler([](const smtp_transaction& /* transaction */) {});
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    EXPECT_THROW(client.authenticate("user", "wrong", auth_method::plain), smtp_exception);

    smtp_message blocked;
    blocked.from = "sender@example.com";
    blocked.to = {"dest@example.com"};
    blocked.subject = "blocked";
    EXPECT_THROW(client.send(blocked), smtp_exception);

    smtp_message accepted;
    accepted.from = "sender@example.com";
    accepted.to = {"dest@example.com"};
    accepted.subject = "accepted";
    client.send(accepted);
    client.disconnect();

    const auto deadline = steady_clock::now() + seconds(5);
    while (calls->load() == 0 && steady_clock::now() < deadline) {
        this_thread::sleep_for(milliseconds(20));
    }
    ASSERT_GT(calls->load(), 0);
    EXPECT_EQ(metrics->accepted, 1U);
    EXPECT_EQ(metrics->rejected, 1U);
    EXPECT_EQ(metrics->sessions, 1U);
    EXPECT_EQ(metrics->active, 0U);
    EXPECT_EQ(metrics->auth_failures, 1U);
}

TEST_F(SmtpServerTest, EhloAdvertisesL3Capabilities) {
    server_->stop();
    server_ = make_unique<smtp_server>(ports(0), ctx_, 1);
    smtp_server::config cfg;
    cfg.session.hostname = "nexus.test";
    cfg.session.allow_plaintext_auth = true;
    cfg.session.timeout = milliseconds(5000);
    ASSERT_TRUE(server_->set_config(cfg));
    server_->set_authenticator(
            [](const string_view user, const string_view password) { return user == "user" && password == "pass"; });
    install_scram_provider(*server_);
    install_oauth_validator(*server_);
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", tls_mode::none);
    EXPECT_TRUE(client.has_capability("SMTPUTF8"));
    EXPECT_TRUE(client.has_capability("DSN"));
    EXPECT_TRUE(client.has_capability("ENHANCEDSTATUSCODES"));
    EXPECT_TRUE(client.has_capability("AUTH"));
    EXPECT_TRUE(client.has_capability("PLAIN"));
    EXPECT_TRUE(client.has_capability("LOGIN"));
    EXPECT_TRUE(client.has_capability("SCRAM-SHA-256"));
    EXPECT_TRUE(client.has_capability("OAUTHBEARER"));
    EXPECT_TRUE(client.has_capability("XOAUTH2"));
    client.disconnect();
}
