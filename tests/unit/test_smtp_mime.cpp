#include <gtest/gtest.h>
#include <NeForce/core/container/map.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
#include <NeForce/network/smtp/smtp_mime.hpp>
using namespace neforce;
using namespace neforce::smtp;

namespace {

    byte_vector bytes_of(const std::initializer_list<unsigned> values) {
        byte_vector result;
        for (const unsigned value: values) {
            result.push_back(static_cast<byte_t>(value));
        }
        return result;
    }

    vector<string> split_lines(const string& text) {
        vector<string> lines;
        size_t start = 0;
        while (start <= text.size()) {
            const size_t eol = text.find("\r\n", start);
            if (eol == string::npos) {
                lines.push_back(text.substr(start));
                break;
            }
            lines.push_back(text.substr(start, eol - start));
            start = eol + 2;
        }
        return lines;
    }

    void expect_crlf_only(const string& text) {
        for (size_t index = 0; index < text.size(); ++index) {
            if (text[index] == '\n') {
                EXPECT_TRUE(index > 0 && text[index - 1] == '\r');
            }
            if (text[index] == '\r') {
                EXPECT_TRUE(index + 1 < text.size() && text[index + 1] == '\n');
            }
        }
    }

    size_t count_occurrences(const string& text, const string& needle) {
        size_t count = 0;
        size_t position = 0;
        while ((position = text.find(needle, position)) != string::npos) {
            ++count;
            position += needle.size();
        }
        return count;
    }

    smtp_mime_message make_basic_message() {
        smtp_mime_message message;
        message.from.name = "Alice";
        message.from.address = "alice@example.com";
        smtp_mailbox recipient;
        recipient.name = "Bob";
        recipient.address = "bob@example.com";
        message.to.push_back(recipient);
        message.subject = "Hello";
        return message;
    }

    smtp_attachment make_attachment(const string& filename, const string& content_type, const byte_vector& data) {
        smtp_attachment attachment;
        attachment.filename = filename;
        attachment.content_type = content_type;
        attachment.data = data;
        return attachment;
    }

} // namespace

TEST(SmtpMimeTest, Rfc2047ChineseAndAscii) {
    EXPECT_EQ(encode_rfc2047("Hello World"), "Hello World");

    const string chinese = "你好，世界";
    const string encoded = encode_rfc2047(chinese.view());
    EXPECT_NE(encoded, chinese);
    EXPECT_EQ(encoded.find("=?UTF-8?B?"), 0u);
    EXPECT_EQ(decode_rfc2047(encoded.view()), chinese);

    const string mixed = "prefix " + encoded + " suffix";
    EXPECT_EQ(decode_rfc2047(mixed.view()), "prefix " + chinese + " suffix");
    EXPECT_EQ(decode_rfc2047("plain text"), "plain text");
    EXPECT_EQ(decode_rfc2047("=?UTF-8?Q?=E4=BD=A0=E5=A5=BD_World?="), "你好 World");
    EXPECT_EQ(decode_rfc2047("=?x-unknown?B?SGVsbG8=?="), "=?x-unknown?B?SGVsbG8=?=");
}

TEST(SmtpMimeTest, QuotedPrintableRoundTrip) {
    const string input = "Hello = world\r\nCaf\té 中文   \r\nshort";
    const string encoded = quote_printable_encode(input.view());
    EXPECT_EQ(quote_printable_decode(encoded.view()), input);
    expect_crlf_only(encoded);
    for (const auto& line: split_lines(encoded)) {
        EXPECT_LE(line.size(), 76u);
    }

    const string long_line(300, 'a');
    const string long_encoded = quote_printable_encode(long_line.view());
    for (const auto& line: split_lines(long_encoded)) {
        EXPECT_LE(line.size(), 76u);
    }
    EXPECT_EQ(quote_printable_decode(long_encoded.view()), long_line);
    EXPECT_THROW((void) (quote_printable_decode("bad=XY")), smtp_mime_exception);
}

