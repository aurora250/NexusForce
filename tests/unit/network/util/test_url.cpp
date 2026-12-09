#include <NeForce/network/util/url.hpp>
#include <NeForce/network/util/network_exception.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class UrlTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(UrlTest, DefaultConstructor) {
    url u;
    EXPECT_TRUE(u.scheme.empty());
    EXPECT_TRUE(u.host.empty());
    EXPECT_EQ(u.port, ports::undef);
    EXPECT_TRUE(u.path.empty());
    EXPECT_TRUE(u.query.empty());
    EXPECT_TRUE(u.fragment.empty());
}

TEST_F(UrlTest, MoveConstructor) {
    url u1;
    u1.scheme = "https";
    u1.host = "example.com";
    u1.port = ports::https;
    u1.path = "/path";
    u1.query = "key=value";
    u1.fragment = "section";

    url u2(move(u1));
    EXPECT_EQ(u2.scheme, "https");
    EXPECT_EQ(u2.host, "example.com");
    EXPECT_EQ(u2.port, ports::https);
    EXPECT_EQ(u2.path, "/path");
    EXPECT_EQ(u2.query, "key=value");
    EXPECT_EQ(u2.fragment, "section");
}

TEST_F(UrlTest, MoveAssignment) {
    url u1;
    u1.scheme = "https";
    u1.host = "example.com";

    url u2;
    u2 = move(u1);
    EXPECT_EQ(u2.scheme, "https");
    EXPECT_EQ(u2.host, "example.com");
}

TEST_F(UrlTest, IsValid) {
    url u;
    u.scheme = "https";
    u.host = "example.com";
    u.path = "/";
    EXPECT_TRUE(u.is_valid());

    u.scheme.clear();
    EXPECT_FALSE(u.is_valid());

    u.scheme = "http";
    u.host.clear();
    EXPECT_FALSE(u.is_valid());

    u.host = "example.com";
    u.path.clear();
    EXPECT_FALSE(u.is_valid());

    u.path = "relative/path";
    EXPECT_FALSE(u.is_valid());

    u.path = "/valid/path";
    EXPECT_TRUE(u.is_valid());
}

TEST_F(UrlTest, IsValidEmptyPath) {
    url u;
    u.scheme = "ftp";
    u.host = "ftp.example.com";
    EXPECT_FALSE(u.is_valid());
}

TEST_F(UrlTest, IsValidPathWithoutLeadingSlash) {
    url u;
    u.scheme = "http";
    u.host = "example.com";
    u.path = "relative";
    EXPECT_FALSE(u.is_valid());
}

TEST_F(UrlTest, ParseBasicHttp) {
    url u = url::parse("http://example.com");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.port, ports::http);
    EXPECT_EQ(u.path, "/");
    EXPECT_TRUE(u.query.empty());
    EXPECT_TRUE(u.fragment.empty());
}

TEST_F(UrlTest, ParseBasicHttps) {
    url u = url::parse("https://example.com");
    EXPECT_EQ(u.scheme, "https");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.port, ports::https);
    EXPECT_EQ(u.path, "/");
}

TEST_F(UrlTest, ParseWithPath) {
    url u = url::parse("http://example.com/path/to/resource");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.port, ports::http);
    EXPECT_EQ(u.path, "/path/to/resource");
    EXPECT_TRUE(u.query.empty());
    EXPECT_TRUE(u.fragment.empty());
}

TEST_F(UrlTest, ParseWithQuery) {
    url u = url::parse("http://example.com/path?key=value&foo=bar");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.path, "/path");
    EXPECT_EQ(u.query, "key=value&foo=bar");
    EXPECT_TRUE(u.fragment.empty());
}

TEST_F(UrlTest, ParseWithFragment) {
    url u = url::parse("http://example.com/path#section");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.path, "/path");
    EXPECT_TRUE(u.query.empty());
    EXPECT_EQ(u.fragment, "section");
}

