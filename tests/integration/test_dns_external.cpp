#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <helper/async.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    struct captured_process {
        int exit_code{-1};
        string output;
        string error;
    };

    captured_process run_capture(const string& executable, const vector<string>& args, const int timeout_ms = 5000) {
        process child;
        child.set_capture_stdout(true).set_capture_stderr(true);
        child.start(executable, args);
        captured_process result;
        result.exit_code = child.wait(milliseconds{timeout_ms});
        if (result.exit_code == -1) {
            child.terminate();
            child.wait(milliseconds{1000});
        }
        result.output = child.stdout_output();
        result.error = child.stderr_output();
        child.close();
        return result;
    }

    path find_executable(const string& env_name, const string& name) {
        const string configured = environment::get(env_name);
        if (!configured.empty()) {
            const path candidate{configured};
            if (candidate.exists() && !candidate.is_directory()) {
                return candidate;
            }
        }
        vector<string> names{name};
#ifdef NEFORCE_PLATFORM_WINDOWS
        names.push_back(name + ".exe");
        names.push_back(name + ".cmd");
        names.push_back(name + ".bat");
#endif
        for (const auto& directory: environment::path_list()) {
            if (directory.empty()) {
                continue;
            }
            for (const auto& candidate_name: names) {
                const path candidate = path{directory} / candidate_name.view();
                if (candidate.exists() && !candidate.is_directory()) {
                    return candidate;
                }
            }
        }
        return {};
    }

    ports allocate_dns_port() {
        for (int attempt = 0; attempt < 64; ++attempt) {
            try {
                udp_socket udp;
                udp.open();
                udp.bind(ip_address::loopback(ports(0u)));
                const auto endpoint = udp.local_endpoint();
                if (!endpoint.has_value()) {
                    udp.close();
                    continue;
                }
                const ports port = endpoint->port();
                tcp_acceptor tcp;
                try {
                    tcp.open(ip_address::loopback(port), 1);
                } catch (...) {
                    udp.close();
                    continue;
                }
                tcp.close();
                udp.close();
                return port;
            } catch (...) {
                continue;
            }
        }
        return ports(0u);
    }

    bool is_blank(const char value) noexcept { return value == ' ' || value == '\t' || value == '\r' || value == '\n'; }

    string trim_copy(const string& value) {
        size_t begin = 0;
        size_t end = value.size();
        while (begin < end && is_blank(value[begin])) {
            ++begin;
        }
        while (end > begin && is_blank(value[end - 1])) {
            --end;
        }
        return value.substr(begin, end - begin);
    }

    const char* type_text(const dns_record::raw type) noexcept {
        switch (type) {
            case dns_record::A:
                return "A";
            case dns_record::AAAA:
                return "AAAA";
            case dns_record::CNAME:
                return "CNAME";
            case dns_record::TXT:
                return "TXT";
            case dns_record::MX:
                return "MX";
            case dns_record::SRV:
                return "SRV";
            case dns_record::PTR:
                return "PTR";
            case dns_record::NS:
                return "NS";
            case dns_record::SOA:
                return "SOA";
            default:
                return "A";
        }
    }

    string normalize_record_value(const dns_record::raw type, const string& raw) {
        string text = trim_copy(raw);
        if (type == dns_record::TXT) {
            if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
                text = text.substr(1, text.size() - 2);
            }
            return text;
        }
        string result;
        size_t position = 0;
        while (position < text.size()) {
            while (position < text.size() && is_blank(text[position])) {
                ++position;
            }
            if (position >= text.size()) {
                break;
            }
            size_t end = position;
            while (end < text.size() && !is_blank(text[end])) {
                ++end;
            }
            string token = text.substr(position, end - position);
            for (char& chr: token) {
                if (chr >= 'A' && chr <= 'Z') {
                    chr = static_cast<char>(chr - 'A' + 'a');
                }
            }
            while (!token.empty() && token.back() == '.') {
                token.resize(token.size() - 1);
            }
            if (!result.empty()) {
                result.push_back(' ');
            }
            result += token;
            position = end;
        }
        return result;
    }

    vector<string> parse_dig_values(const string& output, const dns_record::raw type) {
        vector<string> values;
        size_t start = 0;
        while (start <= output.size()) {
            size_t end = output.find('\n', start);
            if (end == string::npos) {
                end = output.size();
            }
            const string line = trim_copy(output.substr(start, end - start));
            if (!line.empty()) {
                values.push_back(normalize_record_value(type, line));
            }
            if (end == output.size()) {
                break;
            }
            start = end + 1;
        }
        return values;
    }

    vector<string> extract_values(const dns_query_result& result, const dns_record::raw type) {
        vector<string> values;
        for (const auto& record: result.answers) {
            if (record.type == type) {
                values.push_back(normalize_record_value(type, record.data));
            }
        }
        return values;
    }

    bool values_equal(const vector<string>& lhs, const vector<string>& rhs) {
        if (lhs.size() != rhs.size()) {
            return false;
        }
        for (size_t index = 0; index < lhs.size(); ++index) {
            if (lhs[index] != rhs[index]) {
                return false;
            }
        }
        return true;
    }

    void expect_values_equal(const vector<string>& actual, const vector<string>& expected, const size_t case_index) {
        EXPECT_EQ(actual.size(), expected.size()) << "case index " << case_index;
        const size_t count = actual.size() < expected.size() ? actual.size() : expected.size();
        for (size_t index = 0; index < count; ++index) {
            EXPECT_EQ(actual[index], expected[index]) << "case index " << case_index << " value index " << index;
        }
    }

    struct dns_case {
        string name;
        dns_record::raw type{dns_record::A};
        vector<string> expected;
    };

    vector<dns_case> record_cases() {
        vector<dns_case> cases;
        cases.push_back({"host.test", dns_record::A, {"192.0.2.11"}});
        cases.push_back({"host6.test", dns_record::AAAA, {"2001:db8::11"}});
        cases.push_back({"a.test", dns_record::A, {"192.0.2.10"}});
        cases.push_back({"alias.test", dns_record::CNAME, {"host.test"}});
        cases.push_back({"txt.test", dns_record::TXT, {"hello"}});
        cases.push_back({"mx.test", dns_record::MX, {"10 mail.test"}});
        cases.push_back({"_svc._tcp.test", dns_record::SRV, {"0 0 8443 svc.test"}});
        dns_case ipv4_ptr;
        ipv4_ptr.name = dns_resolver::reverse_name("192.0.2.11");
        ipv4_ptr.type = dns_record::PTR;
        ipv4_ptr.expected.push_back("host.test");
        cases.push_back(move(ipv4_ptr));
        dns_case ipv6_ptr;
        ipv6_ptr.name = dns_resolver::reverse_name("2001:db8::11");
        ipv6_ptr.type = dns_record::PTR;
        ipv6_ptr.expected.push_back("host6.test");
        cases.push_back(move(ipv6_ptr));
        cases.push_back({"test", dns_record::NS, {"ns.test"}});
        cases.push_back({"test", dns_record::SOA, {"ns.test hostmaster.test 1 1200 180 1209600 60"}});
        return cases;
    }

    int stress_scale() {
        const string raw = environment::get("NEFORCE_DNS_EXTERNAL_STRESS_SCALE");
        if (raw.empty()) {
            return 1;
        }
        try {
            size_t consumed = 0;
            const int64_t value = to_int64(raw.view(), &consumed);
            if (consumed != raw.size() || value < 1) {
                return 1;
            }
            if (value > 32) {
                return 32;
            }
            return static_cast<int>(value);
        } catch (...) {
            return 1;
        }
    }

    bool run_query(reactor& ioc, dns_resolver& client, const bool async, const string& name, const dns_record::raw type,
                   dns_query_result& result, string* error = nullptr) {
        try {
            if (async) {
                auto outcome = test::run(ioc, client.async_query(name, type), milliseconds{5000});
                if (!outcome) {
                    if (error != nullptr) {
                        *error = outcome.error().message();
                    }
                    return false;
                }
                result = move(*outcome);
                return true;
            }
            result = client.query(name.view(), type);
            return true;
        } catch (const exception& e) {
            if (error != nullptr) {
                *error = e.what();
            }
            return false;
        }
    }

    class dnsmasq_instance {
    public:
        dnsmasq_instance() = default;
        ~dnsmasq_instance() { static_cast<void>(shutdown()); }
        dnsmasq_instance(const dnsmasq_instance&) = delete;
        dnsmasq_instance& operator=(const dnsmasq_instance&) = delete;

        bool start(const path& dnsmasq, const path& dig, const bool probe_udp, const bool probe_tcp, string& reason) {
            dnsmasq_ = dnsmasq;
            dig_ = dig;
            port_ = allocate_dns_port();
            if (port_.value() == 0) {
                reason = "failed to allocate a loopback port for dnsmasq";
                return false;
            }
            const string directory_name = string("nexusforce_dns_external_") +
                                          to_string(static_cast<int64_t>(process::current_id())) + "_" +
                                          to_string(port_.value());
            temp_dir_ = filesystem::temp_directory() / path{directory_name};
            try {
                filesystem::remove_all(temp_dir_);
                if (!filesystem::create_directories(temp_dir_)) {
                    reason = "failed to create temporary directory for dnsmasq";
                    static_cast<void>(shutdown());
                    return false;
                }
            } catch (const exception& e) {
                reason = e.what();
                static_cast<void>(shutdown());
                return false;
            }

            vector<string> args = {"--no-daemon",
                                   "--port=" + to_string(port_.value()),
                                   "--listen-address=127.0.0.1",
                                   "--bind-interfaces",
                                   "--no-resolv",
                                   "--no-hosts",
                                   "--auth-zone=test,192.0.2.0/24,2001:db8::/64",
                                   "--auth-server=ns.test,127.0.0.1",
                                   "--auth-soa=1,hostmaster.test,1200,180,1209600",
                                   "--auth-ttl=60",
                                   "--host-record=host.test,192.0.2.11",
                                   "--host-record=host6.test,2001:db8::11",
                                   "--host-record=a.test,192.0.2.10",
                                   "--cname=alias.test,host.test",
                                   "--txt-record=txt.test,hello",
                                   "--mx-host=mx.test,mail.test,10",
                                   "--srv-host=_svc._tcp.test,svc.test,8443"};
            const string user = environment::current_user();
            if (!user.empty() && user != "root") {
                args.push_back("--user=" + user);
            }
            args.push_back("--pid-file=" + (temp_dir_ / path{"dnsmasq.pid"}).str());
            try {
                process_.set_capture_stdout(true).set_capture_stderr(true);
                process_.start(dnsmasq_.str(), args);
                started_ = true;
            } catch (const exception& e) {
                reason = e.what();
                static_cast<void>(shutdown());
                return false;
            }

            this_thread::sleep_for(milliseconds{50});
            const auto deadline = steady_clock::now() + milliseconds{5000};
            while (steady_clock::now() < deadline) {
                if (!process_.is_running()) {
                    break;
                }
                if (ready(probe_udp, probe_tcp)) {
                    return true;
                }
                this_thread::sleep_for(milliseconds{50});
            }
            reason = process_.stderr_output() + process_.stdout_output();
            static_cast<void>(shutdown());
            return false;
        }

        NEFORCE_NODISCARD ports port() const noexcept { return port_; }

        bool shutdown() {
            bool stopped = true;
            if (started_) {
                try {
                    if (process_.is_running()) {
                        process_.terminate();
                        process_.wait(milliseconds{3000});
                    } else {
                        process_.wait(milliseconds{1000});
                    }
                    if (process_.is_running()) {
                        process_.terminate();
                        process_.wait(milliseconds{1000});
                    }
                    stopped = !process_.is_running();
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    stopped = false;
                }
                try {
                    process_.close();
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    stopped = false;
                }
                started_ = false;
            }
            if (!temp_dir_.str().empty()) {
                try {
                    filesystem::remove_all(temp_dir_);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                }
                temp_dir_ = path{};
            }
            return stopped;
        }

    private:
        bool ready(const bool probe_udp, const bool probe_tcp) {
            if (!probe_udp && !probe_tcp) {
                return true;
            }
            try {
                const string port_text = to_string(port_.value());
                if (probe_udp) {
                    const captured_process udp = run_capture(dig_.str(),
                                                             {"@127.0.0.1", "-p", port_text, "+noall", "+answer",
                                                              "+short", "+time=1", "+tries=1", "host.test", "A"},
                                                             3000);
                    if (udp.exit_code != 0 || udp.output.find("192.0.2.11") == string::npos) {
                        return false;
                    }
                }
                if (probe_tcp) {
                    const captured_process tcp =
                            run_capture(dig_.str(),
                                        {"@127.0.0.1", "-p", port_text, "+tcp", "+noall", "+answer", "+short",
                                         "+time=1", "+tries=1", "host.test", "A"},
                                        3000);
                    if (tcp.exit_code != 0 || tcp.output.find("192.0.2.11") == string::npos) {
                        return false;
                    }
                }
                return true;
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                return false;
            }
        }

        path dnsmasq_;
        path dig_;
        path temp_dir_;
        process process_;
        ports port_;
        bool started_{false};
    };
} // namespace