TEST(SmtpMimeTest, HeaderFolding) {
    const string value = "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda";
    const string folded = fold_header("X-Test", value.view(), 40);
    EXPECT_TRUE(folded.starts_with("X-Test:"));
    expect_crlf_only(folded);
    for (const auto& line: split_lines(folded)) {
        EXPECT_LE(line.size(), 40u);
    }

    string unfolded;
    for (size_t index = 0; index < folded.size(); ++index) {
        if (folded[index] == '\r' && index + 2 < folded.size() && folded[index + 1] == '\n') {
            ++index;
            continue;
        }
        unfolded += folded[index];
    }
    EXPECT_EQ(unfolded, "X-Test: " + value);

    const string long_token(200, 'z');
    const string folded_token = fold_header("X-Long", long_token.view(), 40);
    for (const auto& line: split_lines(folded_token)) {
        EXPECT_LE(line.size(), 40u);
    }
    EXPECT_THROW((void) (fold_header("X-Test", "a\r\nb")), smtp_mime_exception);
}

TEST(SmtpMimeTest, SimpleTextAndHtmlBodies) {
    smtp_mime_message text_message = make_basic_message();
    text_message.text_body = "plain body";
    const string text_raw = text_message.format();
    EXPECT_NE(text_raw.find("Content-Type: text/plain; charset=UTF-8"), string::npos);
    EXPECT_EQ(text_raw.find("multipart/"), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(text_raw.view());
    EXPECT_EQ(parsed.text_body, "plain body");
    EXPECT_EQ(parsed.subject, "Hello");
    ASSERT_EQ(parsed.to.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.to[0].address, "bob@example.com");
    EXPECT_EQ(parsed.from.name, "Alice");

    smtp_mime_message html_message = make_basic_message();
    html_message.html_body = "<p>html body</p>";
    const string html_raw = html_message.format();
    EXPECT_NE(html_raw.find("Content-Type: text/html; charset=UTF-8"), string::npos);
    EXPECT_EQ(html_raw.find("multipart/"), string::npos);

    const smtp_mime_message parsed_html = smtp_mime_message::parse(html_raw.view());
    EXPECT_EQ(parsed_html.html_body, "<p>html body</p>");
}

TEST(SmtpMimeTest, MultipartAlternative) {
    smtp_mime_message message = make_basic_message();
    message.text_body = "plain alternative";
    message.html_body = "<html>html alternative</html>";

    const string raw = message.format();
    EXPECT_NE(raw.find("multipart/alternative"), string::npos);
    EXPECT_NE(raw.find("Content-Transfer-Encoding: 7bit"), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    EXPECT_EQ(parsed.text_body, "plain alternative");
    EXPECT_EQ(parsed.html_body, "<html>html alternative</html>");
}

TEST(SmtpMimeTest, AttachmentBase64RoundTrip) {
    byte_vector data;
    data.push_back(0x00);
    data.push_back(0x01);
    data.push_back(0x02);
    data.push_back(0xFF);
    data.push_back(0x10);
    data.push_back(0x80);

    smtp_mime_message message = make_basic_message();
    message.text_body = "see attachment";
    message.attachments.push_back(make_attachment("data.bin", "application/octet-stream", data));

    const string raw = message.format();
    EXPECT_NE(raw.find("multipart/mixed"), string::npos);
    EXPECT_NE(raw.find("Content-Transfer-Encoding: base64"), string::npos);
    EXPECT_NE(raw.find("Content-Disposition: attachment; filename=\"data.bin\""), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.attachments[0].filename, "data.bin");
    EXPECT_EQ(parsed.attachments[0].content_type, "application/octet-stream");
    ASSERT_EQ(parsed.attachments[0].data.size(), data.size());
    for (size_t index = 0; index < data.size(); ++index) {
        EXPECT_EQ(parsed.attachments[0].data[index], data[index]);
    }
}

TEST(SmtpMimeTest, InlineAttachmentRelated) {
    smtp_mime_message message = make_basic_message();
    message.html_body = "<img src=\"cid:logo\">";
    smtp_attachment attachment = make_attachment("logo.png", "image/png", bytes_of({1, 2, 3}));
    attachment.content_id = "logo";
    attachment.inline_content = true;
    message.attachments.push_back(attachment);

    const string raw = message.format();
    EXPECT_NE(raw.find("multipart/related"), string::npos);
    EXPECT_NE(raw.find("Content-ID: <logo>"), string::npos);
    EXPECT_NE(raw.find("Content-Disposition: inline"), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(1));
    EXPECT_TRUE(parsed.attachments[0].inline_content);
    EXPECT_EQ(parsed.attachments[0].content_id, "logo");
    EXPECT_EQ(parsed.html_body, "<img src=\"cid:logo\">");
}

TEST(SmtpMimeTest, MixedInlineAndRegularAttachments) {
    smtp_mime_message message = make_basic_message();
    message.html_body = "<img src=\"cid:inline-logo\">";

    smtp_attachment inline_attachment = make_attachment("inline.png", "image/png", bytes_of({9, 8, 7}));
    inline_attachment.content_id = "inline-logo";
    inline_attachment.inline_content = true;
    message.attachments.push_back(inline_attachment);
    message.attachments.push_back(make_attachment("report.pdf", "application/pdf", bytes_of({1, 2, 3, 4})));

    const string raw = message.format();
    EXPECT_NE(raw.find("multipart/mixed"), string::npos);
    EXPECT_NE(raw.find("multipart/related"), string::npos);
    EXPECT_NE(raw.find("Content-ID: <inline-logo>"), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    EXPECT_EQ(parsed.html_body, "<img src=\"cid:inline-logo\">");
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(2));
    EXPECT_TRUE(parsed.attachments[0].inline_content);
    EXPECT_EQ(parsed.attachments[0].filename, "inline.png");
    EXPECT_FALSE(parsed.attachments[1].inline_content);
    EXPECT_EQ(parsed.attachments[1].filename, "report.pdf");
    ASSERT_EQ(parsed.attachments[1].data.size(), static_cast<size_t>(4));
}

TEST(SmtpMimeTest, ShortUnicodeFilenameRfc2231) {
    smtp_mime_message message = make_basic_message();
    message.text_body = "body";
    message.attachments.push_back(make_attachment("报告.pdf", "application/pdf", bytes_of({1, 2})));

    const string raw = message.format();
    EXPECT_NE(raw.find("filename*=UTF-8''"), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.attachments[0].filename, "报告.pdf");
}

TEST(SmtpMimeTest, EmptyAttachmentAndBccPrivacy) {
    smtp_mime_message message = make_basic_message();
    message.text_body = "body";
    smtp_mailbox hidden;
    hidden.address = "hidden@example.com";
    message.bcc.push_back(hidden);
    message.attachments.push_back(make_attachment("empty.bin", "application/octet-stream", byte_vector()));

    const string raw = message.format();
    EXPECT_EQ(raw.find("hidden@example.com"), string::npos);
    EXPECT_EQ(raw.find("Bcc:"), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(1));
    EXPECT_TRUE(parsed.attachments[0].data.empty());
}

TEST(SmtpMimeTest, AddressInjectionRejected) {
    smtp_mime_message message = make_basic_message();
    message.text_body = "body";
    message.from.address = "alice@example.com\r\nBcc: evil@example.com";
    EXPECT_THROW((void) (message.format()), smtp_mime_exception);

    message.from.address = "alice@example.com";
    message.to[0].address = "bob@example.com,Bcc: evil@example.com";
    EXPECT_THROW((void) (message.format()), smtp_mime_exception);

    message.to[0].address = "bob@example.com";
    EXPECT_EQ(message.format().find("Bcc:"), string::npos);
}

TEST(SmtpMimeTest, DefaultDateAndMessageId) {
    smtp_mime_message message = make_basic_message();
    message.text_body = "body";
    const string raw = message.format();
    EXPECT_NE(raw.find("Date: "), string::npos);
    EXPECT_NE(raw.find("Message-ID: <"), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    EXPECT_NE(parsed.headers.find("Date"), parsed.headers.end());
    EXPECT_NE(parsed.headers.find("Message-ID"), parsed.headers.end());
}

TEST(SmtpMimeTest, FoldedHeaderAndPreambleParse) {
    const string folded_raw = "Content-Type: text/plain;\r\n"
                              " charset=UTF-8\r\n"
                              "Subject: =?UTF-8?B?5L2g5aW9?=\r\n"
                              " =?UTF-8?B?5LiW55WM?=\r\n"
                              "\r\n"
                              "folded body";
    const smtp_mime_message folded = smtp_mime_message::parse(folded_raw.view());
    EXPECT_EQ(folded.subject, "你好世界");
    EXPECT_EQ(folded.text_body, "folded body");

    const string multipart_raw = "Content-Type: multipart/mixed; boundary=\"b\"\r\n"
                                 "\r\n"
                                 "this is a preamble\r\n"
                                 "--b\r\n"
                                 "Content-Type: text/plain\r\n"
                                 "\r\n"
                                 "hello\r\n"
                                 "--b--\r\n"
                                 "this is an epilogue\r\n";
    const smtp_mime_message multipart = smtp_mime_message::parse(multipart_raw.view());
    EXPECT_EQ(multipart.text_body, "hello");
}

TEST(SmtpMimeTest, BccHeaderParsedButNotFormatted) {
    const string raw = "From: alice@example.com\r\n"
                       "To: bob@example.com\r\n"
                       "Bcc: secret@example.com\r\n"
                       "Subject: bcc\r\n"
                       "\r\n"
                       "body";
    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.bcc.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.bcc[0].address, "secret@example.com");
    EXPECT_EQ(parsed.headers.find("Bcc"), parsed.headers.end());

    const string formatted = parsed.format();
    EXPECT_EQ(formatted.find("secret@example.com"), string::npos);
    EXPECT_EQ(formatted.find("Bcc:"), string::npos);
}

TEST(SmtpMimeTest, EightBitAndQuotedPrintableBodyParse) {
    const string eight_bit_raw = "Content-Type: text/plain; charset=UTF-8\r\n"
                                 "Content-Transfer-Encoding: 8bit\r\n"
                                 "\r\n"
                                 "你好，8bit";
    const smtp_mime_message eight_bit = smtp_mime_message::parse(eight_bit_raw.view());
    EXPECT_EQ(eight_bit.text_body, "你好，8bit");

    const string quoted_printable_raw = "Content-Type: text/plain; charset=UTF-8\r\n"
                                        "Content-Transfer-Encoding: quoted-printable\r\n"
                                        "\r\n"
                                        "=E4=BD=A0=E5=A5=BD";
    const smtp_mime_message quoted_printable = smtp_mime_message::parse(quoted_printable_raw.view());
    EXPECT_EQ(quoted_printable.text_body, "你好");
}

TEST(SmtpMimeTest, Rfc2231Latin1Filename) {
    const string raw = "Content-Type: multipart/mixed; boundary=\"b\"\r\n"
                       "\r\n"
                       "--b\r\n"
                       "Content-Type: text/plain\r\n"
                       "\r\n"
                       "body\r\n"
                       "--b\r\n"
                       "Content-Type: application/octet-stream\r\n"
                       "Content-Transfer-Encoding: base64\r\n"
                       "Content-Disposition: attachment; filename*=ISO-8859-1''caf%E9.txt\r\n"
                       "\r\n"
                       "AQID\r\n"
                       "--b--\r\n";
    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.attachments[0].filename, "café.txt");
}

TEST(SmtpMimeTest, Rfc2231SplitPercentTriplet) {
    const string raw = "Content-Type: multipart/mixed; boundary=\"b\"\r\n"
                       "\r\n"
                       "--b\r\n"
                       "Content-Type: text/plain\r\n"
                       "\r\n"
                       "body\r\n"
                       "--b\r\n"
                       "Content-Type: application/pdf\r\n"
                       "Content-Transfer-Encoding: base64\r\n"
                       "Content-Disposition: attachment; filename*0*=UTF-8''%E6%8A%;\r\n"
                       " filename*1*=A5%E5%91%8A.pdf\r\n"
                       "\r\n"
                       "AQID\r\n"
                       "--b--\r\n";
    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.attachments[0].filename, "报告.pdf");
}

