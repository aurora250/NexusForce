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

TEST(FtpListParser, UnixListEdges) {
    const auto block = parse_list_line("  brw-rw---- 1 root disk 0 Jan 01 2024 dev");
    EXPECT_EQ(block.name, "dev");
    EXPECT_FALSE(block.is_directory);
    EXPECT_FALSE(block.is_symlink);
    EXPECT_EQ(block.permissions, "brw-rw----");

    const auto special = parse_list_line("srwxrwxrwx 1 user group 7 Feb 03 01:02 sock");
    EXPECT_EQ(special.name, "sock");

    const auto link_plain = parse_list_line("lrwxrwxrwx 1 u g 3 Mar 04 2024 linkname");
    EXPECT_EQ(link_plain.name, "linkname");
    EXPECT_TRUE(link_plain.is_symlink);

    const auto missing = parse_list_line("drwxr-xr-x 2 alice staff 4096");
    EXPECT_TRUE(missing.name.empty());
    EXPECT_TRUE(missing.is_directory);

    const auto unknown_prefix = parse_list_line("xrw-r--r-- 1 a b 1 Jan 01 2024 file");
    EXPECT_TRUE(unknown_prefix.name.empty());
    EXPECT_TRUE(parse_list_line("").name.empty());
    EXPECT_TRUE(parse_list_line("    ").name.empty());
    EXPECT_TRUE(parse_list_line("total 12").name.empty());
}

TEST(FtpListParser, DosListEdges) {
    const auto dir = parse_list_line("  12-05-96  05:03PM       <DIR>          docs");
    EXPECT_EQ(dir.name, "docs");
    EXPECT_TRUE(dir.is_directory);
    EXPECT_EQ(dir.size, byte_size{0});

    const auto missing = parse_list_line("12-05-96  05:03PM");
    EXPECT_TRUE(missing.name.empty());

    const auto bad_size = parse_list_line("12-05-96  05:03PM      notnum file");
    EXPECT_EQ(bad_size.name, "file");
    EXPECT_EQ(bad_size.size, byte_size{0});

    const auto empty_name = parse_list_line("12-05-96  05:03PM  10");
    EXPECT_TRUE(empty_name.name.empty());
}

TEST(FtpListParser, WholeListAndNlstEdges) {
    const auto entries = parse_list("total 2\r\n-rw-r--r-- 1 a b 5 Jan 01 2024 one\r\n\r\nunknown line\r\ndrwxr-xr-x 2 "
                                    "a b 0 Jan 01 2024 dir\r\n");
    ASSERT_EQ(entries.size(), 2U);
    EXPECT_EQ(entries[0].name, "one");
    EXPECT_EQ(entries[0].size, 5_B);
    EXPECT_TRUE(entries[1].is_directory);

    EXPECT_TRUE(parse_list("").empty());
    EXPECT_TRUE(parse_nlst("\r\n\n").empty());
    const auto names = parse_nlst("a\nb\r\nc");
    ASSERT_EQ(names.size(), 3U);
    EXPECT_EQ(names[2], "c");
}

TEST(FtpListParser, MlsxFactVariants) {
    const auto full = parse_mlsx_line(
            "type=file;size=42;perm=adfrw;modify=20240101120000;unix.mode=0644;unix.owner=alice;unix.group=staff;"
            "unknown=value; /path/file");
    EXPECT_EQ(full.name, "/path/file");
    EXPECT_EQ(full.type, "file");
    EXPECT_EQ(full.size, 42_B);
    EXPECT_EQ(full.permissions, "0644");
    EXPECT_EQ(full.owner, "alice");
    EXPECT_EQ(full.group, "staff");
    EXPECT_EQ(full.modified, "20240101120000");
    EXPECT_FALSE(full.is_directory);
    EXPECT_FALSE(full.is_symlink);

    const auto dir = parse_mlsx_line("  type=dir;perm=el; /dir");
    EXPECT_TRUE(dir.is_directory);
    EXPECT_EQ(dir.permissions, "el");
    EXPECT_EQ(dir.name, "/dir");

    const auto symlink = parse_mlsx_line("type=OS.unix=slink:/target;size=3; link");
    EXPECT_TRUE(symlink.is_symlink);
    EXPECT_FALSE(symlink.is_directory);
    EXPECT_EQ(symlink.size, 3_B);

    const auto symlink_long = parse_mlsx_line("type=OS.unix=symlink; link2");
    EXPECT_TRUE(symlink_long.is_symlink);

    const auto bad_size = parse_mlsx_line("size=12x; file");
    EXPECT_EQ(bad_size.size, byte_size{0});
    EXPECT_EQ(bad_size.name, "file");

    EXPECT_TRUE(parse_mlsx_line("").name.empty());
    EXPECT_EQ(parse_mlsx_line("type=file; onlyfacts").name, "onlyfacts");
    EXPECT_TRUE(parse_mlsx_line("noequals; file").name.empty());
    EXPECT_TRUE(parse_mlsx_line("type=file no semicolon").name.empty());
    EXPECT_TRUE(parse_mlsx_line("type=file;").name.empty());
}

TEST(FtpListParser, EmptyAndMalformedFields) {
    EXPECT_TRUE(parse_list_line("12-05-96  05:03PM       <DIR>          ").name.empty());
    EXPECT_TRUE(parse_list_line("12-05-96  05:03PM              1234").name.empty());
    EXPECT_TRUE(parse_list_line("-rw-r--r-- 1 a b 5 Jan 01 2024   trailing   ").name.contains("trailing"));
    EXPECT_TRUE(parse_mlsx_line("type=file;size=; name").name.contains("name"));
    EXPECT_TRUE(parse_mlsx_line("size=;").name.empty());
    EXPECT_TRUE(parse_mlsx_line("type=file;size=1;").name.empty());
    EXPECT_TRUE(parse_mlsx_line("type=file; size=1; name").name.contains("name"));
    ftp_response response;
    response.code = 250;
    response.message = "Listing /x\n noequals\n only;\n type=file;size=1; /x\nEnd";
    EXPECT_EQ(parse_mlst_response(response).name, "/x");
    EXPECT_TRUE(parse_mlsx_line("").name.empty());
    EXPECT_EQ(parse_list_line("brw-rw---- 1 a b 0 Jan 01 2024 b").name, "b");
    EXPECT_EQ(parse_list_line("crw-rw---- 1 a b 0 Jan 01 2024 c").name, "c");
    EXPECT_EQ(parse_list_line("prw-rw---- 1 a b 0 Jan 01 2024 p").name, "p");
    EXPECT_EQ(parse_list_line("srwxrwxrwx 1 a b 0 Jan 01 2024 s").name, "s");
}

TEST(FtpListParser, MlstResponseEdges) {
    ftp_response response;
    response.code = 250;
    response.message = "Listing /x\nEnd";
    EXPECT_TRUE(parse_mlst_response(response).name.empty());

    response.message = "Listing /x\n \n type=dir;modify=20240101120000; /x\nEnd";
    const auto entry = parse_mlst_response(response);
    EXPECT_EQ(entry.name, "/x");
    EXPECT_TRUE(entry.is_directory);
    EXPECT_EQ(entry.modified, "20240101120000");

    response.message = "malformedline\n type=file;size=1;bad";
    EXPECT_TRUE(parse_mlst_response(response).name.empty());
}
