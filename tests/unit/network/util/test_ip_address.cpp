#include <NeForce/network/util/ip_address.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class IpAddressTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(IpAddressTest, DefaultConstructor) {
    ip_address addr;
    EXPECT_FALSE(addr.is_valid());
    EXPECT_FALSE(addr.is_ipv4());
    EXPECT_FALSE(addr.is_ipv6());
}

TEST_F(IpAddressTest, ConstructorFromSockaddrIn) {
    const auto parsed = ip_address::parse("192.168.1.1", ports(8080u));
    ASSERT_TRUE(parsed.has_value());
    ::sockaddr_in a4{};
    memory_copy(&a4, parsed->data(), sizeof(a4));

    ip_address addr(a4);
    EXPECT_TRUE(addr.is_valid());
    EXPECT_TRUE(addr.is_ipv4());
    EXPECT_FALSE(addr.is_ipv6());
    EXPECT_EQ(addr.address_family(), ip_family::inet4);
    EXPECT_EQ(addr.port(), ports(8080u));
}

TEST_F(IpAddressTest, ConstructorFromSockaddrIn6) {
    const auto parsed = ip_address::parse("::1", ports(443u));
    ASSERT_TRUE(parsed.has_value());
    ::sockaddr_in6 a6{};
    memory_copy(&a6, parsed->data(), sizeof(a6));

    ip_address addr(a6);
    EXPECT_TRUE(addr.is_valid());
    EXPECT_FALSE(addr.is_ipv4());
    EXPECT_TRUE(addr.is_ipv6());
    EXPECT_EQ(addr.address_family(), ip_family::inet6);
    EXPECT_EQ(addr.port(), ports(443u));
}

TEST_F(IpAddressTest, CopyConstructor) {
    const auto parsed = ip_address::parse("10.0.0.1", ports(80u));
    ASSERT_TRUE(parsed.has_value());
    ::sockaddr_in a4{};
    memory_copy(&a4, parsed->data(), sizeof(a4));

    ip_address addr1(a4);
    ip_address addr2(addr1);

    EXPECT_TRUE(addr2.is_valid());
    EXPECT_TRUE(addr2.is_ipv4());
    EXPECT_EQ(addr2.address_family(), ip_family::inet4);
    EXPECT_EQ(addr2.port(), ports(80u));
    EXPECT_EQ(addr1, addr2);
}

TEST_F(IpAddressTest, CopyAssignment) {
    const auto parsed = ip_address::parse("10.0.0.1", ports(80u));
    ASSERT_TRUE(parsed.has_value());
    ::sockaddr_in a4{};
    memory_copy(&a4, parsed->data(), sizeof(a4));

    ip_address addr1(a4);
    ip_address addr2;
    addr2 = addr1;

    EXPECT_TRUE(addr2.is_valid());
    EXPECT_TRUE(addr2.is_ipv4());
    EXPECT_EQ(addr1, addr2);
}

TEST_F(IpAddressTest, MoveConstructor) {
    const auto parsed = ip_address::parse("10.0.0.1", ports(80u));
    ASSERT_TRUE(parsed.has_value());
    ::sockaddr_in a4{};
    memory_copy(&a4, parsed->data(), sizeof(a4));

    ip_address addr1(a4);
    ip_address addr2(move(addr1));

    EXPECT_TRUE(addr2.is_valid());
    EXPECT_TRUE(addr2.is_ipv4());
}

TEST_F(IpAddressTest, MoveAssignment) {
    const auto parsed = ip_address::parse("10.0.0.1", ports(80u));
    ASSERT_TRUE(parsed.has_value());
    ::sockaddr_in a4{};
    memory_copy(&a4, parsed->data(), sizeof(a4));

    ip_address addr1(a4);
    ip_address addr2;
    addr2 = move(addr1);

    EXPECT_TRUE(addr2.is_valid());
    EXPECT_TRUE(addr2.is_ipv4());
}

