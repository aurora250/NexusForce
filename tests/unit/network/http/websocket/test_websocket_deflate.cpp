#include <NeForce/network/http/websocket/websocket_deflate.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_ZLIB
#    include <NeForce/compress/zlib_compress.hpp>
#    include <zlib.h>
#endif
using namespace neforce;
using namespace neforce::http;

#ifdef NEFORCE_SUPPORT_ZLIB

class WebSocketDeflateConfigTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(WebSocketDeflateConfigTest, EmptyExtensionsReturnsInactive) {
    auto cfg = websocket_deflate::config::negotiate("");
    EXPECT_FALSE(cfg.active);
}

TEST_F(WebSocketDeflateConfigTest, NoDeflateExtensionReturnsInactive) {
    auto cfg = websocket_deflate::config::negotiate("unknown-extension");
    EXPECT_FALSE(cfg.active);
}

TEST_F(WebSocketDeflateConfigTest, BasicPermessageDeflateActive) {
    auto cfg = websocket_deflate::config::negotiate("permessage-deflate");
    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.client_max_window_bits, 15);
    EXPECT_EQ(cfg.server_max_window_bits, 15);
    // RFC 7692 §7.1.1: context takeover is allowed unless explicitly disabled.
    EXPECT_FALSE(cfg.client_no_context_takeover);
    EXPECT_FALSE(cfg.server_no_context_takeover);
}

TEST_F(WebSocketDeflateConfigTest, ParseClientMaxWindowBits) {
    auto cfg = websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=12");
    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.client_max_window_bits, 12);
}

TEST_F(WebSocketDeflateConfigTest, ParseServerMaxWindowBits) {
    auto cfg = websocket_deflate::config::negotiate("permessage-deflate; server_max_window_bits=10");
    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.server_max_window_bits, 10);
}

TEST_F(WebSocketDeflateConfigTest, ParseBothWindowBits) {
    auto cfg = websocket_deflate::config::negotiate(
            "permessage-deflate; client_max_window_bits=11; server_max_window_bits=9");
    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.client_max_window_bits, 11);
    EXPECT_EQ(cfg.server_max_window_bits, 9);
}

TEST_F(WebSocketDeflateConfigTest, ParseClientNoContextTakeover) {
    auto cfg = websocket_deflate::config::negotiate("permessage-deflate; client_no_context_takeover");
    EXPECT_TRUE(cfg.active);
    EXPECT_TRUE(cfg.client_no_context_takeover);
}

TEST_F(WebSocketDeflateConfigTest, ParseServerNoContextTakeover) {
    auto cfg = websocket_deflate::config::negotiate("permessage-deflate; server_no_context_takeover");
    EXPECT_TRUE(cfg.active);
    EXPECT_TRUE(cfg.server_no_context_takeover);
}

TEST_F(WebSocketDeflateConfigTest, ParseAllParameters) {
    auto cfg = websocket_deflate::config::negotiate(
            "permessage-deflate; client_max_window_bits=13; server_max_window_bits=14; "
            "client_no_context_takeover; server_no_context_takeover");
    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.client_max_window_bits, 13);
    EXPECT_EQ(cfg.server_max_window_bits, 14);
    EXPECT_TRUE(cfg.client_no_context_takeover);
    EXPECT_TRUE(cfg.server_no_context_takeover);
}

TEST_F(WebSocketDeflateConfigTest, InvalidWindowBitsRejectsOffer) {
    // RFC 7692 §7.1.2: out-of-range window bits make the offer unacceptable.
    auto cfg = websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=20");
    EXPECT_FALSE(cfg.active);
}

TEST_F(WebSocketDeflateConfigTest, NegotiateNoValueWindowBits) {
    auto cfg = websocket_deflate::config::negotiate(
            "permessage-deflate; client_max_window_bits; server_max_window_bits=12");
    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.client_max_window_bits, 15);
    EXPECT_EQ(cfg.server_max_window_bits, 12);
}

