#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/memory/memory_view.hpp>
#include <NeForce/core/string/format.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <gtest/gtest.h>
#include "../helper/async.hpp"
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <ws2tcpip.h>
#else
#    include <arpa/inet.h>
#endif
using namespace neforce;
using namespace neforce::dns;

namespace {
    void put_u16(byte_vector& out, const uint16_t value) {
        const uint16_t encoded = endian::host_to_network(value);
        out.insert(out.end(), reinterpret_cast<const byte_t*>(&encoded), reinterpret_cast<const byte_t*>(&encoded) + 2);
    }

    void put_u32(byte_vector& out, const uint32_t value) {
        const uint32_t encoded = endian::host_to_network(value);
        out.insert(out.end(), reinterpret_cast<const byte_t*>(&encoded), reinterpret_cast<const byte_t*>(&encoded) + 4);
    }

    uint16_t read_u16(const byte_vector& data, const size_t offset) {
        return static_cast<uint16_t>((static_cast<uint16_t>(data[offset]) << 8) | data[offset + 1]);
    }

    byte_vector encode_name(const string_view name) {
        byte_vector encoded;
        string value(name);
        while (!value.empty() && value.back() == '.') {
            value.pop_back();
        }
        if (value.empty()) {
            encoded.push_back(0);
            return encoded;
        }
        size_t start = 0;
        while (start < value.size()) {
            const size_t dot = value.find('.', start);
            const size_t end = dot == string::npos ? value.size() : dot;
            encoded.push_back(static_cast<byte_t>(end - start));
            encoded.insert(encoded.end(), value.begin() + static_cast<ptrdiff_t>(start),
                           value.begin() + static_cast<ptrdiff_t>(end));
            if (dot == string::npos) {
                break;
            }
            start = dot + 1;
        }
        encoded.push_back(0);
        return encoded;
    }

    size_t question_end(const byte_vector& query) {
        size_t offset = 12;
        while (offset < query.size() && query[offset] != 0) {
            offset += static_cast<size_t>(query[offset]) + 1;
        }
        return offset + 1 + 4;
    }

    string question_name(const byte_vector& query) {
        string name;
        size_t offset = 12;
        while (offset < query.size() && query[offset] != 0) {
            const size_t length = query[offset];
            if (!name.empty()) {
                name += '.';
            }
            name.append(reinterpret_cast<const char*>(&query[offset + 1]), length);
            offset += length + 1;
        }
        for (char& c: name) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return name;
    }

    uint16_t question_type(const byte_vector& query) { return read_u16(query, question_end(query) - 4); }

    void add_record(byte_vector& message, const string_view owner, const uint16_t type, const uint32_t ttl,
                    const byte_vector& rdata) {
        const auto encoded = encode_name(owner);
        message.insert(message.end(), encoded.begin(), encoded.end());
        put_u16(message, type);
        put_u16(message, 1);
        put_u32(message, ttl);
        put_u16(message, static_cast<uint16_t>(rdata.size()));
        message.insert(message.end(), rdata.begin(), rdata.end());
    }

    byte_vector make_header(const byte_vector& query, const uint16_t flags, const uint16_t ancount,
                            const uint16_t nscount, const uint16_t arcount) {
        byte_vector message;
        put_u16(message, read_u16(query, 0));
        put_u16(message, static_cast<uint16_t>(flags | (read_u16(query, 2) & 0x0100)));
        put_u16(message, 1);
        put_u16(message, ancount);
        put_u16(message, nscount);
        put_u16(message, arcount);
        const size_t end = question_end(query);
        message.insert(message.end(), query.begin() + 12, query.begin() + static_cast<ptrdiff_t>(end));
        return message;
    }

    byte_vector ipv4_rdata(const string_view address) {
        byte_vector rdata(4);
        static_cast<void>(::inet_pton(AF_INET, string(address).data(), rdata.data()));
        return rdata;
    }

    byte_vector make_referral(const byte_vector& query, const string_view zone, const string_view ns,
                              const string_view glue) {
        const bool with_glue = !glue.empty();
        auto message = make_header(query, 0x8000, 0, 1, with_glue ? 1 : 0);
        add_record(message, zone, 2, 60, encode_name(ns));
        if (with_glue) {
            add_record(message, ns, 1, 60, ipv4_rdata(glue));
        }
        return message;
    }