TEST_F(IpAddressTest, IsValid) {
    ip_address invalid;
    EXPECT_FALSE(invalid.is_valid());

    auto valid = ip_address::loopback(ports(80u), ip_family::inet4);
    EXPECT_TRUE(valid.is_valid());
}

TEST_F(IpAddressTest, IsIpv4) {
    auto addr = ip_address::loopback(ports(80u), ip_family::inet4);
    EXPECT_TRUE(addr.is_ipv4());
    EXPECT_FALSE(addr.is_ipv6());
}

TEST_F(IpAddressTest, IsIpv6) {
    auto addr = ip_address::loopback(ports(80u), ip_family::inet6);
    EXPECT_FALSE(addr.is_ipv4());
    EXPECT_TRUE(addr.is_ipv6());
}

TEST_F(IpAddressTest, AnyIpv4) {
    auto addr = ip_address::any(ports(8080u), ip_family::inet4);
    EXPECT_TRUE(addr.is_valid());
    EXPECT_TRUE(addr.is_ipv4());
    EXPECT_EQ(addr.address_family(), ip_family::inet4);
    EXPECT_EQ(addr.port(), ports(8080u));
    EXPECT_NE(addr.size(), 0);
}

TEST_F(IpAddressTest, AnyIpv6) {
    auto addr = ip_address::any(ports(8443u), ip_family::inet6);
    EXPECT_TRUE(addr.is_valid());
    EXPECT_TRUE(addr.is_ipv6());
    EXPECT_EQ(addr.address_family(), ip_family::inet6);
    EXPECT_EQ(addr.port(), ports(8443u));
    EXPECT_NE(addr.size(), 0);
}

TEST_F(IpAddressTest, AnyDefaultPort) {
    auto addr = ip_address::any();
    EXPECT_TRUE(addr.is_valid());
    EXPECT_EQ(addr.port(), ports::undef);
}

TEST_F(IpAddressTest, AnyDefaultFamily) {
    auto addr = ip_address::any(ports(80u));
    EXPECT_TRUE(addr.is_valid());
    EXPECT_TRUE(addr.is_ipv4());
    EXPECT_EQ(addr.address_family(), ip_family::inet4);
}

TEST_F(IpAddressTest, LoopbackIpv4) {
    auto addr = ip_address::loopback(ports(22u), ip_family::inet4);
    EXPECT_TRUE(addr.is_valid());
    EXPECT_TRUE(addr.is_ipv4());
    EXPECT_EQ(addr.address_family(), ip_family::inet4);
    EXPECT_EQ(addr.port(), ports(22u));
    EXPECT_NE(addr.size(), 0);
}

TEST_F(IpAddressTest, LoopbackIpv6) {
    auto addr = ip_address::loopback(ports(443u), ip_family::inet6);
    EXPECT_TRUE(addr.is_valid());
    EXPECT_TRUE(addr.is_ipv6());
    EXPECT_EQ(addr.address_family(), ip_family::inet6);
    EXPECT_EQ(addr.port(), ports(443u));
    EXPECT_NE(addr.size(), 0);
}

TEST_F(IpAddressTest, LoopbackDefaultPort) {
    auto addr = ip_address::loopback();
    EXPECT_TRUE(addr.is_valid());
    EXPECT_EQ(addr.port(), ports::undef);
}

TEST_F(IpAddressTest, LoopbackDefaultFamily) {
    auto addr = ip_address::loopback(ports(53u));
    EXPECT_TRUE(addr.is_valid());
    EXPECT_TRUE(addr.is_ipv4());
    EXPECT_EQ(addr.address_family(), ip_family::inet4);
}

TEST_F(IpAddressTest, DataConstValidIpv4) {
    auto addr = ip_address::loopback(ports(80u), ip_family::inet4);
    const ::sockaddr* sa = addr.data();
    EXPECT_NE(sa, nullptr);
    EXPECT_EQ(sa->sa_family, AF_INET);
}

TEST_F(IpAddressTest, DataConstValidIpv6) {
    auto addr = ip_address::loopback(ports(80u), ip_family::inet6);
    const ::sockaddr* sa = addr.data();
    EXPECT_NE(sa, nullptr);
    EXPECT_EQ(sa->sa_family, AF_INET6);
}