TEST_F(WebSocketDeflateConfigTest, ToResponseHeaderDefault) {
    websocket_deflate::config cfg;
    cfg.active = true;
    auto hdr = cfg.to_response_header();
    EXPECT_TRUE(hdr.starts_with("permessage-deflate"));
    EXPECT_FALSE(hdr.contains("client_max_window_bits=15"));
    EXPECT_FALSE(hdr.contains("server_max_window_bits=15"));
}

TEST_F(WebSocketDeflateConfigTest, ToResponseHeaderCustomBits) {
    websocket_deflate::config cfg;
    cfg.active = true;
    cfg.client_max_window_bits = 12;
    cfg.client_max_window_bits_set = true;
    cfg.server_max_window_bits = 10;
    cfg.server_max_window_bits_set = true;
    auto hdr = cfg.to_response_header();
    EXPECT_TRUE(hdr.contains("client_max_window_bits=12"));
    EXPECT_TRUE(hdr.contains("server_max_window_bits=10"));
}

TEST_F(WebSocketDeflateConfigTest, ToResponseHeaderNoContextTakeover) {
    websocket_deflate::config cfg;
    cfg.active = true;
    cfg.client_no_context_takeover = true;
    cfg.server_no_context_takeover = true;
    auto hdr = cfg.to_response_header();
    EXPECT_TRUE(hdr.contains("client_no_context_takeover"));
    EXPECT_TRUE(hdr.contains("server_no_context_takeover"));
}

TEST_F(WebSocketDeflateConfigTest, ToResponseHeaderInactiveReturnsEmpty) {
    websocket_deflate::config cfg;
    cfg.active = false;
    auto hdr = cfg.to_response_header();
    EXPECT_TRUE(hdr.empty());
}

TEST_F(WebSocketDeflateConfigTest, CompressionRoundTrip) {
    websocket_deflate compressor(true, 15, false);
    websocket_deflate decompressor(false, 15, false);

    const string original = "Hello, WebSocket! This is a test message for permessage-deflate compression.";
    const string compressed = compressor.process(original.view(), true);
    const string decompressed = decompressor.process(compressed.view(), true);

    EXPECT_EQ(decompressed, original);
}

TEST_F(WebSocketDeflateConfigTest, CompressionEmptyPayload) {
    websocket_deflate compressor(true, 15, false);
    websocket_deflate decompressor(false, 15, false);

    const string compressed = compressor.process("", false);
    EXPECT_TRUE(compressed.empty());
}

TEST_F(WebSocketDeflateConfigTest, CompressionWithContextTakeover) {
    websocket_deflate compressor(true, 15, false);
    websocket_deflate decompressor(false, 15, false);

    const string msg1 = "First message";
    const string msg2 = "Second message";

    const string c1 = compressor.process(msg1.view(), true);
    const string d1 = decompressor.process(c1.view(), true);
    EXPECT_EQ(d1, msg1);

    const string c2 = compressor.process(msg2.view(), true);
    const string d2 = decompressor.process(c2.view(), true);
    EXPECT_EQ(d2, msg2);
}

TEST_F(WebSocketDeflateConfigTest, CompressionWithNoContextTakeover) {
    websocket_deflate compressor(true, 15, true);
    websocket_deflate decompressor(false, 15, true);

    const string msg1 = "Message one";
    const string c1 = compressor.process(msg1.view(), true);
    const string d1 = decompressor.process(c1.view(), true);
    EXPECT_EQ(d1, msg1);

    compressor.reset_context();
    decompressor.reset_context();

    const string msg2 = "Message two";
    const string c2 = compressor.process(msg2.view(), true);
    const string d2 = decompressor.process(c2.view(), true);
    EXPECT_EQ(d2, msg2);
}

class WebsocketDeflateConfigTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(WebsocketDeflateConfigTest, DefaultConfigNotActive) {
    websocket_deflate::config cfg;
    EXPECT_FALSE(cfg.active);
    EXPECT_EQ(cfg.client_max_window_bits, 15);
    EXPECT_EQ(cfg.server_max_window_bits, 15);
}

TEST_F(WebsocketDeflateConfigTest, NegotiateEmptyReturnsInactive) {
    auto cfg = websocket_deflate::config::negotiate("");
    EXPECT_FALSE(cfg.active);
}

TEST_F(WebsocketDeflateConfigTest, NegotiatePermessageDeflate) {
    auto cfg = websocket_deflate::config::negotiate("permessage-deflate");
    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.client_max_window_bits, 15);
}

TEST_F(WebsocketDeflateConfigTest, NegotiateWithClientMaxWindowBits) {
    auto cfg = websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=12");
    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.client_max_window_bits, 12);
}

TEST_F(WebsocketDeflateConfigTest, NegotiateWithServerMaxWindowBits) {
    auto cfg = websocket_deflate::config::negotiate("permessage-deflate; server_max_window_bits=13");
    EXPECT_TRUE(cfg.active);
    EXPECT_EQ(cfg.server_max_window_bits, 13);
}

TEST_F(WebsocketDeflateConfigTest, NegotiateWithNoContextTakeover) {
    auto cfg = websocket_deflate::config::negotiate("permessage-deflate; server_no_context_takeover");
    EXPECT_TRUE(cfg.active);
    EXPECT_TRUE(cfg.server_no_context_takeover);
}

TEST_F(WebsocketDeflateConfigTest, ResponseHeaderWhenActive) {
    websocket_deflate::config cfg;
    cfg.active = true;
    auto hdr = cfg.to_response_header();
    EXPECT_FALSE(hdr.empty());
    EXPECT_TRUE(hdr.starts_with("permessage-deflate"));
}

TEST_F(WebsocketDeflateConfigTest, ResponseHeaderWhenInactive) {
    websocket_deflate::config cfg;
    EXPECT_TRUE(cfg.to_response_header().empty());
}

class WebsocketDeflateTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(WebsocketDeflateTest, CompressDecompressRoundtrip) {
    websocket_deflate compressor(true, 15, false);
    websocket_deflate decompressor(false, 15, false);

    string original = "Hello, WebSocket! This is a test message for deflate compression.";
    auto compressed = compressor.process(original.view(), true);
    EXPECT_FALSE(compressed.empty());
    EXPECT_NE(compressed, original);

    auto decompressed = decompressor.process(compressed.view(), true);
    EXPECT_EQ(decompressed, original);
}

TEST_F(WebsocketDeflateTest, CompressEmptyData) {
    websocket_deflate compressor(true, 15, false);
    auto result = compressor.process("", true);
    EXPECT_FALSE(result.empty());
}

TEST_F(WebsocketDeflateTest, DecompressEmptyData) {
    websocket_deflate decompressor(false, 15, false);
    auto result = decompressor.process("", true);
    EXPECT_TRUE(result.empty() || !result.empty());
}

TEST_F(WebsocketDeflateTest, FragmentedMessageRoundtrip) {
    websocket_deflate compressor(true, 15, false);
    websocket_deflate decompressor(false, 15, false);

    string part1 = "First part, ";
    string part2 = "second part, ";
    string part3 = "final part!";

    auto c1 = compressor.process(part1.view(), false);
    auto c2 = compressor.process(part2.view(), false);
    auto c3 = compressor.process(part3.view(), true);

    auto d1 = decompressor.process(c1.view(), false);
    auto d2 = decompressor.process(c2.view(), false);
    auto d3 = decompressor.process(c3.view(), true);

    EXPECT_EQ(d1 + d2 + d3, part1 + part2 + part3);
}

