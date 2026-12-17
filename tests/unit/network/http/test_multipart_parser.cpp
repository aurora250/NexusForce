#include <NeForce/network/http/proxy/reverse_proxy.hpp>
#include <NeForce/network/http/multipart_parser.hpp>
#include <helper/bytes.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::text_of;

namespace {
    vector<multipart_parser::field> parse_multipart_ok(multipart_parser& parser, string_view body,
                                                       string_view boundary) {
        multipart_error error = multipart_error::none;
        auto fields = parser.parse(body, boundary, error);
        EXPECT_EQ(error, multipart_error::none);
        return fields;
    }

    string multipart_text_field(const string& boundary, const string& name, const string& value) {
        return "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + name + "\"\r\n\r\n" + value + "\r\n";
    }

    string make_multipart(const string& boundary, const vector<string>& parts) {
        string body;
        for (const auto& part: parts) {
            body += part;
        }
        body += "--" + boundary + "--\r\n";
        return body;
    }
} // namespace


class MultipartParserTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(MultipartParserTest, ExtractBoundary) {
    string_view ct = "multipart/form-data; boundary=----WebKitFormBoundary7MA4YWxk";
    string boundary;
    multipart_error error = multipart_error::none;
    ASSERT_TRUE(multipart_parser::extract_boundary(ct, boundary, error));
    EXPECT_EQ(error, multipart_error::none);
    EXPECT_EQ(boundary, "----WebKitFormBoundary7MA4YWxk");
}

TEST_F(MultipartParserTest, ExtractBoundaryWithQuotes) {
    string_view ct = R"(multipart/form-data; boundary="my boundary")";
    string boundary;
    multipart_error error = multipart_error::none;
    ASSERT_TRUE(multipart_parser::extract_boundary(ct, boundary, error));
    EXPECT_EQ(boundary, "my boundary");
}

TEST_F(MultipartParserTest, ExtractBoundaryNotFound) {
    string boundary;
    multipart_error error = multipart_error::none;
    EXPECT_FALSE(multipart_parser::extract_boundary("text/plain", boundary, error));
    EXPECT_NE(error, multipart_error::none);
}

TEST_F(MultipartParserTest, ParseSimpleTextField) {
    string body = "------TestBoundary\r\n"
                  "Content-Disposition: form-data; name=\"username\"\r\n"
                  "\r\n"
                  "john_doe\r\n"
                  "------TestBoundary--\r\n";
    multipart_parser parser;
    auto fields = parse_multipart_ok(parser, body.view(), "----TestBoundary");
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].name, "username");
    EXPECT_EQ(string(fields[0].data.begin(), fields[0].data.end()), "john_doe");
    EXPECT_FALSE(fields[0].is_file());
}

TEST_F(MultipartParserTest, ParseMultipleFields) {
    string body = "------Boundary\r\n"
                  "Content-Disposition: form-data; name=\"field1\"\r\n"
                  "\r\n"
                  "value1\r\n"
                  "------Boundary\r\n"
                  "Content-Disposition: form-data; name=\"field2\"\r\n"
                  "\r\n"
                  "value2\r\n"
                  "------Boundary--\r\n";
    multipart_parser parser;
    auto fields = parse_multipart_ok(parser, body.view(), "----Boundary");
    ASSERT_EQ(fields.size(), 2u);
    EXPECT_EQ(fields[0].name, "field1");
    EXPECT_EQ(fields[1].name, "field2");
}

TEST_F(MultipartParserTest, ParseFileUpload) {
    string body = "------Boundary\r\n"
                  "Content-Disposition: form-data; name=\"file\"; filename=\"test.txt\"\r\n"
                  "Content-Type: text/plain\r\n"
                  "\r\n"
                  "file content here\r\n"
                  "------Boundary--\r\n";
    multipart_parser parser;
    auto fields = parse_multipart_ok(parser, body.view(), "----Boundary");
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].name, "file");
    EXPECT_EQ(fields[0].filename, "test.txt");
    EXPECT_EQ(fields[0].content_type, "text/plain");
    EXPECT_TRUE(fields[0].is_file());
}

