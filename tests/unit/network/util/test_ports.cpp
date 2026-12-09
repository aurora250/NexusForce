#include <NeForce/network/util/ports.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class PortsTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(PortsTest, DefaultConstructor) {
    ports p;
    EXPECT_EQ(p.port, ports::undef);
    EXPECT_EQ(p.value(), 0u);
    EXPECT_FALSE(static_cast<bool>(p));
}

TEST_F(PortsTest, EnumConstructor) {
    ports p(ports::http);
    EXPECT_EQ(p.port, ports::http);
    EXPECT_EQ(p.value(), 80u);
    EXPECT_TRUE(static_cast<bool>(p));
}

TEST_F(PortsTest, Uint16Constructor) {
    ports p(static_cast<uint16_t>(443));
    EXPECT_EQ(p.port, ports::https);
    EXPECT_EQ(p.value(), 443u);
    EXPECT_TRUE(static_cast<bool>(p));
}

TEST_F(PortsTest, BoolConversion) {
    ports undef;
    EXPECT_FALSE(static_cast<bool>(undef));

    ports http(ports::http);
    EXPECT_TRUE(static_cast<bool>(http));

    ports custom(static_cast<uint16_t>(8080));
    EXPECT_TRUE(static_cast<bool>(custom));
}

TEST_F(PortsTest, Uint16Conversion) {
    ports p(ports::ssh);
    uint16_t val = static_cast<uint16_t>(p);
    EXPECT_EQ(val, 22u);
}

TEST_F(PortsTest, ValueMethod) {
    ports p(ports::dns);
    EXPECT_EQ(p.value(), 53u);
}

TEST_F(PortsTest, IsWellKnown) {
    ports undef;
    EXPECT_TRUE(undef.is_well_known());

    ports http(ports::http);
    EXPECT_TRUE(http.is_well_known());

    ports https(ports::https);
    EXPECT_TRUE(https.is_well_known());

    ports max_well_known(static_cast<uint16_t>(1023));
    EXPECT_TRUE(max_well_known.is_well_known());

    ports registered(static_cast<uint16_t>(1024));
    EXPECT_FALSE(registered.is_well_known());

    ports dynamic(static_cast<uint16_t>(49152));
    EXPECT_FALSE(dynamic.is_well_known());

    ports mysql(ports::mysql);
    EXPECT_FALSE(mysql.is_well_known());
}

TEST_F(PortsTest, IsRegistered) {
    ports undef;
    EXPECT_FALSE(undef.is_registered());

    ports http(ports::http);
    EXPECT_FALSE(http.is_registered());

    ports min_registered(static_cast<uint16_t>(1024));
    EXPECT_TRUE(min_registered.is_registered());

    ports mysql(ports::mysql);
    EXPECT_TRUE(mysql.is_registered());

    ports postgresql(ports::postgresql);
    EXPECT_TRUE(postgresql.is_registered());

    ports redis(ports::redis);
    EXPECT_TRUE(redis.is_registered());

    ports max_registered(static_cast<uint16_t>(49151));
    EXPECT_TRUE(max_registered.is_registered());

    ports dynamic(static_cast<uint16_t>(49152));
    EXPECT_FALSE(dynamic.is_registered());
}

TEST_F(PortsTest, IsDynamic) {
    ports undef;
    EXPECT_FALSE(undef.is_dynamic());

    ports http(ports::http);
    EXPECT_FALSE(http.is_dynamic());

    ports registered(static_cast<uint16_t>(49151));
    EXPECT_FALSE(registered.is_dynamic());

    ports min_dynamic(static_cast<uint16_t>(49152));
    EXPECT_TRUE(min_dynamic.is_dynamic());

    ports max_dynamic(static_cast<uint16_t>(65535));
    EXPECT_TRUE(max_dynamic.is_dynamic());
}

TEST_F(PortsTest, ParseHttp) {
    EXPECT_EQ(ports::parse("http"), ports::http);
    EXPECT_EQ(ports::parse("HTTP"), ports::http);
    EXPECT_EQ(ports::parse("Http"), ports::http);
    EXPECT_EQ(ports::parse("hTtP"), ports::http);
}