TEST_F(UrlTest, ParseWithQueryAndFragment) {
    url u = url::parse("http://example.com/path?key=value#section");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.path, "/path");
    EXPECT_EQ(u.query, "key=value");
    EXPECT_EQ(u.fragment, "section");
}

TEST_F(UrlTest, ParseWithExplicitPort) {
    url u = url::parse("http://example.com:8080/path");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.port.value(), 8080u);
    EXPECT_EQ(u.path, "/path");
}

TEST_F(UrlTest, ParseWithStandardPort) {
    url u = url::parse("https://example.com:443/path");
    EXPECT_EQ(u.scheme, "https");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.port, ports::https);
    EXPECT_EQ(u.path, "/path");
}

TEST_F(UrlTest, ParseIpv4Host) {
    url u = url::parse("http://192.168.1.1:8080/path");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "192.168.1.1");
    EXPECT_EQ(u.port.value(), 8080u);
    EXPECT_EQ(u.path, "/path");
}

TEST_F(UrlTest, ParseIpv6Host) {
    url u = url::parse("http://[::1]:8080/path");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "::1");
    EXPECT_EQ(u.port.value(), 8080u);
    EXPECT_EQ(u.path, "/path");
}

TEST_F(UrlTest, ParseIpv6HostWithoutPort) {
    url u = url::parse("http://[::1]/path");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "::1");
    EXPECT_EQ(u.port, ports::http);
    EXPECT_EQ(u.path, "/path");
}

TEST_F(UrlTest, ParseIpv6HostWithQuery) {
    url u = url::parse("https://[fe80::1%25eth0]:8443/path?q=1");
    EXPECT_EQ(u.scheme, "https");
    EXPECT_EQ(u.host, "fe80::1%25eth0");
    EXPECT_EQ(u.port.value(), 8443u);
    EXPECT_EQ(u.path, "/path");
    EXPECT_EQ(u.query, "q=1");
}

TEST_F(UrlTest, ParseIpv6HostNoPortPathQueryFragment) {
    url u = url::parse("http://[::1]/path?key=val#frag");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "::1");
    EXPECT_EQ(u.port, ports::http);
    EXPECT_EQ(u.path, "/path");
    EXPECT_EQ(u.query, "key=val");
    EXPECT_EQ(u.fragment, "frag");
}

TEST_F(UrlTest, ParseEmptyInput) { EXPECT_THROW(ignore = url::parse(""), network_exception); }

TEST_F(UrlTest, ParseMissingScheme) { EXPECT_THROW(ignore = url::parse("example.com/path"), network_exception); }

TEST_F(UrlTest, ParseMissingHost) { EXPECT_THROW(ignore = url::parse("http://"), network_exception); }

TEST_F(UrlTest, ParseSchemeOnly) { EXPECT_THROW(ignore = url::parse("http://"), network_exception); }

TEST_F(UrlTest, ParseWithColonOnly) { EXPECT_THROW(ignore = url::parse("http:///path"), network_exception); }

TEST_F(UrlTest, ParseUnclosedIpv6Bracket) { EXPECT_THROW(ignore = url::parse("http://[::1/path"), network_exception); }

TEST_F(UrlTest, ParseInvalidPort) {
    EXPECT_THROW(ignore = url::parse("http://example.com:abc/path"), network_exception);
}

TEST_F(UrlTest, ParseFtpScheme) {
    url u = url::parse("ftp://ftp.example.com/files");
    EXPECT_EQ(u.scheme, "ftp");
    EXPECT_EQ(u.host, "ftp.example.com");
    EXPECT_EQ(u.port, ports::ftp);
    EXPECT_EQ(u.path, "/files");
}

TEST_F(UrlTest, ParseWsScheme) {
    url u = url::parse("ws://echo.websocket.org");
    EXPECT_EQ(u.scheme, "ws");
    EXPECT_EQ(u.host, "echo.websocket.org");
    EXPECT_EQ(u.port, ports::ws);
    EXPECT_EQ(u.path, "/");
}

