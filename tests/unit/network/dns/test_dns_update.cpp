#include <NeForce/network/dns/dns_update.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    bool read_framed_message(tcp_socket& client, byte_vector& message) {
        byte_t prefix[2]{0, 0};
        size_t got = 0;
        while (got < 2) {
            const auto n = client.receive(memory_view<char>(reinterpret_cast<char*>(prefix + got), 2 - got));
            if (n <= 0) {
                return false;
            }
            got += static_cast<size_t>(n);
        }
        const uint16_t length = static_cast<uint16_t>((static_cast<uint16_t>(prefix[0]) << 8) | prefix[1]);
        message.resize(length);
        got = 0;
        while (got < length) {
            const auto n =
                    client.receive(memory_view<char>(reinterpret_cast<char*>(message.data() + got), length - got));
            if (n <= 0) {
                return false;
            }
            got += static_cast<size_t>(n);
        }
        return true;
    }

    void send_framed_message(tcp_socket& client, const byte_vector& message) {
        const byte_t prefix[2]{static_cast<byte_t>((message.size() >> 8) & 0xFF),
                               static_cast<byte_t>(message.size() & 0xFF)};
        client.send_all(memory_view<const char>(reinterpret_cast<const char*>(prefix), 2));
        if (!message.empty()) {
            client.send_all(memory_view<const char>(reinterpret_cast<const char*>(message.data()), message.size()));
        }
    }
} // namespace


TEST(DnsUpdate, BuildsRfc2136Sections) {
    dns_update update("example.com");
    update.require_rrset("www.example.com", dns_record::A);
    update.require_absent("old.example.com", dns_record::A);
    update.require_name("www.example.com");
    update.require_name_absent("gone.example.com");
    update.add(dns_record("www.example.com", dns_record::A, dns_class::internet, 300, "192.0.2.10"));
    update.remove(dns_record("www.example.com", dns_record::A, dns_class::internet, 0, "192.0.2.9"));
    update.remove_rrset("old.example.com", dns_record::AAAA);
    update.remove_name("purge.example.com");

    const auto message = update.build();
    EXPECT_EQ(message.opcode, dns_opcode::update);
    ASSERT_EQ(message.questions.size(), 1U);
    EXPECT_EQ(message.questions[0].name, "example.com");
    EXPECT_EQ(message.questions[0].type, dns_record::SOA);
    ASSERT_EQ(message.authorities.size(), 4U);
    EXPECT_EQ(message.authorities[0].class_type, dns_class::any);
    EXPECT_EQ(message.authorities[1].class_type, dns_class::none);
    EXPECT_EQ(message.authorities[2].class_type, dns_class::any);
    EXPECT_EQ(message.authorities[3].class_type, dns_class::none);
    ASSERT_EQ(message.additionals.size(), 4U);
    EXPECT_EQ(message.additionals[0].class_type, dns_class::internet);
    EXPECT_EQ(message.additionals[1].class_type, dns_class::none);
    EXPECT_EQ(message.additionals[2].class_type, dns_class::any);
    EXPECT_EQ(message.additionals[2].effective_type(), static_cast<uint16_t>(dns_record::AAAA));
    EXPECT_EQ(message.additionals[3].effective_type(), static_cast<uint16_t>(dns_record::ANY));
}

TEST(DnsUpdate, SendsUdpUpdateAndValidatesResponse) {
    udp_socket server;
    server.open();
    const auto bind = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind);
    server.bind(*bind);
    const auto endpoint = server.local_endpoint();
    ASSERT_TRUE(endpoint);
    server.set_receive_timeout(milliseconds(3000));

    dns_message received;
    thread worker([&]() {
        byte_vector request(65535);
        const auto peer =
                server.receive_from(memory_view<char>(reinterpret_cast<char*>(request.data()), request.size()));
        if (peer.first <= 0) {
            return;
        }
        request.resize(static_cast<size_t>(peer.first));
        received = dns_message::parse(request);
        dns_message response;
        response.id = received.id;
        response.qr = true;
        response.opcode = dns_opcode::update;
        response.questions = received.questions;
        const auto wire = response.serialize();
        server.send_to(memory_view<const char>(reinterpret_cast<const char*>(wire.data()), wire.size()), peer.second);
    });

    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(2000);
    dns_update_client client(cfg);
    dns_update update("example.com");
    update.add(dns_record("host.example.com", dns_record::A, dns_class::internet, 60, "192.0.2.44"));
    const auto result = client.send(update);
    EXPECT_TRUE(result.success);
    worker.join();
    EXPECT_EQ(received.opcode, dns_opcode::update);
    ASSERT_EQ(received.additionals.size(), 1U);
    EXPECT_EQ(received.additionals[0].class_type, dns_class::internet);
}