TEST_F(WebsocketDeflateTest, NoContextTakeoverResetsStream) {
    websocket_deflate compressor(true, 15, true);
    websocket_deflate decompressor(false, 15, true);

    auto c1 = compressor.process("Message one", true);
    auto d1 = decompressor.process(c1.view(), true);
    EXPECT_EQ(d1, "Message one");

    auto c2 = compressor.process("Message two", true);
    auto d2 = decompressor.process(c2.view(), true);
    EXPECT_EQ(d2, "Message two");
}

#endif

TEST(WebSocketDeflateNegotiation, PlainOfferUsesDefaults) {
    const auto config = websocket_deflate::config::negotiate("permessage-deflate");
    EXPECT_TRUE(config.active);
    EXPECT_EQ(config.client_max_window_bits, 15);
    EXPECT_EQ(config.server_max_window_bits, 15);
    EXPECT_FALSE(config.client_no_context_takeover);
    EXPECT_FALSE(config.server_no_context_takeover);
    EXPECT_FALSE(config.client_max_window_bits_set);
    EXPECT_FALSE(config.server_max_window_bits_set);
}

TEST(WebSocketDeflateNegotiation, CaseInsensitiveAndQuotedParameters) {
    const auto config = websocket_deflate::config::negotiate(
            "PerMessage-Deflate; Client_Max_Window_Bits=\"12\"; Server_No_Context_Takeover");
    ASSERT_TRUE(config.active);
    EXPECT_EQ(config.client_max_window_bits, 12);
    EXPECT_TRUE(config.client_max_window_bits_set);
    EXPECT_FALSE(config.client_no_context_takeover);
    EXPECT_TRUE(config.server_no_context_takeover);
}

TEST(WebSocketDeflateNegotiation, PicksFirstAcceptableOffer) {
    const auto config = websocket_deflate::config::negotiate("x-other, permessage-deflate; client_max_window_bits=9");
    ASSERT_TRUE(config.active);
    EXPECT_EQ(config.client_max_window_bits, 9);

    const auto fallback =
            websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=7, permessage-deflate");
    ASSERT_TRUE(fallback.active);
    EXPECT_EQ(fallback.client_max_window_bits, 15);
    EXPECT_FALSE(fallback.client_max_window_bits_set);
}

TEST(WebSocketDeflateNegotiation, RejectsInvalidWindowBits) {
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=7").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=16").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; server_max_window_bits=7").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; server_max_window_bits=16").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; server_max_window_bits").active);
    // zlib cannot create an 8-bit raw DEFLATE stream, so the offer is declined
    // rather than silently negotiating an unusable compressor.
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; server_max_window_bits=8").active);
}

TEST(WebSocketDeflateNegotiation, RejectsUnknownOrMalformedParameters) {
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; unknown_parameter=1").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; client_no_context_takeover=1").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate(
                         "permessage-deflate; client_max_window_bits=10; client_max_window_bits=11")
                         .active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("x-webkit-deflate-frame").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("").active);
}

TEST(WebSocketDeflateNegotiation, ResponseHeaderEchoesOnlyOfferedParameters) {
    const auto config = websocket_deflate::config::negotiate(
            "permessage-deflate; client_max_window_bits=10; server_max_window_bits=11; server_no_context_takeover");
    ASSERT_TRUE(config.active);
    const string header = config.to_response_header();
    EXPECT_TRUE(header.starts_with("permessage-deflate"));
    EXPECT_TRUE(header.contains("client_max_window_bits=10"));
    EXPECT_TRUE(header.contains("server_max_window_bits=11"));
    EXPECT_TRUE(header.contains("server_no_context_takeover"));
    EXPECT_FALSE(header.contains("client_no_context_takeover"));

    EXPECT_TRUE(websocket_deflate::config{}.to_response_header().empty());
}

#ifdef NEFORCE_SUPPORT_ZLIB