TEST(SmtpMimeTest, RecursiveMultipartParse) {
    const string raw = "Content-Type: multipart/mixed; boundary=\"outer\"\r\n"
                       "MIME-Version: 1.0\r\n"
                       "\r\n"
                       "--outer\r\n"
                       "Content-Type: multipart/alternative; boundary=\"inner\"\r\n"
                       "\r\n"
                       "--inner\r\n"
                       "Content-Type: text/plain; charset=UTF-8\r\n"
                       "Content-Transfer-Encoding: 7bit\r\n"
                       "\r\n"
                       "plain-inner\r\n"
                       "--inner\r\n"
                       "Content-Type: text/html; charset=UTF-8\r\n"
                       "Content-Transfer-Encoding: 7bit\r\n"
                       "\r\n"
                       "<html>inner</html>\r\n"
                       "--inner--\r\n"
                       "--outer\r\n"
                       "Content-Type: application/octet-stream\r\n"
                       "Content-Transfer-Encoding: base64\r\n"
                       "Content-Disposition: attachment; filename=\"nested.bin\"\r\n"
                       "\r\n"
                       "AQID\r\n"
                       "--outer--\r\n";

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    EXPECT_EQ(parsed.text_body, "plain-inner");
    EXPECT_EQ(parsed.html_body, "<html>inner</html>");
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.attachments[0].filename, "nested.bin");
    ASSERT_EQ(parsed.attachments[0].data.size(), static_cast<size_t>(3));
    EXPECT_EQ(parsed.attachments[0].data[0], 1);
    EXPECT_EQ(parsed.attachments[0].data[1], 2);
    EXPECT_EQ(parsed.attachments[0].data[2], 3);
}