class DnsExternalInteropTest : public ::testing::Test {
protected:
    void SetUp() override {
        dnsmasq_ = find_executable("NEFORCE_DNSMASQ", "dnsmasq");
        if (dnsmasq_.empty()) {
            GTEST_SKIP() << "dnsmasq not found: install dnsmasq or set NEFORCE_DNSMASQ to the executable path";
            return;
        }
        dig_ = find_executable("NEFORCE_DIG", "dig");
        if (dig_.empty()) {
            GTEST_SKIP()
                    << "dig not found: install dig (dnsutils/bind-utils) or set NEFORCE_DIG to the executable path";
            return;
        }
        try {
            const captured_process version = run_capture(dnsmasq_.str(), {"--version"}, 5000);
            if (version.exit_code != 0) {
                GTEST_SKIP() << "dnsmasq --version failed with exit code " << version.exit_code << ": "
                             << version.error.data();
                return;
            }
            const captured_process dig_version = run_capture(dig_.str(), {"-v"}, 5000);
            if (dig_version.exit_code != 0) {
                GTEST_SKIP() << "dig -v failed with exit code " << dig_version.exit_code << ": "
                             << dig_version.error.data();
                return;
            }
        } catch (const exception& e) {
            GTEST_SKIP() << "failed to execute DNS tools: " << e.what();
            return;
        }
    }