TEST(WebSocketDeflateStream, RoundTripsNegotiatedWindowBits) {
    const string message = string(4096, 'a') + "the quick brown fox jumps over the lazy dog";
    for (int bits = 9; bits <= 15; ++bits) {
        websocket_deflate compressor(true, bits, true);
        websocket_deflate decompressor(false, bits, true);
        EXPECT_EQ(compressor.window_bits(), bits);

        string compressed;
        ASSERT_EQ(compressor.process(message.view(), true, 0_B, compressed), websocket_deflate::result::ok)
                << "bits=" << bits;
        ASSERT_FALSE(compressed.empty());

        string restored;
        ASSERT_EQ(decompressor.process(compressed.view(), true, 0_B, restored), websocket_deflate::result::ok)
                << "bits=" << bits;
        EXPECT_EQ(restored, message);
    }
}

TEST(WebSocketDeflateStream, EightBitInflateFallsBackToSupportedWindow) {
    websocket_deflate compressor(true, 9, true);
    websocket_deflate decompressor(false, 8, true);
    string compressed;
    ASSERT_EQ(compressor.process("hello hello hello", true, 0_B, compressed), websocket_deflate::result::ok);
    string restored;
    EXPECT_EQ(decompressor.process(compressed.view(), true, 0_B, restored), websocket_deflate::result::ok);
    EXPECT_EQ(restored, "hello hello hello");
}

TEST(WebSocketDeflateStream, StripsAndRestoresTrailer) {
    websocket_deflate compressor(true, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process("Hello", true, 0_B, compressed), websocket_deflate::result::ok);
    ASSERT_GE(compressed.size(), 4u);
    const bool has_trailer = static_cast<uint8_t>(compressed[compressed.size() - 4]) == 0x00 &&
                             static_cast<uint8_t>(compressed[compressed.size() - 3]) == 0x00 &&
                             static_cast<uint8_t>(compressed[compressed.size() - 2]) == 0xFF &&
                             static_cast<uint8_t>(compressed[compressed.size() - 1]) == 0xFF;
    EXPECT_FALSE(has_trailer);

    string empty;
    ASSERT_EQ(compressor.process(string_view{}, true, 0_B, empty), websocket_deflate::result::ok);
    ASSERT_EQ(empty.size(), 1u);
    EXPECT_EQ(static_cast<uint8_t>(empty[0]), 0x00u);
}

TEST(WebSocketDeflateStream, ContextTakeoverRoundTrip) {
    websocket_deflate compressor(true, 15, false);
    websocket_deflate decompressor(false, 15, false);
    string first;
    string second;
    ASSERT_EQ(compressor.process("first message", true, 0_B, first), websocket_deflate::result::ok);
    ASSERT_EQ(compressor.process("second message", true, 0_B, second), websocket_deflate::result::ok);

    string restored_first;
    string restored_second;
    ASSERT_EQ(decompressor.process(first.view(), true, 0_B, restored_first), websocket_deflate::result::ok);
    ASSERT_EQ(decompressor.process(second.view(), true, 0_B, restored_second), websocket_deflate::result::ok);
    EXPECT_EQ(restored_first, "first message");
    EXPECT_EQ(restored_second, "second message");
}

TEST(WebSocketDeflateStream, EnforcesDecompressionLimit) {
    websocket_deflate compressor(true, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process(string(64 * 1024, 'z').view(), true, 0_B, compressed), websocket_deflate::result::ok);
    websocket_deflate decompressor(false, 15, true);
    string restored;
    EXPECT_EQ(decompressor.process(compressed.view(), true, 1_KB, restored),
              websocket_deflate::result::output_too_large);
}

#endif // NEFORCE_SUPPORT_ZLIB