TEST_F(PortsTest, ParseWs) {
    EXPECT_EQ(ports::parse("ws"), ports::ws);
    EXPECT_EQ(ports::parse("WS"), ports::ws);
    EXPECT_EQ(ports::parse("Ws"), ports::ws);
}

TEST_F(PortsTest, ParseHttps) {
    EXPECT_EQ(ports::parse("https"), ports::https);
    EXPECT_EQ(ports::parse("HTTPS"), ports::https);
    EXPECT_EQ(ports::parse("Https"), ports::https);
}

TEST_F(PortsTest, ParseWss) {
    EXPECT_EQ(ports::parse("wss"), ports::wss);
    EXPECT_EQ(ports::parse("WSS"), ports::wss);
    EXPECT_EQ(ports::parse("Wss"), ports::wss);
}

TEST_F(PortsTest, ParseFtp) {
    EXPECT_EQ(ports::parse("ftp"), ports::ftp);
    EXPECT_EQ(ports::parse("FTP"), ports::ftp);
}

TEST_F(PortsTest, ParseFtpData) {
    EXPECT_EQ(ports::parse("ftp-data"), ports::ftp_data);
    EXPECT_EQ(ports::parse("FTP-DATA"), ports::ftp_data);
}

TEST_F(PortsTest, ParseTftp) {
    EXPECT_EQ(ports::parse("tftp"), ports::tftp);
    EXPECT_EQ(ports::parse("TFTP"), ports::tftp);
}

TEST_F(PortsTest, ParseSsh) {
    EXPECT_EQ(ports::parse("ssh"), ports::ssh);
    EXPECT_EQ(ports::parse("SSH"), ports::ssh);
}

TEST_F(PortsTest, ParseTelnet) {
    EXPECT_EQ(ports::parse("telnet"), ports::telnet);
    EXPECT_EQ(ports::parse("TELNET"), ports::telnet);
}

TEST_F(PortsTest, ParseSmtp) {
    EXPECT_EQ(ports::parse("smtp"), ports::smtp);
    EXPECT_EQ(ports::parse("SMTP"), ports::smtp);
}

TEST_F(PortsTest, ParseSmtps) {
    EXPECT_EQ(ports::parse("smtps"), ports::smtps);
    EXPECT_EQ(ports::parse("SMTPS"), ports::smtps);
}

TEST_F(PortsTest, ParseSmtpSubmit) {
    EXPECT_EQ(ports::parse("smtp-submit"), ports::smtp_submit);
    EXPECT_EQ(ports::parse("SMTP-SUBMIT"), ports::smtp_submit);
    EXPECT_EQ(ports::parse("submission"), ports::smtp_submit);
    EXPECT_EQ(ports::parse("SUBMISSION"), ports::smtp_submit);
}

TEST_F(PortsTest, ParsePop3) {
    EXPECT_EQ(ports::parse("pop3"), ports::pop3);
    EXPECT_EQ(ports::parse("POP3"), ports::pop3);
}

TEST_F(PortsTest, ParsePop3s) {
    EXPECT_EQ(ports::parse("pop3s"), ports::pop3s);
    EXPECT_EQ(ports::parse("POP3S"), ports::pop3s);
}

TEST_F(PortsTest, ParseImap) {
    EXPECT_EQ(ports::parse("imap"), ports::imap);
    EXPECT_EQ(ports::parse("IMAP"), ports::imap);
}

TEST_F(PortsTest, ParseImaps) {
    EXPECT_EQ(ports::parse("imaps"), ports::imaps);
    EXPECT_EQ(ports::parse("IMAPS"), ports::imaps);
}

TEST_F(PortsTest, ParseDns) {
    EXPECT_EQ(ports::parse("dns"), ports::dns);
    EXPECT_EQ(ports::parse("DNS"), ports::dns);
}

TEST_F(PortsTest, ParseLdap) {
    EXPECT_EQ(ports::parse("ldap"), ports::ldap);
    EXPECT_EQ(ports::parse("LDAP"), ports::ldap);
}

TEST_F(PortsTest, ParseLdaps) {
    EXPECT_EQ(ports::parse("ldaps"), ports::ldaps);
    EXPECT_EQ(ports::parse("LDAPS"), ports::ldaps);
}