TEST_F(MultipartParserTest, EmptyBodyIsRejected) {
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse("", "boundary", error);
    EXPECT_NE(error, multipart_error::none);
    EXPECT_TRUE(fields.empty());
}

TEST_F(MultipartParserTest, EmptyBoundaryIsRejected) {
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse("some data", "", error);
    EXPECT_EQ(error, multipart_error::invalid_boundary);
    EXPECT_TRUE(fields.empty());
}

TEST_F(MultipartParserTest, MaxFieldsLimitEnforced) {
    multipart_parser parser;
    parser.max_fields = 2;

    string body = "------B\r\n"
                  "Content-Disposition: form-data; name=\"f1\"\r\n\r\nv1\r\n"
                  "------B\r\n"
                  "Content-Disposition: form-data; name=\"f2\"\r\n\r\nv2\r\n"
                  "------B\r\n"
                  "Content-Disposition: form-data; name=\"f3\"\r\n\r\nv3\r\n"
                  "------B--\r\n";
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(body.view(), "----B", error);
    EXPECT_EQ(error, multipart_error::too_many_parts);
    EXPECT_LE(fields.size(), 2u);
}

TEST_F(MultipartParserTest, FieldWithoutNameIsReported) {
    string body = "------Boundary\r\n"
                  "Content-Disposition: form-data\r\n"
                  "\r\n"
                  "no_name_data\r\n"
                  "------Boundary\r\n"
                  "Content-Disposition: form-data; name=\"named\"\r\n"
                  "\r\n"
                  "named_data\r\n"
                  "------Boundary--\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(body.view(), "----Boundary", error);
    EXPECT_EQ(error, multipart_error::missing_name);
    // The strict parser reports the error and may return the parts parsed so far.
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].name, "named");
}

TEST(MultipartFieldTest, IsFileReturnsCorrectly) {
    multipart_parser::field field;
    field.name = "file";
    EXPECT_FALSE(field.is_file());
    field.filename = "test.txt";
    EXPECT_TRUE(field.is_file());
}

TEST(MultipartStandards, ParsesBoundaryParameterCaseInsensitively) {
    const string content_type = "Multipart/Form-Data; BOUNDARY = \"--x--\"";
    const string body = make_multipart("--x--", {multipart_text_field("--x--", "a", "1")});

    multipart_parser parser;
    vector<multipart_parser::field> fields;
    multipart_error error = multipart_error::none;
    ASSERT_TRUE(parser.parse(content_type.view(), body.view(), fields, error));
    EXPECT_EQ(error, multipart_error::none);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].name, "a");
    EXPECT_EQ(text_of(fields[0].data.view()), "1");
}

TEST(MultipartStandards, BoundaryIsOptionalQuoted) {
    multipart_parser parser;
    string boundary;
    multipart_error error = multipart_error::none;
    ASSERT_TRUE(
            multipart_parser::extract_boundary("multipart/form-data; charset=utf-8; boundary=ABCDEF", boundary, error));
    EXPECT_EQ(boundary, "ABCDEF");
    EXPECT_EQ(error, multipart_error::none);

    ASSERT_TRUE(multipart_parser::extract_boundary("multipart/form-data; boundary=\"a b\"", boundary, error));
    EXPECT_EQ(boundary, "a b");
}