TEST_F(UrlTest, ParseWssScheme) {
    url u = url::parse("wss://echo.websocket.org");
    EXPECT_EQ(u.scheme, "wss");
    EXPECT_EQ(u.host, "echo.websocket.org");
    EXPECT_EQ(u.port, ports::wss);
    EXPECT_EQ(u.path, "/");
}

TEST_F(UrlTest, ParseSshScheme) {
    url u = url::parse("ssh://user@host.example.com");
    EXPECT_EQ(u.scheme, "ssh");
    EXPECT_EQ(u.host, "user@host.example.com");
    EXPECT_EQ(u.port, ports::ssh);
}

TEST_F(UrlTest, ParseQueryOnly) {
    url u = url::parse("http://example.com?query");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.path, "/");
    EXPECT_EQ(u.query, "query");
    EXPECT_TRUE(u.fragment.empty());
}

TEST_F(UrlTest, ParseFragmentOnly) {
    url u = url::parse("http://example.com#fragment");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.path, "/");
    EXPECT_TRUE(u.query.empty());
    EXPECT_EQ(u.fragment, "fragment");
}

TEST_F(UrlTest, ParsePathEmptyButSlashPresent) {
    url u = url::parse("http://example.com/");
    EXPECT_EQ(u.scheme, "http");
    EXPECT_EQ(u.host, "example.com");
    EXPECT_EQ(u.path, "/");
}

TEST_F(UrlTest, ParseQueryMultipleEquals) {
    url u = url::parse("http://example.com/path?key=val=ue");
    EXPECT_EQ(u.query, "key=val=ue");
}

TEST_F(UrlTest, ParseHostWithUnderscore) {
    url u = url::parse("http://my_host.example.com/path");
    EXPECT_EQ(u.host, "my_host.example.com");
    EXPECT_EQ(u.path, "/path");
}

TEST_F(UrlTest, ParseHostEndingWithPortColon) {
    EXPECT_THROW(ignore = url::parse("http://example.com:/path"), network_exception);
}

TEST_F(UrlTest, ParseQueryAtPosition) {
    url u = url::parse("http://example.com/path?");
    EXPECT_EQ(u.query, "");
}

TEST_F(UrlTest, ParseFragmentAtPosition) {
    url u = url::parse("http://example.com/path#");
    EXPECT_EQ(u.fragment, "");
}

TEST_F(UrlTest, ToStringBasic) {
    url u = url::parse("http://example.com");
    EXPECT_EQ(u.to_string(), "http://example.com/");
}

TEST_F(UrlTest, ToStringWithPath) {
    url u = url::parse("http://example.com/path/to/resource");
    EXPECT_EQ(u.to_string(), "http://example.com/path/to/resource");
}

TEST_F(UrlTest, ToStringOmitDefaultPort) {
    url u = url::parse("http://example.com:80/path");
    EXPECT_EQ(u.to_string(), "http://example.com/path");
}

TEST_F(UrlTest, ToStringOmitHttpsDefaultPort) {
    url u = url::parse("https://example.com:443/path");
    EXPECT_EQ(u.to_string(), "https://example.com/path");
}

TEST_F(UrlTest, ToStringWithNonDefaultPort) {
    url u = url::parse("http://example.com:8080/path");
    EXPECT_EQ(u.to_string(), "http://example.com:8080/path");
}

TEST_F(UrlTest, ToStringWithQuery) {
    url u = url::parse("http://example.com/path?key=value");
    EXPECT_EQ(u.to_string(), "http://example.com/path?key=value");
}

TEST_F(UrlTest, ToStringWithFragment) {
    url u = url::parse("http://example.com/path#section");
    EXPECT_EQ(u.to_string(), "http://example.com/path#section");
}

TEST_F(UrlTest, ToStringWithQueryAndFragment) {
    url u = url::parse("http://example.com/path?key=value#section");
    EXPECT_EQ(u.to_string(), "http://example.com/path?key=value#section");
}