    void TearDown() override {
        for (auto& instance: instances_) {
            if (!instance->shutdown()) {
                ADD_FAILURE() << "dnsmasq did not terminate";
            }
        }
        instances_.clear();
    }

    dns_resolver::config resolver_config(const ports port) const {
        dns_resolver::config cfg;
        cfg.server = "127.0.0.1";
        cfg.port = port;
        cfg.timeout = milliseconds{700};
        cfg.use_hosts = false;
        cfg.use_system_config = false;
        cfg.use_edns = true;
        cfg.edns_fallback = true;
        cfg.ndots = 1;
        cfg.health.max_failures = 0;
        return cfg;
    }

    vector<string> oracle_short(const ports port, const string& name, const dns_record::raw type,
                                const bool tcp = false, const bool no_edns = false, const int bufsize = 0) {
        vector<string> args = {"@127.0.0.1", "-p", to_string(port.value()), "+noall", "+answer", "+short"};
        if (tcp) {
            args.push_back("+tcp");
        }
        if (no_edns) {
            args.push_back("+noedns");
        }
        if (bufsize > 0) {
            args.push_back("+bufsize=" + to_string(static_cast<uint32_t>(bufsize)));
        }
        args.push_back("+time=1");
        args.push_back("+tries=1");
        args.push_back(name);
        args.push_back(string(type_text(type)));
        captured_process result;
        try {
            result = run_capture(dig_.str(), args, 5000);
        } catch (const exception& e) {
            ADD_FAILURE() << "failed to execute dig: " << e.what();
            return {};
        }
        if (result.exit_code != 0) {
            ADD_FAILURE() << "dig failed with exit code " << result.exit_code << " for type " << type_text(type) << ": "
                          << result.error.data();
            return {};
        }
        return parse_dig_values(result.output, type);
    }