TEST_F(PortsTest, ParseDhcpServer) {
    EXPECT_EQ(ports::parse("dhcp-server"), ports::dhcp_server);
    EXPECT_EQ(ports::parse("DHCP-SERVER"), ports::dhcp_server);
    EXPECT_EQ(ports::parse("dhcps"), ports::dhcp_server);
    EXPECT_EQ(ports::parse("DHCPS"), ports::dhcp_server);
}

TEST_F(PortsTest, ParseDhcpClient) {
    EXPECT_EQ(ports::parse("dhcp-client"), ports::dhcp_client);
    EXPECT_EQ(ports::parse("DHCP-CLIENT"), ports::dhcp_client);
    EXPECT_EQ(ports::parse("dhcpc"), ports::dhcp_client);
    EXPECT_EQ(ports::parse("DHCPC"), ports::dhcp_client);
}

TEST_F(PortsTest, ParseNtp) {
    EXPECT_EQ(ports::parse("ntp"), ports::ntp);
    EXPECT_EQ(ports::parse("NTP"), ports::ntp);
}

TEST_F(PortsTest, ParseSnmp) {
    EXPECT_EQ(ports::parse("snmp"), ports::snmp);
    EXPECT_EQ(ports::parse("SNMP"), ports::snmp);
}

TEST_F(PortsTest, ParseSnmpTrap) {
    EXPECT_EQ(ports::parse("snmp-trap"), ports::snmp_trap);
    EXPECT_EQ(ports::parse("SNMP-TRAP"), ports::snmp_trap);
    EXPECT_EQ(ports::parse("snmptrap"), ports::snmp_trap);
    EXPECT_EQ(ports::parse("SNMPTRAP"), ports::snmp_trap);
}

TEST_F(PortsTest, ParseSmb) {
    EXPECT_EQ(ports::parse("smb"), ports::smb);
    EXPECT_EQ(ports::parse("SMB"), ports::smb);
    EXPECT_EQ(ports::parse("cifs"), ports::smb);
    EXPECT_EQ(ports::parse("CIFS"), ports::smb);
}

TEST_F(PortsTest, ParseMysql) {
    EXPECT_EQ(ports::parse("mysql"), ports::mysql);
    EXPECT_EQ(ports::parse("MYSQL"), ports::mysql);
}

TEST_F(PortsTest, ParsePostgresql) {
    EXPECT_EQ(ports::parse("postgresql"), ports::postgresql);
    EXPECT_EQ(ports::parse("POSTGRESQL"), ports::postgresql);
    EXPECT_EQ(ports::parse("postgres"), ports::postgresql);
    EXPECT_EQ(ports::parse("POSTGRES"), ports::postgresql);
}

TEST_F(PortsTest, ParseRedis) {
    EXPECT_EQ(ports::parse("redis"), ports::redis);
    EXPECT_EQ(ports::parse("REDIS"), ports::redis);
}

TEST_F(PortsTest, ParseMongodb) {
    EXPECT_EQ(ports::parse("mongodb"), ports::mongodb);
    EXPECT_EQ(ports::parse("MONGODB"), ports::mongodb);
    EXPECT_EQ(ports::parse("mongo"), ports::mongodb);
    EXPECT_EQ(ports::parse("MONGO"), ports::mongodb);
}

TEST_F(PortsTest, ParseUnknown) {
    EXPECT_EQ(ports::parse("unknown"), ports::undef);
    EXPECT_EQ(ports::parse(""), ports::undef);
    EXPECT_EQ(ports::parse("xyz"), ports::undef);
    EXPECT_EQ(ports::parse("8080"), ports::undef);
}

TEST_F(PortsTest, ToStringWebSocket) {
    ports http(ports::http);
    EXPECT_EQ(http.to_string(), "http");
    EXPECT_EQ(http.to_string(false), "http");
    EXPECT_EQ(http.to_string(true), "ws");

    ports https(ports::https);
    EXPECT_EQ(https.to_string(), "https");
    EXPECT_EQ(https.to_string(false), "https");
    EXPECT_EQ(https.to_string(true), "wss");
}