TEST(MultipartStandards, RejectsMissingOrInvalidBoundary) {
    multipart_parser parser;
    vector<multipart_parser::field> fields;
    multipart_error error = multipart_error::none;

    EXPECT_FALSE(parser.parse("text/plain", "body", fields, error));
    EXPECT_EQ(error, multipart_error::missing_content_type);

    EXPECT_FALSE(parser.parse("multipart/form-data", "body", fields, error));
    EXPECT_EQ(error, multipart_error::missing_boundary);

    EXPECT_FALSE(parser.parse("multipart/form-data; boundary=\"\"", "body", fields, error));
    EXPECT_EQ(error, multipart_error::invalid_boundary);

    const string too_long = "multipart/form-data; boundary=" + string(71, 'b');
    EXPECT_FALSE(parser.parse(too_long.view(), "body", fields, error));
    EXPECT_EQ(error, multipart_error::invalid_boundary);

    const string at_limit = "multipart/form-data; boundary=" + string(70, 'b');
    const string widest_boundary = string(70, 'b');
    EXPECT_TRUE(multipart_parser::is_valid_boundary(widest_boundary.view()));
    EXPECT_TRUE(parser.parse(at_limit.view(), make_multipart(widest_boundary, {}).view(), fields, error));
    EXPECT_TRUE(multipart_parser::is_valid_boundary("a b"));
    EXPECT_FALSE(multipart_parser::is_valid_boundary("a b "));
    EXPECT_FALSE(multipart_parser::is_valid_boundary("a\"b"));
}

TEST(MultipartStandards, EscapedQuoteInFilenameIsUnescaped) {
    const string boundary = "----b";
    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"f\"; filename=\"re\\\"port.txt\"\r\n\r\n"
                        "data\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].filename, "re\"port.txt");
}

TEST(MultipartStandards, BoundaryProtectsFilenameStar) {
    const string boundary = "----b";
    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"f\"; filename*=UTF-8''%E4%B8%AD%20x.txt\r\n\r\n"
                        "data\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].filename, "\xE4\xB8\xAD x.txt");
    EXPECT_TRUE(fields[0].is_file());
}

TEST(MultipartStandards, NormalisesFileNameToBasename) {
    EXPECT_EQ(multipart_parser::normalize_filename("../../etc/passwd"), "passwd");
    EXPECT_EQ(multipart_parser::normalize_filename("..%2F..%2Fetc%2Fpasswd"), "passwd");
    EXPECT_EQ(multipart_parser::normalize_filename("C:\\temp\\evil.txt"), "evil.txt");
    EXPECT_EQ(multipart_parser::normalize_filename("/absolute/path/name.bin"), "name.bin");
    EXPECT_EQ(multipart_parser::normalize_filename("report%20final.txt"), "report%20final.txt");
    EXPECT_EQ(multipart_parser::normalize_filename("bad%2Gname.txt"), "bad%2Gname.txt");
    EXPECT_EQ(multipart_parser::normalize_filename(".."), "");
    EXPECT_EQ(multipart_parser::normalize_filename("."), "");
    EXPECT_EQ(multipart_parser::normalize_filename("dir/"), "");
}

TEST(MultipartStandards, OnlyLineStartDelimitersTerminateParts) {
    const string boundary = "----b";
    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\n"
                        "line1\r\n--" +
                        boundary + " inside\r\nline3\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(text_of(fields[0].data.view()), "line1\r\n--" + boundary + " inside\r\nline3");
}

TEST(MultipartStandards, BoundaryPrefixDoesNotMatchLongerLine) {
    const string boundary = "bc";
    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\n"
                        "v\r\n--bcx\r\nstill part\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(text_of(fields[0].data.view()), "v\r\n--bcx\r\nstill part");
}

TEST(MultipartStandards, AcceptsTransportPadding) {
    const string boundary = "----b";
    const string body = "--" + boundary +
                        " \t\r\n"
                        "Content-Disposition: form-data; name=\"a\"\r\n\r\n"
                        "v\r\n--" +
                        boundary + "-- \r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(body.view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(text_of(fields[0].data.view()), "v");
}

TEST(MultipartStandards, MissingNameIsAnExplicitError) {
    const string boundary = "----b";
    const string part = "--" + boundary + "\r\nContent-Disposition: form-data\r\n\r\nv\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    vector<multipart_parser::field> fields;
    const bool ok = parser.parse(("multipart/form-data; boundary=" + boundary).view(),
                                 make_multipart(boundary, {part}).view(), fields, error);
    EXPECT_FALSE(ok);
    EXPECT_EQ(error, multipart_error::missing_name);
    EXPECT_TRUE(fields.empty());
}