    string oracle_status(const ports port, const string& name, const dns_record::raw type, const bool tcp = false) {
        vector<string> args = {"@127.0.0.1", "-p", to_string(port.value()), "+noall", "+comments"};
        if (tcp) {
            args.push_back("+tcp");
        }
        args.push_back("+time=1");
        args.push_back("+tries=1");
        args.push_back(name);
        args.push_back(string(type_text(type)));
        captured_process result;
        try {
            result = run_capture(dig_.str(), args, 5000);
        } catch (const exception& e) {
            ADD_FAILURE() << "failed to execute dig: " << e.what();
            return {};
        }
        if (result.exit_code != 0) {
            ADD_FAILURE() << "dig status failed with exit code " << result.exit_code;
            return {};
        }
        const size_t marker = result.output.find("status: ");
        if (marker == string::npos) {
            ADD_FAILURE() << "dig status line is missing";
            return {};
        }
        string status = result.output.substr(marker + 8);
        const size_t comma = status.find(',');
        if (comma != string::npos) {
            status = status.substr(0, comma);
        }
        return trim_copy(status);
    }

    const string& start_error() const noexcept { return start_error_; }

    dnsmasq_instance* add_instance(const bool probe_udp, const bool probe_tcp) {
        auto instance = make_unique<dnsmasq_instance>();
        string reason;
        if (!instance->start(dnsmasq_, dig_, probe_udp, probe_tcp, reason)) {
            start_error_ = reason;
            return nullptr;
        }
        dnsmasq_instance* raw = instance.get();
        instances_.push_back(move(instance));
        return raw;
    }

private:
    path dnsmasq_;
    path dig_;
    vector<unique_ptr<dnsmasq_instance>> instances_;
    string start_error_;
};