TEST(DnsUpdate, SendsTcpUpdate) {
    tcp_acceptor acceptor;
    const auto bind = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind);
    acceptor.open(*bind, 4);
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint);

    atomic<bool> parsed{false};
    thread worker([&]() {
        try {
            auto client = acceptor.accept();
            byte_t length_bytes[2]{0, 0};
            size_t got = 0;
            while (got < 2) {
                const auto n = client.receive(memory_view<char>(reinterpret_cast<char*>(length_bytes + got), 2 - got));
                if (n <= 0) {
                    return;
                }
                got += static_cast<size_t>(n);
            }
            const uint16_t length = endian::network_to_host(*reinterpret_cast<uint16_t*>(length_bytes));
            byte_vector request(length);
            got = 0;
            while (got < length) {
                const auto n =
                        client.receive(memory_view<char>(reinterpret_cast<char*>(request.data() + got), length - got));
                if (n <= 0) {
                    return;
                }
                got += static_cast<size_t>(n);
            }
            const auto received = dns_message::parse(request);
            parsed = received.opcode == dns_opcode::update && !received.additionals.empty();
            dns_message response;
            response.id = received.id;
            response.qr = true;
            response.opcode = dns_opcode::update;
            response.questions = received.questions;
            const auto wire = response.serialize();
            const uint16_t encoded_length = endian::host_to_network(static_cast<uint16_t>(wire.size()));
            client.send_all(memory_view<const char>(reinterpret_cast<const char*>(&encoded_length), 2));
            client.send_all(memory_view<const char>(reinterpret_cast<const char*>(wire.data()), wire.size()));
            client.close();
        } catch (...) {
            parsed = false;
        }
    });

    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(2000);
    cfg.use_tcp = true;
    dns_update_client client(cfg);
    dns_update update("example.com");
    update.add(dns_record("host.example.com", dns_record::A, dns_class::internet, 60, "192.0.2.45"));
    const auto result = client.send(update);
    EXPECT_TRUE(result.success);
    worker.join();
    EXPECT_TRUE(parsed.load());
}

TEST(DnsUpdate, NotifyEncodesOpcodeAndSoa) {
    udp_socket server;
    server.open();
    const auto bind = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind);
    server.bind(*bind);
    const auto endpoint = server.local_endpoint();
    ASSERT_TRUE(endpoint);
    server.set_receive_timeout(milliseconds(3000));

    dns_message received;
    thread worker([&]() {
        byte_vector request(65535);
        const auto peer =
                server.receive_from(memory_view<char>(reinterpret_cast<char*>(request.data()), request.size()));
        if (peer.first <= 0) {
            return;
        }
        request.resize(static_cast<size_t>(peer.first));
        received = dns_message::parse(request);
        dns_message response;
        response.id = received.id;
        response.qr = true;
        response.opcode = dns_opcode::notify;
        response.questions = received.questions;
        const auto wire = response.serialize();
        server.send_to(memory_view<const char>(reinterpret_cast<const char*>(wire.data()), wire.size()), peer.second);
    });

    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(2000);
    dns_update_client client(cfg);
    const auto result = client.notify("example.com", 42);
    EXPECT_TRUE(result.success);
    worker.join();
    EXPECT_EQ(received.opcode, dns_opcode::notify);
    ASSERT_EQ(received.questions.size(), 1U);
    EXPECT_EQ(received.questions[0].type, dns_record::SOA);
    ASSERT_EQ(received.answers.size(), 1U);
    EXPECT_EQ(received.answers[0].type, dns_record::SOA);
}

