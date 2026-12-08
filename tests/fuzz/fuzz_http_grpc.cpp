#include <cstdint>
#include <NeForce/network/http/grpc/grpc.hpp>

NEFORCE_C_API int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size) {
    if (size > 1u << 20) {
        return 0;
    }

    using namespace neforce;
    using namespace neforce::http;

    try {
        grpc_framer framer;
        framer.max_receive_size = 1_MB;

        vector<grpc_message> messages;
        const int decoded = framer.decode(data, size, messages);
        if (decoded <= 0) {
            return 0;
        }

        vector<grpc_message> copies;
        copies.reserve(messages.size());
        for (const auto& message: messages) {
            copies.push_back(grpc_message{message.payload, message.compressed});
        }

        const auto encoded = grpc_framer::encode_messages(copies);
        vector<grpc_message> round_trip;
        (void) framer.decode(encoded.data(), encoded.size(), round_trip);
    } catch (...) {
    }

    return 0;
}
