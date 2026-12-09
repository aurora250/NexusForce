#ifndef NEFORCE_TESTS_SMTP_HELPER_HPP__
#define NEFORCE_TESTS_SMTP_HELPER_HPP__
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
namespace test {
    using namespace neforce;
    using namespace neforce::smtp;

    inline string make_temp_path() {
        static atomic<uint64_t> sequence{0};
        string result = filesystem::temp_directory().str();
        result += path::preferred_separator;
        result += "nexusforce-smtp-test-";
        result += to_string(static_cast<int64_t>(system_clock::now().since_epoch().count()));
        result += "-";
        result += to_string(static_cast<int64_t>(++sequence));
        return result;
    }

    inline smtp_message make_test_message() {
        smtp_message message;
        message.from = "alice@example.com";
        message.to = {"bob@example.org", "carol@example.net"};
        message.cc = {"dave@example.org"};
        message.bcc = {"eve@example.net"};
        message.subject = "Hello from NeForce";
        message.body = "line one\r\nline two\n\n.dot line\r\n.\r\nend";
        message.is_html = true;
        message.extra_headers["X-Custom"] = "value%with\ttab";
        message.extra_headers["X-Newline"] = "line1\nline2";
        return message;
    }
} // namespace test
#endif // NEFORCE_TESTS_SMTP_HELPER_HPP__
