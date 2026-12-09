#include <NeForce/network/smtp/smtp_client.hpp>
#include <NeForce/network/smtp/smtp_socket.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <gtest/gtest.h>
#include "../../../helper/async.hpp"
using namespace neforce;
using namespace neforce::smtp;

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
    const auto outcome = test::run(ioc, smtp.async_connect(invalid, "localhost", tls_mode::none, nullptr, ""));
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
    const auto outcome = test::run(ioc, smtp.async_connect(addr, "localhost", tls_mode::none, nullptr, ""), seconds(3));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
    EXPECT_FALSE(smtp.is_connected());
}