TEST(SmtpMimeTest, HeaderInjectionRejected) {
    smtp_mime_message message = make_basic_message();
    message.text_body = "body";
    EXPECT_NO_THROW((void) (message.format()));

    message.subject = "hello\r\nBcc: evil@example.com";
    EXPECT_THROW((void) (message.format()), smtp_mime_exception);
    message.subject = "hello";

    message.from.name = "Alice\r\nBcc: evil@example.com";
    EXPECT_THROW((void) (message.format()), smtp_mime_exception);
    message.from.name = "Alice";

    message.headers["X-Test"] = "ok\r\nInjected: yes";
    EXPECT_THROW((void) (message.format()), smtp_mime_exception);
    message.headers.clear();

    message.attachments.push_back(make_attachment("bad\r\nname.txt", "text/plain", bytes_of({1})));
    EXPECT_THROW((void) (message.format()), smtp_mime_exception);

    EXPECT_THROW((void) (encode_rfc2047("a\r\nb")), smtp_mime_exception);
    EXPECT_THROW((void) (fold_header("X-Test", "a\r\nb")), smtp_mime_exception);
}

TEST(SmtpMimeTest, LongFilenameRfc2231) {
    EXPECT_EQ(encode_rfc2231("a b.txt"), "UTF-8''a%20b.txt");
    EXPECT_EQ(encode_rfc2231("plain-name_1.txt"), "UTF-8''plain-name_1.txt");

    const string long_name = "很长的中文附件文件名_" + string(80, 'x') + ".txt";
    smtp_mime_message message = make_basic_message();
    message.text_body = "body";
    message.attachments.push_back(make_attachment(long_name, "text/plain", bytes_of({1, 2, 3})));

    const string raw = message.format();
    EXPECT_NE(raw.find("filename*0*="), string::npos);
    EXPECT_NE(raw.find("filename*1*="), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.attachments[0].filename, long_name);
}

