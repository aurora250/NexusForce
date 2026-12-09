#include <NeForce/network/ftp/ftp_data_channel.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::ftp;

TEST(FtpDataChannel, PasvAndEpsvParsing) {
    const auto pasv = parse_pasv_port("Entering Passive Mode (127,0,0,1,10,20).");
    ASSERT_TRUE(pasv.has_value());
    EXPECT_EQ(pasv->value(), 2580);

    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode (127,0,0,1,10).").has_value());
    EXPECT_FALSE(parse_pasv_port("Entering Passive Mode (127,0,0,1,999,20).").has_value());

    const auto epsv = parse_epsv_port("Entering Extended Passive Mode (|||6446|)");
    ASSERT_TRUE(epsv.has_value());
    EXPECT_EQ(epsv->value(), 6446);

    const auto custom = parse_epsv_port("Entering Extended Passive Mode (!!!21!)");
    ASSERT_TRUE(custom.has_value());
    EXPECT_EQ(custom->value(), 21);

    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|||0|)").has_value());
    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|||1000000|)").has_value());
    EXPECT_FALSE(parse_epsv_port("Entering Extended Passive Mode (|||21!)").has_value());
}

TEST(FtpDataChannel, PortAndEprtArguments) {
    const auto ipv4 = ip_address::parse("127.0.0.1", ports{2580});
    ASSERT_TRUE(ipv4.has_value());
    EXPECT_EQ(format_port_argument(*ipv4, ports{2580}), "127,0,0,1,10,20");
    ip_address parsed;
    ASSERT_TRUE(parse_port_argument("127,0,0,1,10,20", parsed));
    EXPECT_EQ(parsed.to_ip_string(), "127.0.0.1");
    EXPECT_EQ(parsed.port().value(), 2580);
    EXPECT_FALSE(parse_port_argument("127,0,0,1,0,0", parsed));

    EXPECT_EQ(format_eprt_argument(*ipv4, ports{2580}), "|1|127.0.0.1|2580|");
    ASSERT_TRUE(parse_eprt_argument("|1|127.0.0.1|2580|", parsed));
    EXPECT_EQ(parsed.to_ip_string(), "127.0.0.1");
    EXPECT_FALSE(parse_eprt_argument("|2|127.0.0.1|2580|", parsed));

    const auto ipv6 = ip_address::parse("::1", ports{2121});
    ASSERT_TRUE(ipv6.has_value());
    EXPECT_EQ(format_eprt_argument(*ipv6, ports{2121}), "|2|::1|2121|");
    ASSERT_TRUE(parse_eprt_argument("|2|::1|2121|", parsed));
    EXPECT_TRUE(parsed.is_ipv6());
}
