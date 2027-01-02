#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/string/string_view.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/duration.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_exception.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <NeForce/network/util/ports.hpp>
using namespace neforce;

namespace {
    struct options {
        string role;
        string transport{"tcp"};
        string version{"tls1.3"};
        string host{"127.0.0.1"};
        string peer_host{"127.0.0.1"};
        ports port;
        ports local_port;
        ports peer_port;
        string sni;
        string identity;
        string alpn;
        string cert;
        string key;
        string ca;
        string session_in;
        string session_out;
        string message{"hello-interop"};
        uint32_t connections{1};
        milliseconds timeout{5000};
        milliseconds read_timeout{2000};
        bool require_client_cert{false};
        bool verify_peer{false};
        bool verify_none{false};
        string revocation_policy{"strict"};
    };

    void usage() {
        println("interop_probe client|server [options]");
        println("  --transport tcp|udp --version tls1.2|tls1.3|dtls1.2|dtls1.3");
        println("  --host HOST --port PORT --local-port PORT --peer-host HOST --peer-port PORT");
        println("  --sni NAME --identity NAME --alpn h2,http/1.1 --cert FILE --key FILE --ca FILE");
        println("  --session-in FILE --session-out FILE --connections N --message TEXT");
        println("  --timeout-ms N --read-timeout-ms N --require-client-cert --verify-peer --verify-none");
        println("  --revocation-policy strict|required|best_effort (default: strict for protocol interop)");
    }

    bool parse_u16(const string& text, uint16_t& value) {
        try {
            const uinteger16 parsed = uinteger16::parse(text.view());
            value = static_cast<uint16_t>(parsed.value());
            return true;
        } catch (...) {
            return false;
        }
    }

    bool parse_u32(const string& text, uint32_t& value) {
        try {
            const uinteger32 parsed = uinteger32::parse(text.view());
            value = static_cast<uint32_t>(parsed.value());
            return true;
        } catch (...) {
            return false;
        }
    }

    bool parse_options(const int argc, char** argv, options& result) {
        if (argc < 2) {
            return false;
        }
        string first(argv[1]);
        if (first == "client" || first == "server") {
            result.role = move(first);
        } else if (first == "--help" || first == "-h") {
            return false;
        } else {
            result.role = first;
        }
        for (int index = (result.role == "client" || result.role == "server") ? 2 : 2; index < argc; ++index) {
            const string argument(argv[index]);
            if (argument == "--help" || argument == "-h") {
                return false;
            }
            if (argument == "--require-client-cert") {
                result.require_client_cert = true;
                continue;
            }
            if (argument == "--verify-peer") {
                result.verify_peer = true;
                continue;
            }
            if (argument == "--verify-none") {
                result.verify_none = true;
                continue;
            }
            if (index + 1 >= argc) {
                return false;
            }
            const string value(argv[++index]);
            if (argument == "--role") {
                result.role = value;
            } else if (argument == "--transport") {
                result.transport = value;
            } else if (argument == "--version") {
                result.version = value;
            } else if (argument == "--host") {
                result.host = value;
            } else if (argument == "--peer-host") {
                result.peer_host = value;
            } else if (argument == "--port") {
                uint16_t parsed_port = 0;
                if (!parse_u16(value, parsed_port)) {
                    return false;
                }
                result.port = ports(parsed_port);
            } else if (argument == "--local-port") {
                uint16_t parsed_local_port = 0;
                if (!parse_u16(value, parsed_local_port)) {
                    return false;
                }
                result.local_port = ports(parsed_local_port);
            } else if (argument == "--peer-port") {
                uint16_t parsed_peer_port = 0;
                if (!parse_u16(value, parsed_peer_port)) {
                    return false;
                }
                result.peer_port = ports(parsed_peer_port);
            } else if (argument == "--sni") {
                result.sni = value;
            } else if (argument == "--identity") {
                result.identity = value;
            } else if (argument == "--alpn") {
                result.alpn = value;
            } else if (argument == "--cert") {
                result.cert = value;
            } else if (argument == "--key") {
                result.key = value;
            } else if (argument == "--ca") {
                result.ca = value;
            } else if (argument == "--session-in") {
                result.session_in = value;
            } else if (argument == "--session-out") {
                result.session_out = value;
            } else if (argument == "--message") {
                result.message = value;
            } else if (argument == "--connections") {
                if (!parse_u32(value, result.connections) || result.connections == 0) {
                    return false;
                }
            } else if (argument == "--timeout-ms") {
                uint32_t parsed_timeout = 0;
                if (!parse_u32(value, parsed_timeout)) {
                    return false;
                }
                result.timeout = milliseconds(static_cast<milliseconds::rep>(parsed_timeout));
            } else if (argument == "--read-timeout-ms") {
                uint32_t parsed_read_timeout = 0;
                if (!parse_u32(value, parsed_read_timeout)) {
                    return false;
                }
                result.read_timeout = milliseconds(static_cast<milliseconds::rep>(parsed_read_timeout));
            } else if (argument == "--revocation-policy") {
                result.revocation_policy = value;
            } else {
                return false;
            }
        }
        return (result.role == "client" || result.role == "server") && result.port != ports::undef;
    }

