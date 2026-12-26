#include <NeForce/core/file/path.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/dns/dns_resolver.hpp>
#include <NeForce/network/dns/dns_update.hpp>
#include <NeForce/network/dns/dns_zone_transfer.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <helper/async.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    string python_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "python";
#else
        return "python3";
#endif
    }

    ports allocate_udp_port() {
        udp_socket probe;
        probe.open();
        probe.bind(ip_address::loopback(ports(0u)));
        ports port = probe.local_endpoint()->port();
        probe.close();
        return port;
    }

    ports allocate_tcp_port() {
        tcp_acceptor probe;
        probe.open(ip_address::loopback(ports(0u)), 1);
        ports port = probe.local_endpoint()->port();
        probe.close();
        return port;
    }

    int dns_stress_scale() {
        const string text = environment::get("NEFORCE_DNS_STRESS_SCALE");
        if (text.empty()) {
            return 1;
        }
        int value = 0;
        for (const char c: text) {
            if (c < '0' || c > '9') {
                return 1;
            }
            value = value * 10 + static_cast<int>(c - '0');
            if (value > 4) {
                return 4;
            }
        }
        return value < 1 ? 1 : value;
    }

    path make_ready_file(const ports port) {
        string name{"dns_process_ready_" + to_string(port.value()) + ".tmp"};
        return path::current_path() / name.view();
    }

    bool wait_ready(const path& ready_file, const process& child, const int timeout_ms = 5000) {
        const auto deadline = steady_clock::now() + milliseconds(timeout_ms);
        while (steady_clock::now() < deadline) {
            if (ready_file.exists()) {
                return true;
            }
            if (!child.is_running()) {
                return false;
            }
            this_thread::sleep_for(milliseconds(50));
        }
        return false;
    }

    const char* dns_consistency_script = R"PY(
import socket, struct, sys, hashlib

port = int(sys.argv[1])
ready = sys.argv[2]
mode = sys.argv[3] if len(sys.argv) > 3 else ''
badcookie_once_done = False

server = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
server.bind(('127.0.0.1', port))
with open(ready, 'w') as f:
    f.write('ready')

cookies = {}


def read_name(data, offset):
    labels = []
    while offset < len(data) and data[offset] != 0:
        length = data[offset]
        labels.append(data[offset + 1:offset + 1 + length].decode('ascii', 'replace'))
        offset += length + 1
    return '.'.join(labels), offset + 1


def encode_name(name):
    out = b''
    for label in name.split('.'):
        if label:
            out += bytes([len(label)]) + label.encode('ascii')
    return out + b'\x00'


def parse_opt(data, offset, count):
    ecs_tag = 0
    cookie = None
    for _ in range(count):
        if offset >= len(data):
            break
        if data[offset] == 0:
            offset += 1
        else:
            _, offset = read_name(data, offset)
        if offset + 10 > len(data):
            break
        rtype, rclass, ttl, rdlen = struct.unpack('>HHIH', data[offset:offset + 10])
        offset += 10
        rdata = data[offset:offset + rdlen]
        offset += rdlen
        if rtype != 41:
            continue
        pos = 0
        while pos + 4 <= len(rdata):
            code, length = struct.unpack('>HH', rdata[pos:pos + 4])
            pos += 4
            value = rdata[pos:pos + length]
            pos += length
            if code == 8 and len(value) >= 4:
                _, _, _, address = struct.unpack('>HBB', value[:4]) + (value[4:],)
                first = address[0] if address else 0
                ecs_tag = 1 if first == 192 else (2 if first == 198 else 3)
            elif code == 10:
                cookie = value
    return ecs_tag, cookie