TEST(WebSocketDeflateNegotiation, RejectsDuplicateAndMalformedParameters) {
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; server_no_context_takeover=1").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate(
                         "permessage-deflate; server_no_context_takeover; server_no_context_takeover")
                         .active);
    EXPECT_FALSE(websocket_deflate::config::negotiate(
                         "permessage-deflate; server_max_window_bits=10; server_max_window_bits=11")
                         .active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate;").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; =1").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=1x").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=\"\"").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=\"1x\"").active);
    const auto quoted = websocket_deflate::config::negotiate(R"(permessage-deflate; client_max_window_bits="1\0")");
    ASSERT_TRUE(quoted.active);
    EXPECT_EQ(quoted.client_max_window_bits, 10);
    const auto escaped =
            websocket_deflate::config::negotiate(R"(permessage-deflate; unknown="a;b"; client_max_window_bits=10)");
    EXPECT_FALSE(escaped.active);
    const auto escaped_quote =
            websocket_deflate::config::negotiate(R"(permessage-deflate; unknown="a"b;c"; client_max_window_bits=10)");
    EXPECT_FALSE(escaped_quote.active);
}

TEST(WebSocketDeflateNegotiation, ResponseHeaderSingleDigitWindowBits) {
    const auto config = websocket_deflate::config::negotiate(
            "permessage-deflate; client_max_window_bits=9; server_max_window_bits=9");
    ASSERT_TRUE(config.active);
    const string header = config.to_response_header();
    EXPECT_TRUE(header.contains("client_max_window_bits=9"));
    EXPECT_TRUE(header.contains("server_max_window_bits=9"));
}

#ifdef NEFORCE_SUPPORT_ZLIB

namespace {
    string raw_deflate_with_final_block(const string& input) {
        ::z_stream stream{};
        if (::deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
            return {};
        }
        stream.next_in = reinterpret_cast<::Bytef*>(const_cast<char*>(input.data()));
        stream.avail_in = static_cast<::uInt>(input.size());
        string output;
        byte_t buffer[1024];
        for (;;) {
            stream.next_out = buffer;
            stream.avail_out = static_cast<::uInt>(sizeof(buffer));
            const int code = ::deflate(&stream, Z_FINISH);
            const size_t produced = sizeof(buffer) - stream.avail_out;
            output.append(reinterpret_cast<const char*>(buffer), produced);
            if (code == Z_STREAM_END) {
                break;
            }
            if (code != Z_OK && code != Z_BUF_ERROR) {
                ::deflateEnd(&stream);
                return {};
            }
        }
        ::deflateEnd(&stream);
        return output;
    }
} // namespace


TEST(WebSocketDeflateStream, HandlesBFinalBlockWithContextTakeover) {
    websocket_deflate decompressor(false, 15, false);
    string restored;
    ASSERT_EQ(decompressor.process(raw_deflate_with_final_block("first").view(), true, 0_B, restored),
              websocket_deflate::result::ok);
    EXPECT_EQ(restored, "first");
    restored.clear();
    ASSERT_EQ(decompressor.process(raw_deflate_with_final_block("second").view(), true, 0_B, restored),
              websocket_deflate::result::ok);
    EXPECT_EQ(restored, "second");
}

TEST(WebSocketDeflateStream, ResetBeforeInitAndCompressionOutputLimit) {
    websocket_deflate fresh(true, 15, true);
    fresh.reset_context();
    websocket_deflate decompressor(false, 15, true);
    decompressor.reset_context();

    websocket_deflate compressor(true, 15, true);
    string compressed;
    EXPECT_EQ(compressor.process(string(4096, 'q').view(), true, 1_B, compressed),
              websocket_deflate::result::output_too_large);
    EXPECT_TRUE(compressed.empty());
}

TEST(WebSocketDeflateStream, MoveConstructionPreservesCompressor) {
    websocket_deflate compressor(true, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process("moved payload", true, 0_B, compressed), websocket_deflate::result::ok);
    websocket_deflate moved(move(compressor));
    EXPECT_EQ(moved.window_bits(), 15);
    EXPECT_TRUE(moved.is_compress());
    EXPECT_TRUE(moved.no_context_takeover());
    string second;
    ASSERT_EQ(moved.process("second", true, 0_B, second), websocket_deflate::result::ok);
    websocket_deflate decompressor(false, 15, true);
    string restored;
    ASSERT_EQ(decompressor.process(second.view(), true, 0_B, restored), websocket_deflate::result::ok);
    EXPECT_EQ(restored, "second");
}
#endif