TEST(MultipartStandards, MissingDispositionIsAnExplicitError) {
    const string boundary = "----b";
    const string part = "--" + boundary + "\r\nContent-Type: text/plain\r\n\r\nv\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    EXPECT_EQ(error, multipart_error::missing_disposition);
    EXPECT_TRUE(fields.empty());
}

TEST(MultipartStandards, ReportsMissingClosingDelimiter) {
    const string boundary = "----b";
    const string body = "--" + boundary + "\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nv\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(body.view(), boundary.view(), error);
    EXPECT_EQ(error, multipart_error::malformed_body);
    EXPECT_TRUE(fields.empty());
}

TEST(MultipartStandards, EnforcesPartCountLimit) {
    const string boundary = "----b";
    multipart_parser parser;
    parser.max_fields = 1;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {multipart_text_field(boundary, "a", "1"),
                                                               multipart_text_field(boundary, "b", "2")})
                                             .view(),
                                     boundary.view(), error);
    EXPECT_EQ(error, multipart_error::too_many_parts);
    EXPECT_EQ(fields.size(), 1u);
}

TEST(MultipartStandards, EnforcesPartSizeLimit) {
    const string boundary = "----b";
    multipart_parser parser;
    parser.max_field_size = byte_size{4};
    multipart_error error = multipart_error::none;
    const auto fields =
            parser.parse(make_multipart(boundary, {multipart_text_field(boundary, "a", "0123456789")}).view(),
                         boundary.view(), error);
    EXPECT_EQ(error, multipart_error::part_too_large);
    EXPECT_TRUE(fields.empty());
}

TEST(MultipartStandards, EnforcesTotalSizeLimit) {
    const string boundary = "----b";
    multipart_parser parser;
    parser.max_total_size = byte_size{8};
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {multipart_text_field(boundary, "a", "123456"),
                                                               multipart_text_field(boundary, "b", "123456")})
                                             .view(),
                                     boundary.view(), error);
    EXPECT_EQ(error, multipart_error::total_too_large);
    ASSERT_EQ(fields.size(), 1u);
}

TEST(MultipartStandards, EnforcesHeaderSizeLimit) {
    const string boundary = "----b";
    multipart_parser parser;
    parser.max_header_size = byte_size{16};
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {multipart_text_field(boundary, "a", "1")}).view(),
                                     boundary.view(), error);
    EXPECT_EQ(error, multipart_error::headers_too_large);
    EXPECT_TRUE(fields.empty());
}

TEST(MultipartStandards, KeepsBinaryPayloadIntact) {
    const string boundary = "----b";
    string payload;
    payload += 'A';
    payload += '\0';
    payload += '\xFF';
    payload += '\r';
    payload += '\n';
    payload += '-';
    payload += '-';
    payload += 'B';

    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"blob\"; filename=\"b.bin\"\r\n"
                        "Content-Type: application/octet-stream\r\n\r\n" +
                        payload + "\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].filename, "b.bin");
    EXPECT_EQ(fields[0].content_type, "application/octet-stream");
    ASSERT_EQ(fields[0].data.size(), payload.size());
    const string decoded = text_of(fields[0].data.view());
    EXPECT_EQ(decoded, payload);
    EXPECT_EQ(decoded.find('\0'), 1u);
}

TEST(MultipartStandards, IgnoresContentTransferEncoding) {
    const string boundary = "----b";
    const string part = "--" + boundary +
                        "\r\nContent-Disposition: form-data; name=\"a\"\r\n"
                        "Content-Transfer-Encoding: base64\r\n\r\n" +
                        "aGVsbG8=\r\n";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(text_of(fields[0].data.view()), "aGVsbG8=");
}

TEST(MultipartStandards, KeepsCharsetFieldAsOrdinaryField) {
    const string boundary = "----b";
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const auto fields =
            parser.parse(make_multipart(boundary, {multipart_text_field(boundary, "_charset_", "UTF-8")}).view(),
                         boundary.view(), error);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].name, "_charset_");
    EXPECT_EQ(text_of(fields[0].data.view()), "UTF-8");
}