TEST_F(PortsTest, ToStringFtp) {
    ports p(ports::ftp_data);
    EXPECT_EQ(p.to_string(), "ftp-data");
    EXPECT_EQ(p.to_string(true), "ftp-data");

    ports ftp(ports::ftp);
    EXPECT_EQ(ftp.to_string(), "ftp");
}

TEST_F(PortsTest, ToStringTftp) {
    ports p(ports::tftp);
    EXPECT_EQ(p.to_string(), "tftp");
}

TEST_F(PortsTest, ToStringSsh) {
    ports p(ports::ssh);
    EXPECT_EQ(p.to_string(), "ssh");
}

TEST_F(PortsTest, ToStringTelnet) {
    ports p(ports::telnet);
    EXPECT_EQ(p.to_string(), "telnet");
}

TEST_F(PortsTest, ToStringSmtp) {
    ports p(ports::smtp);
    EXPECT_EQ(p.to_string(), "smtp");
}

TEST_F(PortsTest, ToStringSmtps) {
    ports p(ports::smtps);
    EXPECT_EQ(p.to_string(), "smtps");
}

TEST_F(PortsTest, ToStringSmtpSubmit) {
    ports p(ports::smtp_submit);
    EXPECT_EQ(p.to_string(), "smtp-submit");
}

TEST_F(PortsTest, ToStringPop3) {
    ports p(ports::pop3);
    EXPECT_EQ(p.to_string(), "pop3");
}

TEST_F(PortsTest, ToStringPop3s) {
    ports p(ports::pop3s);
    EXPECT_EQ(p.to_string(), "pop3s");
}

TEST_F(PortsTest, ToStringImap) {
    ports p(ports::imap);
    EXPECT_EQ(p.to_string(), "imap");
}

TEST_F(PortsTest, ToStringImaps) {
    ports p(ports::imaps);
    EXPECT_EQ(p.to_string(), "imaps");
}

TEST_F(PortsTest, ToStringDns) {
    ports p(ports::dns);
    EXPECT_EQ(p.to_string(), "dns");
}

TEST_F(PortsTest, ToStringLdap) {
    ports p(ports::ldap);
    EXPECT_EQ(p.to_string(), "ldap");
}

TEST_F(PortsTest, ToStringLdaps) {
    ports p(ports::ldaps);
    EXPECT_EQ(p.to_string(), "ldaps");
}

TEST_F(PortsTest, ToStringDhcpServer) {
    ports p(ports::dhcp_server);
    EXPECT_EQ(p.to_string(), "dhcp-server");
}

TEST_F(PortsTest, ToStringDhcpClient) {
    ports p(ports::dhcp_client);
    EXPECT_EQ(p.to_string(), "dhcp-client");
}

TEST_F(PortsTest, ToStringNtp) {
    ports p(ports::ntp);
    EXPECT_EQ(p.to_string(), "ntp");
}

TEST_F(PortsTest, ToStringSnmp) {
    ports p(ports::snmp);
    EXPECT_EQ(p.to_string(), "snmp");
}

TEST_F(PortsTest, ToStringSnmpTrap) {
    ports p(ports::snmp_trap);
    EXPECT_EQ(p.to_string(), "snmp-trap");
}

TEST_F(PortsTest, ToStringSmb) {
    ports p(ports::smb);
    EXPECT_EQ(p.to_string(), "smb");
}

TEST_F(PortsTest, ToStringMysql) {
    ports p(ports::mysql);
    EXPECT_EQ(p.to_string(), "mysql");
}

TEST_F(PortsTest, ToStringPostgresql) {
    ports p(ports::postgresql);
    EXPECT_EQ(p.to_string(), "postgresql");
}

TEST_F(PortsTest, ToStringRedis) {
    ports p(ports::redis);
    EXPECT_EQ(p.to_string(), "redis");
}

TEST_F(PortsTest, ToStringMongodb) {
    ports p(ports::mongodb);
    EXPECT_EQ(p.to_string(), "mongodb");
}

TEST_F(PortsTest, ToStringUnknown) {
    ports undef;
    EXPECT_EQ(undef.to_string(), "");

    ports custom(static_cast<uint16_t>(8080));
    EXPECT_EQ(custom.to_string(), "");
}

