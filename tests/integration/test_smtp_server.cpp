#include <NeForce/core/file/path.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
#include <NeForce/network/smtp/smtp_security.hpp>
#include <NeForce/network/smtp/smtp_server.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include "../helper/utils.hpp"
#ifdef NEFORCE_STANDARD_20
#    include <NeForce/core/async/coroutine/task.hpp>
#    include "../helper/async.hpp"
#endif
#include <gtest/gtest.h>
using namespace neforce;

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

    bool wait_ready(const string& file, const process& child, const int timeout_ms = 5000) {
        const auto deadline = steady_clock::now() + milliseconds(timeout_ms);
        while (steady_clock::now() < deadline) {
            if (path(file).exists()) {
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
        client.connect(ip_address::loopback(port_), "client.test", smtp_client::tls_mode::none);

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
    client.connect(ip_address::loopback(server_->port()), "client.test", smtp_client::tls_mode::none);
    smtp_message message;
    message.from = "sender@example.com";
    message.to = {"to@example.com"};
    EXPECT_THROW(client.send(message), smtp_exception);
    client.authenticate("user", "pass", smtp_client::auth_method::plain);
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
    client.connect(ip_address::loopback(server_->port()), "client.test", smtp_client::tls_mode::none);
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
    client.connect(ip_address::loopback(server_->port()), "client.test", smtp_client::tls_mode::implicit, &client_tls,
                   "localhost");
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
    client.connect(ip_address::loopback(server_->port()), "client.test", smtp_client::tls_mode::starttls, &client_tls,
                   "localhost");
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
    client.connect(ip_address::loopback(server_->port()), "client.test", smtp_client::tls_mode::none);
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
    cfg.session.max_message_size = 128;
    ASSERT_TRUE(server_->set_config(cfg));
    server_->set_message_handler([this](const smtp_transaction& transaction) {
        lock<mutex> lk(mutex_);
        last_ = transaction;
    });
    ASSERT_TRUE(server_->start());

    smtp_client client;
    client.connect(ip_address::loopback(server_->port()), "client.test", smtp_client::tls_mode::none);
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
    client.connect(ip_address::loopback(server_->port()), "client.test", smtp_client::tls_mode::none);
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
    second.connect(ip_address::loopback(server_->port()), "client.test", smtp_client::tls_mode::none);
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
    client.connect(ip_address::loopback(port_), "client.test", smtp_client::tls_mode::none);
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
    client.connect(ip_address::loopback(port_), "client.test", smtp_client::tls_mode::none);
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
    EXPECT_THROW(anonymous.connect(ip_address::loopback(server_->port()), "client.test",
                                   smtp_client::tls_mode::implicit, &no_cert, "localhost"),
                 smtp_exception);

    ssl_context with_cert(ssl_method::tls_client);
    ASSERT_TRUE(with_cert.load_certificate(server_cert, server_key));
    with_cert.set_verify_mode(ssl_verify::none);
    smtp_client authenticated;
    try {
        authenticated.connect(ip_address::loopback(server_->port()), "client.test", smtp_client::tls_mode::implicit,
                              &with_cert, "localhost");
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
    client.connect(ip_address::loopback(server_->port()), "client.test", smtp_client::tls_mode::none);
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
    const string ready_file = path::current_path().str() + "/smtp_python_ready_" + to_string(port.value()) + ".tmp";
    ::remove(ready_file.data());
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
        child.start(python_executable(), {"-u", "-c", script, to_string(port.value()), ready_file});
    } catch (const exception&) {
        GTEST_SKIP() << "python is not available";
    }
    if (!wait_ready(ready_file, child)) {
        child.terminate();
        ::remove(ready_file.data());
        GTEST_SKIP() << "python SMTP server did not start: " << child.stderr_output().data();
    }

    smtp_client client;
    client.connect(ip_address::loopback(port), "client.test", smtp_client::tls_mode::none);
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
        client.connect(ip_address::loopback(port), "client.test", smtp_client::tls_mode::none);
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
        client.connect(ip_address::loopback(port), "client.test", smtp_client::tls_mode::none);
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
        client.connect(ip_address::loopback(port), "client.test", smtp_client::tls_mode::none);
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
        client.connect(ip_address::loopback(port), "client.test", smtp_client::tls_mode::none);
        client.authenticate("async-user", "async-pass", smtp_client::auth_method::login);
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
        client.connect(ip_address::loopback(port), "client.test", smtp_client::tls_mode::none);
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
                client.connect(ip_address::loopback(port), "client.test", smtp_client::tls_mode::none);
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