TEST(MultipartStandards, EmptyBodyAndEmptyBoundaryAreHandledExplicitly) {
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    EXPECT_TRUE(parser.parse("", "b", error).empty());
    EXPECT_EQ(error, multipart_error::malformed_body);

    EXPECT_TRUE(parser.parse("data", "", error).empty());
    EXPECT_EQ(error, multipart_error::invalid_boundary);
}

TEST(MultipartExtra, ErrorMessagesCoverAllValues) {
    struct row {
        multipart_error error;
        const char* message;
    };
    const row rows[] = {
            {multipart_error::none, "no error"},
            {multipart_error::missing_content_type, "not a multipart/form-data request"},
            {multipart_error::missing_boundary, "multipart boundary parameter is missing"},
            {multipart_error::invalid_boundary, "multipart boundary is invalid"},
            {multipart_error::malformed_body, "multipart body is malformed"},
            {multipart_error::missing_disposition, "part is missing Content-Disposition"},
            {multipart_error::missing_name, "part Content-Disposition is missing the name parameter"},
            {multipart_error::too_many_parts, "too many multipart parts"},
            {multipart_error::part_too_large, "multipart part exceeds the size limit"},
            {multipart_error::total_too_large, "multipart body exceeds the total size limit"},
            {multipart_error::headers_too_large, "multipart part headers exceed the size limit"},
            {static_cast<multipart_error>(99), "unknown multipart error"},
    };
    for (const auto& item: rows) {
        EXPECT_EQ(multipart_error_message(item.error), item.message);
    }
}

TEST(MultipartExtra, ExtractBoundaryParameterParsingEdges) {
    string boundary;
    multipart_error error = multipart_error::none;
    EXPECT_TRUE(multipart_parser::extract_boundary("  multipart/form-data; boundary=x", boundary, error));
    EXPECT_EQ(boundary, "x");
    EXPECT_EQ(error, multipart_error::none);

    EXPECT_TRUE(multipart_parser::extract_boundary("multipart/form-data; boundary=x;", boundary, error));
    EXPECT_EQ(boundary, "x");

    EXPECT_TRUE(multipart_parser::extract_boundary("multipart/form-data; flag; boundary=x", boundary, error));
    EXPECT_EQ(boundary, "x");

    EXPECT_TRUE(multipart_parser::extract_boundary("multipart/form-data; =ignored; boundary=x", boundary, error));
    EXPECT_EQ(boundary, "x");

    EXPECT_FALSE(multipart_parser::extract_boundary("", boundary, error));
    EXPECT_EQ(error, multipart_error::missing_content_type);

    EXPECT_FALSE(multipart_parser::extract_boundary("; boundary=x", boundary, error));
    EXPECT_EQ(error, multipart_error::missing_boundary);

    EXPECT_FALSE(multipart_parser::extract_boundary("multipart/form-data; ; boundary=x", boundary, error));
    EXPECT_EQ(error, multipart_error::missing_boundary);

    EXPECT_FALSE(multipart_parser::extract_boundary("multipart/form-data; boundary=\"unterminated", boundary, error));
    EXPECT_EQ(error, multipart_error::missing_boundary);
}

