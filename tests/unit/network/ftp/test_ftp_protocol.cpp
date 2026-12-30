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

TEST(FtpProtocol, ReplyCodeBoundariesAndClassifiers) {
    EXPECT_TRUE(is_valid_reply_code(100));
    EXPECT_TRUE(is_valid_reply_code(599));
    EXPECT_FALSE(is_valid_reply_code(0));
    EXPECT_FALSE(is_valid_reply_code(-1));
    EXPECT_TRUE(is_positive_preliminary(100));
    EXPECT_TRUE(is_positive_preliminary(199));
    EXPECT_FALSE(is_positive_preliminary(200));
    EXPECT_TRUE(is_positive_completion(200));
    EXPECT_TRUE(is_positive_completion(299));
    EXPECT_FALSE(is_positive_completion(300));
    EXPECT_TRUE(is_intermediate(300));
    EXPECT_TRUE(is_intermediate(399));
    EXPECT_FALSE(is_intermediate(400));
    EXPECT_TRUE(is_transient_negative(400));
    EXPECT_TRUE(is_transient_negative(499));
    EXPECT_FALSE(is_transient_negative(500));
    EXPECT_TRUE(is_permanent_negative(500));
    EXPECT_TRUE(is_permanent_negative(599));
    EXPECT_FALSE(is_permanent_negative(600));

    ftp_response response;
    response.code = 199;
    EXPECT_TRUE(response.is_positive_preliminary());
    EXPECT_FALSE(response.is_success());
    response.code = 200;
    EXPECT_TRUE(response.is_positive_completion());
    EXPECT_TRUE(response.is_success());
    response.code = 299;
    EXPECT_TRUE(response.is_success());
    response.code = 300;
    EXPECT_TRUE(response.is_intermediate());
    EXPECT_TRUE(response.is_success());
    response.code = 399;
    EXPECT_TRUE(response.is_success());
    response.code = 400;
    EXPECT_FALSE(response.is_success());
    response.code = 499;
    EXPECT_TRUE(response.is_transient_negative());
    response.code = 500;
    EXPECT_FALSE(response.is_success());
    response.code = 599;
    EXPECT_TRUE(response.is_permanent_negative());
}

TEST(FtpProtocol, ResponseParserEdges) {
    {
        ftp_response_parser parser{0};
        EXPECT_TRUE(parser.feed_line("200"));
        EXPECT_TRUE(parser.complete());
        EXPECT_EQ(parser.response().code, 200);
        EXPECT_TRUE(parser.response().message.empty());
        EXPECT_THROW(parser.feed_line("200 Again"), ftp_exception);
    }
    {
        ftp_response_parser parser;
        EXPECT_FALSE(parser.feed_line("211-"));
        EXPECT_FALSE(parser.feed_line("211-mid"));
        EXPECT_FALSE(parser.feed_line("211"));
        EXPECT_TRUE(parser.feed_line("211 Done"));
        EXPECT_EQ(parser.response().code, 211);
        EXPECT_EQ(parser.response().message, "\nmid\n211\nDone");
    }
    {
        ftp_response_parser parser;
        EXPECT_FALSE(parser.feed_line("211-first"));
        EXPECT_FALSE(parser.feed_line("211\tstill text"));
        EXPECT_FALSE(parser.feed_line("210 other code"));
        EXPECT_TRUE(parser.feed_line("211 last"));
        EXPECT_EQ(parser.response().message, "first\n211\tstill text\n210 other code\nlast");
    }
    {
        ftp_response_parser parser;
        EXPECT_FALSE(parser.feed_line("150-"));
        EXPECT_TRUE(parser.feed_line("150 done"));
        EXPECT_EQ(parser.response().code, 150);
        EXPECT_EQ(parser.response().message, "\ndone");
    }
    {
        ftp_response_parser parser;
        EXPECT_THROW(parser.feed_line("2"), ftp_exception);
    }
    {
        ftp_response_parser parser;
        EXPECT_THROW(parser.feed_line("200xtext"), ftp_exception);
    }
    {
        ftp_response_parser parser;
        EXPECT_THROW(parser.feed_line("200\rtext"), ftp_exception);
    }
    {
        ftp_response_parser parser;
        EXPECT_EQ(parser.response().code, 0);
        EXPECT_FALSE(parser.complete());
    }
}

