#include <NeForce/network/ftp/ftp_list_parser.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::ftp;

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