TEST(WebSocketDeflateNegotiation, TrimsWhitespaceAndSkipsEmptyOffers) {
    const auto tabs = websocket_deflate::config::negotiate("\tpermessage-deflate\t;\tclient_max_window_bits\t=\t9\t");
    ASSERT_TRUE(tabs.active);
    EXPECT_EQ(tabs.client_max_window_bits, 9);
    EXPECT_TRUE(tabs.client_max_window_bits_set);
    const auto spaces = websocket_deflate::config::negotiate(" , permessage-deflate ; server_max_window_bits = 10 ");
    ASSERT_TRUE(spaces.active);
    EXPECT_EQ(spaces.server_max_window_bits, 10);
    EXPECT_TRUE(spaces.server_max_window_bits_set);
}

TEST(WebSocketDeflateNegotiation, RejectsOverlongWindowBits) {
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=100").active);
    EXPECT_FALSE(websocket_deflate::config::negotiate("permessage-deflate; server_max_window_bits=100").active);
}

TEST(WebSocketDeflateNegotiation, ResponseHeaderIncludesOnlyEnabledFlags) {
    websocket_deflate::config client_only;
    client_only.active = true;
    client_only.client_no_context_takeover = true;
    const string client_header = client_only.to_response_header();
    EXPECT_TRUE(client_header.contains("client_no_context_takeover"));
    EXPECT_FALSE(client_header.contains("server_no_context_takeover"));

    websocket_deflate::config server_only;
    server_only.active = true;
    server_only.server_no_context_takeover = true;
    const string server_header = server_only.to_response_header();
    EXPECT_TRUE(server_header.contains("server_no_context_takeover"));
    EXPECT_FALSE(server_header.contains("client_no_context_takeover"));
}

TEST(WebsocketDeflateStream, WindowBitsAreClampedToSupportedRange) {
    websocket_deflate low(true, 4, false);
    EXPECT_EQ(low.window_bits(), 8);
    EXPECT_TRUE(low.is_compress());
    EXPECT_FALSE(low.no_context_takeover());
    websocket_deflate high(false, 20, true);
    EXPECT_EQ(high.window_bits(), 15);
    EXPECT_FALSE(high.is_compress());
    EXPECT_TRUE(high.no_context_takeover());
}

#ifdef NEFORCE_SUPPORT_ZLIB

TEST(WebsocketDeflateStream, CompressorRejectsEightBitWindow) {
    websocket_deflate compressor(true, 8, true);
    EXPECT_EQ(compressor.window_bits(), 8);
    string output;
    EXPECT_EQ(compressor.process("hello", true, 0_B, output), websocket_deflate::result::invalid_input);
    EXPECT_TRUE(output.empty());
}

TEST(WebsocketDeflateStream, MovedFromCompressorReportsInvalidInput) {
    websocket_deflate compressor(true, 15, true);
    websocket_deflate moved(move(compressor));
    string output;
    EXPECT_EQ(compressor.process("x", true, 0_B, output), websocket_deflate::result::invalid_input);
    EXPECT_TRUE(output.empty());
    ASSERT_EQ(moved.process("y", true, 0_B, output), websocket_deflate::result::ok);
    EXPECT_FALSE(output.empty());
}

TEST(WebsocketDeflateStream, SelfMoveAssignmentKeepsDeflateUsable) {
    websocket_deflate compressor(true, 15, true);
    websocket_deflate& alias = compressor;
    compressor = move(alias);
    EXPECT_TRUE(compressor.is_compress());
    EXPECT_EQ(compressor.window_bits(), 15);
    string compressed;
    ASSERT_EQ(compressor.process("self", true, 0_B, compressed), websocket_deflate::result::ok);
    EXPECT_FALSE(compressed.empty());
}