    bool is_dtls_version(const string& version) { return version == "dtls1.2" || version == "dtls1.3"; }

    bool is_tls13_version(const string& version) { return version == "tls1.3" || version == "dtls1.3"; }

    tls_version protocol_version_of(const string& version) {
        return (version == "tls1.2" || version == "dtls1.2") ? tls_version::tls_1_2 : tls_version::tls_1_3;
    }

    string protocol_tag(const tls_version version) {
        return version == tls_version::tls_1_3 ? string("tls1.3") : string("tls1.2");
    }

    string bool_text(const bool value) { return value ? string("1") : string("0"); }

    string describe_error(const exception& error) {
        const char* message = error.what();
        return escape(string_view(message == nullptr ? "" : message));
    }

    bool load_session_file(const string& filename, shared_ptr<tls_session>& session) {
        if (filename.empty()) {
            return true;
        }
        file input(path(filename), false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
        if (!input.is_opened()) {
            return false;
        }
        const string bytes = input.read_binary();
        const optional<tls_session> parsed =
                tls_session::deserialize(const_byte_view(reinterpret_cast<const byte_t*>(bytes.data()), bytes.size()));
        if (!parsed) {
            return false;
        }
        session = make_shared<tls_session>(*parsed);
        return true;
    }

    bool save_session_file(const string& filename, const shared_ptr<tls_session>& session) {
        if (filename.empty() || !session) {
            return true;
        }
        const byte_vector bytes = session->serialize();
        file output(path(filename), false, file_access::write, file_shared::share_read_write,
                    file_creation::create_force);
        if (!output.is_opened()) {
            return false;
        }
        output.write(bytes.data(), bytes.size());
        output.flush();
        output.close();
        return true;
    }

    void print_handshake(const string& role, const int connection, const ssl_stream& stream) {
        string line("HANDSHAKE role=" + role + " conn=" + to_string(connection) +
                    " ok=1 protocol=" + protocol_tag(stream.protocol_version()) +
                    " cipher=" + escape(stream.cipher_name().view()) + " alpn=" +
                    (stream.alpn_negotiated().empty() ? string("none") : escape(stream.alpn_negotiated().view())) +
                    " session_reused=" + bool_text(stream.session_reused()) +
                    " session_resumable=" + bool_text(stream.session_resumable()));
        println(line);
    }

    void print_failure(const string& phase, const int connection, const string& error) {
        println("HANDSHAKE conn=" + to_string(connection) + " ok=0 phase=" + phase + " error=" + error);
    }

    ssl_context make_context(const options& args) {
        const bool server = args.role == "server";
        const bool dtls = args.transport == "udp" || is_dtls_version(args.version);
        ssl_method method = dtls ? (server ? ssl_method::dtls_server : ssl_method::dtls_client)
                                 : (server ? ssl_method::tls_server : ssl_method::tls_client);
        ssl_context context(method);
        const tls_version version = protocol_version_of(args.version);
        context.set_max_version(version);
        context.set_min_version(version);
        if (!args.cert.empty() || !args.key.empty()) {
            if (args.cert.empty() || args.key.empty() || !context.load_certificate(path(args.cert), path(args.key))) {
                throw ssl_exception("failed to load certificate/key");
            }
        } else if (server) {
            throw ssl_exception("server requires --cert and --key");
        }
        if (!args.ca.empty() && !context.load_verify_locations(path(args.ca), path())) {
            throw ssl_exception("failed to load CA");
        }
        if (server) {
            if (args.require_client_cert) {
                context.set_verify_mode(ssl_verify::peer);
                context.require_client_certificate();
            } else if (args.verify_peer) {
                context.set_verify_mode(ssl_verify::peer);
            } else {
                context.set_verify_mode(ssl_verify::none);
            }
        } else if (args.verify_none) {
            context.set_verify_mode(ssl_verify::none);
        } else if (!args.ca.empty() || args.verify_peer) {
            context.set_verify_mode(ssl_verify::peer);
        } else {
            context.set_verify_mode(ssl_verify::none);
        }
        if (args.revocation_policy == "strict") {
            context.set_revocation_policy(ssl_revocation_policy::strict);
        } else if (args.revocation_policy == "required") {
            context.set_revocation_policy(ssl_revocation_policy::required);
        } else if (args.revocation_policy == "best_effort") {
            context.set_revocation_policy(ssl_revocation_policy::best_effort);
        } else {
            throw ssl_exception("invalid revocation policy");
        }
        if (!args.alpn.empty()) {
            vector<string> protocols;
            for (const string& item: args.alpn.split(',', true)) {
                protocols.push_back(item);
            }
            if (!protocols.empty()) {
                context.set_alpn_protos(protocols);
            }
        }
        context.enable_session_reuse(true);
        if (!is_dtls_version(args.version) && !is_tls13_version(args.version)) {
            context.enable_tls12_short_connection_acceleration(true);
        }
        return context;
    }

    shared_ptr<tls_session> collect_tcp_session(ssl_socket& socket, const string& version) {
        for (int attempt = 0; attempt < 50; ++attempt) {
            shared_ptr<tls_session> session = socket.get_ssl_stream().session();
            if (session && session->resumable()) {
                return session;
            }
            if (is_tls13_version(version)) {
                socket.drain_session_tickets();
            } else {
                break;
            }
            this_thread::sleep_for(milliseconds(10));
        }
        return socket.get_ssl_stream().session();
    }

    shared_ptr<tls_session> collect_stream_session(ssl_stream& stream, const string& version) {
        for (int attempt = 0; attempt < 50; ++attempt) {
            shared_ptr<tls_session> session = stream.session();
            if (session && session->resumable()) {
                return session;
            }
            if (is_tls13_version(version)) {
                stream.poll_session_tickets();
            } else {
                break;
            }
            this_thread::sleep_for(milliseconds(10));
        }
        return stream.session();
    }

    string tail_text(const char* data, const size_t size) { return escape(string_view(data, size > 512 ? 512 : size)); }

    string data_digest(const char* data, const size_t size) {
        return SHA256::hash_hex(const_byte_view(reinterpret_cast<const byte_t*>(data), size));
    }

    int run_tcp_client(const options& args, ssl_context& context) {
        shared_ptr<tls_session> next_session;
        if (!load_session_file(args.session_in, next_session)) {
            println("RESULT ok=0 connections=0 failures=1 error=session-load-failed");
            return 1;
        }
        const optional<ip_address> remote = ip_address::parse(args.host, args.port);
        if (!remote) {
            println("RESULT ok=0 connections=0 failures=1 error=invalid-address");
            return 1;
        }
        const string identity = !args.identity.empty() ? args.identity : (!args.sni.empty() ? args.sni : args.host);
        const string sni_override = args.sni;
        uint32_t failures = 0;
        for (uint32_t connection = 0; connection < args.connections; ++connection) {
            try {
                ssl_socket client;
                client.open();
                if (!client.connect(*remote, args.timeout)) {
                    print_failure("connect", static_cast<int>(connection + 1), "connect-failed");
                    ++failures;
                    break;
                }
                client.init_client_ssl(context, identity, next_session, args.timeout, sni_override);
                print_handshake("client", static_cast<int>(connection + 1), client.get_ssl_stream());
                client.set_receive_timeout(args.read_timeout);
                if (!args.message.empty()) {
                    const ssize_t sent = client.send({args.message.data(), args.message.size()});
                    println("SEND conn=" + to_string(connection + 1) + " bytes=" + to_string(sent >= 0 ? sent : 0));
                }
                char buffer[8192];
                const ssize_t received = client.receive({buffer, sizeof(buffer)});
                if (received > 0) {
                    println("DATA conn=" + to_string(connection + 1) + " bytes=" + to_string(received) +
                            " text=" + tail_text(buffer, static_cast<size_t>(received)) +
                            " sha256=" + data_digest(buffer, static_cast<size_t>(received)));
                } else {
                    println("DATA conn=" + to_string(connection + 1) + " bytes=0");
                }
                shared_ptr<tls_session> session = collect_tcp_session(client, args.version);
                if (session) {
                    next_session = session;
                    if (!args.session_out.empty() && !save_session_file(args.session_out, session)) {
                        println("SESSION conn=" + to_string(connection + 1) + " ok=0 error=session-save-failed");
                    } else {
                        println("SESSION conn=" + to_string(connection + 1) + " ok=1");
                    }
                } else {
                    println("SESSION conn=" + to_string(connection + 1) + " ok=0 error=no-session");
                }
                client.get_ssl_stream().shutdown();
                client.close();
            } catch (const exception& error) {
                print_failure("handshake", static_cast<int>(connection + 1), describe_error(error));
                ++failures;
                break;
            }
        }
        const uint32_t succeeded = args.connections - failures;
        println("RESULT ok=" + bool_text(failures == 0) + " connections=" + to_string(succeeded) +
                " failures=" + to_string(failures));
        return failures == 0 ? 0 : 1;
    }

    int run_tcp_server(const options& args, ssl_context& context) {
        const optional<ip_address> bind_address = ip_address::parse(args.host, args.port);
        if (!bind_address) {
            println("RESULT ok=0 connections=0 failures=1 error=invalid-address");
            return 1;
        }
        tcp_acceptor acceptor;
        acceptor.open(*bind_address);
        println("LISTEN role=server transport=tcp protocol=" + args.version + " host=" + args.host +
                " port=" + to_string(args.port.value()));
        uint32_t failures = 0;
        for (uint32_t connection = 0; connection < args.connections; ++connection) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(context, args.timeout);
                print_handshake("server", static_cast<int>(connection + 1), socket.get_ssl_stream());
                socket.set_receive_timeout(args.read_timeout);
                char buffer[8192];
                const ssize_t received = socket.receive({buffer, sizeof(buffer)});
                if (received > 0) {
                    println("DATA conn=" + to_string(connection + 1) + " bytes=" + to_string(received) +
                            " text=" + tail_text(buffer, static_cast<size_t>(received)) +
                            " sha256=" + data_digest(buffer, static_cast<size_t>(received)));
                    const ssize_t written = socket.send({buffer, static_cast<size_t>(received)});
                    println("ECHO conn=" + to_string(connection + 1) + " ok=" + bool_text(written == received) +
                            " bytes=" + to_string(written >= 0 ? written : 0));
                } else {
                    println("DATA conn=" + to_string(connection + 1) + " bytes=0");
                }
                socket.get_ssl_stream().shutdown();
                socket.close();
            } catch (const exception& error) {
                print_failure("handshake", static_cast<int>(connection + 1), describe_error(error));
                ++failures;
            }
        }
        const uint32_t succeeded = args.connections - failures;
        println("RESULT ok=" + bool_text(failures == 0) + " connections=" + to_string(succeeded) +
                " failures=" + to_string(failures));
        return failures == 0 ? 0 : 1;
    }

    int run_udp_client(const options& args, ssl_context& context) {
        shared_ptr<tls_session> next_session;
        if (!load_session_file(args.session_in, next_session)) {
            println("RESULT ok=0 connections=0 failures=1 error=session-load-failed");
            return 1;
        }
        const optional<ip_address> remote = ip_address::parse(args.host, args.port);
        const optional<ip_address> local = ip_address::parse("127.0.0.1", args.local_port);
        if (!remote || !local) {
            println("RESULT ok=0 connections=0 failures=1 error=invalid-address");
            return 1;
        }
        const string identity = !args.identity.empty() ? args.identity : (!args.sni.empty() ? args.sni : args.host);
        uint32_t failures = 0;
        for (uint32_t connection = 0; connection < args.connections; ++connection) {
            try {
                udp_socket socket;
                socket.open(ip_family::inet4);
                socket.bind(*local);
                socket.connect(*remote);
                socket.set_receive_timeout(args.read_timeout);
                ssl_stream stream(context);
                stream.set_fd(socket.native_handle());
                if (!identity.empty()) {
                    stream.set_peer_identity(identity);
                }
                if (!args.sni.empty()) {
                    stream.set_sni_hostname(args.sni);
                }
                if (next_session) {
                    stream.set_session(next_session);
                }
                if (!stream.connect()) {
                    print_failure("handshake", static_cast<int>(connection + 1), escape(stream.last_error().view()));
                    ++failures;
                    break;
                }
                print_handshake("client", static_cast<int>(connection + 1), stream);
                if (!args.message.empty()) {
                    const ssize_t sent = stream.write(args.message.data(), args.message.size());
                    println("SEND conn=" + to_string(connection + 1) + " bytes=" + to_string(sent >= 0 ? sent : 0));
                }
                char buffer[8192];
                const ssize_t received = stream.read(buffer, sizeof(buffer));
                if (received > 0) {
                    println("DATA conn=" + to_string(connection + 1) + " bytes=" + to_string(received) +
                            " text=" + tail_text(buffer, static_cast<size_t>(received)) +
                            " sha256=" + data_digest(buffer, static_cast<size_t>(received)));
                } else {
                    println("DATA conn=" + to_string(connection + 1) + " bytes=0");
                }
                shared_ptr<tls_session> session = collect_stream_session(stream, args.version);
                if (session) {
                    next_session = session;
                    if (!args.session_out.empty() && !save_session_file(args.session_out, session)) {
                        println("SESSION conn=" + to_string(connection + 1) + " ok=0 error=session-save-failed");
                    } else {
                        println("SESSION conn=" + to_string(connection + 1) + " ok=1");
                    }
                }
                stream.shutdown();
                stream.close();
                socket.close();
            } catch (const exception& error) {
                print_failure("handshake", static_cast<int>(connection + 1), describe_error(error));
                ++failures;
                break;
            }
        }
        const uint32_t succeeded = args.connections - failures;
        println("RESULT ok=" + bool_text(failures == 0) + " connections=" + to_string(succeeded) +
                " failures=" + to_string(failures));
        return failures == 0 ? 0 : 1;
    }

    int run_udp_server(const options& args, ssl_context& context) {
        if (args.peer_port == ports::undef) {
            println("RESULT ok=0 connections=0 failures=1 error=udp-server-requires-peer-port");
            return 1;
        }
        const optional<ip_address> bind_address = ip_address::parse(args.host, args.port);
        const optional<ip_address> peer_address = ip_address::parse(args.peer_host, args.peer_port);
        if (!bind_address || !peer_address) {
            println("RESULT ok=0 connections=0 failures=1 error=invalid-address");
            return 1;
        }
        udp_socket socket;
        socket.open(ip_family::inet4);
        socket.bind(*bind_address);
        socket.connect(*peer_address);
        socket.set_receive_timeout(args.read_timeout);
        println("LISTEN role=server transport=udp protocol=" + args.version + " host=" + args.host +
                " port=" + to_string(args.port.value()) + " peer_port=" + to_string(args.peer_port.value()));
        uint32_t failures = 0;
        for (uint32_t connection = 0; connection < args.connections; ++connection) {
            try {
                ssl_stream stream(context);
                stream.set_fd(socket.native_handle());
                stream.accept();
                print_handshake("server", static_cast<int>(connection + 1), stream);
                char buffer[8192];
                const ssize_t received = stream.read(buffer, sizeof(buffer));
                if (received > 0) {
                    println("DATA conn=" + to_string(connection + 1) + " bytes=" + to_string(received) +
                            " text=" + tail_text(buffer, static_cast<size_t>(received)) +
                            " sha256=" + data_digest(buffer, static_cast<size_t>(received)));
                    const ssize_t written = stream.write(buffer, static_cast<size_t>(received));
                    println("ECHO conn=" + to_string(connection + 1) + " ok=" + bool_text(written == received) +
                            " bytes=" + to_string(written >= 0 ? written : 0));
                } else {
                    println("DATA conn=" + to_string(connection + 1) + " bytes=0");
                }
                stream.shutdown();
                stream.close();
            } catch (const exception& error) {
                print_failure("handshake", static_cast<int>(connection + 1), describe_error(error));
                ++failures;
            }
        }
        socket.close();
        const uint32_t succeeded = args.connections - failures;
        println("RESULT ok=" + bool_text(failures == 0) + " connections=" + to_string(succeeded) +
                " failures=" + to_string(failures));
        return failures == 0 ? 0 : 1;
    }
} // namespace


int main(const int argc, char** argv) {
    for (int index = 1; index < argc; ++index) {
        const string_view argument(argv[index]);
        if (argument == "--help" || argument == "-h") {
            usage();
            return 0;
        }
    }
    options args;
    if (!parse_options(argc, argv, args)) {
        usage();
        return 2;
    }
    try {
        ssl_context context = make_context(args);
        const bool dtls = args.transport == "udp" || is_dtls_version(args.version);
        if (args.role == "client") {
            return dtls ? run_udp_client(args, context) : run_tcp_client(args, context);
        }
        return dtls ? run_udp_server(args, context) : run_tcp_server(args, context);
    } catch (const exception& error) {
        println("RESULT ok=0 connections=0 failures=1 error=" + describe_error(error));
        return 1;
    }
}