TEST_F(DnsExternalInteropTest, AllRecordTypesMatchDigOverUdpAndTcp) {
    dnsmasq_instance* oracle = add_instance(true, true);
    dnsmasq_instance* udp_instance = add_instance(true, false);
    dnsmasq_instance* tcp_instance = add_instance(false, true);
    if (oracle == nullptr || udp_instance == nullptr || tcp_instance == nullptr) {
        GTEST_SKIP() << "dnsmasq failed to start: " << start_error().data();
        return;
    }
    reactor ioc;
    dns_resolver udp(resolver_config(udp_instance->port()), ioc);
    udp.set_max_udp_retries(1);
    dns_resolver tcp(resolver_config(tcp_instance->port()), ioc, true);
    tcp.set_max_udp_retries(1);
    const vector<dns_case> cases = record_cases();
    for (size_t index = 0; index < cases.size(); ++index) {
        SCOPED_TRACE(index);
        const dns_case& item = cases[index];
        const vector<string> oracle_udp = oracle_short(oracle->port(), item.name, item.type, false);
        const vector<string> oracle_tcp = oracle_short(oracle->port(), item.name, item.type, true);
        expect_values_equal(oracle_udp, item.expected, index);
        expect_values_equal(oracle_tcp, item.expected, index);

        const dns_query_result udp_result = udp.query(item.name.view(), item.type);
        EXPECT_TRUE(udp_result.is_success());
        EXPECT_TRUE(udp_result.authoritative);
        const vector<string> udp_values = extract_values(udp_result, item.type);
        expect_values_equal(udp_values, oracle_udp, index);

        const dns_query_result tcp_result = tcp.query(item.name.view(), item.type);
        EXPECT_TRUE(tcp_result.is_success());
        EXPECT_TRUE(tcp_result.authoritative);
        const vector<string> tcp_values = extract_values(tcp_result, item.type);
        expect_values_equal(tcp_values, oracle_tcp, index);
    }
}

TEST_F(DnsExternalInteropTest, NxdomainAndNodataMatchDig) {
    dnsmasq_instance* oracle = add_instance(true, false);
    dnsmasq_instance* client_instance = add_instance(true, false);
    if (oracle == nullptr || client_instance == nullptr) {
        GTEST_SKIP() << "dnsmasq failed to start: " << start_error().data();
        return;
    }
    reactor ioc;
    dns_resolver client(resolver_config(client_instance->port()), ioc);
    client.set_max_udp_retries(1);

    EXPECT_EQ(oracle_status(oracle->port(), "missing.test", dns_record::A), string("NXDOMAIN"));
    EXPECT_TRUE(oracle_short(oracle->port(), "missing.test", dns_record::A).empty());
    const dns_query_result nxdomain = client.query("missing.test", dns_record::A);
    EXPECT_EQ(nxdomain.response_code, dns_response::name_error);
    EXPECT_FALSE(nxdomain.is_success());
    EXPECT_TRUE(nxdomain.answers.empty());
    EXPECT_TRUE(nxdomain.authoritative);
    bool nxdomain_soa = false;
    for (const auto& record: nxdomain.authorities) {
        if (record.type == dns_record::SOA) {
            nxdomain_soa = true;
            break;
        }
    }
    EXPECT_TRUE(nxdomain_soa);
    EXPECT_TRUE(client.resolve_a("missing.test").empty());

    EXPECT_EQ(oracle_status(oracle->port(), "missing.test", dns_record::AAAA), string("NXDOMAIN"));
    const dns_query_result nxdomain_v6 = client.query("missing.test", dns_record::AAAA);
    EXPECT_EQ(nxdomain_v6.response_code, dns_response::name_error);
    EXPECT_TRUE(nxdomain_v6.answers.empty());
    EXPECT_TRUE(nxdomain_v6.authoritative);

    EXPECT_EQ(oracle_status(oracle->port(), "host.test", dns_record::MX), string("NOERROR"));
    EXPECT_TRUE(oracle_short(oracle->port(), "host.test", dns_record::MX).empty());
    const dns_query_result nodata = client.query("host.test", dns_record::MX);
    EXPECT_EQ(nodata.response_code, dns_response::non_error);
    EXPECT_TRUE(nodata.answers.empty());
    EXPECT_TRUE(nodata.authoritative);
    bool nodata_soa = false;
    for (const auto& record: nodata.authorities) {
        if (record.type == dns_record::SOA) {
            nodata_soa = true;
            break;
        }
    }
    EXPECT_TRUE(nodata_soa);
    EXPECT_TRUE(client.resolve_mx("host.test").empty());
}