TEST_F(UrlTest, ToStringEmptyPath) {
    url u = url::parse("http://example.com");
    u.path.clear();
    EXPECT_EQ(u.to_string(), "http://example.com/");
}

TEST_F(UrlTest, ToStringUndefPort) {
    url u;
    u.scheme = "custom";
    u.host = "example.com";
    u.port = ports::undef;
    u.path = "/test";
    EXPECT_EQ(u.to_string(), "custom://example.com/test");
}

TEST_F(UrlTest, ToStringNonZeroPortWithUndefDefault) {
    url u = url::parse("http://example.com:8080/path");
    EXPECT_EQ(u.to_string(), "http://example.com:8080/path");
}

TEST_F(UrlTest, ToStringIpv6AddsBrackets) {
    url u = url::parse("http://[::1]:8080/path");
    EXPECT_EQ(u.to_string(), "http://[::1]:8080/path");
}

TEST_F(UrlTest, AppendPathSegment) {
    url u = url::parse("https://example.com/api");
    EXPECT_EQ((u / "v1").to_string(), "https://example.com/api/v1");
    EXPECT_EQ((u / "/v1").to_string(), "https://example.com/api/v1");
    EXPECT_EQ((u / "v1/").to_string(), "https://example.com/api/v1/");
    EXPECT_EQ((u / "v1" / "users").to_string(), "https://example.com/api/v1/users");
}

TEST_F(UrlTest, AppendPathSegmentKeepsQueryAndFragment) {
    url u = url::parse("https://example.com/api?x=1#top");
    EXPECT_EQ((u / "v1").to_string(), "https://example.com/api/v1?x=1#top");
}

TEST_F(UrlTest, AppendEmptyPathSegmentIsNoop) {
    url u = url::parse("https://example.com/api");
    EXPECT_EQ((u / "").to_string(), "https://example.com/api");
}

TEST_F(UrlTest, ResolveRfc3986Examples) {
    const url base = url::parse("http://a/b/c/d;p?q");
    EXPECT_EQ(base.resolve("g").to_string(), "http://a/b/c/g");
    EXPECT_EQ(base.resolve("./g").to_string(), "http://a/b/c/g");
    EXPECT_EQ(base.resolve("g/").to_string(), "http://a/b/c/g/");
    EXPECT_EQ(base.resolve("/g").to_string(), "http://a/g");
    EXPECT_EQ(base.resolve("//g").to_string(), "http://g/");
    EXPECT_EQ(base.resolve("?y").to_string(), "http://a/b/c/d;p?y");
    EXPECT_EQ(base.resolve("g?y").to_string(), "http://a/b/c/g?y");
    EXPECT_EQ(base.resolve("#s").to_string(), "http://a/b/c/d;p?q#s");
    EXPECT_EQ(base.resolve("../g").to_string(), "http://a/b/g");
    EXPECT_EQ(base.resolve("../../g").to_string(), "http://a/g");
    EXPECT_EQ(base.resolve("http://x/y").to_string(), "http://x/y");
}

TEST_F(UrlTest, ResolveNetworkPathWithPort) {
    const url base = url::parse("https://example.com/api");
    EXPECT_EQ(base.resolve("//cdn.example.com:8443/lib.js").to_string(), "https://cdn.example.com:8443/lib.js");
}

TEST_F(UrlTest, LexicallyNormalRemovesDotSegments) {
    const url u = url::parse("http://example.com/a/./b/../c");
    EXPECT_EQ(u.lexically_normal().to_string(), "http://example.com/a/c");
}

TEST_F(UrlTest, EncodeBasic) {
    EXPECT_EQ(url::encode("hello world"), "hello%20world");
    EXPECT_EQ(url::encode("hello%20world"), "hello%2520world");
    EXPECT_EQ(url::encode("test&value"), "test%26value");
    EXPECT_EQ(url::encode("test=value"), "test%3Dvalue");
}

