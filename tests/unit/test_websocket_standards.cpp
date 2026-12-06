#include <gtest/gtest.h>
#include <NeForce/network/http/websocket.hpp>
#include <NeForce/network/http/websocket_deflate.hpp>
#include <initializer_list>

using namespace neforce;
using namespace neforce::http;

namespace {

    byte_vector bytes(const std::initializer_list<int> values) {
        byte_vector out;
        out.reserve(values.size());
        for (const int value: values) {
            out.push_back(static_cast<byte_t>(value));
        }
        return out;
    }

    byte_vector client_frame(const websocket_opcode opcode, const string_view payload, const bool fin = true,
                             const bool rsv1 = false, const bool masked = true, const uint32_t mask_key = 0x01020304u) {
        byte_vector frame;
        byte_t first = static_cast<byte_t>(static_cast<uint8_t>(opcode) & 0x0F);
        if (rsv1) {
            first = static_cast<byte_t>(first | 0x40);
        }
        if (fin) {
            first = static_cast<byte_t>(first | 0x80);
        }
        frame.push_back(first);

        const size_t length = payload.size();
        const byte_t mask_bit = masked ? 0x80 : 0x00;
        if (length < 126) {
            frame.push_back(static_cast<byte_t>(mask_bit | length));
        } else if (length <= 0xFFFF) {
            frame.push_back(static_cast<byte_t>(mask_bit | 126));
            frame.push_back(static_cast<byte_t>((length >> 8) & 0xFF));
            frame.push_back(static_cast<byte_t>(length & 0xFF));
        } else {
            frame.push_back(static_cast<byte_t>(mask_bit | 127));
            for (int shift = 56; shift >= 0; shift -= 8) {
                frame.push_back(static_cast<byte_t>((static_cast<uint64_t>(length) >> shift) & 0xFF));
            }
        }

        byte_t key[4] = {static_cast<byte_t>(mask_key & 0xFF), static_cast<byte_t>((mask_key >> 8) & 0xFF),
                         static_cast<byte_t>((mask_key >> 16) & 0xFF), static_cast<byte_t>((mask_key >> 24) & 0xFF)};
        if (masked) {
            for (const byte_t value: key) {
                frame.push_back(value);
            }
        }
        for (size_t i = 0; i < length; ++i) {
            const auto value = static_cast<byte_t>(payload[i]);
            frame.push_back(masked ? static_cast<byte_t>(value ^ key[i % 4]) : value);
        }
        return frame;
    }

    struct parse_outcome {
        http::inner::ws_frame_error error = http::inner::ws_frame_error::none;
        http::inner::ws_frame_header_info header;
    };

    parse_outcome parse_bytes(const byte_vector& frame, const bool expect_masked = true,
                              const bool permessage_deflate = false,
                              const byte_size max_message_size = 16_MB) {
        parse_outcome outcome;
        outcome.error = http::inner::parse_frame_header(frame.data(), frame.size(), expect_masked, permessage_deflate,
                                                        max_message_size, outcome.header);
        return outcome;
    }

    http::inner::ws_frame_header_info frame_header(const websocket_opcode opcode, const bool fin,
                                                   const bool rsv1 = false) {
        http::inner::ws_frame_header_info header;
        header.opcode = opcode;
        header.fin = fin;
        header.rsv1 = rsv1;
        header.masked = true;
        return header;
    }

} // namespace

TEST(WebSocketFrameParse, AcceptsMaskedClientFrame) {
    const auto frame = client_frame(websocket_opcode::text, "Hello");
    const auto outcome = parse_bytes(frame);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.header.fin);
    EXPECT_TRUE(outcome.header.masked);
    EXPECT_FALSE(outcome.header.rsv1);
    EXPECT_EQ(outcome.header.opcode, websocket_opcode::text);
    EXPECT_EQ(outcome.header.payload_length, 5u);
    EXPECT_EQ(outcome.header.header_length, 6u);
}