TEST_F(DnsExternalInteropTest, ResolverHelpersMatchDig) {
    dnsmasq_instance* client_instance = add_instance(true, false);
    if (client_instance == nullptr) {
        GTEST_SKIP() << "dnsmasq failed to start: " << start_error().data();
        return;
    }
    reactor ioc;
    dns_resolver client(resolver_config(client_instance->port()), ioc);
    client.set_max_udp_retries(1);

    const vector<string> addresses = client.resolve_a("host.test");
    ASSERT_EQ(addresses.size(), 1u);
    EXPECT_EQ(addresses[0], string("192.0.2.11"));
    const vector<string> alias_addresses = client.resolve_a("alias.test");
    ASSERT_EQ(alias_addresses.size(), 1u);
    EXPECT_EQ(alias_addresses[0], string("192.0.2.11"));
    const vector<string> addresses_v6 = client.resolve_aaaa("host6.test");
    ASSERT_EQ(addresses_v6.size(), 1u);
    EXPECT_EQ(addresses_v6[0], string("2001:db8::11"));
    const vector<string> aliases = client.resolve_cname("alias.test");
    ASSERT_EQ(aliases.size(), 1u);
    EXPECT_EQ(aliases[0], string("host.test"));
    const vector<string> texts = client.resolve_txt("txt.test");
    ASSERT_EQ(texts.size(), 1u);
    EXPECT_EQ(texts[0], string("hello"));
    const vector<string> mail = client.resolve_mx("mx.test");
    ASSERT_EQ(mail.size(), 1u);
    EXPECT_EQ(mail[0], string("10 mail.test"));
    const vector<dns_srv_record> services = client.resolve_srv("_svc._tcp.test");
    ASSERT_EQ(services.size(), 1u);
    EXPECT_EQ(services[0].priority, 0u);
    EXPECT_EQ(services[0].weight, 0u);
    EXPECT_EQ(services[0].port, 8443u);
    EXPECT_EQ(services[0].target, string("svc.test"));
    const optional<dns_soa_record> soa = client.resolve_soa("test");
    ASSERT_TRUE(soa.has_value());
    EXPECT_EQ(soa->mname, string("ns.test"));
    EXPECT_EQ(soa->rname, string("hostmaster.test"));
    EXPECT_EQ(soa->serial, 1u);
    EXPECT_EQ(soa->refresh.count(), 1200);
    EXPECT_EQ(soa->retry.count(), 180);
    EXPECT_EQ(soa->expire.count(), 1209600);
    EXPECT_EQ(soa->minimum.count(), 60);
    EXPECT_EQ(client.reverse_name("192.0.2.11"), string("11.2.0.192.in-addr.arpa"));
    EXPECT_EQ(client.reverse_query("192.0.2.11"), string("host.test"));
    EXPECT_EQ(client.reverse_query("2001:db8::11"), string("host6.test"));

    const vector<ip_address> hosts = client.resolve_host("host.test");
    ASSERT_EQ(hosts.size(), 1u);
    EXPECT_EQ(hosts[0].to_ip_string(), string("192.0.2.11"));
    const vector<ip_address> hosts_v6 = client.resolve_host("host6.test");
    ASSERT_EQ(hosts_v6.size(), 1u);
    EXPECT_EQ(hosts_v6[0].to_ip_string(), string("2001:db8::11"));
    const vector<dns_endpoint> endpoints = client.resolve_endpoints("host.test", "8443");
    ASSERT_EQ(endpoints.size(), 1u);
    EXPECT_EQ(endpoints[0].address.to_ip_string(), string("192.0.2.11"));
    EXPECT_EQ(endpoints[0].port.value(), 8443u);
}