TEST_F(PortsTest, EqualityOperators) {
    ports lhs(ports::http);
    ports rhs(ports::http);
    ports other(ports::https);

    EXPECT_TRUE(lhs == rhs);
    EXPECT_FALSE(lhs == other);
    EXPECT_TRUE(lhs != other);
    EXPECT_FALSE(lhs != rhs);

    EXPECT_TRUE(lhs == ports::http);
    EXPECT_FALSE(lhs == ports::https);
    EXPECT_TRUE(lhs != ports::https);
    EXPECT_FALSE(lhs != ports::http);

    EXPECT_TRUE(ports::http == lhs);
    EXPECT_FALSE(ports::https == lhs);
    EXPECT_TRUE(ports::https != lhs);
    EXPECT_FALSE(ports::http != lhs);

    EXPECT_TRUE(lhs == uint16_t(80));
    EXPECT_FALSE(lhs == uint16_t(443));
    EXPECT_TRUE(lhs != uint16_t(443));
    EXPECT_FALSE(lhs != uint16_t(80));

    EXPECT_TRUE(uint16_t(80) == lhs);
    EXPECT_FALSE(uint16_t(443) == lhs);
    EXPECT_TRUE(uint16_t(443) != lhs);
    EXPECT_FALSE(uint16_t(80) != lhs);
}

TEST_F(PortsTest, EqualityWithUndef) {
    ports undef1;
    ports undef2;

    EXPECT_TRUE(undef1 == undef2);
    EXPECT_TRUE(undef1 == ports::undef);
    EXPECT_TRUE(ports::undef == undef1);
    EXPECT_TRUE(undef1 == uint16_t(0));
    EXPECT_TRUE(uint16_t(0) == undef1);

    EXPECT_FALSE(undef1 != undef2);
}

TEST_F(PortsTest, EqualityWithEnum) {
    ports lhs(ports::ssh);
    EXPECT_TRUE(lhs == ports::raw::ssh);
    EXPECT_FALSE(lhs == ports::raw::telnet);
    EXPECT_TRUE(lhs != ports::raw::telnet);
    EXPECT_FALSE(lhs != ports::raw::ssh);

    EXPECT_TRUE(ports::raw::ssh == lhs);
    EXPECT_FALSE(ports::raw::telnet == lhs);
    EXPECT_TRUE(ports::raw::telnet != lhs);
    EXPECT_FALSE(ports::raw::ssh != lhs);
}

TEST_F(PortsTest, ConstexprPortValues) {
    constexpr ports http(ports::http);
    constexpr ports undef;
    constexpr ports from_uint(static_cast<uint16_t>(22));

    static_assert(http.port == ports::http);
    static_assert(undef.port == ports::undef);
    static_assert(from_uint.port == ports::ssh);
    static_assert(http.value() == 80u);
    static_assert(undef.value() == 0u);
    static_assert(from_uint.value() == 22u);
}

TEST_F(PortsTest, ConstexprBoolConversion) {
    constexpr ports http(ports::http);
    constexpr ports undef;

    static_assert(static_cast<bool>(http));
    static_assert(!static_cast<bool>(undef));
}

TEST_F(PortsTest, ConstexprRangeChecks) {
    constexpr ports http(ports::http);
    constexpr ports mysql(ports::mysql);
    constexpr ports dynamic(static_cast<uint16_t>(60000));

    static_assert(http.is_well_known());
    static_assert(!http.is_registered());
    static_assert(!http.is_dynamic());

    static_assert(!mysql.is_well_known());
    static_assert(mysql.is_registered());
    static_assert(!mysql.is_dynamic());

    static_assert(!dynamic.is_well_known());
    static_assert(!dynamic.is_registered());
    static_assert(dynamic.is_dynamic());
}

TEST_F(PortsTest, ConstexprEquality) {
    constexpr ports lhs(ports::http);
    constexpr ports rhs(ports::http);
    constexpr ports other(ports::https);

    static_assert(lhs == rhs);
    static_assert(lhs != other);
    static_assert(lhs == uint16_t(80));
    static_assert(lhs != uint16_t(443));
    static_assert(uint16_t(80) == lhs);
}