TEST(SmtpMimeTest, CorruptMultipartRejected) {
    EXPECT_THROW((void) (smtp_mime_message::parse("Content-Type: multipart/mixed\r\n\r\n--x\r\n")),
                 smtp_mime_exception);
    EXPECT_THROW((void) (smtp_mime_message::parse("Content-Type: multipart/mixed; boundary=\"b\"\r\n\r\n"
                                                  "--b\r\nContent-Type: text/plain\r\n\r\nhello\r\n")),
                 smtp_mime_exception);
    EXPECT_THROW((void) (smtp_mime_message::parse("Broken header without colon\r\n\r\nbody")), smtp_mime_exception);
    EXPECT_THROW((void) (smtp_mime_message::parse("Content-Type: text/plain\r\n"
                                                  "Content-Transfer-Encoding: x-unknown\r\n\r\nbody")),
                 smtp_mime_exception);
    EXPECT_THROW((void) (smtp_mime_message::parse("Content-Type: application/octet-stream\r\n"
                                                  "Content-Transfer-Encoding: base64\r\n\r\n!!!!")),
                 smtp_mime_exception);
}

TEST(SmtpMimeTest, EmptyBody) {
    smtp_mime_message message = make_basic_message();
    message.subject.clear();
    const string raw = message.format();
    EXPECT_NE(raw.find("Content-Type: text/plain; charset=UTF-8"), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    EXPECT_TRUE(parsed.text_body.empty());
    EXPECT_TRUE(parsed.html_body.empty());
    EXPECT_TRUE(parsed.attachments.empty());
    EXPECT_TRUE(parsed.subject.empty());
}

TEST(SmtpMimeTest, MultipleAttachments) {
    smtp_mime_message message = make_basic_message();
    message.text_body = "multi attachment";
    for (size_t index = 0; index < 3; ++index) {
        byte_vector data;
        for (size_t byte = 0; byte <= index; ++byte) {
            data.push_back(static_cast<byte_t>(index * 10 + byte));
        }
        message.attachments.push_back(
                make_attachment("file" + to_string(index) + ".bin", "application/octet-stream", data));
    }

    const string raw = message.format();
    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(3));
    for (size_t index = 0; index < 3; ++index) {
        EXPECT_EQ(parsed.attachments[index].filename, "file" + to_string(index) + ".bin");
        ASSERT_EQ(parsed.attachments[index].data.size(), index + 1);
        for (size_t byte = 0; byte <= index; ++byte) {
            EXPECT_EQ(parsed.attachments[index].data[byte], static_cast<byte_t>(index * 10 + byte));
        }
    }
}