    byte_vector make_answer(const byte_vector& query, const string_view owner, const string_view address) {
        auto message = make_header(query, 0x8400, 1, 0, 0);
        add_record(message, owner, 1, 60, ipv4_rdata(address));
        return message;
    }

    byte_vector make_cname(const byte_vector& query, const string_view owner, const string_view target) {
        auto message = make_header(query, 0x8400, 1, 0, 0);
        add_record(message, owner, 5, 60, encode_name(target));
        return message;
    }

    byte_vector make_nxdomain(const byte_vector& query) { return make_header(query, 0x8003, 0, 0, 0); }

    byte_vector make_servfail(const byte_vector& query) { return make_header(query, 0x8002, 0, 0, 0); }

    uint16_t pick_port() {
        static atomic<uint16_t> next_port{55200};
        for (int attempt = 0; attempt < 80; ++attempt) {
            const uint16_t port = next_port.fetch_add(1);
            try {
                udp_socket socket;
                socket.open();
                socket.bind(*ip_address::parse("127.0.0.1", ports{port}));
                socket.close();
                return port;
            } catch (...) {
                // NOLINTNEXTLINE(bugprone-empty-catch)
            }
        }
        return 0;
    }
} // namespace

class DnsRecursiveTest : public ::testing::Test {
protected:
    void SetUp() override {
        port_ = pick_port();
        ASSERT_NE(port_, 0);
        deadline_ = steady_clock::now() + seconds(15);
    }

    void TearDown() override {
        stop_.store(true);
        for (auto& worker: workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
    }

    void serve(const string& ip, function<byte_vector(const byte_vector&)> handler) {
        udp_socket socket;
        socket.open();
        socket.bind(*ip_address::parse(ip, ports{port_}));
        socket.set_nonblocking(true);
        workers_.emplace_back([this, sock = neforce::move(socket), handler = neforce::move(handler)]() mutable {
            byte_vector buffer(65535);
            while (!stop_.load() && steady_clock::now() < deadline_) {
                try {
                    const auto received =
                            sock.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                    if (received.first <= 0) {
                        this_thread::sleep_for(milliseconds(2));
                        continue;
                    }
                    byte_vector query(buffer.begin(), buffer.begin() + received.first);
                    auto response = handler(query);
                    if (!response.empty()) {
                        sock.send_to(memory_view<const char>(reinterpret_cast<const char*>(response.data()),
                                                             response.size()),
                                     received.second);
                    }
                } catch (...) {
                    this_thread::sleep_for(milliseconds(2));
                }
            }
            sock.close();
        });
    }

    dns_resolver::config config() const {
        dns_resolver::config cfg{};
        cfg.iterative = true;
        cfg.root_servers = {"127.0.0.1"};
        cfg.port = ports{port_};
        cfg.timeout = milliseconds(600);
        cfg.use_hosts = false;
        return cfg;
    }

    uint16_t port_{0};
    atomic<bool> stop_{false};
    steady_clock::time_point deadline_{};
    vector<thread> workers_;
};

TEST_F(DnsRecursiveTest, FollowsReferralsWithGlue) {
    serve("127.0.0.1", [](const byte_vector& query) {
        if ((read_u16(query, 2) & 0x0100) != 0) {
            return make_servfail(query);
        }
        return make_referral(query, "test", "ns.test", "127.0.0.2");
    });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) {
        if (question_name(query) == "www.example.test" && question_type(query) == 1) {
            return make_answer(query, "www.example.test", "10.1.2.3");
        }
        return make_nxdomain(query);
    });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "10.1.2.3");
}

TEST_F(DnsRecursiveTest, FollowsCnameAndKeepsChain) {
    atomic<int> root_queries{0};
    serve("127.0.0.1", [&root_queries](const byte_vector& query) {
        ++root_queries;
        return make_referral(query, "test", "ns.test", "127.0.0.2");
    });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) {
        if (question_name(query) == "alias.example.test") {
            return make_cname(query, "alias.example.test", "www.example.test");
        }
        if (question_name(query) == "www.example.test") {
            return make_answer(query, "www.example.test", "10.9.8.7");
        }
        return make_nxdomain(query);
    });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("alias.example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 2U);
    EXPECT_EQ(result.answers[0].type, dns_record::CNAME);
    EXPECT_EQ(result.answers[0].data, "www.example.test");
    EXPECT_EQ(result.answers[1].type, dns_record::A);
    EXPECT_EQ(result.answers[1].data, "10.9.8.7");
    EXPECT_GE(root_queries.load(), 2);
}