TEST(FtpProtocol, CommandParsingEdges) {
    const auto empty_argument = ftp_command::parse("NOOP ");
    EXPECT_EQ(empty_argument.name, "NOOP");
    EXPECT_TRUE(empty_argument.argument.empty());
    EXPECT_EQ(empty_argument.to_string(), "NOOP\r\n");

    const auto four = ftp_command::parse("ABCD");
    EXPECT_EQ(four.name, "ABCD");
    const auto single = ftp_command::parse("A");
    EXPECT_EQ(single.name, "A");
    EXPECT_TRUE(single.is("a"));
    EXPECT_FALSE(single.is(""));

    const auto with_spaces = ftp_command::parse("RETR a b");
    EXPECT_EQ(with_spaces.argument, "a b");
    EXPECT_EQ(with_spaces.to_string(), "RETR a b\r\n");
    EXPECT_THROW(static_cast<void>(ftp_command::parse("RETR a\tb")), ftp_exception);

    EXPECT_THROW(static_cast<void>(ftp_command::parse("\x7f")), ftp_exception);
    EXPECT_THROW(static_cast<void>(ftp_command::parse("USER\tname")), ftp_exception);
    EXPECT_THROW(static_cast<void>(ftp_command::parse("ABCDE x")), ftp_exception);
    EXPECT_THROW(static_cast<void>(ftp_command::parse("USER1 x")), ftp_exception);
    EXPECT_THROW(static_cast<void>(ftp_command::parse("US-ER x")), ftp_exception);
    EXPECT_THROW(static_cast<void>(ftp_command::parse("USER a\nb")), ftp_exception);
}

TEST(FtpProtocol, Utf8ValidationEdges) {
    EXPECT_FALSE(is_valid_utf8("\xC0\x80"));
    EXPECT_FALSE(is_valid_utf8("\xE0\x80\x80"));
    EXPECT_FALSE(is_valid_utf8("\xF0\x80\x80\x80"));
    EXPECT_FALSE(is_valid_utf8("\xF4\x90\x80\x80"));
    EXPECT_TRUE(is_valid_utf8(""));
    EXPECT_TRUE(is_valid_utf8("\x7F"));
    EXPECT_FALSE(is_valid_utf8("\xBF"));
    EXPECT_FALSE(is_valid_utf8("\xC1\xBF"));
    EXPECT_FALSE(is_valid_utf8("\xC2"));
    EXPECT_FALSE(is_valid_utf8("\xC2\x41"));
    EXPECT_FALSE(is_valid_utf8("\xE0\x80\x80"));
    EXPECT_FALSE(is_valid_utf8("\xE1\x80\x41"));
    EXPECT_FALSE(is_valid_utf8("\xF0\x80\x80\x80"));
    EXPECT_FALSE(is_valid_utf8("\xF0\x90\x80"));
    EXPECT_FALSE(is_valid_utf8("\xF5\x80\x80\x80"));
    EXPECT_FALSE(is_valid_utf8("\xED\xBF\xBF"));
    EXPECT_FALSE(is_valid_utf8("\xFE"));
    EXPECT_TRUE(is_valid_utf8("\xEF\xBF\xBD"));
    EXPECT_TRUE(is_valid_utf8("\xF4\x8F\xBF\xBF"));
}

TEST(FtpProtocol, PwdPathEdges) {
    EXPECT_EQ(parse_pwd_path(""), "");
    EXPECT_EQ(parse_pwd_path("\"\""), "");
    EXPECT_EQ(parse_pwd_path("\"unterminated"), "unterminated");
    EXPECT_EQ(parse_pwd_path("\"a\"//\"b\""), "a");
    EXPECT_EQ(parse_pwd_path("\"/a\"b"), "/a");
    EXPECT_EQ(parse_pwd_path("  /leading"), "  /leading");
    EXPECT_THROW(static_cast<void>(parse_pwd_path(string_view("\"a\nb\"", 5))), ftp_exception);
    EXPECT_THROW(static_cast<void>(parse_pwd_path(string_view("\"a\x7f\"", 4))), ftp_exception);
}

TEST(FtpProtocol, NetasciiEdges) {
    EXPECT_EQ(netascii_to_local("", false), "");
    EXPECT_EQ(local_to_netascii("", false), "");
    EXPECT_EQ(netascii_to_local("x\r", false), "x\r");
    EXPECT_EQ(netascii_to_local("\rX", false), "\rX");
    EXPECT_EQ(netascii_to_local(string_view("\r\0\r\n", 4), false), "\r\n");
    EXPECT_EQ(netascii_to_local("\r\n", true), "\r\n");
    EXPECT_EQ(local_to_netascii("x\r", false), string{string_view("x\r\0", 3)});
    EXPECT_EQ(local_to_netascii("x\r", true), string{string_view("x\r\0", 3)});
    EXPECT_EQ(local_to_netascii(string_view("\r\r\n", 3), true), string{string_view("\r\0\r\n", 4)});
    EXPECT_EQ(local_to_netascii("\n", true), "\r\n");
}