while True:
    try:
        data, peer = server.recvfrom(4096)
    except OSError:
        break
    if len(data) < 12:
        continue
    tid, flags, qd, an, ns, ar = struct.unpack('>HHHHHH', data[:12])
    if qd != 1:
        continue
    qname, offset = read_name(data, 12)
    qtype, qclass = struct.unpack('>HH', data[offset:offset + 4])
    offset += 4

    ecs_tag, cookie = parse_opt(data, offset, ar)
    client_cookie = cookie[:8] if cookie is not None and len(cookie) >= 8 else None
    server_cookie = cookie[8:] if cookie is not None and len(cookie) > 8 else b''

    cookie_tag = 0
    bad = False
    if client_cookie is not None:
        expected = cookies.get(client_cookie)
        if expected is None:
            expected = hashlib.sha256(client_cookie).digest()[:8]
            cookies[client_cookie] = expected
        if server_cookie == expected:
            if mode == 'badcookie' and not badcookie_once_done:
                badcookie_once_done = True
                cookies[client_cookie] = hashlib.sha256(expected + b'rotate').digest()[:8]
                bad = True
                cookie_tag = 3
            else:
                cookie_tag = 2
        elif server_cookie == b'':
            cookie_tag = 1
            if client_cookie in cookies and getattr(server, 'strict_cookie', False):
                bad = True
        else:
            bad = True
            cookie_tag = 3

    ip = '10.0.{}.{}'.format(ecs_tag, cookie_tag)
    if bad:
        out_flags = 0x8000 | (flags & 0x0100) | 7
        answer_count = 0
    else:
        out_flags = 0x8000 | 0x0400 | (flags & 0x0100)
        answer_count = 1

    response = struct.pack('>HHHHHH', tid, out_flags, 1, answer_count, 0, 1)
    response += data[12:offset]
    if answer_count:
        response += encode_name(qname) + struct.pack('>HHIH', 1, 1, 60, 4) + socket.inet_aton(ip)

    options = b''
    if client_cookie is not None:
        expected = cookies.get(client_cookie, b'')
        value = client_cookie + expected
        options += struct.pack('>HH', 10, len(value)) + value
    ttl = (1 << 24) if bad else 0
    response += b'\x00' + struct.pack('>HHIH', 41, 1232, ttl, len(options)) + options
    server.sendto(response, peer)
)PY";

    const char* dot_consistency_script = R"PY(
import socket, ssl, struct, sys

port = int(sys.argv[1])
ready = sys.argv[2]
cert = sys.argv[3]
key = sys.argv[4]

context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)
server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(('127.0.0.1', port))
server.listen(1)
with open(ready, 'w') as f:
    f.write('ready')


def read_name(data, offset):
    labels = []
    while data[offset] != 0:
        length = data[offset]
        labels.append(data[offset + 1:offset + 1 + length].decode('ascii', 'replace'))
        offset += length + 1
    return '.'.join(labels), offset + 1


def encode_name(name):
    out = b''
    for label in name.split('.'):
        if label:
            out += bytes([len(label)]) + label.encode('ascii')
    return out + b'\x00'


def read_exact(tls, size):
    data = b''
    while len(data) < size:
        chunk = tls.recv(size - len(data))
        if not chunk:
            raise EOFError()
        data += chunk
    return data


try:
    conn, _ = server.accept()
    tls = context.wrap_socket(conn, server_side=True)
    length = struct.unpack('>H', read_exact(tls, 2))[0]
    query = read_exact(tls, length)
    tid, flags, qd, an, ns, ar = struct.unpack('>HHHHHH', query[:12])
    qname, offset = read_name(query, 12)
    offset += 4
    response = struct.pack('>HHHHHH', tid, 0x8400 | (flags & 0x0100), 1, 1, 0, 0)
    response += query[12:offset]
    response += encode_name(qname) + struct.pack('>HHIH', 1, 1, 60, 4) + socket.inet_aton('10.0.5.5')
    tls.sendall(struct.pack('>H', len(response)) + response)
    tls.close()
finally:
    server.close()
)PY";

    const char* axfr_consistency_script = R"PY(
import socket, struct, sys, hmac, hashlib, time

port = int(sys.argv[1])
ready = sys.argv[2]
tsig_mode = len(sys.argv) > 3 and sys.argv[3] == 'tsig'
TSIG_SECRET = b'1234567890abcdef'

server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(('127.0.0.1', port))
server.listen(1)
with open(ready, 'w') as f:
    f.write('ready')


def encode_name(name):
    out = b''
    for label in name.split('.'):
        if label:
            out += bytes([len(label)]) + label.encode('ascii')
    return out + b'\x00'


def soa(serial):
    return (encode_name('ns.example.test') + encode_name('admin.example.test') +
            struct.pack('>IIIII', serial, 3600, 600, 86400, 300))


def record(name, rtype, ttl, rdata):
    return encode_name(name) + struct.pack('>HHIH', rtype, 1, ttl, len(rdata)) + rdata