TEST_F(IpAddressTest, DataConstInvalid) {
    ip_address addr;
    const ::sockaddr* sa = addr.data();
    EXPECT_EQ(sa, nullptr);
}

TEST_F(IpAddressTest, DataNonConstValid) {
    auto addr = ip_address::loopback(ports(80u), ip_family::inet4);
    ::sockaddr* sa = addr.data();
    EXPECT_NE(sa, nullptr);
    EXPECT_EQ(sa->sa_family, AF_INET);
}

TEST_F(IpAddressTest, DataNonConstInvalid) {
    ip_address addr;
    ::sockaddr* sa = addr.data();
    EXPECT_EQ(sa, nullptr);
}

TEST_F(IpAddressTest, SizeIpv4) {
    auto addr = ip_address::loopback(ports(80u), ip_family::inet4);
    EXPECT_EQ(addr.size(), static_cast<int>(sizeof(::sockaddr_in)));
}

TEST_F(IpAddressTest, SizeIpv6) {
    auto addr = ip_address::loopback(ports(80u), ip_family::inet6);
    EXPECT_EQ(addr.size(), static_cast<int>(sizeof(::sockaddr_in6)));
}

TEST_F(IpAddressTest, SizeInvalid) {
    ip_address addr;
    EXPECT_EQ(addr.size(), 0);
}

TEST_F(IpAddressTest, AddressAccessorIpv4) {
    auto addr = ip_address::loopback(ports(80u), ip_family::inet4);
    const auto& var = addr.address();
    EXPECT_TRUE(var.holds_alternative<::sockaddr_in>());
    EXPECT_FALSE(var.holds_alternative<::sockaddr_in6>());
    EXPECT_FALSE(var.holds_alternative<none_t>());
}

TEST_F(IpAddressTest, AddressAccessorIpv6) {
    auto addr = ip_address::loopback(ports(80u), ip_family::inet6);
    const auto& var = addr.address();
    EXPECT_FALSE(var.holds_alternative<::sockaddr_in>());
    EXPECT_TRUE(var.holds_alternative<::sockaddr_in6>());
    EXPECT_FALSE(var.holds_alternative<none_t>());
}

TEST_F(IpAddressTest, AddressAccessorInvalid) {
    ip_address addr;
    const auto& var = addr.address();
    EXPECT_TRUE(var.holds_alternative<none_t>());
}

TEST_F(IpAddressTest, FamilyIpv4) {
    auto addr = ip_address::loopback(ports::undef, ip_family::inet4);
    EXPECT_EQ(addr.address_family(), ip_family::inet4);
}

TEST_F(IpAddressTest, FamilyIpv6) {
    auto addr = ip_address::loopback(ports::undef, ip_family::inet6);
    EXPECT_EQ(addr.address_family(), ip_family::inet6);
}

TEST_F(IpAddressTest, FamilyInvalid) {
    ip_address addr;
    EXPECT_EQ(addr.address_family(), ip_family::undef);
}

TEST_F(IpAddressTest, PortIpv4) {
    auto addr = ip_address::loopback(ports(25u), ip_family::inet4);
    EXPECT_EQ(addr.port(), ports(25u));
}

TEST_F(IpAddressTest, PortIpv6) {
    auto addr = ip_address::loopback(ports(993u), ip_family::inet6);
    EXPECT_EQ(addr.port(), ports(993u));
}

TEST_F(IpAddressTest, PortInvalid) {
    ip_address addr;
    EXPECT_EQ(addr.port(), ports::undef);
}

TEST_F(IpAddressTest, ToStringIpv4) {
    auto addr = ip_address::loopback(ports(8080u), ip_family::inet4);
    string str = addr.to_string();
    EXPECT_EQ(str, "127.0.0.1:8080");
}

TEST_F(IpAddressTest, ToStringIpv6) {
    auto addr = ip_address::loopback(ports(443u), ip_family::inet6);
    string str = addr.to_string();
    EXPECT_EQ(str, "[::1]:443");
}

