#ifndef NEFORCE_TESTS_HELPER_ICMP_HELPERS_HPP__
#define NEFORCE_TESTS_HELPER_ICMP_HELPERS_HPP__
#ifdef NEFORCE_PLATFORM_POSIX
#    include <NeForce/core/atomic/atomic.hpp>
#    include <NeForce/core/functional/function.hpp>
#    include <NeForce/core/thread/thread.hpp>
#    include <NeForce/network/icmp/icmp_socket.hpp>
#    include <NeForce/network/udp_socket.hpp>
#    include <helper/network_helpers.hpp>
namespace neforce::test {
    class icmp_udp_channel {
    public:
        icmp_udp_channel() {
            client_.open();
            client_.bind(ip_address::loopback(ports::undef, ip_family::inet4));
            peer_.open();
            peer_.bind(ip_address::loopback(ports::undef, ip_family::inet4));
            client_endpoint_ = *client_.local_endpoint();
            peer_endpoint_ = *peer_.local_endpoint();
            peer_.set_receive_timeout(milliseconds(20));
        }

        ~icmp_udp_channel() { stop(); }

        icmp_udp_channel(const icmp_udp_channel&) = delete;
        icmp_udp_channel& operator=(const icmp_udp_channel&) = delete;

        NEFORCE_NODISCARD ip_address target() const noexcept { return peer_endpoint_; }

        NEFORCE_NODISCARD ip_address client_endpoint() const noexcept { return client_endpoint_; }

        NEFORCE_NODISCARD icmp::icmp_socket make_socket() { return icmp::icmp_socket(client_.release()); }

        void send_packet(const byte_vector& packet) {
            peer_.send_to(memory_view<const char>(reinterpret_cast<const char*>(packet.data()), packet.size()),
                          client_endpoint_);
        }

        void start(function<void(const icmp::icmp_message&)> handler) {
            stop();
            stop_flag_.store(false, memory_order_relaxed);
            worker_ = thread([this, handler = _NEFORCE move(handler)]() mutable {
                byte_vector buffer(65536);
                while (!stop_flag_.load(memory_order_relaxed)) {
                    try {
                        auto received = peer_.receive_from(
                                memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                        if (received.first <= 0) {
                            continue;
                        }
                        const auto request = icmp::icmp_message::parse(memory_view<const byte_t>(
                                reinterpret_cast<const byte_t*>(buffer.data()), static_cast<size_t>(received.first)));
                        handler(request);
                    } catch (...) {
                    }
                }
            });
        }

        void stop() noexcept {
            stop_flag_.store(true, memory_order_relaxed);
            if (worker_.joinable()) {
                try {
                    worker_.join();
                } catch (...) {
                }
            }
        }

    private:
        udp_socket client_;
        udp_socket peer_;
        ip_address client_endpoint_;
        ip_address peer_endpoint_;
        atomic<bool> stop_flag_{false};
        thread worker_;
    };

    inline icmp::icmp_socket make_unbound_icmp_socket() {
        udp_socket socket;
        socket.open();
        return icmp::icmp_socket(socket.release());
    }

    inline byte_vector make_echo_reply_packet(const icmp::icmp_message& request, const uint8_t source_last = 1,
                                              const uint16_t identifier_delta = 0, const uint16_t sequence_delta = 0) {
        const auto echo = request.echo();
        if (!echo.has_value()) {
            return {};
        }
        const auto data = memory_view<const byte_t>(echo->data.data(), echo->data.size());
        const auto reply =
                icmp::icmp_message::make_echo_reply(static_cast<uint16_t>(echo->identifier + identifier_delta),
                                                    static_cast<uint16_t>(echo->sequence + sequence_delta), data);
        return ipv4_packet(reply, 0, source_last, 1);
    }

    inline byte_vector make_time_exceeded_packet(const icmp::icmp_message& request, const uint8_t code,
                                                 const uint8_t source_last = 2) {
        const auto original = ipv4_packet(request);
        const auto message = icmp::icmp_message::make_time_exceeded(
                code, memory_view<const byte_t>(original.data(), original.size()));
        return ipv4_packet(message, 0, source_last, 1);
    }

    inline byte_vector make_destination_unreachable_packet(const icmp::icmp_message& request, const uint8_t code,
                                                           const uint8_t source_last = 2) {
        const auto original = ipv4_packet(request);
        const auto message = icmp::icmp_message::make_destination_unreachable(
                code, memory_view<const byte_t>(original.data(), original.size()));
        return ipv4_packet(message, 0, source_last, 1);
    }

    inline byte_vector make_parameter_problem_packet(const icmp::icmp_message& request, const uint8_t code,
                                                     const uint8_t pointer, const uint8_t source_last = 2) {
        const auto original = ipv4_packet(request);
        const auto message = icmp::icmp_message::make_parameter_problem(
                code, pointer, memory_view<const byte_t>(original.data(), original.size()));
        return ipv4_packet(message, 0, source_last, 1);
    }
} // namespace neforce::test
#endif
#endif