TEST(SmtpMimeTest, CrlfNormalization) {
    smtp_mime_message message = make_basic_message();
    message.text_body = "line1\nline2\rline3\r\nline4";
    const string raw = message.format();
    expect_crlf_only(raw);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    EXPECT_EQ(parsed.text_body, "line1\r\nline2\r\nline3\r\nline4");
}

TEST(SmtpMimeTest, UnicodeSubject) {
    smtp_mime_message message = make_basic_message();
    message.subject = "Unicode 主题：会议安排 " + string(120, 'x') + " 结尾";
    const string raw = message.format();
    EXPECT_NE(raw.find("Subject:"), string::npos);
    EXPECT_NE(raw.find("=?UTF-8?B?"), string::npos);
    expect_crlf_only(raw);
    for (const auto& line: split_lines(raw)) {
        EXPECT_LE(line.size(), 78u);
    }

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    EXPECT_EQ(parsed.subject, message.subject);
}

TEST(SmtpMimeTest, DisplayNameRoundTrip) {
    smtp_mime_message message;
    message.from.name = "张三";
    message.from.address = "zhangsan@example.com";
    smtp_mailbox first;
    first.name = "Li Si";
    first.address = "li@example.com";
    smtp_mailbox second;
    second.address = "wang@example.com";
    message.to.push_back(first);
    message.to.push_back(second);
    message.text_body = "names";

    const string raw = message.format();
    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    EXPECT_EQ(parsed.from.name, "张三");
    EXPECT_EQ(parsed.from.address, "zhangsan@example.com");
    ASSERT_EQ(parsed.to.size(), static_cast<size_t>(2));
    EXPECT_EQ(parsed.to[0].name, "Li Si");
    EXPECT_EQ(parsed.to[0].address, "li@example.com");
    EXPECT_EQ(parsed.to[1].address, "wang@example.com");
}