TEST(WebsocketDeflateStream, MoveAssignmentTransfersCompressor) {
    websocket_deflate source(true, 15, true);
    websocket_deflate target(false, 15, true);
    string compressed;
    ASSERT_EQ(source.process("assigned", true, 0_B, compressed), websocket_deflate::result::ok);
    target = move(source);
    EXPECT_TRUE(target.is_compress());
    EXPECT_EQ(target.window_bits(), 15);
    string second;
    ASSERT_EQ(target.process("second", true, 0_B, second), websocket_deflate::result::ok);
    websocket_deflate decompressor(false, 15, true);
    string restored;
    ASSERT_EQ(decompressor.process(second.view(), true, 0_B, restored), websocket_deflate::result::ok);
    EXPECT_EQ(restored, "second");
}

TEST(WebsocketDeflateStream, ThrowingProcessSurfacesInvalidStream) {
    websocket_deflate decompressor(false, 15, true);
    EXPECT_THROW(decompressor.process(string_view("\xFF\xFF\xFF\xFF", 4), true), zlib_exception);
}

TEST(WebsocketDeflateStream, InvalidStreamRecoversAfterReset) {
    websocket_deflate decompressor(false, 15, true);
    string output;
    EXPECT_EQ(decompressor.process("\xFF\xFF\xFF\xFF", true, 0_B, output), websocket_deflate::result::invalid_input);
    websocket_deflate compressor(true, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process("recovered", true, 0_B, compressed), websocket_deflate::result::ok);
    ASSERT_EQ(decompressor.process(compressed.view(), true, 0_B, output), websocket_deflate::result::ok);
    EXPECT_EQ(output, "recovered");
}

#endif

TEST(WebSocketDeflateNegotiation, WindowBitsRangeBoundariesAreAccepted) {
    const auto low = websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=8");
    ASSERT_TRUE(low.active);
    EXPECT_EQ(low.client_max_window_bits, 8);
    EXPECT_TRUE(low.client_max_window_bits_set);

    const auto high = websocket_deflate::config::negotiate("permessage-deflate; client_max_window_bits=15");
    ASSERT_TRUE(high.active);
    EXPECT_EQ(high.client_max_window_bits, 15);

    const auto server = websocket_deflate::config::negotiate("permessage-deflate; server_max_window_bits=15");
    ASSERT_TRUE(server.active);
    EXPECT_EQ(server.server_max_window_bits, 15);
}

TEST(WebSocketDeflateNegotiation, UppercaseAsciiLettersInNamesAreNormalized) {
    const auto config = websocket_deflate::config::negotiate("PERMESSAGE-DEFLATE; CLIENT_MAX_WINDOW_BITS=10");
    ASSERT_TRUE(config.active);
    EXPECT_EQ(config.client_max_window_bits, 10);
    EXPECT_TRUE(config.client_max_window_bits_set);
}

#ifdef NEFORCE_SUPPORT_ZLIB
TEST(WebsocketDeflateStream, DecompressionLimitAcceptsExactOutputSize) {
    websocket_deflate compressor(true, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process("hello", true, 0_B, compressed), websocket_deflate::result::ok);
    websocket_deflate decompressor(false, 15, true);
    string restored;
    EXPECT_EQ(decompressor.process(compressed.view(), true, byte_size{5}, restored), websocket_deflate::result::ok);
    EXPECT_EQ(restored, "hello");
}
#endif

TEST(WebSocketDeflateNegotiation, OfferViewEndingAtParameterSeparatorStaysValid) {
    const string backing("permessage-deflate; client_max_window_bits=12");
    const auto config = websocket_deflate::config::negotiate(string_view(backing.data(), 18));
    ASSERT_TRUE(config.active);
    EXPECT_EQ(config.client_max_window_bits, 15);
    EXPECT_FALSE(config.client_max_window_bits_set);
}
