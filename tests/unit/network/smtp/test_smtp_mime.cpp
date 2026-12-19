#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
#include <NeForce/network/smtp/smtp_mime.hpp>
#include <helper/bytes.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::smtp;
using neforce::test::bytes;

namespace {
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
    for (const auto& line: encoded.split_line()) {
        EXPECT_LE(line.size(), 76u);
    }

    const string long_line(300, 'a');
    const string long_encoded = quote_printable_encode(long_line.view());
    for (const auto& line: long_encoded.split_line()) {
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
    for (const auto& line: folded.split_line()) {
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
    for (const auto& line: folded_token.split_line()) {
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
    smtp_attachment attachment = make_attachment("logo.png", "image/png", bytes({1, 2, 3}));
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

    smtp_attachment inline_attachment = make_attachment("inline.png", "image/png", bytes({9, 8, 7}));
    inline_attachment.content_id = "inline-logo";
    inline_attachment.inline_content = true;
    message.attachments.push_back(inline_attachment);
    message.attachments.push_back(make_attachment("report.pdf", "application/pdf", bytes({1, 2, 3, 4})));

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
    message.attachments.push_back(make_attachment("报告.pdf", "application/pdf", bytes({1, 2})));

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

    message.attachments.push_back(make_attachment("bad\r\nname.txt", "text/plain", bytes({1})));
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
    message.attachments.push_back(make_attachment(long_name, "text/plain", bytes({1, 2, 3})));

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
    for (const auto& line: raw.split_line()) {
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
    for (const auto& line: raw.split_line()) {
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

TEST(SmtpMimeTest, HeaderAndMailboxValidationErrors) {
    {
        smtp_mime_message message = make_basic_message();
        message.from.name = "Named";
        message.from.address.clear();
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_basic_message();
        message.from = smtp_mailbox{};
        message.to.clear();
        message.to.push_back(smtp_mailbox{});
        message.text_body = "body";
        const string raw = message.format();
        EXPECT_EQ(raw.find("From:"), string::npos);
        EXPECT_EQ(raw.find("To:"), string::npos);
    }
    {
        smtp_mime_message message = make_basic_message();
        message.headers[""] = "value";
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_basic_message();
        message.headers["Bad Header"] = "value";
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_basic_message();
        message.headers["X-Test"] = string(1, static_cast<char>(1));
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_basic_message();
        message.subject = string("bad") + static_cast<char>(2);
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_basic_message();
        message.to[0].address = string("bad") + static_cast<char>(1);
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
        message.to[0].address = "bad<address>";
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
        message.to[0].address = "bob@example.com";
        message.to[0].name = "bad\r\nname";
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_basic_message();
        smtp_attachment attachment =
                make_attachment("bad" + string(1, static_cast<char>(1)), "application/octet-stream", {1});
        message.attachments.push_back(attachment);
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_basic_message();
        message.attachments.push_back(make_attachment("a.bin", "textplain", {1}));
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_basic_message();
        message.attachments.push_back(make_attachment("a.bin", "text/ plain", {1}));
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_basic_message();
        smtp_attachment attachment = make_attachment("a.bin", "application/octet-stream", {1});
        attachment.content_id = "bad id";
        message.attachments.push_back(attachment);
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_basic_message();
        message.text_body = "inline";
        smtp_attachment attachment = make_attachment("logo.png", "image/png", {1, 2, 3});
        attachment.inline_content = true;
        message.attachments.push_back(attachment);
        const string raw = message.format();
        EXPECT_NE(raw.find("Content-ID: <"), string::npos);
        EXPECT_NE(raw.find("@nexusforce.local>"), string::npos);
        const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
        ASSERT_EQ(parsed.attachments.size(), static_cast<size_t>(1));
        EXPECT_FALSE(parsed.attachments[0].content_id.empty());
        EXPECT_TRUE(parsed.attachments[0].inline_content);
    }
}

TEST(SmtpMimeTest, Rfc2047AndQuotedPrintableEdgeCases) {
    EXPECT_EQ(encode_rfc2047(""), "");
    EXPECT_THROW((void) encode_rfc2047("你好", "bad charset"), smtp_mime_exception);
    EXPECT_THROW((void) encode_rfc2047("你好", string(80, 'a').view()), smtp_mime_exception);
    const string non_utf8_input(200, static_cast<char>(0xE9));
    const string latin = encode_rfc2047(non_utf8_input.view(), "ISO-8859-1");
    EXPECT_NE(latin.find("=?ISO-8859-1?B?"), string::npos);
    EXPECT_EQ(count_occurrences(latin, "=?ISO-8859-1?B?"), static_cast<size_t>(5));
    const string utf8_alias = encode_rfc2047("你好", "UTF8");
    EXPECT_NE(utf8_alias.find("=?UTF8?B?"), string::npos);
    EXPECT_EQ(encode_rfc2047("plain % ascii", "ISO-8859-1"), "plain % ascii");

    EXPECT_EQ(decode_rfc2047("no encoded = ?"), "no encoded = ?");
    EXPECT_EQ(decode_rfc2047("=?"), "=?");
    EXPECT_EQ(decode_rfc2047("=?UTF-8?X?abc?="), "=?UTF-8?X?abc?=");
    EXPECT_EQ(decode_rfc2047("=?UTF-8?B?abcdef"), "=?UTF-8?B?abcdef");
    EXPECT_EQ(decode_rfc2047("=?UTF-8?B?"
                             "?="),
              "");
    EXPECT_EQ(decode_rfc2047("=?utf-8?q?hello_world?="), "hello world");
    EXPECT_EQ(decode_rfc2047("=?utf-8?b?aGk=?="), "hi");
    EXPECT_EQ(decode_rfc2047("=?UTF-8?B?aGk=?=   =?UTF-8?B?dGhlcmU=?="), "hithere");
    EXPECT_THROW((void) decode_rfc2047("=?UTF-8?B?!!!?="), smtp_mime_exception);

    EXPECT_EQ(quote_printable_encode(""), "");
    const string ending = quote_printable_encode("line\r\n");
    EXPECT_TRUE(ending.ends_with("line\r\n"));
    EXPECT_EQ(quote_printable_decode("a=\nb"), "ab");
    EXPECT_EQ(quote_printable_decode("a=\r\nb"), "ab");
    EXPECT_THROW((void) quote_printable_decode("a=\rb"), smtp_mime_exception);
    EXPECT_EQ(quote_printable_decode("a\rb\nc"), "a\r\nb\r\nc");
    EXPECT_EQ(quote_printable_decode("=41=42"), "AB");
    EXPECT_THROW((void) quote_printable_decode("a=\rX"), smtp_mime_exception);
    EXPECT_THROW((void) quote_printable_decode("a=ZZ"), smtp_mime_exception);
    EXPECT_THROW((void) quote_printable_decode("a="), smtp_mime_exception);
}

TEST(SmtpMimeTest, ParseRejectsMalformedHeadersAndParameters) {
    const auto expect_failure = [](const string& raw, const string& fragment) {
        try {
            static_cast<void>(smtp_mime_message::parse(raw.view()));
            FAIL() << "parse should fail";
        } catch (const smtp_mime_exception& error) {
            EXPECT_NE(string(error.what()).find(fragment), string::npos) << error.what();
        }
    };
    expect_failure("X: " + string(70000, 'a') + "\r\n\r\nbody", "too large");
    expect_failure("\tfolded\r\n\r\nbody", "continuation without a preceding field");
    expect_failure("NoColon\r\n\r\nbody", "missing a colon");
    expect_failure("Bad Name: value\r\n\r\nbody", "invalid character in MIME header name");
    expect_failure("Content-Type: \r\n\r\nbody", "MIME header value is empty");
    expect_failure("Content-Type: textplain\r\n\r\nbody", "must contain a slash");
    expect_failure("Content-Type: te xt/plain\r\n\r\nbody", "invalid MIME content type");
    expect_failure("Content-Type: text/plain; charset\r\n\r\nbody", "missing '='");
    expect_failure("Content-Type: text/plain; =utf-8\r\n\r\nbody", "invalid MIME parameter name");
    expect_failure("Content-Type: text/plain; name=\"abc\r\n\r\nbody", "unterminated quoted MIME parameter");
    expect_failure("Content-Type: text/plain; name=\"abc\"x\r\n\r\nbody", "garbage after quoted MIME parameter");
    expect_failure("Content-Type: text/plain; name=\"abc\\\r\n\r\nbody", "unterminated quoted MIME parameter");
    expect_failure("Content-Type: application/octet-stream; name*=UTF-8''%ZZ\r\n\r\nbody",
                   "invalid percent-encoded MIME parameter");
    expect_failure("Content-Type: multipart/mixed\r\n\r\nbody", "missing a boundary");
    expect_failure("Content-Type: multipart/mixed; boundary=\"bad@boundary\"\r\n\r\nbody", "invalid MIME boundary");
    expect_failure("Content-Type: multipart/mixed; boundary=\"\"\r\n\r\nbody", "invalid MIME boundary");
    smtp_message malformed_mailbox;
    malformed_mailbox.from = "<missing@example.com";
    EXPECT_THROW(static_cast<void>(smtp_mime_message::from_smtp_message(malformed_mailbox)), smtp_mime_exception);

    const smtp_mime_message trailing = smtp_mime_message::parse("Content-Type: text/plain; \r\n\r\nbody");
    EXPECT_EQ(trailing.text_body, "body");
    const smtp_mime_message escaped = smtp_mime_message::parse("Content-Type: text/plain; name=\"a\\\"b\"\r\n\r\nbody");
    ASSERT_EQ(escaped.attachments.size(), static_cast<size_t>(1));
    EXPECT_EQ(escaped.attachments[0].filename, "a\"b");
    const smtp_mime_message malformed_suffix =
            smtp_mime_message::parse("Content-Type: application/octet-stream; name*foo=bar\r\n\r\nbody");
    ASSERT_EQ(malformed_suffix.attachments.size(), static_cast<size_t>(1));
    EXPECT_TRUE(malformed_suffix.attachments[0].filename.empty());
    const smtp_mime_message double_star =
            smtp_mime_message::parse("Content-Type: application/octet-stream; name**=bar\r\n\r\nbody");
    ASSERT_EQ(double_star.attachments.size(), static_cast<size_t>(1));
    EXPECT_TRUE(double_star.attachments[0].filename.empty());
}

TEST(SmtpMimeTest, ParseLimitsAndRepeatedBodyParts) {
    {
        string nested = "Content-Type: text/plain\r\n\r\nleaf";
        for (int index = 0; index < 34; ++index) {
            const string boundary = "b" + to_string(index);
            string wrapped = "Content-Type: multipart/mixed; boundary=" + boundary + "\r\n\r\n--" + boundary + "\r\n" +
                             nested + "\r\n--" + boundary + "--\r\n";
            nested = move(wrapped);
        }
        EXPECT_THROW((void) smtp_mime_message::parse(nested.view()), smtp_mime_exception);
    }
    {
        string raw = "Content-Type: multipart/mixed; boundary=b\r\n\r\n";
        for (int index = 0; index < 1030; ++index) {
            raw += "--b\r\nContent-Type: text/plain\r\n\r\nx\r\n";
        }
        raw += "--b--\r\n";
        EXPECT_THROW((void) smtp_mime_message::parse(raw.view()), smtp_mime_exception);
    }
    {
        const string raw = "Content-Type: multipart/mixed; boundary=b\r\n\r\n"
                           "--b\r\nContent-Type: text/plain\r\n\r\none\r\n"
                           "--b\r\nContent-Type: text/plain\r\n\r\ntwo\r\n"
                           "--b\r\nContent-Type: text/html\r\n\r\n<p>1</p>\r\n"
                           "--b\r\nContent-Type: text/html\r\n\r\n<p>2</p>\r\n"
                           "--b--\r\n";
        const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
        EXPECT_EQ(parsed.text_body, "one\r\ntwo");
        EXPECT_EQ(parsed.html_body, "<p>1</p>\r\n<p>2</p>");
    }
    {
        const string raw = "From: \"Display \\\"Quote\\\"\" <a@b>\r\n"
                           "To: plain@example.com, \"Q\" <q@example.com>\r\n"
                           "Subject: folded\r\n\tvalue\r\n\r\nbody";
        const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
        EXPECT_EQ(parsed.from.name, "Display \"Quote\"");
        EXPECT_EQ(parsed.from.address, "a@b");
        ASSERT_EQ(parsed.to.size(), static_cast<size_t>(2));
        EXPECT_EQ(parsed.to[0].address, "plain@example.com");
        EXPECT_EQ(parsed.to[1].name, "Q");
        EXPECT_EQ(parsed.subject, "folded value");
    }
}

TEST(SmtpMimeTest, AttachmentFromFileExtensionsAndConversions) {
    EXPECT_THROW((void) smtp_attachment::from_file(""), smtp_mime_exception);
    const vector<pair<string, string>> extensions = {
            {"txt", "text/plain"},
            {"log", "text/plain"},
            {"html", "text/html"},
            {"htm", "text/html"},
            {"css", "text/css"},
            {"csv", "text/csv"},
            {"json", "application/json"},
            {"xml", "application/xml"},
            {"pdf", "application/pdf"},
            {"png", "image/png"},
            {"jpg", "image/jpeg"},
            {"jpeg", "image/jpeg"},
            {"gif", "image/gif"},
            {"svg", "image/svg+xml"},
            {"webp", "image/webp"},
            {"zip", "application/zip"},
            {"unknown", "application/octet-stream"},
            {"", "application/octet-stream"},
    };
    for (const auto& item: extensions) {
        const string name =
                item.first.empty() ? string("nexusforce_smtp_mime_noext") : "nexusforce_smtp_mime_guess." + item.first;
        const path file_path = path::temp_directory_path() / name.view();
        ASSERT_TRUE(filesystem::create_and_write(file_path, "data"));
        const smtp_attachment attachment = smtp_attachment::from_file(file_path.to_string());
        EXPECT_EQ(attachment.content_type, item.second);
        EXPECT_EQ(attachment.filename, name);
        ignore = filesystem::remove(file_path);
    }
    {
        const path file_path = path::temp_directory_path() / "nexusforce_smtp_mime_override.TXT";
        ASSERT_TRUE(filesystem::create_and_write(file_path, "data"));
        const smtp_attachment attachment = smtp_attachment::from_file(file_path.to_string(), "text/custom");
        EXPECT_EQ(attachment.content_type, "text/custom");
        EXPECT_THROW((void) smtp_attachment::from_file(file_path.to_string(), "invalid"), smtp_mime_exception);
        ignore = filesystem::remove(file_path);
    }
    {
        smtp_message legacy;
        legacy.to.push_back("");
        legacy.to.push_back("bob@example.com");
        legacy.cc.push_back("");
        legacy.bcc.push_back("");
        legacy.bcc.push_back("carol@example.com");
        legacy.subject = "html";
        legacy.body = "<p>html</p>";
        legacy.is_html = true;
        const smtp_mime_message converted = smtp_mime_message::from_smtp_message(legacy);
        EXPECT_EQ(converted.text_body, "");
        EXPECT_EQ(converted.html_body, "<p>html</p>");
        ASSERT_EQ(converted.to.size(), static_cast<size_t>(1));
        ASSERT_EQ(converted.bcc.size(), static_cast<size_t>(1));
        EXPECT_TRUE(converted.cc.empty());
    }
    {
        smtp_mime_message html_message;
        html_message.from.address = "alice@example.com";
        smtp_mailbox empty;
        smtp_mailbox bob;
        bob.address = "bob@example.com";
        html_message.to.push_back(empty);
        html_message.to.push_back(bob);
        html_message.cc.push_back(empty);
        html_message.bcc.push_back(empty);
        html_message.bcc.push_back(bob);
        html_message.subject = "html only";
        html_message.html_body = "<p>only html</p>";
        const smtp_message converted = html_message.to_smtp_message();
        ASSERT_EQ(converted.to.size(), static_cast<size_t>(1));
        EXPECT_EQ(converted.to[0], "bob@example.com");
        EXPECT_TRUE(converted.cc.empty());
        ASSERT_EQ(converted.bcc.size(), static_cast<size_t>(1));
        EXPECT_EQ(converted.bcc[0], "bob@example.com");
        EXPECT_EQ(converted.body, "<p>only html</p>");
        EXPECT_TRUE(converted.is_html);
        EXPECT_FALSE(converted.raw_content.empty());
    }
}

TEST(SmtpMimeTest, HeaderNamesAreCaseInsensitive) {
    smtp_mime_message message = make_basic_message();
    message.text_body = "body";
    message.headers["X-Custom"] = "alpha";
    message.headers["x-custom"] = "beta";
    EXPECT_EQ(message.headers.size(), static_cast<size_t>(1));
    const auto updated = message.headers.find("X-CUSTOM");
    ASSERT_NE(updated, message.headers.end());
    EXPECT_EQ(updated->second, "beta");

    const string raw = message.format();
    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    const auto found = parsed.headers.find("x-custom");
    ASSERT_NE(found, parsed.headers.end());
    EXPECT_EQ(found->second, "beta");
    const auto upper = parsed.headers.find("X-CuStOm");
    ASSERT_NE(upper, parsed.headers.end());
    EXPECT_EQ(upper->second, "beta");
    EXPECT_EQ(parsed.headers.count("x-custom"), static_cast<size_t>(1));

    const smtp_mime_message lower = smtp_mime_message::parse("x-custom: gamma\r\n\r\nbody");
    const auto lower_found = lower.headers.find("X-Custom");
    ASSERT_NE(lower_found, lower.headers.end());
    EXPECT_EQ(lower_found->second, "gamma");
}

TEST(SmtpMimeTest, MailGroupFormatAndParse) {
    smtp_mime_message message;
    message.from = {"Sender", "sender@example.com"};
    message.subject = "groups";
    message.text_body = "group body";

    smtp_mail_group team;
    team.name = "Team";
    team.members.push_back({"Alice", "alice@example.com"});
    team.members.push_back({"", "bob@example.com"});
    message.to_groups.push_back(team);

    smtp_mail_group watchers;
    watchers.name = "Watchers";
    watchers.members.push_back({"", "carol@example.com"});
    message.cc_groups.push_back(watchers);

    smtp_mail_group hidden;
    hidden.name = "Hidden";
    hidden.members.push_back({"", "hidden@example.com"});
    message.bcc_groups.push_back(hidden);

    const string raw = message.format();
    EXPECT_NE(raw.find("To: Team: Alice <alice@example.com>, bob@example.com;\r\n"), string::npos);
    EXPECT_NE(raw.find("Cc: Watchers: carol@example.com;\r\n"), string::npos);
    EXPECT_EQ(raw.find("Hidden"), string::npos);
    EXPECT_EQ(raw.find("hidden@example.com"), string::npos);

    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.to_groups.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.to_groups[0].name, "Team");
    ASSERT_EQ(parsed.to_groups[0].members.size(), static_cast<size_t>(2));
    EXPECT_EQ(parsed.to_groups[0].members[0].name, "Alice");
    EXPECT_EQ(parsed.to_groups[0].members[0].address, "alice@example.com");
    EXPECT_EQ(parsed.to_groups[0].members[1].address, "bob@example.com");
    ASSERT_EQ(parsed.cc_groups.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.cc_groups[0].name, "Watchers");
    ASSERT_EQ(parsed.cc_groups[0].members.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.cc_groups[0].members[0].address, "carol@example.com");
    EXPECT_TRUE(parsed.bcc_groups.empty());

    const smtp_message envelope = message.to_smtp_message();
    ASSERT_EQ(envelope.to.size(), static_cast<size_t>(2));
    EXPECT_EQ(envelope.to[0], "alice@example.com");
    EXPECT_EQ(envelope.to[1], "bob@example.com");
    ASSERT_EQ(envelope.cc.size(), static_cast<size_t>(1));
    EXPECT_EQ(envelope.cc[0], "carol@example.com");
    ASSERT_EQ(envelope.bcc.size(), static_cast<size_t>(1));
    EXPECT_EQ(envelope.bcc[0], "hidden@example.com");
    EXPECT_NE(envelope.raw_content.find("To: Team: Alice <alice@example.com>, bob@example.com;\r\n"), string::npos);
}

TEST(SmtpMimeTest, MailGroupParseEdgeCases) {
    const string raw = "From: sender@example.com\r\n"
                       "To: Team: Alice <alice@example.com>, bob@example.com;, carol@example.com\r\n"
                       "Cc: undisclosed-recipients:;\r\n"
                       "Subject: groups\r\n"
                       "\r\n"
                       "body";
    const smtp_mime_message parsed = smtp_mime_message::parse(raw.view());
    ASSERT_EQ(parsed.to.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.to[0].address, "carol@example.com");
    ASSERT_EQ(parsed.to_groups.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.to_groups[0].name, "Team");
    ASSERT_EQ(parsed.to_groups[0].members.size(), static_cast<size_t>(2));
    ASSERT_EQ(parsed.cc_groups.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.cc_groups[0].name, "undisclosed-recipients");
    EXPECT_TRUE(parsed.cc_groups[0].members.empty());

    smtp_mime_message message;
    message.from.address = "sender@example.com";
    smtp_mail_group group;
    group.name = "研发, 一组";
    group.members.push_back({"", "dev@example.com"});
    message.to_groups.push_back(group);
    message.text_body = "body";
    const string formatted = message.format();
    const smtp_mime_message reparsed = smtp_mime_message::parse(formatted.view());
    ASSERT_EQ(reparsed.to_groups.size(), static_cast<size_t>(1));
    EXPECT_EQ(reparsed.to_groups[0].name, "研发, 一组");
    ASSERT_EQ(reparsed.to_groups[0].members.size(), static_cast<size_t>(1));
    EXPECT_EQ(reparsed.to_groups[0].members[0].address, "dev@example.com");

    smtp_mime_message quoted;
    quoted.from.address = "sender@example.com";
    smtp_mail_group quoted_group;
    quoted_group.name = "Team, A";
    quoted_group.members.push_back({"", "dev@example.com"});
    quoted.to_groups.push_back(quoted_group);
    quoted.text_body = "body";
    const string quoted_raw = quoted.format();
    EXPECT_NE(quoted_raw.find("\"Team, A\": dev@example.com;"), string::npos);
    const smtp_mime_message quoted_parsed = smtp_mime_message::parse(quoted_raw.view());
    ASSERT_EQ(quoted_parsed.to_groups.size(), static_cast<size_t>(1));
    EXPECT_EQ(quoted_parsed.to_groups[0].name, "Team, A");

    EXPECT_THROW((void) smtp_mime_message::parse("To: Team: a@example.com\r\n\r\nbody"), smtp_mime_exception);
    EXPECT_THROW((void) smtp_mime_message::parse("To: : a@example.com;\r\n\r\nbody"), smtp_mime_exception);
    EXPECT_THROW((void) smtp_mime_message::parse("To: Outer: Inner: a@example.com;;\r\n\r\nbody"), smtp_mime_exception);
}

TEST(SmtpMimeTest, MailGroupValidationRejectsInjection) {
    const auto make_message = []() {
        smtp_mime_message message;
        message.from.address = "sender@example.com";
        message.text_body = "body";
        return message;
    };
    {
        smtp_mime_message message = make_message();
        smtp_mail_group group;
        group.name = "bad\r\nBcc: evil@example.com";
        group.members.push_back({"", "dev@example.com"});
        message.to_groups.push_back(group);
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_message();
        smtp_mail_group group;
        group.name = "Team";
        group.members.push_back({"", "bad\r\nBcc: evil@example.com"});
        message.to_groups.push_back(group);
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_message();
        smtp_mail_group group;
        group.members.push_back({"", "dev@example.com"});
        message.to_groups.push_back(group);
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
    {
        smtp_mime_message message = make_message();
        smtp_mail_group group;
        group.name = "Team";
        group.members.push_back({"name", ""});
        message.to_groups.push_back(group);
        EXPECT_THROW((void) message.format(), smtp_mime_exception);
    }
}

TEST(SmtpMimeTest, EncodedWordSeparatorsInAddress) {
    const smtp_mime_message parsed =
            smtp_mime_message::parse("To: =?UTF-8?Q?Team:_Sales,_APAC?= <team@example.com>\r\n\r\nbody");
    ASSERT_EQ(parsed.to.size(), static_cast<size_t>(1));
    EXPECT_EQ(parsed.to[0].name, "Team: Sales, APAC");
    EXPECT_EQ(parsed.to[0].address, "team@example.com");
    EXPECT_TRUE(parsed.to_groups.empty());
}