TEST_F(DnsRecursiveTest, ResolvesNameserverWithoutGlue) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", "127.0.0.2"); });
    serve("127.0.0.2", [](const byte_vector& query) {
        const string name = question_name(query);
        if (name == "www.example.test") {
            return make_referral(query, "example.test", "ns.other.test", "");
        }
        if (name == "ns.other.test") {
            return make_referral(query, "other.test", "ns.other.test", "127.0.0.4");
        }
        return make_nxdomain(query);
    });
    serve("127.0.0.4", [](const byte_vector& query) {
        if (question_name(query) == "ns.other.test" && question_type(query) == 1) {
            return make_answer(query, "ns.other.test", "127.0.0.3");
        }
        return make_nxdomain(query);
    });
    serve("127.0.0.3", [](const byte_vector& query) {
        if (question_name(query) == "www.example.test") {
            return make_answer(query, "www.example.test", "10.4.5.6");
        }
        return make_nxdomain(query);
    });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "10.4.5.6");
}

TEST_F(DnsRecursiveTest, PropagatesNxdomain) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", "127.0.0.2"); });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) { return make_nxdomain(query); });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto result = resolver.query("missing.example.test", dns_record::A);

    EXPECT_FALSE(result.is_success());
    EXPECT_EQ(result.response_code, dns_response::name_error);
}

TEST_F(DnsRecursiveTest, UsesConfiguredRootServerOnly) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", "127.0.0.2"); });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) { return make_answer(query, "www.example.test", "10.7.7.7"); });

    reactor ioc;
    auto cfg = config();
    cfg.server = "192.0.2.1";
    cfg.servers = {"192.0.2.2"};
    dns_resolver resolver(cfg, ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_EQ(result.answers.size(), 1U);
    EXPECT_EQ(result.answers[0].data, "10.7.7.7");
}

TEST_F(DnsRecursiveTest, QnameMinimizationQueriesSuffixes) {
    atomic<bool> root_ok{false};
    atomic<bool> tld_ok{false};
    atomic<bool> auth_ok{false};

    serve("127.0.0.1", [&root_ok](const byte_vector& query) {
        root_ok = question_name(query) == "test" && question_type(query) == 2;
        return make_referral(query, "test", "ns.test", "127.0.0.2");
    });
    serve("127.0.0.2", [&tld_ok](const byte_vector& query) {
        tld_ok = question_name(query) == "example.test" && question_type(query) == 2;
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [&auth_ok](const byte_vector& query) {
        auth_ok = question_name(query) == "www.example.test" && question_type(query) == 1;
        return make_answer(query, "www.example.test", "10.2.3.4");
    });

    reactor ioc;
    auto cfg = config();
    cfg.qname_minimization = true;
    dns_resolver resolver(cfg, ioc);
    const auto result = resolver.query("www.example.test", dns_record::A);

    ASSERT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "10.2.3.4");
    EXPECT_TRUE(root_ok.load());
    EXPECT_TRUE(tld_ok.load());
    EXPECT_TRUE(auth_ok.load());
}

TEST_F(DnsRecursiveTest, AsyncIterativeResolution) {
    serve("127.0.0.1", [](const byte_vector& query) { return make_referral(query, "test", "ns.test", "127.0.0.2"); });
    serve("127.0.0.2", [](const byte_vector& query) {
        return make_referral(query, "example.test", "ns.example.test", "127.0.0.3");
    });
    serve("127.0.0.3", [](const byte_vector& query) { return make_answer(query, "async.example.test", "10.8.8.8"); });

    reactor ioc;
    dns_resolver resolver(config(), ioc);
    const auto outcome =
            test::run(ioc, resolver.async_query("async.example.test", dns_record::A, dns_class::internet), seconds(5));
    ASSERT_TRUE(outcome);
    ASSERT_FALSE(outcome->answers.empty());
    EXPECT_EQ(outcome->answers[0].data, "10.8.8.8");
}