TEST(DnsUpdate, ValidatesClientConfigurationAndRequireRecord) {
    dns_update_client::config empty;
    empty.server = "";
    EXPECT_THROW(dns_update_client client(empty), dns_exception);
    dns_update_client::config zero;
    zero.timeout = milliseconds(0);
    EXPECT_THROW(dns_update_client client(zero), dns_exception);
    dns_update_client::config negative;
    negative.timeout = milliseconds(-1);
    EXPECT_THROW(dns_update_client client(negative), dns_exception);

    dns_update update("example.com", dns_class::chaos, 7);
    update.require_record(dns_record("www.example.com", dns_record::A, dns_class::any, 99, "192.0.2.5"));
    const auto message = update.build();
    ASSERT_EQ(message.authorities.size(), 1u);
    EXPECT_EQ(message.authorities[0].class_type, dns_class::internet);
    EXPECT_EQ(message.authorities[0].ttl.count(), 0);
    EXPECT_EQ(message.id, 7);
    EXPECT_EQ(message.questions[0].qclass, dns_class::chaos);

    dns_update_client::config cfg;
    cfg.server = "not-an-ip";
    cfg.timeout = milliseconds(200);
    dns_update_client client(cfg);
    EXPECT_THROW(static_cast<void>(client.send(update)), dns_exception);
}

TEST(DnsUpdate, RejectsNonResponseOpcodeAndClosedTcp) {
    udp_socket server;
    server.open();
    const auto bind = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind);
    server.bind(*bind);
    const auto endpoint = server.local_endpoint();
    ASSERT_TRUE(endpoint);
    server.set_receive_timeout(milliseconds(2000));

    thread worker([&]() {
        byte_vector request(65535);
        const auto peer =
                server.receive_from(memory_view<char>(reinterpret_cast<char*>(request.data()), request.size()));
        if (peer.first <= 0) {
            return;
        }
        request.resize(static_cast<size_t>(peer.first));
        const auto received = dns_message::parse(request);
        dns_message response;
        response.id = received.id;
        response.qr = false;
        response.opcode = dns_opcode::update;
        const auto wire = response.serialize();
        server.send_to(memory_view<const char>(reinterpret_cast<const char*>(wire.data()), wire.size()), peer.second);
    });
    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(1000);
    dns_update_client client(cfg);
    dns_update update("example.com");
    EXPECT_THROW(static_cast<void>(client.send(update)), dns_exception);
    worker.join();

    tcp_acceptor acceptor;
    const auto listen = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(listen);
    acceptor.open(*listen, 4);
    const auto tcp_endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(tcp_endpoint);
    acceptor.set_nonblocking(true);
    thread closer([&]() {
        const auto deadline = steady_clock::now() + seconds(2);
        while (steady_clock::now() < deadline) {
            try {
                auto peer = acceptor.accept_nonblock();
                if (!peer) {
                    this_thread::sleep_for(milliseconds(5));
                    continue;
                }
                this_thread::sleep_for(milliseconds(20));
                peer->close();
                return;
            } catch (...) {
                return;
            }
        }
    });
    cfg.use_tcp = true;
    cfg.port = tcp_endpoint->port();
    dns_update_client tcp_client(cfg);
    EXPECT_THROW(static_cast<void>(tcp_client.send(update)), dns_exception);
    closer.join();

    acceptor.close();
    cfg.port = tcp_endpoint->port();
    dns_update_client refused(cfg);
    EXPECT_THROW(static_cast<void>(refused.notify("example.com")), dns_exception);
}

TEST(DnsUpdate, NotifyWithoutSerialOmitsSoa) {
    udp_socket server;
    server.open();
    server.bind(*ip_address::parse("127.0.0.1", ports(0)));
    const auto endpoint = server.local_endpoint();
    ASSERT_TRUE(endpoint);
    server.set_receive_timeout(milliseconds(2000));
    dns_message received;
    thread worker([&]() {
        byte_vector request(65535);
        const auto peer =
                server.receive_from(memory_view<char>(reinterpret_cast<char*>(request.data()), request.size()));
        if (peer.first <= 0) {
            return;
        }
        request.resize(static_cast<size_t>(peer.first));
        received = dns_message::parse(request);
        dns_message response;
        response.id = received.id;
        response.qr = true;
        response.opcode = dns_opcode::notify;
        response.questions = received.questions;
        const auto wire = response.serialize();
        server.send_to(memory_view<const char>(reinterpret_cast<const char*>(wire.data()), wire.size()), peer.second);
    });
    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(1000);
    dns_update_client client(cfg);
    const auto result = client.notify("example.com", 0);
    worker.join();
    EXPECT_TRUE(result.success);
    EXPECT_EQ(received.opcode, dns_opcode::notify);
    EXPECT_TRUE(received.answers.empty());
}