TEST(MultipartExtra, MalformedPartsAndHeadersReportErrors) {
    multipart_parser parser;
    multipart_error error = multipart_error::none;

    {
        const auto fields = parser.parse("--b\r\n\r\nvalue\r\n--b--\r\n", "b", error);
        EXPECT_TRUE(fields.empty());
        EXPECT_EQ(error, multipart_error::missing_disposition);
    }
    {
        const auto fields = parser.parse("hello world", "b", error);
        EXPECT_TRUE(fields.empty());
        EXPECT_EQ(error, multipart_error::malformed_body);
    }
    {
        const auto fields = parser.parse("--b-X\r\nContent-Type: text/plain\r\n\r\nv\r\n--b--\r\n", "b", error);
        EXPECT_TRUE(fields.empty());
        EXPECT_EQ(error, multipart_error::malformed_body);
    }
    {
        const auto fields = parser.parse("--b\r\nBadHeader\r\n--b--\r\n", "b", error);
        EXPECT_TRUE(fields.empty());
        EXPECT_EQ(error, multipart_error::malformed_body);
    }
    {
        const auto fields = parser.parse("--b\r\nNoColon\r\nX: 1\r\n\r\nv\r\n--b--\r\n", "b", error);
        EXPECT_TRUE(fields.empty());
        EXPECT_EQ(error, multipart_error::malformed_body);
    }
    {
        const auto fields = parser.parse("--b\r\n: value\r\n\r\nv\r\n--b--\r\n", "b", error);
        EXPECT_TRUE(fields.empty());
        EXPECT_EQ(error, multipart_error::malformed_body);
    }
    {
        const auto fields =
                parser.parse("--b\r\nContent-Disposition: attachment; name=\"f\"\r\n\r\nv\r\n--b--\r\n", "b", error);
        EXPECT_TRUE(fields.empty());
        EXPECT_EQ(error, multipart_error::malformed_body);
    }
}

TEST(MultipartExtra, FoldedHeaderAndTrailingDelimiterAtEof) {
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const string folded = "--b\r\n"
                          "X-Test: a\r\n"
                          " continued\r\n"
                          "Content-Disposition: form-data; name=\"f\"\r\n"
                          "\r\n"
                          "v\r\n--b--\r\n";
    const auto fields = parser.parse(folded.view(), "b", error);
    EXPECT_EQ(error, multipart_error::none);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].headers.at("X-Test"), "a continued");
    EXPECT_EQ(text_of(fields[0].data.view()), "v");

    const string at_eof = "--b\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nv\r\n--b";
    const auto eof_fields = parser.parse(at_eof.view(), "b", error);
    EXPECT_EQ(error, multipart_error::malformed_body);
    ASSERT_EQ(eof_fields.size(), 1u);
    EXPECT_EQ(eof_fields[0].name, "a");
}

TEST(MultipartExtra, MidLineBoundaryTextDoesNotSplitPart) {
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const string body = "--b\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nv--bX\r\n--b--\r\n";
    const auto fields = parser.parse(body.view(), "b", error);
    EXPECT_EQ(error, multipart_error::none);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(text_of(fields[0].data.view()), "v--bX");
}

TEST(MultipartExtra, FilenameStarInvalidValuesFallBackToFilename) {
    multipart_parser parser;
    multipart_error error = multipart_error::none;
    const string boundary = "----b";
    const char* star_values[] = {"noquote", "UTF-8'onlyonequote", "UTF-8''abc%", "UTF-8''%ZZ", "UTF-8''"};
    for (const char* star: star_values) {
        const string part =
                "--" + boundary +
                "\r\nContent-Disposition: form-data; name=\"f\"; filename=\"fallback.txt\"; filename*=" + star +
                "\r\n\r\ndata\r\n";
        const auto fields = parser.parse(make_multipart(boundary, {part}).view(), boundary.view(), error);
        ASSERT_EQ(fields.size(), 1u) << star;
        EXPECT_EQ(error, multipart_error::none) << star;
        EXPECT_EQ(fields[0].filename, "fallback.txt") << star;
    }
}

TEST(MultipartExtra, NormalizeFilenameEdgeCases) {
    EXPECT_EQ(multipart_parser::normalize_filename("name.txt   "), "name.txt");
    EXPECT_EQ(multipart_parser::normalize_filename("a%00b.txt"), "a_b.txt");
    EXPECT_EQ(multipart_parser::normalize_filename("report:final.txt"), "reportfinal.txt");
    EXPECT_EQ(multipart_parser::normalize_filename("file..."), "file");
    EXPECT_EQ(multipart_parser::normalize_filename("a%"), "a%");
    EXPECT_EQ(multipart_parser::normalize_filename("a%2"), "a%2");
    EXPECT_EQ(multipart_parser::normalize_filename("dir%2Fsub%5Cfile.txt"), "file.txt");
    EXPECT_EQ(multipart_parser::normalize_filename("clean.txt. . "), "clean.txt");
}