TEST(SmtpMimeTest, ExtraHeadersAndFixedDate) {
    smtp_mime_message message = make_basic_message();
    message.text_body = "headers";
    message.headers["X-Custom"] = "alpha";
    message.headers["Date"] = "Thu, 01 Jan 2026 00:00:00 +0000";
    message.headers["Message-ID"] = "<fixed@example.com>";

    const string raw = message.format();
    EXPECT_EQ(count_occurrences(raw, "\r\nDate:") + (raw.starts_with("Date:") ? 1u : 0u), static_cast<size_t>(1));
    EXPECT_EQ(count_occurrences(raw, "Message-ID:"), static_cast<size_t>(1));
    EXPECT_NE(raw.find("X-Custom: alpha"), string::npos);

    smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    EXPECT_EQ(parsed.headers["X-Custom"], "alpha");
    EXPECT_EQ(parsed.headers["Date"], "Thu, 01 Jan 2026 00:00:00 +0000");
    EXPECT_EQ(parsed.headers["Message-ID"], "<fixed@example.com>");
}

TEST(SmtpMimeTest, Base64AttachmentLineLength) {
    byte_vector data;
    for (size_t index = 0; index < 400; ++index) {
        data.push_back(static_cast<byte_t>(index & 0xFF));
    }
    smtp_mime_message message = make_basic_message();
    message.text_body = "long attachment";
    message.attachments.push_back(make_attachment("large.bin", "application/octet-stream", data));

    const string raw = message.format();
    expect_crlf_only(raw);
    for (const auto& line: split_lines(raw)) {
        EXPECT_LE(line.size(), 78u);
    }
    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(1));
    ASSERT_EQ(parsed.attachments[0].data.size(), data.size());
    EXPECT_EQ(parsed.attachments[0].data[399], static_cast<byte_t>(399 & 0xFF));
}

TEST(SmtpMimeTest, AttachmentFromFile) {
    const path file_path = path::temp_directory_path() / "nexusforce_smtp_mime_attachment_test.bin";
    const byte_t expected[] = {0x01, 0x02, 0x03, 0x04};
    {
        file output(file_path, false, file_access::write, file_shared::share_read_write, file_creation::create_force);
        ASSERT_TRUE(output.is_opened());
        output.write(expected, sizeof(expected));
        output.flush();
    }

    const smtp_attachment attachment = smtp_attachment::from_file(file_path.to_string());
    EXPECT_EQ(attachment.filename, "nexusforce_smtp_mime_attachment_test.bin");
    EXPECT_EQ(attachment.content_type, "application/octet-stream");
    ASSERT_EQ(attachment.data.size(), sizeof(expected));
    for (size_t index = 0; index < sizeof(expected); ++index) {
        EXPECT_EQ(attachment.data[index], expected[index]);
    }
    EXPECT_TRUE(filesystem::remove(file_path));
    const path missing = path::temp_directory_path() / "nexusforce_smtp_mime_missing_attachment.bin";
    EXPECT_THROW((void) (smtp_attachment::from_file(missing.to_string())), smtp_mime_exception);
}

TEST(SmtpMimeTest, ConvertFromSmtpMessage) {
    smtp_message legacy;
    legacy.from = "alice@example.com";
    legacy.to.push_back("bob@example.com");
    legacy.cc.push_back("carol@example.com");
    legacy.subject = "Legacy";
    legacy.body = "legacy body";
    legacy.is_html = false;
    legacy.extra_headers["X-Legacy"] = "yes";

    smtp_mime_message converted = smtp_mime_message::from_smtp_message(legacy);
    EXPECT_EQ(converted.from.address, "alice@example.com");
    ASSERT_EQ(converted.to.size(), static_cast<size_t>(1));
    EXPECT_EQ(converted.to[0].address, "bob@example.com");
    EXPECT_EQ(converted.text_body, "legacy body");
    EXPECT_EQ(converted.headers["X-Legacy"], "yes");

    const smtp_message round_trip = converted.to_smtp_message();
    EXPECT_EQ(round_trip.from, "alice@example.com");
    ASSERT_EQ(round_trip.to.size(), static_cast<size_t>(1));
    EXPECT_EQ(round_trip.to[0], "bob@example.com");
    EXPECT_EQ(round_trip.subject, "Legacy");
    EXPECT_EQ(round_trip.body, "legacy body");
    EXPECT_FALSE(round_trip.is_html);
}