TEST_F(IpAddressTest, ToIpStringIpv4OmitsPort) {
    auto addr = ip_address::loopback(ports(8080u), ip_family::inet4);
    EXPECT_EQ(addr.to_ip_string(), "127.0.0.1");
}

TEST_F(IpAddressTest, ToIpStringIpv6OmitsPortAndBrackets) {
    auto addr = ip_address::loopback(ports(443u), ip_family::inet6);
    EXPECT_EQ(addr.to_ip_string(), "::1");
}

TEST_F(IpAddressTest, ToIpStringInvalid) {
    ip_address addr;
    EXPECT_EQ(addr.to_ip_string(), "");
}

TEST_F(IpAddressTest, ToStringInvalid) {
    ip_address addr;
    string str = addr.to_string();
    EXPECT_EQ(str, "");
}

TEST_F(IpAddressTest, ToStringAnyIpv4) {
    auto addr = ip_address::any(ports(80u), ip_family::inet4);
    string str = addr.to_string();
    EXPECT_EQ(str, "0.0.0.0:80");
}

TEST_F(IpAddressTest, ToStringAnyIpv6) {
    auto addr = ip_address::any(ports(80u), ip_family::inet6);
    string str = addr.to_string();
    EXPECT_EQ(str, "[::]:80");
}

TEST_F(IpAddressTest, ParseIpv4) {
    auto result = ip_address::parse("192.168.1.100", ports(9090u));
    EXPECT_TRUE(result.has_value());
    EXPECT_TRUE(result->is_ipv4());
    EXPECT_EQ(result->port(), ports(9090u));
    EXPECT_EQ(result->to_string(), "192.168.1.100:9090");
}

TEST_F(IpAddressTest, ParseIpv6) {
    auto result = ip_address::parse("::1", ports(22u));
    EXPECT_TRUE(result.has_value());
    EXPECT_TRUE(result->is_ipv6());
    EXPECT_EQ(result->port(), ports(22u));
    EXPECT_EQ(result->to_string(), "[::1]:22");
}

TEST_F(IpAddressTest, ParseIpv6Full) {
    auto result = ip_address::parse("2001:db8::1", ports(8443u));
    EXPECT_TRUE(result.has_value());
    EXPECT_TRUE(result->is_ipv6());
    EXPECT_EQ(result->port(), ports(8443u));
}

TEST_F(IpAddressTest, ParseInvalidAddress) {
    auto result = ip_address::parse("invalid_ip", ports(80u));
    EXPECT_FALSE(result.has_value());
}

TEST_F(IpAddressTest, ParseEmptyString) {
    auto result = ip_address::parse("", ports(80u));
    EXPECT_FALSE(result.has_value());
}

TEST_F(IpAddressTest, ParseDomainName) {
    auto result = ip_address::parse("example.com", ports(80u));
    EXPECT_FALSE(result.has_value());
}

TEST_F(IpAddressTest, ParseIpv4DefaultPort) {
    auto result = ip_address::parse("10.0.0.1");
    EXPECT_TRUE(result.has_value());
    EXPECT_TRUE(result->is_ipv4());
    EXPECT_EQ(result->port(), ports::undef);
}

TEST_F(IpAddressTest, EqualitySameIpv4) {
    auto addr1 = ip_address::parse("192.168.1.1", ports(80u));
    auto addr2 = ip_address::parse("192.168.1.1", ports(80u));
    EXPECT_TRUE(addr1.has_value());
    EXPECT_TRUE(addr2.has_value());
    EXPECT_TRUE(*addr1 == *addr2);
    EXPECT_FALSE(*addr1 != *addr2);
}

TEST_F(IpAddressTest, EqualityDifferentIpv4) {
    auto addr1 = ip_address::parse("192.168.1.1", ports(80u));
    auto addr2 = ip_address::parse("192.168.1.2", ports(80u));
    EXPECT_TRUE(addr1.has_value());
    EXPECT_TRUE(addr2.has_value());
    EXPECT_FALSE(*addr1 == *addr2);
    EXPECT_TRUE(*addr1 != *addr2);
}