TEST_F(UrlTest, EncodeUnreservedCharacters) {
    EXPECT_EQ(url::encode("ABCDEFGHIJKLMNOPQRSTUVWXYZ"), "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    EXPECT_EQ(url::encode("abcdefghijklmnopqrstuvwxyz"), "abcdefghijklmnopqrstuvwxyz");
    EXPECT_EQ(url::encode("0123456789"), "0123456789");
    EXPECT_EQ(url::encode("-._~"), "-._~");
}

TEST_F(UrlTest, EncodeSlashWithFlag) { EXPECT_EQ(url::encode("/path/to", true), "%2Fpath%2Fto"); }

TEST_F(UrlTest, EncodeSlashWithoutFlag) { EXPECT_EQ(url::encode("/path/to", false), "/path/to"); }

TEST_F(UrlTest, EncodePrintableSpecial) {
    EXPECT_EQ(url::encode("!*'();:@&=+$,?#[]"), "%21%2A%27%28%29%3B%3A%40%26%3D%2B%24%2C%3F%23%5B%5D");
}

TEST_F(UrlTest, EncodeEmptyString) {
    EXPECT_EQ(url::encode(""), "");
    EXPECT_EQ(url::encode("", false), "");
}

TEST_F(UrlTest, EncodeAlreadyEncoded) { EXPECT_EQ(url::encode("%20"), "%2520"); }

TEST_F(UrlTest, DecodeBasic) {
    auto result = url::decode("hello%20world");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(*result, "hello world");
}

TEST_F(UrlTest, DecodePlusSignPreserved) {
    auto result = url::decode("hello+world");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(*result, "hello+world");
}

TEST_F(UrlTest, DecodeMultipleSequences) {
    auto result = url::decode("%48%65%6C%6C%6F");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(*result, "Hello");
}

TEST_F(UrlTest, DecodeLowercaseHex) {
    auto result = url::decode("%48%65%6c%6c%6f");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(*result, "Hello");
}

TEST_F(UrlTest, DecodeMixedCaseHex) {
    auto result = url::decode("%4A%6f%68%6E");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(*result, "John");
}

TEST_F(UrlTest, DecodeEmptyString) {
    auto result = url::decode("");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(*result, "");
}

TEST_F(UrlTest, DecodePlainString) {
    auto result = url::decode("hello");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(*result, "hello");
}

TEST_F(UrlTest, DecodeInvalidIncompletePercent) {
    auto result = url::decode("hello%2");
    EXPECT_FALSE(result.has_value());
}

TEST_F(UrlTest, DecodeInvalidTrailingPercent) {
    auto result = url::decode("hello%");
    EXPECT_FALSE(result.has_value());
}

TEST_F(UrlTest, DecodeInvalidHexCharacters) {
    auto result = url::decode("hello%GG");
    EXPECT_FALSE(result.has_value());
}

TEST_F(UrlTest, DecodeInvalidPartialHex) {
    auto result = url::decode("hello%2G");
    EXPECT_FALSE(result.has_value());
}

TEST_F(UrlTest, DecodeNullCharacter) {
    auto result = url::decode("%00");
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ((*result)[0], '\0');
    EXPECT_EQ(result->size(), 1u);
}

TEST_F(UrlTest, EncodeFormBasic) {
    EXPECT_EQ(url::encode_form("hello world"), "hello+world");
    EXPECT_EQ(url::encode_form("test&value"), "test%26value");
    EXPECT_EQ(url::encode_form("test=value"), "test%3Dvalue");
}

TEST_F(UrlTest, EncodeFormUnreservedCharacters) {
    EXPECT_EQ(url::encode_form("ABCDEFGHIJKLMNOPQRSTUVWXYZ"), "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    EXPECT_EQ(url::encode_form("abcdefghijklmnopqrstuvwxyz"), "abcdefghijklmnopqrstuvwxyz");
    EXPECT_EQ(url::encode_form("0123456789"), "0123456789");
    EXPECT_EQ(url::encode_form("-._~"), "-._~");
}

TEST_F(UrlTest, EncodeFormSpecialCharacters) {
    EXPECT_EQ(url::encode_form("!*'();:@&=+$,/?#[]"), "%21%2A%27%28%29%3B%3A%40%26%3D%2B%24%2C%2F%3F%23%5B%5D");
}

TEST_F(UrlTest, EncodeFormEmptyString) { EXPECT_EQ(url::encode_form(""), ""); }

TEST_F(UrlTest, EncodeFormPercentSign) { EXPECT_EQ(url::encode_form("%"), "%25"); }

TEST_F(UrlTest, DecodeTolerantValid) { EXPECT_EQ(url::decode_tolerant("hello%20world"), "hello world"); }

TEST_F(UrlTest, DecodeTolerantPlusSign) { EXPECT_EQ(url::decode_tolerant("hello+world"), "hello world"); }

TEST_F(UrlTest, DecodeTolerantInvalidPercent) { EXPECT_EQ(url::decode_tolerant("hello%2"), "hello%2"); }

TEST_F(UrlTest, DecodeTolerantTrailingPercent) { EXPECT_EQ(url::decode_tolerant("hello%"), "hello%"); }

TEST_F(UrlTest, DecodeTolerantInvalidHex) { EXPECT_EQ(url::decode_tolerant("hello%GG"), "hello%GG"); }

TEST_F(UrlTest, DecodeTolerantMixedValidAndInvalid) {
    EXPECT_EQ(url::decode_tolerant("hello%20world%2"), "hello world%2");
}

TEST_F(UrlTest, DecodeTolerantEmptyString) { EXPECT_EQ(url::decode_tolerant(""), ""); }

TEST_F(UrlTest, DecodeTolerantPlainString) { EXPECT_EQ(url::decode_tolerant("hello"), "hello"); }

TEST_F(UrlTest, ParseQueryBasic) {
    flat_unordered_map<string, string> params;
    url::parse_query("key1=value1&key2=value2", params);
    EXPECT_EQ(params.size(), 2u);
    EXPECT_EQ(params["key1"], "value1");
    EXPECT_EQ(params["key2"], "value2");
}

TEST_F(UrlTest, ParseQuerySinglePair) {
    flat_unordered_map<string, string> params;
    url::parse_query("key=value", params);
    EXPECT_EQ(params.size(), 1u);
    EXPECT_EQ(params["key"], "value");
}

TEST_F(UrlTest, ParseQueryNoEquals) {
    flat_unordered_map<string, string> params;
    url::parse_query("key1&key2=value2", params);
    EXPECT_EQ(params.size(), 1u);
    EXPECT_EQ(params["key2"], "value2");
}

TEST_F(UrlTest, ParseQueryEmptyString) {
    flat_unordered_map<string, string> params;
    url::parse_query("", params);
    EXPECT_TRUE(params.empty());
}

TEST_F(UrlTest, ParseQueryEncodedCharacters) {
    flat_unordered_map<string, string> params;
    url::parse_query("key%20name=value%20data", params);
    EXPECT_EQ(params.size(), 1u);
    EXPECT_EQ(params["key name"], "value data");
}

TEST_F(UrlTest, ParseQueryPlusSignForSpace) {
    flat_unordered_map<string, string> params;
    url::parse_query("key+name=value+data", params);
    EXPECT_EQ(params.size(), 1u);
    EXPECT_EQ(params["key name"], "value data");
}

TEST_F(UrlTest, ParseQueryMultipleSameKey) {
    flat_unordered_map<string, string> params;
    url::parse_query("key=val1&key=val2", params);
    EXPECT_EQ(params.size(), 1u);
}

TEST_F(UrlTest, ParseQueryValueWithEquals) {
    flat_unordered_map<string, string> params;
    url::parse_query("key=val=ue", params);
    EXPECT_EQ(params.size(), 1u);
    EXPECT_EQ(params["key"], "val=ue");
}

TEST_F(UrlTest, ParseQueryEmptyValue) {
    flat_unordered_map<string, string> params;
    url::parse_query("key=", params);
    EXPECT_EQ(params.size(), 1u);
    EXPECT_EQ(params["key"], "");
}

TEST_F(UrlTest, ParseQueryEmptyKey) {
    flat_unordered_map<string, string> params;
    url::parse_query("=value", params);
    EXPECT_EQ(params.size(), 1u);
    EXPECT_EQ(params[""], "value");
}

TEST_F(UrlTest, ParseQueryTrailingSeparator) {
    flat_unordered_map<string, string> params;
    url::parse_query("key=value&", params);
    EXPECT_EQ(params.size(), 1u);
    EXPECT_EQ(params["key"], "value");
}

TEST_F(UrlTest, BuildQueryBasic) {
    flat_unordered_map<string, string> params;
    params["key1"] = "value1";
    params["key2"] = "value2";
    string result = url::build_query(params);
    EXPECT_TRUE(result == "key1=value1&key2=value2" || result == "key2=value2&key1=value1");
}

TEST_F(UrlTest, BuildQuerySinglePair) {
    flat_unordered_map<string, string> params;
    params["key"] = "value";
    EXPECT_EQ(url::build_query(params), "key=value");
}

TEST_F(UrlTest, BuildQueryEmpty) {
    flat_unordered_map<string, string> params;
    EXPECT_EQ(url::build_query(params), "");
}

TEST_F(UrlTest, BuildQueryEncodedCharacters) {
    flat_unordered_map<string, string> params;
    params["key name"] = "value data";
    EXPECT_EQ(url::build_query(params), "key+name=value+data");
}

TEST_F(UrlTest, BuildQuerySpecialCharacters) {
    flat_unordered_map<string, string> params;
    params["key&"] = "val=";
    EXPECT_EQ(url::build_query(params), "key%26=val%3D");
}

TEST_F(UrlTest, RoundtripParseAndToString) {
    string_view original = "https://example.com:8443/path/to/resource?key=value&foo=bar#section";
    url u = url::parse(original);
    string rebuilt = u.to_string();
    EXPECT_EQ(rebuilt, original);
}

TEST_F(UrlTest, RoundtripDefaultPort) {
    string_view original = "http://example.com/path";
    url u = url::parse(original);
    EXPECT_EQ(u.to_string(), original);
}

TEST_F(UrlTest, RoundtripEncodeDecode) {
    string_view original = "hello world!@#";
    string encoded = url::encode(original);
    auto decoded = url::decode(encoded.view());
    EXPECT_TRUE(decoded.has_value());
    EXPECT_EQ(*decoded, original);
}

TEST_F(UrlTest, RoundtripEncodeDecodeSlash) {
    string_view original = "/path/to/resource";
    string encoded = url::encode(original, true);
    auto decoded = url::decode(encoded.view());
    EXPECT_TRUE(decoded.has_value());
    EXPECT_EQ(*decoded, original);
}

TEST_F(UrlTest, RoundtripFormEncodeAndDecode) {
    string_view original = "hello world";
    string encoded = url::encode_form(original);
    string decoded = url::decode_tolerant(encoded.view());
    EXPECT_EQ(decoded, original);
}

TEST_F(UrlTest, RoundtripBuildAndParseQuery) {
    flat_unordered_map<string, string> original;
    original["key1"] = "value1";
    original["key2"] = "value2";
    string query_string = url::build_query(original);

    flat_unordered_map<string, string> parsed;
    url::parse_query(query_string.view(), parsed);
    EXPECT_EQ(parsed.size(), original.size());
    EXPECT_EQ(parsed["key1"], "value1");
    EXPECT_EQ(parsed["key2"], "value2");
}

TEST_F(UrlTest, ParseQueryWithFragmentMarkerNotPresent) {
    flat_unordered_map<string, string> params;
    url::parse_query("key=value", params);
    EXPECT_EQ(params.size(), 1u);
    EXPECT_EQ(params["key"], "value");
}