TEST_F(DnsExternalInteropTest, EdnsAndPlainUdpMatchDig) {
    dnsmasq_instance* oracle = add_instance(true, false);
    dnsmasq_instance* edns_instance = add_instance(true, false);
    dnsmasq_instance* plain_instance = add_instance(true, false);
    if (oracle == nullptr || edns_instance == nullptr || plain_instance == nullptr) {
        GTEST_SKIP() << "dnsmasq failed to start: " << start_error().data();
        return;
    }
    reactor ioc;
    dns_resolver edns_client(resolver_config(edns_instance->port()), ioc);
    edns_client.set_max_udp_retries(1);
    edns_client.set_edns_udp_payload(4096);
    const dns_query_result edns_result = edns_client.query("host.test", dns_record::A);
    EXPECT_TRUE(edns_result.is_success());
    EXPECT_TRUE(edns_result.authoritative);
    EXPECT_GT(edns_result.udp_payload_size, 512u);
    expect_values_equal(extract_values(edns_result, dns_record::A),
                        oracle_short(oracle->port(), "host.test", dns_record::A, false, false, 4096), 0);

    dns_resolver::config plain_config = resolver_config(plain_instance->port());
    plain_config.use_edns = false;
    dns_resolver plain_client(plain_config, ioc);
    plain_client.set_max_udp_retries(1);
    const dns_query_result plain_result = plain_client.query("host.test", dns_record::A);
    EXPECT_TRUE(plain_result.is_success());
    EXPECT_TRUE(plain_result.authoritative);
    EXPECT_EQ(plain_result.udp_payload_size, 512u);
    expect_values_equal(extract_values(plain_result, dns_record::A),
                        oracle_short(oracle->port(), "host.test", dns_record::A, false, true), 0);
}

TEST_F(DnsExternalInteropTest, SynchronousAndAsynchronousQueriesAgree) {
    dnsmasq_instance* oracle = add_instance(true, false);
    dnsmasq_instance* sync_instance = add_instance(true, false);
    dnsmasq_instance* async_udp_instance = add_instance(true, false);
    dnsmasq_instance* async_tcp_instance = add_instance(false, true);
    if (oracle == nullptr || sync_instance == nullptr || async_udp_instance == nullptr ||
        async_tcp_instance == nullptr) {
        GTEST_SKIP() << "dnsmasq failed to start: " << start_error().data();
        return;
    }
    reactor ioc;
    dns_resolver sync_client(resolver_config(sync_instance->port()), ioc);
    sync_client.set_max_udp_retries(1);
    dns_resolver async_udp(resolver_config(async_udp_instance->port()), ioc);
    async_udp.set_max_udp_retries(1);
    dns_resolver async_tcp(resolver_config(async_tcp_instance->port()), ioc, true);
    async_tcp.set_max_udp_retries(1);
    const vector<dns_case> cases = record_cases();
    for (size_t index = 0; index < cases.size(); ++index) {
        SCOPED_TRACE(index);
        const dns_case& item = cases[index];
        const vector<string> oracle_values = oracle_short(oracle->port(), item.name, item.type, false);
        expect_values_equal(oracle_values, item.expected, index);

        const dns_query_result sync_result = sync_client.query(item.name.view(), item.type);
        EXPECT_TRUE(sync_result.is_success());
        EXPECT_TRUE(sync_result.authoritative);
        expect_values_equal(extract_values(sync_result, item.type), oracle_values, index);

        dns_query_result async_udp_result;
        string error;
        ASSERT_TRUE(run_query(ioc, async_udp, true, item.name, item.type, async_udp_result, &error)) << index;
        EXPECT_TRUE(async_udp_result.is_success());
        EXPECT_TRUE(async_udp_result.authoritative);
        expect_values_equal(extract_values(async_udp_result, item.type), oracle_values, index);

        dns_query_result async_tcp_result;
        ASSERT_TRUE(run_query(ioc, async_tcp, true, item.name, item.type, async_tcp_result, &error)) << index;
        EXPECT_TRUE(async_tcp_result.is_success());
        EXPECT_TRUE(async_tcp_result.authoritative);
        expect_values_equal(extract_values(async_tcp_result, item.type), oracle_values, index);
    }
}