TEST_F(IpAddressTest, EqualityDifferentPort) {
    auto addr1 = ip_address::parse("192.168.1.1", ports(80u));
    auto addr2 = ip_address::parse("192.168.1.1", ports(443u));
    EXPECT_TRUE(addr1.has_value());
    EXPECT_TRUE(addr2.has_value());
    EXPECT_FALSE(*addr1 == *addr2);
    EXPECT_TRUE(*addr1 != *addr2);
}

TEST_F(IpAddressTest, EqualityDifferentFamily) {
    auto addr1 = ip_address::parse("127.0.0.1", ports(80u));
    auto addr2 = ip_address::parse("::1", ports(80u));
    EXPECT_TRUE(addr1.has_value());
    EXPECT_TRUE(addr2.has_value());
    EXPECT_FALSE(*addr1 == *addr2);
    EXPECT_TRUE(*addr1 != *addr2);
}

TEST_F(IpAddressTest, EqualitySameIpv6) {
    auto addr1 = ip_address::parse("::1", ports(22u));
    auto addr2 = ip_address::parse("::1", ports(22u));
    EXPECT_TRUE(addr1.has_value());
    EXPECT_TRUE(addr2.has_value());
    EXPECT_TRUE(*addr1 == *addr2);
}

TEST_F(IpAddressTest, EqualityDifferentIpv6) {
    auto addr1 = ip_address::parse("::1", ports(22u));
    auto addr2 = ip_address::parse("::2", ports(22u));
    EXPECT_TRUE(addr1.has_value());
    EXPECT_TRUE(addr2.has_value());
    EXPECT_FALSE(*addr1 == *addr2);
}

TEST_F(IpAddressTest, EqualityBothInvalid) {
    ip_address addr1;
    ip_address addr2;
    EXPECT_TRUE(addr1 == addr2);
    EXPECT_FALSE(addr1 != addr2);
}

TEST_F(IpAddressTest, EqualityOneInvalid) {
    ip_address addr1;
    auto addr2 = ip_address::parse("127.0.0.1", ports(80u));
    EXPECT_TRUE(addr2.has_value());
    EXPECT_FALSE(addr1 == *addr2);
    EXPECT_TRUE(addr1 != *addr2);
    EXPECT_FALSE(*addr2 == addr1);
    EXPECT_TRUE(*addr2 != addr1);
}

TEST_F(IpAddressTest, EqualitySameAddressDifferentObjectOrder) {
    auto addr1 = ip_address::loopback(ports(80u), ip_family::inet4);
    auto addr2 = ip_address::loopback(ports(80u), ip_family::inet4);
    EXPECT_TRUE(addr1 == addr2);
    EXPECT_TRUE(addr2 == addr1);
}

TEST_F(IpAddressTest, AnyInvalidFamily) {
    auto addr = ip_address::any(ports(80u), ip_family::undef);
    EXPECT_FALSE(addr.is_valid());
}

TEST_F(IpAddressTest, LoopbackInvalidFamily) {
    auto addr = ip_address::loopback(ports(80u), ip_family::undef);
    EXPECT_FALSE(addr.is_valid());
}

TEST_F(IpAddressTest, ToStringIpv4WithoutPort) {
    auto addr = ip_address::parse("192.168.0.1", ports::undef);
    EXPECT_TRUE(addr.has_value());
    EXPECT_EQ(addr->to_string(), "192.168.0.1:0");
}

TEST_F(IpAddressTest, ToStringIpv6WithoutPort) {
    auto addr = ip_address::parse("fe80::1", ports::undef);
    EXPECT_TRUE(addr.has_value());
    EXPECT_EQ(addr->to_string(), "[fe80::1]:0");
}

TEST_F(IpAddressTest, ParseIpv4Loopback) {
    auto result = ip_address::parse("127.0.0.1", ports(5432u));
    EXPECT_TRUE(result.has_value());
    EXPECT_TRUE(result->is_ipv4());
    EXPECT_EQ(result->to_string(), "127.0.0.1:5432");
}