def read_exact(conn, size):
    data = b''
    while len(data) < size:
        chunk = conn.recv(size - len(data))
        if not chunk:
            raise EOFError()
        data += chunk
    return data


def decode_name(data, offset):
    labels = []
    while offset < len(data):
        length = data[offset]
        offset += 1
        if length == 0:
            return '.'.join(labels), offset
        if length & 0xC0:
            raise ValueError('compressed name is not supported')
        labels.append(data[offset:offset + length].decode('ascii', 'replace'))
        offset += length
    raise ValueError('unterminated name')


def parse_request_tsig(query):
    tid, flags, qd, an, ns, ar = struct.unpack('>HHHHHH', query[:12])
    offset = 12
    for _ in range(qd):
        _, offset = decode_name(query, offset)
        offset += 4
    for count in (an, ns):
        for _ in range(count):
            _, offset = decode_name(query, offset)
            if offset + 10 > len(query):
                raise ValueError('record is truncated')
            _, _, _, rdlen = struct.unpack('>HHIH', query[offset:offset + 10])
            offset += 10 + rdlen
    request_mac = b''
    original_id = tid
    for _ in range(ar):
        _, offset = decode_name(query, offset)
        if offset + 10 > len(query):
            raise ValueError('record is truncated')
        rtype, _, _, rdlen = struct.unpack('>HHIH', query[offset:offset + 10])
        offset += 10
        rdata = query[offset:offset + rdlen]
        offset += rdlen
        if rtype != 250:
            continue
        _, pos = decode_name(rdata, 0)
        pos += 6
        fudge, mac_size = struct.unpack('>HH', rdata[pos:pos + 4])
        pos += 4
        request_mac = rdata[pos:pos + mac_size]
        pos += mac_size
        original_id, _, _ = struct.unpack('>HHH', rdata[pos:pos + 6])
    return request_mac, original_id


def pack_time(value):
    return struct.pack('>HI', (value >> 32) & 0xFFFF, value & 0xFFFFFFFF)


def append_tsig(message, mac, original_id, time_signed):
    algorithm = encode_name('hmac-sha256')
    rdata = (algorithm + pack_time(time_signed) +
             struct.pack('>HH', 300, len(mac)) + mac +
             struct.pack('>HHH', original_id, 0, 0))
    record = b'\x00' + struct.pack('>HHIH', 250, 255, 0, len(rdata)) + rdata
    arcount = struct.unpack('>H', message[10:12])[0] + 1
    return message[:10] + struct.pack('>H', arcount) + message[12:] + record


def sign_first(message, request_mac, original_id, time_signed):
    variables = (b'\x00' + struct.pack('>HI', 255, 0) + encode_name('hmac-sha256') +
                 pack_time(time_signed) + struct.pack('>HHH', 300, 0, 0))
    data = struct.pack('>H', len(request_mac)) + request_mac + message + variables
    mac = hmac.new(TSIG_SECRET, data, hashlib.sha256).digest()[:16]
    return append_tsig(message, mac, original_id, time_signed), mac


def sign_later(message, previous_mac, original_id, time_signed):
    data = (struct.pack('>H', len(previous_mac)) + previous_mac + message +
            pack_time(time_signed) + struct.pack('>H', 300))
    mac = hmac.new(TSIG_SECRET, data, hashlib.sha256).digest()[:16]
    return append_tsig(message, mac, original_id, time_signed), mac


try:
    conn, _ = server.accept()
    length = struct.unpack('>H', read_exact(conn, 2))[0]
    query = read_exact(conn, length)
    tid = struct.unpack('>H', query[:2])[0]
    question_end = 12
    while query[question_end] != 0:
        question_end += query[question_end] + 1
    question_end += 1 + 4
    question = query[12:question_end]
    name_end = 12
    labels = []
    while query[name_end] != 0:
        size = query[name_end]
        labels.append(query[name_end + 1:name_end + 1 + size].decode('ascii', 'replace'))
        name_end += size + 1
    qname = '.'.join(labels)

    first = struct.pack('>HHHHHH', tid, 0x8400, 1, 2, 0, 0) + question
    first += record(qname, 6, 60, soa(100))
    first += record(qname, 1, 60, socket.inet_aton('10.0.6.6'))
    second = struct.pack('>HHHHHH', tid, 0x8400, 0, 2, 0, 0)
    second += record(qname, 1, 60, socket.inet_aton('10.0.6.7'))
    second += record(qname, 6, 60, soa(100))

    if tsig_mode:
        request_mac, original_id = parse_request_tsig(query)
        now = int(time.time())
        first, first_mac = sign_first(first, request_mac, original_id, now)
        second, _ = sign_later(second, first_mac, original_id, now)

    conn.sendall(struct.pack('>H', len(first)) + first)
    conn.sendall(struct.pack('>H', len(second)) + second)
    conn.close()