TEST_F(DnsExternalInteropTest, CacheHitAndClearWork) {
    dnsmasq_instance* client_instance = add_instance(true, false);
    if (client_instance == nullptr) {
        GTEST_SKIP() << "dnsmasq failed to start: " << start_error().data();
        return;
    }
    reactor ioc;
    dns_resolver client(resolver_config(client_instance->port()), ioc);
    client.set_max_udp_retries(1);
    client.clear_cache();
    const dns_cache_stats before = client.cache_stats();
    const dns_query_result first = client.query("host.test", dns_record::A);
    EXPECT_TRUE(first.is_success());
    const dns_cache_stats after_first = client.cache_stats();
    EXPECT_GT(after_first.inserts, before.inserts);

    const dns_query_result second = client.query("host.test", dns_record::A);
    EXPECT_TRUE(second.is_success());
    const dns_cache_stats after_second = client.cache_stats();
    EXPECT_EQ(after_second.hits, after_first.hits + 1u);
    expect_values_equal(extract_values(second, dns_record::A), {"192.0.2.11"}, 0);

    client.clear_cache();
    const dns_query_result third = client.query("host.test", dns_record::A);
    EXPECT_TRUE(third.is_success());
    const dns_cache_stats after_third = client.cache_stats();
    EXPECT_EQ(after_third.hits, after_second.hits);
    EXPECT_GT(after_third.misses, after_second.misses);
    expect_values_equal(extract_values(third, dns_record::A), {"192.0.2.11"}, 0);
}

TEST_F(DnsExternalInteropTest, MixedStressQueriesMatchOracle) {
    dnsmasq_instance* oracle = add_instance(true, false);
    dnsmasq_instance* udp_instance = add_instance(true, false);
    dnsmasq_instance* tcp_instance = add_instance(false, true);
    dnsmasq_instance* async_udp_instance = add_instance(true, false);
    dnsmasq_instance* async_tcp_instance = add_instance(false, true);
    if (oracle == nullptr || udp_instance == nullptr || tcp_instance == nullptr || async_udp_instance == nullptr ||
        async_tcp_instance == nullptr) {
        GTEST_SKIP() << "dnsmasq failed to start: " << start_error().data();
        return;
    }
    const int scale = stress_scale();
    const size_t iterations = static_cast<size_t>(200 * scale);
    const vector<dns_case> cases = record_cases();
    for (size_t index = 0; index < cases.size(); ++index) {
        expect_values_equal(oracle_short(oracle->port(), cases[index].name, cases[index].type, false),
                            cases[index].expected, index);
    }

    reactor ioc;
    dns_resolver udp(resolver_config(udp_instance->port()), ioc);
    udp.set_max_udp_retries(1);
    dns_resolver tcp(resolver_config(tcp_instance->port()), ioc, true);
    tcp.set_max_udp_retries(1);
    dns_resolver async_udp(resolver_config(async_udp_instance->port()), ioc);
    async_udp.set_max_udp_retries(1);
    dns_resolver async_tcp(resolver_config(async_tcp_instance->port()), ioc, true);
    async_tcp.set_max_udp_retries(1);
    dns_resolver* clients[] = {&udp, &tcp, &async_udp, &async_tcp};

    size_t failures = 0;
    size_t executed = 0;
    for (size_t iteration = 0; iteration < iterations; ++iteration) {
        const size_t mode = iteration % 4;
        const bool async = mode >= 2;
        dns_resolver& client = *clients[mode];
        const dns_case& item = cases[iteration % cases.size()];
        client.clear_cache();
        dns_query_result result;
        if (!run_query(ioc, client, async, item.name, item.type, result)) {
            ++failures;
            if (failures >= 5) {
                break;
            }
            continue;
        }
        ++executed;
        if (!result.is_success() || !result.authoritative ||
            !values_equal(extract_values(result, item.type), item.expected)) {
            ++failures;
            if (failures >= 5) {
                break;
            }
            continue;
        }
        if (iteration % 7 == 0) {
            const dns_cache_stats before = client.cache_stats();
            dns_query_result cached;
            if (!run_query(ioc, client, async, item.name, item.type, cached)) {
                ++failures;
            } else {
                ++executed;
                if (!cached.is_success() || !cached.authoritative ||
                    !values_equal(extract_values(cached, item.type), item.expected)) {
                    ++failures;
                }
            }
            const dns_cache_stats after = client.cache_stats();
            if (after.hits <= before.hits) {
                ++failures;
            }
            if (failures >= 5) {
                break;
            }
        }
    }
    EXPECT_EQ(failures, 0u) << "scale=" << scale << " iterations=" << iterations << " executed=" << executed;
}