TEST(DnsUpdate, TcpUpdateThrowsWhenConnectionClosesBeforeLength) {
    tcp_acceptor acceptor;
    const auto bind = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind);
    acceptor.open(*bind, 4);
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint);
    thread worker([&]() {
        try {
            auto tcp_client = acceptor.accept();
            byte_vector request;
            if (read_framed_message(tcp_client, request)) {
                tcp_client.close();
            }
        } catch (...) {
        }
    });
    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(1000);
    cfg.use_tcp = true;
    dns_update_client client(cfg);
    dns_update update("example.com");
    string error;
    try {
        static_cast<void>(client.send(update));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    worker.join();
    acceptor.close();
    EXPECT_NE(error.find("DNS UPDATE TCP connection closed"), string::npos) << error.data();
}

TEST(DnsUpdate, TcpUpdateThrowsWhenConnectionClosesInsideResponse) {
    tcp_acceptor acceptor;
    const auto bind = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind);
    acceptor.open(*bind, 4);
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint);
    thread worker([&]() {
        try {
            auto tcp_client = acceptor.accept();
            byte_vector request;
            if (!read_framed_message(tcp_client, request)) {
                tcp_client.close();
                return;
            }
            const byte_t prefix[2]{0, 12};
            tcp_client.send_all(memory_view<const char>(reinterpret_cast<const char*>(prefix), 2));
            tcp_client.close();
        } catch (...) {
        }
    });
    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(1000);
    cfg.use_tcp = true;
    dns_update_client client(cfg);
    dns_update update("example.com");
    string error;
    try {
        static_cast<void>(client.send(update));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    worker.join();
    acceptor.close();
    EXPECT_NE(error.find("DNS UPDATE TCP connection closed"), string::npos) << error.data();
}

TEST(DnsUpdate, TcpUpdateTimesOutWhileReadingResponse) {
    tcp_acceptor acceptor;
    const auto bind = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind);
    acceptor.open(*bind, 4);
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint);
    thread worker([&]() {
        try {
            auto tcp_client = acceptor.accept();
            byte_vector request;
            if (!read_framed_message(tcp_client, request)) {
                tcp_client.close();
                return;
            }
            this_thread::sleep_for(milliseconds(1300));
            const byte_t first = 0;
            tcp_client.send_all(memory_view<const char>(reinterpret_cast<const char*>(&first), 1));
            this_thread::sleep_for(milliseconds(1400));
            const byte_t second = 12;
            tcp_client.send_all(memory_view<const char>(reinterpret_cast<const char*>(&second), 1));
            tcp_client.close();
        } catch (...) {
        }
    });
    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(2500);
    cfg.use_tcp = true;
    dns_update_client client(cfg);
    dns_update update("example.com");
    string error;
    try {
        static_cast<void>(client.send(update));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    worker.join();
    acceptor.close();
    EXPECT_NE(error.find("DNS UPDATE TCP response read timed out"), string::npos) << error.data();
}

TEST(DnsUpdate, UdpUpdateTimesOutWithoutResponse) {
    udp_socket server;
    server.open();
    const auto bind = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind);
    server.bind(*bind);
    const auto endpoint = server.local_endpoint();
    ASSERT_TRUE(endpoint);
    server.set_receive_timeout(milliseconds(2000));
    thread worker([&]() {
        byte_vector request(65535);
        server.receive_from(memory_view<char>(reinterpret_cast<char*>(request.data()), request.size()));
    });
    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(200);
    dns_update_client client(cfg);
    dns_update update("example.com");
    string error;
    try {
        static_cast<void>(client.send(update));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    worker.join();
    EXPECT_NE(error.find("DNS UPDATE UDP response timed out"), string::npos) << error.data();
}

