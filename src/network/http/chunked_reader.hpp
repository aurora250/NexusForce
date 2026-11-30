#ifndef NEFORCE_NETWORK_HTTP_CHUNKED_READER_HPP__
#define NEFORCE_NETWORK_HTTP_CHUNKED_READER_HPP__
#include <NeForce/core/container/unordered_map.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/utility/byte_size.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/network/http/http_constants.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

class chunked_body_reader {
public:
    byte_size max_chunk_size{1_MB};
    byte_size max_total_size{100_MB};
    milliseconds read_timeout{30000};

    explicit chunked_body_reader(tcp_socket& socket) :
    socket_(&socket) {}

    bool next_chunk(byte_vector& out) {
        if (complete_) {
            return false;
        }

        string size_line;
        if (!read_line(size_line)) {
            NEFORCE_THROW_EXCEPTION(http_exception("Failed to read chunk size"));
        }

        const size_t chunk_size = parse_chunk_size(size_line.view());

        if (chunk_size == 0) {
            parse_trailers();
            complete_ = true;
            return false;
        }

        if (chunk_size > max_chunk_size.bytes()) {
            NEFORCE_THROW_EXCEPTION(http_exception("Chunk exceeds max_chunk_size"));
        }

        total_read_ += byte_size{chunk_size};
        if (total_read_.bytes() > max_total_size.bytes()) {
            NEFORCE_THROW_EXCEPTION(http_exception("Total chunked body exceeds max_total_size"));
        }

        out.resize(chunk_size);
        ssize_t total_received = 0;
        while (compare_less(total_received, chunk_size)) {
            const ssize_t n = socket_->receive(memory_view<char>{reinterpret_cast<char*>(out.data()) + total_received,
                                                                 chunk_size - static_cast<size_t>(total_received)});
            if (n <= 0) {
                NEFORCE_THROW_EXCEPTION(http_exception("Failed to read complete chunk data"));
            }
            total_received += n;
        }

        string crlf;
        if (!read_line(crlf)) {
            NEFORCE_THROW_EXCEPTION(http_exception("Missing CRLF after chunk data"));
        }

        return true;
    }

    NEFORCE_NODISCARD const unordered_map<string, string>& trailers() const noexcept { return trailers_; }
    NEFORCE_NODISCARD byte_size total_read() const noexcept { return total_read_; }
    NEFORCE_NODISCARD bool is_complete() const noexcept { return complete_; }

private:
    tcp_socket* socket_;
    byte_size total_read_{0};
    bool complete_{false};
    bool trailers_parsed_{false};
    unordered_map<string, string> trailers_;
    byte_vector buffer_;

    static size_t parse_chunk_size(string_view line) {
        const auto semi = line.find(';');
        if (semi != string_view::npos) {
            line = line.substr(0, semi);
        }

        while (!line.empty() && (line[0] == ' ' || line[0] == '\t')) {
            line = line.substr(1);
        }

        if (line.empty()) {
            NEFORCE_THROW_EXCEPTION(http_exception("Empty chunk size"));
        }

        return hexadecimal::parse(line).value();
    }

    bool read_line(string& line) {
        line.clear();
        char c = '\0';
        while (true) {
            const auto n = socket_->receive({&c, 1}, 1);
            if (n != 1) {
                return false;
            }
            if (c == '\n') {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                return true;
            }
            line += c;
            if (line.size() > 4096) {
                NEFORCE_THROW_EXCEPTION(http_exception("Chunk header line too long"));
            }
        }
    }

    void parse_trailers() {
        if (trailers_parsed_) {
            return;
        }
        trailers_parsed_ = true;

        string line;
        while (read_line(line)) {
            if (line.empty()) {
                break;
            }
            const auto colon = line.find(':');
            if (colon != string::npos) {
                const string_view key = line.view(0, colon);
                string_view value = line.view(colon + 1);
                while (!value.empty() && value[0] == ' ') {
                    value = value.substr(1);
                }
                trailers_[key] = value;
            }
        }
    }
};

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_CHUNKED_READER_HPP__
