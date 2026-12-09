#include <NeForce/network/ftp/ftp_protocol.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::ftp;

TEST(FtpProtocol, ReplyClassification) {
    EXPECT_TRUE(is_valid_reply_code(220));
    EXPECT_FALSE(is_valid_reply_code(99));
    EXPECT_FALSE(is_valid_reply_code(600));

    ftp_response response;
    response.code = 150;
    EXPECT_TRUE(response.is_positive_preliminary());
    response.code = 230;
    EXPECT_TRUE(response.is_positive_completion());
    EXPECT_TRUE(response.is_success());
    response.code = 331;
    EXPECT_TRUE(response.is_intermediate());
    EXPECT_TRUE(response.is_success());
    response.code = 425;
    EXPECT_TRUE(response.is_transient_negative());
    EXPECT_FALSE(response.is_success());
    response.code = 550;
    EXPECT_TRUE(response.is_permanent_negative());
}

TEST(FtpProtocol, ResponseParserSingleAndMultiline) {
    ftp_response_parser single{8};
    EXPECT_TRUE(single.feed_line("220 Ready"));
    EXPECT_TRUE(single.complete());
    EXPECT_EQ(single.response().code, 220);
    EXPECT_EQ(single.response().message, "Ready");

    ftp_response_parser multiline{8};
    EXPECT_FALSE(multiline.feed_line("211-Features:"));
    EXPECT_FALSE(multiline.feed_line(" UTF8"));
    EXPECT_FALSE(multiline.feed_line(" MDTM"));
    EXPECT_TRUE(multiline.feed_line("211 End"));
    EXPECT_EQ(multiline.response().code, 211);
    EXPECT_EQ(multiline.response().message, "Features:\n UTF8\n MDTM\nEnd");
}

TEST(FtpProtocol, ResponseParserRejectsMalformedInput) {
    {
        ftp_response_parser parser;
        EXPECT_THROW(parser.feed_line("22x Ready"), ftp_exception);
    }
    {
        ftp_response_parser parser;
        EXPECT_THROW(parser.feed_line("220Ready"), ftp_exception);
    }
    {
        ftp_response_parser parser;
        EXPECT_THROW(parser.feed_line("099 Ready"), ftp_exception);
    }
    {
        ftp_response_parser parser;
        EXPECT_THROW(parser.feed_line("700 Ready"), ftp_exception);
    }
    {
        ftp_response_parser parser{1};
        EXPECT_FALSE(parser.feed_line("211-Features:"));
        EXPECT_THROW(parser.feed_line(" UTF8"), ftp_exception);
    }
}

TEST(FtpProtocol, CommandParsing) {
    const auto user = ftp_command::parse("USER alice");
    EXPECT_EQ(user.name, "USER");
    EXPECT_EQ(user.argument, "alice");
    EXPECT_TRUE(user.is("user"));
    EXPECT_EQ(user.to_string(), "USER alice\r\n");

    const auto site = ftp_command::parse("SITE CHMOD 644 a b");
    EXPECT_EQ(site.name, "SITE");
    EXPECT_EQ(site.argument, "CHMOD 644 a b");

    const auto no_argument = ftp_command::parse("NOOP");
    EXPECT_TRUE(no_argument.is("noop"));
    EXPECT_FALSE(no_argument.is("noop "));
    EXPECT_EQ(no_argument.to_string(), "NOOP\r\n");

    EXPECT_THROW(static_cast<void>(ftp_command::parse("")), ftp_exception);
    EXPECT_THROW(static_cast<void>(ftp_command::parse(" USER alice")), ftp_exception);
    EXPECT_THROW(static_cast<void>(ftp_command::parse("TOOLONG x")), ftp_exception);
    EXPECT_THROW(static_cast<void>(ftp_command::parse("12 x")), ftp_exception);
    EXPECT_THROW(static_cast<void>(ftp_command::parse(string_view("USER a\0b", 8))), ftp_exception);
    EXPECT_THROW(static_cast<void>(ftp_command::parse(string_view("USER a\rb", 8))), ftp_exception);
}

TEST(FtpProtocol, Utf8Validation) {
    EXPECT_TRUE(is_valid_utf8("plain-ascii"));
    EXPECT_TRUE(is_valid_utf8("\xE4\xB8\xAD\xE6\x96\x87.txt"));
    EXPECT_TRUE(is_valid_utf8("\xF0\x9F\x98\x80"));
    EXPECT_FALSE(is_valid_utf8("\x80"));
    EXPECT_FALSE(is_valid_utf8("\xC0\x80"));
    EXPECT_FALSE(is_valid_utf8("\xED\xA0\x80"));
    EXPECT_FALSE(is_valid_utf8("\xF4\x90\x80\x80"));
    EXPECT_FALSE(is_valid_utf8("\xE4\xB8"));
}

TEST(FtpProtocol, PwdPathUnquoting) {
    EXPECT_EQ(parse_pwd_path("\"/pub\""), "/pub");
    EXPECT_EQ(parse_pwd_path("\"/a\"\"b\""), "/a\"b");
    EXPECT_EQ(parse_pwd_path("/already/unquoted"), "/already/unquoted");
    EXPECT_THROW(static_cast<void>(parse_pwd_path(string_view("\"/bad\rname\"", 11))), ftp_exception);
}

TEST(FtpProtocol, NetasciiConversion) {
    const char raw[] = {'a', '\r', '\n', 'b', '\r', '\0', 'c'};
    const string network{raw, sizeof(raw)};
    EXPECT_EQ(netascii_to_local(network.view(), false), "a\nb\rc");
    EXPECT_EQ(local_to_netascii("a\nb\rc", false), network);
    EXPECT_EQ(local_to_netascii("a\r\nb", true), "a\r\nb");
    EXPECT_EQ(netascii_to_local("a\r\nb", true), "a\r\nb");
}