TEST(DnsUpdate, UdpTruncatedResponseFallsBackToTcp) {
    tcp_acceptor acceptor;
    const auto listen = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(listen);
    acceptor.open(*listen, 4);
    const auto tcp_endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(tcp_endpoint);

    udp_socket udp;
    udp.open();
    udp.set_reuse_address(true);
    const auto bind = ip_address::parse("127.0.0.1", tcp_endpoint->port());
    ASSERT_TRUE(bind);
    udp.bind(*bind);
    const auto udp_endpoint = udp.local_endpoint();
    ASSERT_TRUE(udp_endpoint);
    udp.set_receive_timeout(milliseconds(3000));

    atomic<bool> used_tcp{false};
    thread worker([&]() {
        try {
            byte_vector request(65535);
            const auto peer =
                    udp.receive_from(memory_view<char>(reinterpret_cast<char*>(request.data()), request.size()));
            if (peer.first > 0) {
                request.resize(static_cast<size_t>(peer.first));
                const auto received = dns_message::parse(request);
                dns_message response;
                response.id = received.id;
                response.qr = true;
                response.opcode = dns_opcode::update;
                response.tc = true;
                response.questions = received.questions;
                const auto wire = response.serialize();
                udp.send_to(memory_view<const char>(reinterpret_cast<const char*>(wire.data()), wire.size()),
                            peer.second);
            }
            auto tcp_client = acceptor.accept();
            byte_vector tcp_request;
            if (!read_framed_message(tcp_client, tcp_request)) {
                tcp_client.close();
                return;
            }
            const auto received = dns_message::parse(tcp_request);
            used_tcp.store(received.opcode == dns_opcode::update);
            dns_message response;
            response.id = received.id;
            response.qr = true;
            response.opcode = dns_opcode::update;
            response.questions = received.questions;
            const auto wire = response.serialize();
            send_framed_message(tcp_client, wire);
            tcp_client.close();
        } catch (...) {
        }
    });

    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = udp_endpoint->port();
    cfg.timeout = milliseconds(2000);
    dns_update_client client(cfg);
    dns_update update("example.com");
    update.add(dns_record("host.example.com", dns_record::A, dns_class::internet, 60, "192.0.2.46"));
    const auto result = client.send(update);
    worker.join();
    acceptor.close();
    EXPECT_TRUE(result.success);
    EXPECT_TRUE(used_tcp.load());
}

TEST(DnsUpdate, RejectsResponseWithDifferentOpcode) {
    udp_socket server;
    server.open();
    const auto bind = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind);
    server.bind(*bind);
    const auto endpoint = server.local_endpoint();
    ASSERT_TRUE(endpoint);
    server.set_receive_timeout(milliseconds(2000));
    thread worker([&]() {
        byte_vector request(65535);
        const auto peer =
                server.receive_from(memory_view<char>(reinterpret_cast<char*>(request.data()), request.size()));
        if (peer.first <= 0) {
            return;
        }
        request.resize(static_cast<size_t>(peer.first));
        const auto received = dns_message::parse(request);
        dns_message response;
        response.id = received.id;
        response.qr = true;
        response.opcode = dns_opcode::notify;
        response.questions = received.questions;
        const auto wire = response.serialize();
        server.send_to(memory_view<const char>(reinterpret_cast<const char*>(wire.data()), wire.size()), peer.second);
    });
    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(1000);
    dns_update_client client(cfg);
    dns_update update("example.com");
    string error;
    try {
        static_cast<void>(client.send(update));
    } catch (const dns_exception& e) {
        error = e.what();
    }
    worker.join();
    EXPECT_NE(error.find("DNS UPDATE response opcode mismatch"), string::npos) << error.data();
}

TEST(DnsUpdate, SendsTcpUpdateOverIpv6) {
    tcp_acceptor acceptor;
    const auto bind = ip_address::parse("::1", ports(0));
    if (!bind) {
        GTEST_SKIP() << "IPv6 loopback is not available";
    }
    try {
        acceptor.open(*bind, 4);
    } catch (const exception&) {
        GTEST_SKIP() << "IPv6 loopback is not available";
    }
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint);
    thread worker([&]() {
        try {
            auto tcp_client = acceptor.accept();
            byte_vector request;
            if (!read_framed_message(tcp_client, request)) {
                tcp_client.close();
                return;
            }
            const auto received = dns_message::parse(request);
            dns_message response;
            response.id = received.id;
            response.qr = true;
            response.opcode = dns_opcode::update;
            response.questions = received.questions;
            send_framed_message(tcp_client, response.serialize());
            tcp_client.close();
        } catch (...) {
        }
    });
    dns_update_client::config cfg;
    cfg.server = "::1";
    cfg.port = endpoint->port();
    cfg.timeout = milliseconds(2000);
    cfg.use_tcp = true;
    dns_update_client client(cfg);
    dns_update update("example.com");
    const auto result = client.send(update);
    worker.join();
    acceptor.close();
    EXPECT_TRUE(result.success);
}