finally:
    server.close()
)PY";

    const char* malformed_update_script = R"PY(
import socket, struct, sys

port = int(sys.argv[1])
ready = sys.argv[2]

server = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
server.bind(('127.0.0.1', port))
with open(ready, 'w') as f:
    f.write('ready')


def read_name(data, offset):
    labels = []
    while offset < len(data) and data[offset] != 0:
        length = data[offset]
        labels.append(data[offset + 1:offset + 1 + length].decode('ascii', 'replace'))
        offset += length + 1
    return '.'.join(labels), offset + 1


while True:
    try:
        data, peer = server.recvfrom(4096)
    except OSError:
        break
    if len(data) < 12:
        continue
    tid, flags, qd, an, ns, ar = struct.unpack('>HHHHHH', data[:12])
    if qd != 1:
        continue
    qname, question_end = read_name(data, 12)
    question_end += 4
    question = data[12:question_end]

    if qname.startswith('svcb'):
        rtype = 64
        rdata = b'\x00\x01\x01\x61'
    elif qname.startswith('https'):
        rtype = 65
        rdata = b'\x00\x01\x01\x61'
    elif qname.startswith('rrsig'):
        rtype = 46
        rdata = b'\x00' * 18
    else:
        rtype = 24
        rdata = b'\x00' * 18

    response = struct.pack('>HHHHHH', tid, 0xA800, 1, 1, 0, 0)
    response += question
    response += b'\xc0\x0c'
    response += struct.pack('>HHIH', rtype, 1, 60, len(rdata))
    response += rdata
    response += b'\x00'
    server.sendto(response, peer)
)PY";

    class DnsProcessInteropTest : public ::testing::Test {
    protected:
        void SetUp() override { start_server(""); }

        void start_server(const string& mode) {
            port_ = allocate_udp_port();
            ready_file_ = make_ready_file(port_);
            filesystem::remove(ready_file_);
            child_.set_capture_stdout(true).set_capture_stderr(true);
            vector<string> args{"-u", "-c", dns_consistency_script, to_string(port_.value()), ready_file_.str()};
            if (!mode.empty()) {
                args.push_back(mode);
            }
            try {
                child_.start(python_executable(), args);
            } catch (const exception&) {
                GTEST_SKIP() << "python is not available";
                return;
            }
            if (!wait_ready(ready_file_, child_)) {
                child_.terminate();
                GTEST_SKIP() << "python DNS server did not start: " << child_.stderr_output().data();
            }
        }

        void TearDown() override {
            child_.terminate();
            child_.wait(2000);
            filesystem::remove(ready_file_);
        }

        dns_resolver::config make_config() const {
            dns_resolver::config cfg;
            cfg.server = "127.0.0.1";
            cfg.port = port_;
            cfg.timeout = milliseconds(3000);
            cfg.use_hosts = false;
            return cfg;
        }

        ports port_;
        path ready_file_;
        process child_;
    };

    class DnsBadCookieInteropTest : public DnsProcessInteropTest {
    protected:
        void SetUp() override { start_server("badcookie"); }
    };

    class DnsDotProcessInteropTest : public ::testing::Test {
    protected:
        void SetUp() override {
            if (!server_cert.exists() || !server_key.exists()) {
                GTEST_SKIP() << "test TLS certificate is missing";
            }
            port_ = allocate_tcp_port();
            ready_file_ = make_ready_file(port_);
            filesystem::remove(ready_file_);
            child_.set_capture_stdout(true).set_capture_stderr(true);
            try {
                child_.start(python_executable(), {"-u", "-c", dot_consistency_script, to_string(port_.value()),
                                                   ready_file_.str(), server_cert.str(), server_key.str()});
            } catch (const exception&) {
                GTEST_SKIP() << "python is not available";
                return;
            }
            if (!wait_ready(ready_file_, child_)) {
                child_.terminate();
                GTEST_SKIP() << "python DoT server did not start: " << child_.stderr_output().data();
            }
        }

        void TearDown() override {
            child_.terminate();
            child_.wait(2000);
            filesystem::remove(ready_file_);
        }

        ports port_{};
        path ready_file_;
        process child_;
    };

    class DnsAxfrProcessInteropTest : public ::testing::Test {
    protected:
        void SetUp() override {
            port_ = allocate_tcp_port();
            ready_file_ = make_ready_file(port_);
            filesystem::remove(ready_file_);
            child_.set_capture_stdout(true).set_capture_stderr(true);
            try {
                child_.start(python_executable(),
                             {"-u", "-c", axfr_consistency_script, to_string(port_.value()), ready_file_.str()});
            } catch (const exception&) {
                GTEST_SKIP() << "python is not available";
                return;
            }
            if (!wait_ready(ready_file_, child_)) {
                child_.terminate();
                GTEST_SKIP() << "python AXFR server did not start: " << child_.stderr_output().data();
            }
        }

        void TearDown() override {
            child_.terminate();
            child_.wait(2000);
            filesystem::remove(ready_file_);
        }

        ports port_{};
        path ready_file_;
        process child_;
    };

    class DnsAxfrTsigProcessInteropTest : public ::testing::Test {
    protected:
        void SetUp() override {
            port_ = allocate_tcp_port();
            ready_file_ = make_ready_file(port_);
            filesystem::remove(ready_file_);
            child_.set_capture_stdout(true).set_capture_stderr(true);
            try {
                child_.start(python_executable(), {"-u", "-c", axfr_consistency_script, to_string(port_.value()),
                                                   ready_file_.str(), "tsig"});
            } catch (const exception&) {
                GTEST_SKIP() << "python is not available";
                return;
            }
            if (!wait_ready(ready_file_, child_)) {
                child_.terminate();
                GTEST_SKIP() << "python TSIG AXFR server did not start: " << child_.stderr_output().data();
            }
        }

        void TearDown() override {
            child_.terminate();
            child_.wait(2000);
            filesystem::remove(ready_file_);
        }

        ports port_{};
        path ready_file_;
        process child_;
    };

    class DnsMalformedUpdateProcessInteropTest : public ::testing::Test {
    protected:
        void SetUp() override {
            port_ = allocate_udp_port();
            ready_file_ = make_ready_file(port_);
            static_cast<void>(filesystem::remove(ready_file_));
            child_.set_capture_stdout(true).set_capture_stderr(true);
            try {
                child_.start(python_executable(),
                             {"-u", "-c", malformed_update_script, to_string(port_.value()), ready_file_.str()});
            } catch (const exception&) {
                GTEST_SKIP() << "python is not available";
                return;
            }
            if (!wait_ready(ready_file_, child_)) {
                child_.terminate();
                GTEST_SKIP() << "python malformed DNS server did not start: " << child_.stderr_output().data();
            }
        }

        void TearDown() override {
            child_.terminate();
            child_.wait(2000);
            filesystem::remove(ready_file_);
        }

        ports port_;
        path ready_file_;
        process child_;
    };
} // namespace


