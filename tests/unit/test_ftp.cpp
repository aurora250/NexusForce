#include <gtest/gtest.h>
#include <NeForce/network/ftp/ftp_client.hpp>
#include <NeForce/network/ftp/ftp_list_parser.hpp>
#include <NeForce/network/ftp/ftp_protocol.hpp>
#include <NeForce/network/ftp/ftp_session.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
using namespace neforce;
using namespace neforce::ftp;

namespace {
    class testable_ftp_socket : public ftp_socket {
    public:
        explicit testable_ftp_socket(tcp_socket&& sock) :
        ftp_socket(sock.release()) {}

        using ftp_socket::read_response;
        using ftp_socket::send_response;
    };

    struct tcp_pair {
        tcp_socket client;
        tcp_socket server;
    };

    tcp_pair make_tcp_pair() {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback(ports{0}));
        const auto endpoint = acceptor.local_endpoint();
        EXPECT_TRUE(endpoint.has_value());

        tcp_socket client;
        client.open();
        EXPECT_TRUE(client.connect(ip_address::loopback(endpoint->port()), milliseconds{2000}));
        tcp_socket server = acceptor.accept();
        return {move(client), move(server)};
    }

    string read_control_line(tcp_socket& sock) {
        string line;
        char ch = 0;
        while (true) {
            const ssize_t received = sock.receive(memory_view<char>(&ch, 1));
            if (received <= 0) {
                return line;
            }
            if (ch == '\n') {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                return line;
            }
            line += ch;
        }
    }
} // namespace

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

TEST(FtpListParser, UnixList) {
    const auto file = parse_list_line("-rw-r--r-- 1 alice staff 1024 Jan 02 12:34 file.txt");
    EXPECT_EQ(file.name, "file.txt");
    EXPECT_EQ(file.permissions, "-rw-r--r--");
    EXPECT_EQ(file.owner, "alice");
    EXPECT_EQ(file.group, "staff");
    EXPECT_EQ(file.size, 1_KB);
    EXPECT_FALSE(file.is_directory);

    const auto directory = parse_list_line("drwxr-xr-x 2 alice staff 4096 Jan 02 2024 dir name");
    EXPECT_EQ(directory.name, "dir name");
    EXPECT_TRUE(directory.is_directory);

    const auto link = parse_list_line("lrwxrwxrwx 1 alice staff 5 Jan 02 12:34 link -> target");
    EXPECT_EQ(link.name, "link");
    EXPECT_TRUE(link.is_symlink);

    EXPECT_TRUE(parse_list_line("total 8").name.empty());
}

TEST(FtpListParser, DosList) {
    const auto directory = parse_list_line("12-05-96  05:03PM       <DIR>          docs");
    EXPECT_EQ(directory.name, "docs");
    EXPECT_TRUE(directory.is_directory);
    EXPECT_EQ(directory.modified, "12-05-96 05:03PM");

    const auto file = parse_list_line("12-05-96  05:03PM              1234 file.txt");
    EXPECT_EQ(file.name, "file.txt");
    EXPECT_FALSE(file.is_directory);
    EXPECT_EQ(file.size, 1234_B);
}

TEST(FtpListParser, NlstAndMlsx) {
    const auto names = parse_nlst("one\r\ntwo\r\n");
    ASSERT_EQ(names.size(), 2U);
    EXPECT_EQ(names[0], "one");
    EXPECT_EQ(names[1], "two");

    const auto entry = parse_mlsx_line("type=file;size=1234;modify=20240101120000; name with space.txt");
    EXPECT_EQ(entry.name, "name with space.txt");
    EXPECT_EQ(entry.type, "file");
    EXPECT_EQ(entry.size, 1234_B);
    EXPECT_EQ(entry.modified, "20240101120000");
    EXPECT_FALSE(entry.is_directory);

    ftp_response response;
    response.code = 250;
    response.message = "Listing /pub\n type=dir;modify=20240101120000; /pub\nEnd";
    const auto mlst = parse_mlst_response(response);
    EXPECT_EQ(mlst.name, "/pub");
    EXPECT_TRUE(mlst.is_directory);
}

TEST(FtpSocket, ReadAndWriteResponseOverTcp) {
    auto pair = make_tcp_pair();
    testable_ftp_socket socket{move(pair.server)};

    pair.client.send_all("220 Hello\r\n");
    const auto hello = socket.read_response();
    EXPECT_EQ(hello.code, 220);
    EXPECT_EQ(hello.message, "Hello");

    socket.send_response(200, "OK");
    EXPECT_EQ(read_control_line(pair.client), "200 OK");
}

TEST(FtpSocket, ReadMultilineAndRejectOverlongLine) {
    {
        auto pair = make_tcp_pair();
        testable_ftp_socket socket{move(pair.server)};
        pair.client.send_all("211-Features:\r\n UTF8\r\n MDTM\r\n211 End\r\n");
        const auto response = socket.read_response();
        EXPECT_EQ(response.code, 211);
        EXPECT_EQ(response.message, "Features:\n UTF8\n MDTM\nEnd");
    }
    {
        auto pair = make_tcp_pair();
        testable_ftp_socket socket{move(pair.server)};
        string line(ftp_socket::max_line_length.bytes() + 10, 'A');
        line += "\r\n";
        pair.client.send_all(memory_view<const char>(line.data(), line.size()));
        EXPECT_THROW(socket.read_response(), ftp_exception);
    }
}

TEST(FtpSession, PassiveModeRoundTrip) {
    auto pair = make_tcp_pair();
    ftp_session session{move(pair.server)};

    session.enter_passive(ip_family::inet4);
    session.reply_pasv();
    const string reply = read_control_line(pair.client);
    ASSERT_TRUE(reply.starts_with("227 "));

    const auto port = parse_pasv_port(reply.view());
    ASSERT_TRUE(port.has_value());

    tcp_socket data_client;
    data_client.open(ip_family::inet4);
    ASSERT_TRUE(data_client.connect(ip_address::loopback(*port), milliseconds{2000}));

    auto data = session.accept_data(milliseconds{2000});
    ASSERT_TRUE(data.has_value());
    data->write_all("payload", 7);

    char buffer[16]{};
    const ssize_t received = data_client.receive(memory_view<char>(buffer, sizeof(buffer)));
    EXPECT_EQ(received, 7);
    EXPECT_EQ(string_view(buffer, 7), "payload");
}

TEST(FtpSession, RejectsSpoofedActiveModeAddress) {
    auto pair = make_tcp_pair();
    ftp_session session{move(pair.server)};

    const auto spoofed = ip_address::parse("10.0.0.1", ports{2580});
    ASSERT_TRUE(spoofed.has_value());
    const string argument = format_port_argument(*spoofed, ports{2580});
    EXPECT_THROW(static_cast<void>(session.open_active(argument.view(), false)), ftp_exception);
}