TEST_F(IpAddressTest, ParseIpv4Broadcast) {
    auto result = ip_address::parse("255.255.255.255", ports(67u));
    EXPECT_TRUE(result.has_value());
    EXPECT_TRUE(result->is_ipv4());
}

TEST_F(IpAddressTest, EqualityAfterMove) {
    auto addr1 = ip_address::loopback(ports(80u), ip_family::inet4);
    ip_address addr2(move(addr1));
    EXPECT_TRUE(addr2.is_valid());
}

TEST_F(IpAddressTest, ParseIpv6LinkLocal) {
    auto result = ip_address::parse("fe80::1", ports(80u));
    EXPECT_TRUE(result.has_value());
    EXPECT_TRUE(result->is_ipv6());
}

TEST_F(IpAddressTest, ParseIpv6Multicast) {
    auto result = ip_address::parse("ff02::1", ports(5353u));
    EXPECT_TRUE(result.has_value());
    EXPECT_TRUE(result->is_ipv6());
}

TEST_F(IpAddressTest, EqualityPortComparison) {
    auto addr1 = ip_address::parse("10.0.0.1", ports(80u));
    auto addr2 = ip_address::parse("10.0.0.2", ports(80u));
    EXPECT_TRUE(addr1.has_value());
    EXPECT_TRUE(addr2.has_value());
    EXPECT_FALSE(*addr1 == *addr2);
}

TEST_F(IpAddressTest, InvalidAddressAccessorsAndMutations) {
    ip_address invalid;
    EXPECT_EQ(invalid.data(), nullptr);
    EXPECT_EQ(invalid.size(), 0);
    EXPECT_EQ(invalid.address_family(), ip_family::undef);
    EXPECT_EQ(invalid.port(), ports::undef);
    EXPECT_EQ(invalid.to_string(), "");
    EXPECT_EQ(invalid.to_ip_string(), "");
    EXPECT_FALSE(ip_address::parse("not-an-ip", ports(80u)).has_value());
    EXPECT_FALSE(ip_address::parse("999.1.1.1", ports(80u)).has_value());

    auto parsed = ip_address::parse("127.0.0.1", ports(80u));
    ASSERT_TRUE(parsed.has_value());
    EXPECT_NE(parsed->data(), nullptr);
    EXPECT_EQ(parsed->size(), static_cast<int>(sizeof(::sockaddr_in)));
    EXPECT_EQ(parsed->address_family(), ip_family::inet4);
    EXPECT_EQ(parsed->port(), ports(80u));
    EXPECT_EQ(parsed->to_ip_string(), "127.0.0.1");
    EXPECT_NE(const_cast<const ip_address*>(&*parsed)->data(), nullptr);
}

TEST_F(IpAddressTest, Ipv6FactoriesAndFormatting) {
    const auto any6 = ip_address::any(ports(5353u), ip_family::inet6);
    EXPECT_TRUE(any6.is_ipv6());
    EXPECT_EQ(any6.to_ip_string(), "::");
    EXPECT_EQ(any6.to_string(), "[::]:5353");
    EXPECT_EQ(any6.size(), static_cast<int>(sizeof(::sockaddr_in6)));
    EXPECT_EQ(any6.address_family(), ip_family::inet6);

    const auto loop6 = ip_address::loopback(ports(443u), ip_family::inet6);
    EXPECT_TRUE(loop6.is_ipv6());
    EXPECT_EQ(loop6.to_ip_string(), "::1");
    EXPECT_EQ(loop6.to_string(), "[::1]:443");

    const auto loop4 = ip_address::loopback(ports(80u), ip_family::inet4);
    EXPECT_EQ(loop4.to_ip_string(), "127.0.0.1");
    EXPECT_EQ(loop4.to_string(), "127.0.0.1:80");

    ip_address moved;
    moved = move(loop6);
    EXPECT_TRUE(moved.is_ipv6());
}