TEST_F(DnsProcessInteropTest, EcsSeparatesCacheEntries) {
    reactor ioc;
    dns_resolver resolver(make_config(), ioc);
    resolver.set_edns_options({edns::make_client_subnet("192.0.2.0", 24)});
    const auto first = resolver.query("ecs.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    ASSERT_FALSE(first.answers.empty());
    EXPECT_EQ(first.answers[0].data, "10.0.1.0");

    resolver.set_edns_options({edns::make_client_subnet("198.51.100.0", 24)});
    const auto second = resolver.query("ecs.example", dns_record::A);
    ASSERT_TRUE(second.is_success());
    ASSERT_FALSE(second.answers.empty());
    EXPECT_EQ(second.answers[0].data, "10.0.2.0");

    resolver.set_edns_options({edns::make_client_subnet("192.0.2.0", 24)});
    const auto cached = resolver.query("ecs.example", dns_record::A);
    ASSERT_TRUE(cached.is_success());
    ASSERT_FALSE(cached.answers.empty());
    EXPECT_EQ(cached.answers[0].data, "10.0.1.0");
}

TEST_F(DnsProcessInteropTest, CookieLifecycleSurvivesMultipleQueries) {
    reactor ioc;
    auto cfg = make_config();
    cfg.use_cookies = true;
    dns_resolver resolver(cfg, ioc);

    const auto first = resolver.query("cookie1.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    ASSERT_FALSE(first.answers.empty());
    EXPECT_EQ(first.answers[0].data, "10.0.0.1");

    const auto second = resolver.query("cookie2.example", dns_record::A);
    ASSERT_TRUE(second.is_success());
    ASSERT_FALSE(second.answers.empty());
    EXPECT_EQ(second.answers[0].data, "10.0.0.2");

    const auto third = resolver.query("cookie3.example", dns_record::A);
    ASSERT_TRUE(third.is_success());
    ASSERT_FALSE(third.answers.empty());
    EXPECT_EQ(third.answers[0].data, "10.0.0.2");
}

TEST_F(DnsProcessInteropTest, StressThreeHundredMixedQueries) {
    reactor ioc;
    auto cfg = make_config();
    cfg.use_cookies = true;
    cfg.use_edns = true;
    dns_resolver resolver(cfg, ioc);
    resolver.set_max_udp_retries(1);
    const int total = 300 * dns_stress_scale();
    for (int i = 0; i < total; ++i) {
        const string name = "stress" + to_string(i) + ".example";
        const auto result = resolver.query(name.view(), dns_record::A);
        ASSERT_TRUE(result.is_success()) << "query failed at index " << i;
        ASSERT_EQ(result.answers.size(), 1U);
        EXPECT_FALSE(result.answers[0].data.empty());
    }
}

TEST_F(DnsProcessInteropTest, StressConcurrentAsyncQueries) {
    reactor ioc;
    auto cfg = make_config();
    cfg.use_edns = true;
    dns_resolver resolver(cfg, ioc);
    const int total = 64 * dns_stress_scale();
    const int concurrency = 4;
    const auto deadline = steady_clock::now() + seconds(30);
    int processed = 0;
    while (processed < total) {
        const int wave = (total - processed < concurrency) ? (total - processed) : concurrency;
        vector<shared_ptr<test::coroutine_state<dns_query_result>>> states;
        states.reserve(static_cast<size_t>(wave));
        for (int i = 0; i < wave; ++i) {
            auto state = make_shared<test::coroutine_state<dns_query_result>>();
            states.push_back(state);
            const string name = "asyncstress" + to_string(processed + i) + ".example";
            detach(spawn(any_executor(ioc.get_executor()),
                         test::coroutine_body<dns_query_result>(
                                 resolver.async_query(name.view(), dns_record::A, dns_class::internet), state)));
        }
        while (steady_clock::now() < deadline) {
            bool all_done = true;
            for (const auto& state: states) {
                if (!state->done) {
                    all_done = false;
                    break;
                }
            }
            if (all_done) {
                break;
            }
            ioc.run_one(20);
        }
        for (int i = 0; i < wave; ++i) {
            SCOPED_TRACE(processed + i);
            const auto& state = states[static_cast<size_t>(i)];
            ASSERT_TRUE(state->done);
            ASSERT_TRUE(state->outcome.has_value());
            const auto& outcome = *state->outcome;
            ASSERT_TRUE(outcome);
            ASSERT_EQ(outcome->answers.size(), 1U);
            EXPECT_FALSE(outcome->answers[0].data.empty());
        }
        processed += wave;
    }
    const auto cached = resolver.query("asyncstress0.example", dns_record::A);
    ASSERT_TRUE(cached.is_success());
    ASSERT_FALSE(cached.answers.empty());
}

TEST_F(DnsBadCookieInteropTest, RetriesAfterBadCookie) {
    reactor ioc;
    auto cfg = make_config();
    cfg.use_cookies = true;
    dns_resolver resolver(cfg, ioc);

    const auto first = resolver.query("badcookie1.example", dns_record::A);
    ASSERT_TRUE(first.is_success());
    ASSERT_FALSE(first.answers.empty());
    EXPECT_EQ(first.answers[0].data, "10.0.0.1");

    const auto second = resolver.query("badcookie2.example", dns_record::A);
    ASSERT_TRUE(second.is_success());
    ASSERT_FALSE(second.answers.empty());
    EXPECT_EQ(second.answers[0].data, "10.0.0.2");
}

TEST_F(DnsBadCookieInteropTest, AsyncRetriesAfterBadCookie) {
    reactor ioc;
    auto cfg = make_config();
    cfg.use_cookies = true;
    dns_resolver resolver(cfg, ioc);

    const auto first = test::run(
            ioc, resolver.async_query("asyncbadcookie1.example", dns_record::A, dns_class::internet), seconds(5));
    ASSERT_TRUE(first);
    ASSERT_FALSE(first->answers.empty());
    EXPECT_EQ(first->answers[0].data, "10.0.0.1");

    const auto second = test::run(
            ioc, resolver.async_query("asyncbadcookie2.example", dns_record::A, dns_class::internet), seconds(5));
    ASSERT_TRUE(second);
    ASSERT_FALSE(second->answers.empty());
    EXPECT_EQ(second->answers[0].data, "10.0.0.2");
}

TEST_F(DnsDotProcessInteropTest, DotQueryAgainstPythonServer) {
    reactor ioc;
    dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.dot_port = port_;
    cfg.use_tls = true;
    cfg.tls_server_name = "localhost";
    cfg.verify_tls = false;
    cfg.timeout = milliseconds(3000);
    cfg.use_hosts = false;
    dns_resolver resolver(cfg, ioc);

    const auto result = resolver.query("dot.example", dns_record::A);
    ASSERT_TRUE(result.is_success());
    ASSERT_FALSE(result.answers.empty());
    EXPECT_EQ(result.answers[0].data, "10.0.5.5");
}

TEST_F(DnsAxfrProcessInteropTest, AxfrAgainstPythonServer) {
    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = port_;
    cfg.timeout = milliseconds(3000);
    dns_zone_transfer client{cfg};

    const auto result = client.axfr("example.test");
    EXPECT_EQ(result.current_serial, 100U);
    EXPECT_FALSE(result.incremental);
    ASSERT_EQ(result.records.size(), 3U);
    EXPECT_EQ(result.records[0].type, dns_record::SOA);
    EXPECT_EQ(result.records[1].type, dns_record::A);
    EXPECT_EQ(result.records[2].type, dns_record::A);
    EXPECT_EQ(result.records[1].data, "10.0.6.6");
    EXPECT_EQ(result.records[2].data, "10.0.6.7");
}

TEST_F(DnsAxfrTsigProcessInteropTest, AxfrWithRootKeyAndTruncatedMac) {
    dns_zone_transfer::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = port_;
    cfg.timeout = milliseconds(3000);
    cfg.tsig_key_name = ".";
    cfg.tsig_algorithm = "hmac-sha256";
    const string secret_text = "1234567890abcdef";
    cfg.tsig_secret = byte_vector(secret_text.begin(), secret_text.end());
    cfg.tsig_fudge = seconds(300);
    dns_zone_transfer client{cfg};

    const auto result = client.axfr("example.test");
    EXPECT_EQ(result.current_serial, 100U);
    EXPECT_FALSE(result.incremental);
    ASSERT_EQ(result.records.size(), 3U);
    EXPECT_EQ(result.records[0].type, dns_record::SOA);
    EXPECT_EQ(result.records[1].type, dns_record::A);
    EXPECT_EQ(result.records[2].type, dns_record::A);
    EXPECT_EQ(result.records[1].data, "10.0.6.6");
    EXPECT_EQ(result.records[2].data, "10.0.6.7");
}

TEST_F(DnsMalformedUpdateProcessInteropTest, RejectsMalformedSvcbRecords) {
    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = port_;
    cfg.timeout = milliseconds(3000);
    dns_update_client client{cfg};
    for (const string& zone: {string("svcb.example"), string("https.example")}) {
        SCOPED_TRACE(zone.view().data());
        dns_update update(zone);
        EXPECT_THROW(static_cast<void>(client.send(update)), dns_exception);
    }
}

TEST_F(DnsMalformedUpdateProcessInteropTest, RejectsMalformedSigRecords) {
    dns_update_client::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = port_;
    cfg.timeout = milliseconds(3000);
    dns_update_client client{cfg};
    for (const string& zone: {string("sig.example"), string("rrsig.example")}) {
        SCOPED_TRACE(zone.view().data());
        dns_update update(zone);
        EXPECT_THROW(static_cast<void>(client.send(update)), dns_exception);
    }
}