TEST(WebSocketFrameParse, RejectsUnmaskedClientFrame) {
    const auto frame = client_frame(websocket_opcode::text, "Hello", true, false, false);
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsMaskedServerFrame) {
    const auto frame = client_frame(websocket_opcode::text, "Hello");
    EXPECT_EQ(parse_bytes(frame, false).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, AcceptsUnmaskedServerFrame) {
    const auto frame = client_frame(websocket_opcode::binary, "abc", true, false, false);
    const auto outcome = parse_bytes(frame, false);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(outcome.header.masked);
    EXPECT_EQ(outcome.header.payload_length, 3u);
    EXPECT_EQ(outcome.header.header_length, 2u);
}

TEST(WebSocketFrameParse, RejectsHighBitOf64BitLength) {
    auto frame = bytes({0x82, 0xFF, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01});
    for (int i = 0; i < 4; ++i) {
        frame.push_back(0x00);
    }
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsNonMinimal16BitLength) {
    const auto frame = bytes({0x82, 0xFE, 0x00, 0x64, 0x01, 0x02, 0x03, 0x04});
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsNonMinimal64BitLength) {
    const auto frame = bytes({0x82, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, AcceptsMinimal64BitLength) {
    const uint64_t length = 70000;
    byte_vector frame = bytes({0x82, 0xFF});
    for (int shift = 56; shift >= 0; shift -= 8) {
        frame.push_back(static_cast<byte_t>((length >> shift) & 0xFF));
    }
    for (int i = 0; i < 4; ++i) {
        frame.push_back(0x00);
    }
    const auto outcome = parse_bytes(frame);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_EQ(outcome.header.payload_length, length);
    EXPECT_EQ(outcome.header.header_length, 14u);
}

TEST(WebSocketFrameParse, RejectsControlFrameWithExtendedLength) {
    const auto frame = bytes({0x89, 0xFE, 0x00, 0x7E, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsFragmentedControlFrame) {
    const auto frame = bytes({0x09, 0x80, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsUnknownOpcode) {
    const auto frame = bytes({0x83, 0x80, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
    const auto reserved_opcode = bytes({0x8B, 0x80, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(reserved_opcode).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsReservedBits) {
    const auto rsv2 = bytes({0xA1, 0x80, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(rsv2).error, http::inner::ws_frame_error::protocol_error);
    const auto rsv3 = bytes({0x91, 0x80, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(rsv3).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, Rsv1RequiresNegotiation) {
    const auto frame = client_frame(websocket_opcode::text, "x", true, true);
    EXPECT_EQ(parse_bytes(frame, true, false).error, http::inner::ws_frame_error::protocol_error);
    const auto accepted = parse_bytes(frame, true, true);
    ASSERT_EQ(accepted.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(accepted.header.rsv1);
}

TEST(WebSocketFrameParse, RejectsRsv1OnControlFrame) {
    const auto frame = client_frame(websocket_opcode::ping, "x", true, true);
    EXPECT_EQ(parse_bytes(frame, true, true).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsRsv1OnContinuationFrame) {
    const auto frame = client_frame(websocket_opcode::continuation, "x", true, true);
    EXPECT_EQ(parse_bytes(frame, true, true).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, NeedsMoreData) {
    EXPECT_EQ(parse_bytes(bytes({0x81})).error, http::inner::ws_frame_error::need_more_data);
    EXPECT_EQ(parse_bytes(bytes({0x81, 0xFE, 0x00})).error, http::inner::ws_frame_error::need_more_data);
    EXPECT_EQ(parse_bytes(bytes({0x81, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 1, 2})).error,
              http::inner::ws_frame_error::need_more_data);
    EXPECT_EQ(parse_bytes(bytes({0x81, 0x85, 1, 2})).error, http::inner::ws_frame_error::need_more_data);
}

TEST(WebSocketFrameParse, RejectsPayloadOverLimit) {
    const auto frame = client_frame(websocket_opcode::binary, "0123456789");
    EXPECT_EQ(parse_bytes(frame, true, false, 4_B).error, http::inner::ws_frame_error::message_too_big);
}

TEST(WebSocketFrameEncode, ServerFramesAreUnmaskedAndMinimallyEncoded) {
    const auto short_frame = http::inner::encode_frame(websocket_opcode::text, "Hello");
    ASSERT_EQ(short_frame.size(), 7u);
    EXPECT_EQ(static_cast<uint8_t>(short_frame[0]), 0x81u);
    EXPECT_EQ(static_cast<uint8_t>(short_frame[1]), 0x05u);
    const auto short_parsed = parse_bytes(short_frame, false);
    ASSERT_EQ(short_parsed.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(short_parsed.header.masked);
    EXPECT_EQ(short_parsed.header.payload_length, 5u);

    const auto medium_frame = http::inner::encode_frame(websocket_opcode::binary, string(300, 'a').view());
    ASSERT_EQ(medium_frame.size(), 304u);
    EXPECT_EQ(static_cast<uint8_t>(medium_frame[1]), 126u);
    EXPECT_EQ(parse_bytes(medium_frame, false).header.payload_length, 300u);

    const auto large_frame = http::inner::encode_frame(websocket_opcode::text, string(70000, 'b').view());
    ASSERT_EQ(large_frame.size(), 70010u);
    EXPECT_EQ(static_cast<uint8_t>(large_frame[1]), 127u);
    EXPECT_EQ(parse_bytes(large_frame, false).header.payload_length, 70000u);

    const auto fin_and_rsv1 = http::inner::encode_frame(websocket_opcode::text, "x", true, true);
    EXPECT_EQ(static_cast<uint8_t>(fin_and_rsv1[0]), 0xC1u);
}

TEST(WebSocketUtf8, AcceptsValidSequences) {
    EXPECT_TRUE(http::inner::is_valid_utf8(""));
    EXPECT_TRUE(http::inner::is_valid_utf8("plain ascii"));
    EXPECT_TRUE(http::inner::is_valid_utf8("\xC3\xA9"));
    EXPECT_TRUE(http::inner::is_valid_utf8("\xE2\x82\xAC"));
    EXPECT_TRUE(http::inner::is_valid_utf8("\xF0\x9F\x98\x80"));
}

TEST(WebSocketUtf8, RejectsInvalidSequences) {
    EXPECT_FALSE(http::inner::is_valid_utf8("\x80"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xC0\xAF"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xE0\x80\xAF"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xED\xA0\x80"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xF4\x90\x80\x80"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xE2\x82"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xFF"));
}

TEST(WebSocketClose, EmptyPayloadHasNoStatus) {
    const auto info = http::inner::parse_close_payload(string_view{});
    EXPECT_EQ(info.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::no_status_rcvd);
}

TEST(WebSocketClose, OneBytePayloadIsProtocolError) {
    EXPECT_EQ(http::inner::parse_close_payload(string_view("\x03", 1)).error,
              http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketClose, ParsesValidStatusAndReason) {
    const string payload("\x03\xE8"
                         "bye",
                         5);
    const auto info = http::inner::parse_close_payload(payload.view());
    EXPECT_EQ(info.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::normal_closure);
    EXPECT_EQ(info.reason, "bye");
}

TEST(WebSocketClose, RejectsReservedAndUnknownCodes) {
    const uint16_t invalid[] = {0, 999, 1004, 1005, 1006, 1015, 1016, 2000, 2999, 5000};
    for (const uint16_t code: invalid) {
        string payload;
        payload.push_back(static_cast<char>((code >> 8) & 0xFF));
        payload.push_back(static_cast<char>(code & 0xFF));
        const auto info = http::inner::parse_close_payload(payload.view());
        EXPECT_EQ(info.error, http::inner::ws_frame_error::protocol_error) << "code=" << code;
        EXPECT_FALSE(info.has_status) << "code=" << code;
    }
}

TEST(WebSocketClose, AcceptsPrivateUseAndStandardCodes) {
    const uint16_t valid[] = {1000, 1001, 1002, 1003, 1007, 1008, 1009, 1010, 1011, 1012, 1013, 1014, 3000, 4999};
    for (const uint16_t code: valid) {
        string payload;
        payload.push_back(static_cast<char>((code >> 8) & 0xFF));
        payload.push_back(static_cast<char>(code & 0xFF));
        const auto info = http::inner::parse_close_payload(payload.view());
        EXPECT_EQ(info.error, http::inner::ws_frame_error::none) << "code=" << code;
        EXPECT_TRUE(info.has_status) << "code=" << code;
    }
}

TEST(WebSocketClose, RejectsInvalidReasonUtf8) {
    const string payload("\x03\xE8\xC0\xAF", 4);
    EXPECT_EQ(http::inner::parse_close_payload(payload.view()).error, http::inner::ws_frame_error::invalid_utf8);
}

TEST(WebSocketClose, CannotSendReservedCodes) {
    EXPECT_FALSE(http::inner::is_sendable_close_status(1004));
    EXPECT_FALSE(http::inner::is_sendable_close_status(1005));
    EXPECT_FALSE(http::inner::is_sendable_close_status(1006));
    EXPECT_FALSE(http::inner::is_sendable_close_status(1015));
    EXPECT_TRUE(http::inner::is_sendable_close_status(1000));
    EXPECT_TRUE(http::inner::is_sendable_close_status(1014));
    EXPECT_TRUE(http::inner::is_sendable_close_status(3000));
}

TEST(WebSocketClose, EncodesPayload) {
    const string payload = http::inner::encode_close_payload(websocket_status::normal_closure, "bye");
    ASSERT_EQ(payload.size(), 5u);
    EXPECT_EQ(static_cast<uint8_t>(payload[0]), 0x03u);
    EXPECT_EQ(static_cast<uint8_t>(payload[1]), 0xE8u);
    EXPECT_EQ(payload.tail(2), "bye");
}

TEST(WebSocketMessageAssembler, CompletesSingleTextFrame) {
    http::inner::message_assembler assembler;
    const auto outcome = assembler.push(frame_header(websocket_opcode::text, true), "Hello");
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.opcode, websocket_opcode::text);
    EXPECT_EQ(outcome.data, "Hello");
}

TEST(WebSocketMessageAssembler, CompletesFragmentedText) {
    http::inner::message_assembler assembler;
    auto outcome = assembler.push(frame_header(websocket_opcode::text, false), "Hel");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(outcome.complete);
    EXPECT_TRUE(assembler.in_progress());

    outcome = assembler.push(frame_header(websocket_opcode::continuation, true), "lo");
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.data, "Hello");
    EXPECT_FALSE(assembler.in_progress());
}

TEST(WebSocketMessageAssembler, ValidatesUtf8AcrossFragmentBoundary) {
    http::inner::message_assembler assembler;
    const string first("\xE2\x82", 2);
    const string second("\xAC", 1);
    EXPECT_EQ(assembler.push(frame_header(websocket_opcode::text, false), first).error,
              http::inner::ws_frame_error::none);
    const auto outcome = assembler.push(frame_header(websocket_opcode::continuation, true), second);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.data, string("\xE2\x82\xAC", 3));
}

TEST(WebSocketMessageAssembler, RejectsInvalidUtf8) {
    http::inner::message_assembler assembler;
    const auto outcome = assembler.push(frame_header(websocket_opcode::text, true), string("\xC0\xAF", 2));
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::invalid_utf8);
    EXPECT_FALSE(outcome.complete);
}

TEST(WebSocketMessageAssembler, BinaryMessagesSkipUtf8Validation) {
    http::inner::message_assembler assembler;
    const auto outcome = assembler.push(frame_header(websocket_opcode::binary, true), string("\xFF", 1));
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
}

TEST(WebSocketMessageAssembler, RejectsUnexpectedContinuation) {
    http::inner::message_assembler assembler;
    const auto outcome = assembler.push(frame_header(websocket_opcode::continuation, true), "x");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketMessageAssembler, RejectsDataFrameDuringFragment) {
    http::inner::message_assembler assembler;
    EXPECT_EQ(assembler.push(frame_header(websocket_opcode::text, false), "a").error,
              http::inner::ws_frame_error::none);
    const auto outcome = assembler.push(frame_header(websocket_opcode::text, true), "b");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketMessageAssembler, RejectsOversizedFragmentTotal) {
    http::inner::message_assembler assembler(10_B);
    EXPECT_EQ(assembler.push(frame_header(websocket_opcode::binary, false), "012345").error,
              http::inner::ws_frame_error::none);
    const auto outcome = assembler.push(frame_header(websocket_opcode::continuation, true), "678901");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::message_too_big);
    EXPECT_FALSE(assembler.in_progress());
    EXPECT_EQ(assembler.buffered_size(), 0u);
}

TEST(WebSocketMessageAssembler, RejectsSingleFrameOverLimit) {
    http::inner::message_assembler assembler(4_B);
    const auto outcome = assembler.push(frame_header(websocket_opcode::binary, true), "12345");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::message_too_big);
}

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

TEST(WebSocketMessageAssembler, DecompressesSingleFrameMessage) {
    websocket_deflate compressor(true, 15, true);
    websocket_deflate decompressor(false, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process("compressed hello", true, 0_B, compressed), websocket_deflate::result::ok);

    http::inner::message_assembler assembler;
    assembler.set_decompressor(&decompressor);
    const auto outcome = assembler.push(frame_header(websocket_opcode::text, true, true), compressed);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.data, "compressed hello");
}

TEST(WebSocketMessageAssembler, DecompressesFragmentedMessage) {
    const string message = "fragmented permessage-deflate payload";
    websocket_deflate compressor(true, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process(message.view(), true, 0_B, compressed), websocket_deflate::result::ok);
    ASSERT_GT(compressed.size(), 2u);

    const size_t split = compressed.size() / 2;
    const string first(compressed.data(), split);
    const string second(compressed.data() + split, compressed.size() - split);

    websocket_deflate decompressor(false, 15, true);
    http::inner::message_assembler assembler;
    assembler.set_decompressor(&decompressor);

    auto outcome = assembler.push(frame_header(websocket_opcode::text, false, true), first);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(outcome.complete);
    outcome = assembler.push(frame_header(websocket_opcode::continuation, true, false), second);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.data, message);
}

TEST(WebSocketMessageAssembler, RejectsCompressionBomb) {
    const string bomb = string(1024 * 1024, 'a');
    websocket_deflate compressor(true, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process(bomb.view(), true, 0_B, compressed), websocket_deflate::result::ok);
    ASSERT_LT(compressed.size(), 4096u);

    websocket_deflate decompressor(false, 15, true);
    http::inner::message_assembler assembler(4_KB);
    assembler.set_decompressor(&decompressor);
    const auto outcome = assembler.push(frame_header(websocket_opcode::text, true, true), compressed);
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::message_too_big);
    EXPECT_FALSE(outcome.complete);
}

#endif // NEFORCE_SUPPORT_ZLIB
