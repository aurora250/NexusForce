#include <NeForce/core/container/map.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/smtp/smtp_security.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <openssl/evp.h>
#include <openssl/x509.h>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr int spf_max_dns_lookups = 10;
    constexpr int spf_max_recursion_depth = 10;
    constexpr size_t dkim_signature_limit = 32;
    constexpr size_t dns_name_walk_limit = 8;

    bool is_wsp(const char chr) noexcept { return chr == ' ' || chr == '\t'; }

    string strip_wsp(const string_view text) {
        string result;
        result.reserve(text.size());
        for (const char chr: text) {
            if (!is_space(chr)) {
                result += chr;
            }
        }
        return result;
    }

    string strip_wsp(const string& text) { return strip_wsp(text.view()); }

    bool istarts_with(const string_view value, const string_view prefix) {
        if (value.size() < prefix.size()) {
            return false;
        }
        for (size_t i = 0; i < prefix.size(); ++i) {
            if (to_lowercase(value[i]) != to_lowercase(prefix[i])) {
                return false;
            }
        }
        return true;
    }

    bool istarts_with(const string& value, const string_view prefix) { return istarts_with(value.view(), prefix); }

    size_t find_icase(const string_view haystack, const string_view needle) {
        if (needle.empty() || needle.size() > haystack.size()) {
            return string::npos;
        }
        const size_t last = haystack.size() - needle.size();
        for (size_t i = 0; i <= last; ++i) {
            bool matched = true;
            for (size_t j = 0; j < needle.size(); ++j) {
                if (to_lowercase(haystack[i + j]) != to_lowercase(needle[j])) {
                    matched = false;
                    break;
                }
            }
            if (matched) {
                return i;
            }
        }
        return string::npos;
    }

    size_t find_icase(const string& haystack, const string& needle) {
        return find_icase(haystack.view(), needle.view());
    }

    size_t find_icase(const string& haystack, const char* needle) {
        return find_icase(haystack.view(), string_view(needle));
    }

    string normalize_domain(const string_view domain) {
        string value = domain.trim();
        while (!value.empty() && (value.front() == '<' || value.front() == '"')) {
            value = value.substr(1);
        }
        while (!value.empty() && (value.back() == '>' || value.back() == '"' || value.back() == '.')) {
            value.pop_back();
        }
        if (istarts_with(value, "mailto:")) {
            value = value.substr(7);
        }
        while (!value.empty() && (value.back() == '.' || value.back() == ' ' || value.back() == '\t')) {
            value.pop_back();
        }
        return value.lowercase();
    }

    string normalize_domain(const string& domain) { return normalize_domain(domain.view()); }

    string address_domain(const string_view address) {
        string_view value = address.trim();
        const size_t open = value.find('<');
        const size_t close = value.find('>');
        if (open != string::npos && close != string::npos && close > open) {
            value = value.substr(open + 1, close - open - 1);
        }
        const size_t at = value.rfind('@');
        if (at == string::npos) {
            return {};
        }
        return normalize_domain(value.substr(at + 1));
    }

    string address_domain(const string& address) { return address_domain(address.view()); }

    string normalize_address(const string_view address) {
        string value = address.trim();
        const size_t open = value.find('<');
        const size_t close = value.find('>');
        if (open != string::npos && close != string::npos && close > open) {
            value = value.substr(open + 1, close - open - 1);
        }
        return value.trim().lowercase();
    }

    string normalize_address(const string& address) { return normalize_address(address.view()); }

    vector<string> split_ws(const string_view text) {
        vector<string> parts;
        size_t pos = 0;
        while (pos < text.size()) {
            while (pos < text.size() && is_space(text[pos])) {
                ++pos;
            }
            const size_t begin = pos;
            while (pos < text.size() && !is_space(text[pos])) {
                ++pos;
            }
            if (pos > begin) {
                parts.push_back(string(text.substr(begin, pos - begin)));
            }
        }
        return parts;
    }

    vector<string> split_ws(const string& text) { return split_ws(text.view()); }

    string normalize_crlf(const string_view text) {
        string result;
        result.reserve(text.size() + text.size() / 16 + 2);
        for (size_t i = 0; i < text.size(); ++i) {
            const char chr = text[i];
            if (chr == '\r') {
                if (i + 1 < text.size() && text[i + 1] == '\n') {
                    result += "\r\n";
                    ++i;
                } else {
                    result += "\r\n";
                }
            } else if (chr == '\n') {
                result += "\r\n";
            } else {
                result += chr;
            }
        }
        return result;
    }

    string normalize_crlf(const string& text) { return normalize_crlf(text.view()); }

    // TODO: using base64 instead

    unsigned char base64_value(const char chr) noexcept {
        if (chr >= 'A' && chr <= 'Z') {
            return static_cast<unsigned char>(chr - 'A');
        }
        if (chr >= 'a' && chr <= 'z') {
            return static_cast<unsigned char>(chr - 'a' + 26);
        }
        if (chr >= '0' && chr <= '9') {
            return static_cast<unsigned char>(chr - '0' + 52);
        }
        if (chr == '+' || chr == '-') {
            return 62;
        }
        if (chr == '/' || chr == '_') {
            return 63;
        }
        return 0xFF;
    }

    bool base64_decode_loose(const string_view text, byte_vector& output) {
        output.clear();
        uint32_t accumulator = 0;
        int bits = -8;
        bool padding_seen = false;
        for (const char chr: text) {
            if (is_space(chr)) {
                continue;
            }
            if (chr == '=') {
                padding_seen = true;
                continue;
            }
            if (padding_seen) {
                return false;
            }
            const unsigned char value = base64_value(chr);
            if (value == 0xFF) {
                return false;
            }
            accumulator = ((accumulator << 6) | value) & 0x00FFFFFFU;
            bits += 6;
            if (bits >= 0) {
                output.push_back(static_cast<byte_t>((accumulator >> bits) & 0xFFU));
                bits -= 8;
            }
        }
        return true;
    }

    bool base64_decode_loose(const string& text, byte_vector& output) {
        return base64_decode_loose(text.view(), output);
    }

    bool parse_uint(const string_view text, uint64_t& value) {
        const string_view trimmed = text.trim();
        if (trimmed.empty()) {
            return false;
        }
        uint64_t result = 0;
        for (const char chr: trimmed) {
            if (chr < '0' || chr > '9') {
                return false;
            }
            if (result > (numeric_traits<uint64_t>::max() - static_cast<uint64_t>(chr - '0')) / 10U) {
                return false;
            }
            result = result * 10U + static_cast<uint64_t>(chr - '0');
        }
        value = result;
        return true;
    }

    bool parse_uint(const string& text, uint64_t& value) { return parse_uint(text.view(), value); }

    struct ip_bytes {
        bool valid{false};
        bool ipv6{false};
        byte_vector bytes;
    };

    ip_bytes parse_ip(const string_view text) {
        ip_bytes result;
        const optional<ip_address> parsed = ip_address::parse(string(text));
        if (!parsed) {
            return result;
        }
        if (parsed->is_ipv4()) {
            const auto& address = parsed->address().get<::sockaddr_in>();
            const auto* raw = reinterpret_cast<const byte_t*>(&address.sin_addr.s_addr);
            result.bytes.push_back(raw[0]);
            result.bytes.push_back(raw[1]);
            result.bytes.push_back(raw[2]);
            result.bytes.push_back(raw[3]);
            result.ipv6 = false;
            result.valid = true;
        } else if (parsed->is_ipv6()) {
            const auto& address = parsed->address().get<::sockaddr_in6>();
            for (size_t i = 0; i < 16; ++i) {
                result.bytes.push_back(address.sin6_addr.s6_addr[i]);
            }
            result.ipv6 = true;
            result.valid = true;
        }
        return result;
    }

    ip_bytes parse_ip(const string& text) { return parse_ip(text.view()); }

    bool prefix_matches(const byte_vector& value, const byte_vector& network, const uint8_t prefix) {
        if (value.size() != network.size()) {
            return false;
        }
        const size_t full_bytes = prefix / 8U;
        const auto remainder = static_cast<uint8_t>(prefix % 8U);
        for (size_t i = 0; i < full_bytes && i < value.size(); ++i) {
            if (value[i] != network[i]) {
                return false;
            }
        }
        if (remainder != 0 && full_bytes < value.size()) {
            const auto mask = static_cast<uint8_t>(0xFFU << (8U - remainder));
            if ((value[full_bytes] & mask) != (network[full_bytes] & mask)) {
                return false;
            }
        }
        return true;
    }

    bool match_address_text(const string_view candidate, const ip_bytes& client, const uint8_t prefix4,
                            const uint8_t prefix6) {
        const ip_bytes address = parse_ip(candidate.trim());
        if (!address.valid || address.ipv6 != client.ipv6) {
            return false;
        }
        return prefix_matches(client.bytes, address.bytes, client.ipv6 ? prefix6 : prefix4);
    }

    bool match_address_text(const string& candidate, const ip_bytes& client, const uint8_t prefix4,
                            const uint8_t prefix6) {
        return match_address_text(candidate.view(), client, prefix4, prefix6);
    }

    bool match_address_records(const optional<string>& records, const ip_bytes& client, const uint8_t prefix4,
                               const uint8_t prefix6) {
        if (!records) {
            return false;
        }
        for (const string& line: records->split_line()) {
            if (match_address_text(line, client, prefix4, prefix6)) {
                return true;
            }
        }
        return false;
    }

    bool parse_cidr_suffix(const string_view suffix, uint8_t& cidr4, uint8_t& cidr6, bool& has4, bool& has6) {
        has4 = false;
        has6 = false;
        if (suffix.empty()) {
            return true;
        }
        if (suffix[0] != '/') {
            return false;
        }
        size_t pos = 1;
        if (pos < suffix.size() && suffix[pos] == '/') {
            ++pos;
            const string_view digits = suffix.substr(pos);
            uint64_t value = 0;
            if (!parse_uint(digits, value) || value > 128) {
                return false;
            }
            cidr6 = static_cast<uint8_t>(value);
            has6 = true;
            return true;
        }
        const size_t next = suffix.find('/', pos);
        const string_view digits = next == string::npos ? suffix.substr(pos) : suffix.substr(pos, next - pos);
        uint64_t value = 0;
        if (!parse_uint(digits, value) || value > 32) {
            return false;
        }
        cidr4 = static_cast<uint8_t>(value);
        has4 = true;
        if (next == string::npos) {
            return true;
        }
        const string_view tail = suffix.substr(next);
        if (tail.size() < 2 || tail[0] != '/' || tail[1] != '/') {
            return false;
        }
        uint64_t value6 = 0;
        if (!parse_uint(tail.substr(2), value6) || value6 > 128) {
            return false;
        }
        cidr6 = static_cast<uint8_t>(value6);
        has6 = true;
        return true;
    }

    bool parse_cidr_suffix(const string& suffix, uint8_t& cidr4, uint8_t& cidr6, bool& has4, bool& has6) {
        return parse_cidr_suffix(suffix.view(), cidr4, cidr6, has4, has6);
    }

    bool valid_domain_spec(const string_view domain) {
        if (domain.empty() || domain.find('%') != string::npos) {
            return false;
        }
        for (const char chr: domain) {
            const bool accepted = (chr >= 'a' && chr <= 'z') || (chr >= 'A' && chr <= 'Z') ||
                                  (chr >= '0' && chr <= '9') || chr == '-' || chr == '.' || chr == '_';
            if (!accepted) {
                return false;
            }
        }
        return true;
    }

    bool valid_domain_spec(const string& domain) { return valid_domain_spec(domain.view()); }

    /** SPF term kinds. */
    enum class spf_term_kind {
        all,
        ip4,
        ip6,
        a,
        mx,
        include,
        exists,
        redirect,
        exp,
        ignored
    };

    struct spf_term {
        spf_term_kind kind{spf_term_kind::ignored};
        char qualifier{'+'};
        string argument;
        string raw;
    };

    bool parse_spf_term(const string_view text_in, spf_term& term) {
        const string_view raw = text_in.trim();
        if (raw.empty()) {
            return false;
        }
        term = spf_term{};
        term.raw = raw;

        size_t pos = 0;
        char qualifier = '+';
        bool has_qualifier = false;
        if (raw[pos] == '+' || raw[pos] == '-' || raw[pos] == '~' || raw[pos] == '?') {
            qualifier = raw[pos];
            has_qualifier = true;
            ++pos;
        }
        if (pos >= raw.size()) {
            return false;
        }

        const string_view body(raw.data() + pos, raw.size() - pos);
        const size_t colon = body.find(':');
        const size_t slash = body.find('/');
        const size_t equal = body.find('=');
        const bool is_modifier = equal != string::npos && (colon == string::npos || equal < colon) &&
                                 (slash == string::npos || equal < slash);

        size_t name_end = body.size();
        if (colon != string::npos) {
            name_end = colon;
        }
        if (slash != string::npos && slash < name_end) {
            name_end = slash;
        }
        if (equal != string::npos && equal < name_end) {
            name_end = equal;
        }
        string name = body.substr(0, name_end);
        name.lowercase();
        if (name.empty()) {
            return false;
        }

        if (is_modifier) {
            if (has_qualifier) {
                return false;
            }
            const string_view value = body.substr(equal + 1).trim();
            if (name == "redirect") {
                term.kind = spf_term_kind::redirect;
                term.argument = value;
                return !value.empty();
            }
            if (name == "exp") {
                term.kind = spf_term_kind::exp;
                term.argument = value;
                return !value.empty();
            }
            term.kind = spf_term_kind::ignored;
            return true;
        }

        term.qualifier = qualifier;
        if (name == "all") {
            term.kind = spf_term_kind::all;
            return name_end == body.size();
        }
        if (name == "ip4" || name == "ip6") {
            if (colon == string::npos) {
                return false;
            }
            string value = body.substr(colon + 1).trim();
            if (value.empty()) {
                return false;
            }
            term.kind = name == "ip4" ? spf_term_kind::ip4 : spf_term_kind::ip6;
            term.argument = move(value);
            return true;
        }
        if (name == "a" || name == "mx") {
            term.kind = name == "a" ? spf_term_kind::a : spf_term_kind::mx;
            term.argument = string(body.substr(name_end));
            return true;
        }
        if (name == "include" || name == "exists") {
            if (colon == string::npos) {
                return false;
            }
            string value = body.substr(colon + 1).trim();
            if (value.empty()) {
                return false;
            }
            term.kind = name == "include" ? spf_term_kind::include : spf_term_kind::exists;
            term.argument = move(value);
            return true;
        }
        return false;
    }

    bool parse_spf_term(const string& text_in, spf_term& term) { return parse_spf_term(text_in.view(), term); }

    spf_status spf_status_from_qualifier(const char qualifier, const spf_status matched) {
        if (matched != spf_status::pass) {
            return matched;
        }
        switch (qualifier) {
            case '-':
                return spf_status::fail;
            case '~':
                return spf_status::softfail;
            case '?':
                return spf_status::neutral;
            default:
                return spf_status::pass;
        }
    }

    string spf_status_text(const spf_status status) {
        switch (status) {
            case spf_status::none:
                return "none";
            case spf_status::neutral:
                return "neutral";
            case spf_status::pass:
                return "pass";
            case spf_status::fail:
                return "fail";
            case spf_status::softfail:
                return "softfail";
            case spf_status::temperror:
                return "temperror";
            case spf_status::permerror:
                return "permerror";
        }
        return "unknown";
    }

    struct spf_a_spec {
        string target;
        uint8_t cidr4{32};
        uint8_t cidr6{128};
        bool valid{true};
    };

    spf_a_spec parse_spf_a_spec(const string_view suffix, const string& current_domain) {
        spf_a_spec spec;
        spec.target = current_domain;
        string_view rest = suffix;
        if (!rest.empty() && rest[0] == ':') {
            const size_t slash = rest.find('/', 1);
            const string_view target = slash == string::npos ? rest.substr(1) : rest.substr(1, slash - 1);
            spec.target = normalize_domain(target);
            rest = slash == string::npos ? string_view{} : rest.substr(slash);
        } else if (!rest.empty() && rest[0] != '/') {
            spec.valid = false;
            return spec;
        }
        if (!valid_domain_spec(spec.target)) {
            spec.valid = false;
            return spec;
        }
        bool has4 = false;
        bool has6 = false;
        uint8_t cidr4 = 32;
        uint8_t cidr6 = 128;
        if (!parse_cidr_suffix(rest, cidr4, cidr6, has4, has6)) {
            spec.valid = false;
            return spec;
        }
        if (has4) {
            spec.cidr4 = cidr4;
        }
        if (has6) {
            spec.cidr6 = cidr6;
        }
        return spec;
    }

    spf_a_spec parse_spf_a_spec(const string& suffix, const string& current_domain) {
        return parse_spf_a_spec(suffix.view(), current_domain);
    }

    struct mail_header {
        string name;
        string raw;
        string value;
    };

    struct mail_layout {
        vector<mail_header> headers;
        string body;
    };

    mail_layout parse_mail(const string_view raw_message) {
        mail_layout layout;
        const string message = normalize_crlf(raw_message);
        const size_t separator = message.find("\r\n\r\n");
        string header_block;
        if (separator == string::npos) {
            header_block = message;
        } else {
            header_block = message.substr(0, separator);
            layout.body = message.substr(separator + 4);
        }

        size_t pos = 0;
        while (pos < header_block.size()) {
            const size_t eol = header_block.find("\r\n", pos);
            const size_t end = eol == string::npos ? header_block.size() : eol;
            const string_view line(header_block.data() + pos, end - pos);
            if (!line.empty() && (line[0] == ' ' || line[0] == '\t') && !layout.headers.empty()) {
                layout.headers.back().raw += "\r\n";
                layout.headers.back().raw += string(line);
                layout.headers.back().value += "\r\n";
                layout.headers.back().value += string(line);
            } else if (!line.empty()) {
                const size_t colon = line.find(':');
                if (colon != string::npos) {
                    mail_header header;
                    header.name = string(line.substr(0, colon).trim()).lowercase();
                    header.value = string(line.substr(colon + 1));
                    header.raw = string(line);
                    layout.headers.push_back(header);
                }
            }
            if (eol == string::npos) {
                break;
            }
            pos = eol + 2;
        }
        return layout;
    }

    mail_layout parse_mail(const string& raw_message) { return parse_mail(raw_message.view()); }

    const mail_header* find_header(const mail_layout& layout, const string_view name) {
        for (const mail_header& header: layout.headers) {
            if (header.name == name) {
                return &header;
            }
        }
        return nullptr;
    }

    string canonicalize_header(const mail_header& header, const bool relaxed) {
        if (!relaxed) {
            return header.raw + "\r\n";
        }
        string unfolded;
        unfolded.reserve(header.value.size());
        for (size_t i = 0; i < header.value.size(); ++i) {
            if (header.value[i] == '\r' && i + 2 < header.value.size() && header.value[i + 1] == '\n' &&
                is_wsp(header.value[i + 2])) {
                ++i;
                unfolded += header.value[++i];
                continue;
            }
            unfolded += header.value[i];
        }
        string collapsed;
        collapsed.reserve(unfolded.size());
        bool pending_space = false;
        for (const char chr: unfolded) {
            if (is_wsp(chr)) {
                pending_space = true;
                continue;
            }
            if (pending_space && !collapsed.empty()) {
                collapsed += ' ';
            }
            pending_space = false;
            collapsed += chr;
        }
        return header.name + ":" + collapsed + "\r\n";
    }

    string canonicalize_body(const string& body, const bool relaxed) {
        vector<string> lines = body.split_line();
        if (relaxed) {
            for (string& line: lines) {
                string reduced;
                reduced.reserve(line.size());
                bool pending_space = false;
                for (const char chr: line) {
                    if (is_wsp(chr)) {
                        pending_space = true;
                        continue;
                    }
                    if (pending_space) {
                        reduced += ' ';
                    }
                    pending_space = false;
                    reduced += chr;
                }
                line = reduced;
            }
        }
        while (!lines.empty() && lines.back().empty()) {
            lines.pop_back();
        }
        if (lines.empty()) {
            return relaxed ? string{} : string("\r\n");
        }
        string result;
        for (const string& line: lines) {
            result += line;
            result += "\r\n";
        }
        return result;
    }

    byte_vector hash_data(const string_view data, const bool use_sha1) {
        const cbyte_view view{reinterpret_cast<const byte_t*>(data.data()), data.size()};
        return use_sha1 ? SHA1::hash(view) : SHA256::hash(view);
    }

    byte_vector hash_data(const string& data, const bool use_sha1) { return hash_data(data.view(), use_sha1); }

    bool parse_tag_list(const string_view text, map<string, string>& tags) {
        size_t pos = 0;
        while (pos <= text.size()) {
            const size_t next = text.find(';', pos);
            const size_t end = next == string::npos ? text.size() : next;
            const string segment = text.substr(pos, end - pos).trim();
            if (!segment.empty()) {
                const size_t equal = segment.find('=');
                if (equal == string::npos) {
                    return false;
                }
                const string key = strip_wsp(segment.substr(0, equal)).lowercase();
                if (key.empty() || tags.find(key) != tags.end()) {
                    return false;
                }
                tags[key] = segment.substr(equal + 1).trim();
            }
            if (next == string::npos) {
                break;
            }
            pos = next + 1;
        }
        return true;
    }

    bool parse_tag_list(const string& text, map<string, string>& tags) { return parse_tag_list(text.view(), tags); }

    string tag_value(const map<string, string>& tags, const char* key) {
        const auto iterator = tags.find(string(key));
        return iterator == tags.end() ? string{} : strip_wsp(iterator->second);
    }

    bool tag_present(const map<string, string>& tags, const char* key) { return tags.find(string(key)) != tags.end(); }

    string modify_signature_b(const mail_header& signature) {
        string raw = signature.raw;
        const size_t colon = raw.find(':');
        if (colon == string::npos) {
            return raw;
        }
        string value = signature.value;
        size_t pos = 0;
        while (pos <= value.size()) {
            const size_t next = value.find(';', pos);
            const size_t end = next == string::npos ? value.size() : next;
            const string_view segment(value.data() + pos, end - pos);
            const size_t equal = segment.find('=');
            if (equal != string::npos) {
                const string key = strip_wsp(segment.substr(0, equal)).lowercase();
                if (key == "b") {
                    const size_t remove_begin = pos + equal + 1;
                    value.erase(remove_begin, end - remove_begin);
                    break;
                }
            }
            if (next == string::npos) {
                break;
            }
            pos = next + 1;
        }
        return raw.substr(0, colon + 1) + value;
    }

    struct pkey_deleter {
        void operator()(::EVP_PKEY* pointer) const noexcept { ::EVP_PKEY_free(pointer); }
    };

    struct md_ctx_deleter {
        void operator()(::EVP_MD_CTX* pointer) const noexcept { ::EVP_MD_CTX_free(pointer); }
    };

    bool verify_rsa_signature(const byte_vector& public_key, const ::EVP_MD* digest, const byte_vector& signature,
                              const string_view data) {
        const unsigned char* cursor = public_key.data();
        ::EVP_PKEY* raw_key = ::d2i_PUBKEY(nullptr, &cursor, static_cast<long>(public_key.size()));
        if (raw_key == nullptr || cursor != public_key.data() + public_key.size()) {
            if (raw_key != nullptr) {
                ::EVP_PKEY_free(raw_key);
            }
            return false;
        }
        unique_ptr<::EVP_PKEY, pkey_deleter> key(raw_key);
        unique_ptr<::EVP_MD_CTX, md_ctx_deleter> context(EVP_MD_CTX_new());
        if (!context) {
            return false;
        }
        if (::EVP_DigestVerifyInit(context.get(), nullptr, digest, nullptr, key.get()) != 1) {
            return false;
        }
        const int result = ::EVP_DigestVerify(context.get(), signature.data(), signature.size(),
                                            reinterpret_cast<const unsigned char*>(data.data()), data.size());
        return result == 1;
    }

    bool verify_rsa_signature(const byte_vector& public_key, const ::EVP_MD* digest, const byte_vector& signature,
                              const string& data) {
        return verify_rsa_signature(public_key, digest, signature, data.view());
    }

    using dkim_lookup = function<optional<string>(string_view)>;

    dkim_result dkim_error(const dkim_status status, const string& domain, const string& selector,
                           const string& reason) {
        dkim_result result;
        result.status = status;
        result.domain = domain;
        result.selector = selector;
        result.reason = reason;
        return result;
    }

    bool body_hash_matches(const byte_vector& computed, const byte_vector& expected) {
        if (computed.size() != expected.size()) {
            return false;
        }
        for (size_t i = 0; i < computed.size(); ++i) {
            if (computed[i] != expected[i]) {
                return false;
            }
        }
        return true;
    }

    dkim_result verify_single_signature(const mail_layout& mail, const size_t signature_index,
                                        const dkim_lookup& lookup) {
        const mail_header& signature = mail.headers[signature_index];
        map<string, string> tags;
        if (!parse_tag_list(signature.value, tags)) {
            return dkim_error(dkim_status::permerror, "", "", "malformed DKIM-Signature tags");
        }
        const string domain = normalize_domain(tag_value(tags, "d"));
        const string selector = normalize_domain(tag_value(tags, "s"));
        if (tag_value(tags, "v") != "1") {
            return dkim_error(dkim_status::permerror, domain, selector, "unsupported DKIM version");
        }
        const string algorithm = tag_value(tags, "a").lowercase();
        bool use_sha1 = false;
        const ::EVP_MD* digest = nullptr;
        if (algorithm == "rsa-sha256") {
            digest = EVP_sha256();
        } else if (algorithm == "rsa-sha1") {
            digest = EVP_sha1();
            use_sha1 = true;
        } else {
            return dkim_error(dkim_status::permerror, domain, selector, "unsupported signature algorithm");
        }
        if (domain.empty() || selector.empty()) {
            return dkim_error(dkim_status::permerror, domain, selector, "missing d= or s= tag");
        }

        const string canonicalization = tag_value(tags, "c");
        bool relaxed_header = false;
        bool relaxed_body = false;
        if (!canonicalization.empty()) {
            const vector<string> parts = canonicalization.split('/');
            if (parts.empty() || parts.size() > 2) {
                return dkim_error(dkim_status::permerror, domain, selector, "malformed c= tag");
            }
            const string header_algorithm = parts[0].trim().lowercase();
            const string body_algorithm = parts.size() > 1 ? parts[1].trim().lowercase() : "simple";
            if ((header_algorithm != "simple" && header_algorithm != "relaxed") ||
                (body_algorithm != "simple" && body_algorithm != "relaxed")) {
                return dkim_error(dkim_status::permerror, domain, selector, "unsupported canonicalization");
            }
            relaxed_header = header_algorithm == "relaxed";
            relaxed_body = body_algorithm == "relaxed";
        }

        const string query_method = tag_value(tags, "q").lowercase();
        if (!query_method.empty()) {
            bool supported = false;
            for (const string& method: query_method.split(':')) {
                if (method.trim().compare_ignore_case("dns/txt")) {
                    supported = true;
                    break;
                }
            }
            if (!supported) {
                return dkim_error(dkim_status::permerror, domain, selector, "unsupported key query method");
            }
        }

        const string body_length_tag = tag_value(tags, "l");
        bool has_body_length = false;
        uint64_t body_length = 0;
        if (!body_length_tag.empty()) {
            if (!parse_uint(body_length_tag, body_length)) {
                return dkim_error(dkim_status::permerror, domain, selector, "invalid l= tag");
            }
            has_body_length = true;
        }

        const string expiration_tag = tag_value(tags, "x");
        if (!expiration_tag.empty()) {
            uint64_t expiration = 0;
            if (!parse_uint(expiration_tag, expiration)) {
                return dkim_error(dkim_status::permerror, domain, selector, "invalid x= tag");
            }
            const int64_t now = system_clock::now().since_epoch().to_sec().count();
            if (now >= 0 && static_cast<uint64_t>(now) > expiration) {
                return dkim_error(dkim_status::fail, domain, selector, "signature expired");
            }
        }

        const string timestamp_tag = tag_value(tags, "t");
        if (!timestamp_tag.empty()) {
            uint64_t timestamp = 0;
            if (!parse_uint(timestamp_tag, timestamp)) {
                return dkim_error(dkim_status::permerror, domain, selector, "invalid t= tag");
            }
        }

        const string identity = tag_value(tags, "i");
        if (!identity.empty()) {
            const size_t at = identity.rfind('@');
            const string identity_domain = normalize_domain(at == string::npos ? identity : identity.substr(at + 1));
            if (!identity_domain.empty() && identity_domain != domain &&
                !identity_domain.ends_with(string(".") + domain)) {
                return dkim_error(dkim_status::permerror, domain, selector, "i= domain is outside d=");
            }
        }

        byte_vector body_hash;
        if (!tag_present(tags, "bh") || !base64_decode_loose(tag_value(tags, "bh"), body_hash)) {
            return dkim_error(dkim_status::permerror, domain, selector, "invalid bh= tag");
        }
        byte_vector signature_value;
        if (!base64_decode_loose(tag_value(tags, "b"), signature_value)) {
            return dkim_error(dkim_status::permerror, domain, selector, "invalid b= tag");
        }
        if (signature_value.empty()) {
            return dkim_error(dkim_status::permerror, domain, selector, "empty b= tag");
        }

        string canonical_body = canonicalize_body(mail.body, relaxed_body);
        if (has_body_length) {
            if (body_length > canonical_body.size()) {
                return dkim_error(dkim_status::fail, domain, selector, "l= exceeds canonical body length");
            }
            canonical_body = canonical_body.substr(0, static_cast<size_t>(body_length));
        }
        const byte_vector computed_body_hash = hash_data(canonical_body, use_sha1);
        if (!body_hash_matches(computed_body_hash, body_hash)) {
            return dkim_error(dkim_status::fail, domain, selector, "body hash mismatch");
        }

        string key_name = selector + "._domainkey." + domain;
        optional<string> key_record;
        try {
            key_record = lookup(key_name.view());
        } catch (...) {
            return dkim_error(dkim_status::temperror, domain, selector, "key record lookup failed");
        }
        if (!key_record) {
            return dkim_error(dkim_status::permerror, domain, selector, "key record not found");
        }

        string key_text;
        for (const string& line: key_record->split_line()) {
            if (find_icase(line, "p=") != string::npos) {
                key_text = line.trim();
                if (key_text.size() >= 2 && key_text.front() == '"' && key_text.back() == '"') {
                    key_text = key_text.substr(1, key_text.size() - 2);
                }
                break;
            }
        }
        if (key_text.empty()) {
            return dkim_error(dkim_status::permerror, domain, selector, "key record has no p= tag");
        }
        map<string, string> key_tags;
        if (!parse_tag_list(key_text, key_tags)) {
            return dkim_error(dkim_status::permerror, domain, selector, "malformed key record");
        }
        const string key_version = tag_value(key_tags, "v");
        if (!key_version.empty() && !key_version.compare_ignore_case("DKIM1")) {
            return dkim_error(dkim_status::permerror, domain, selector, "unsupported key record version");
        }
        const string key_type = tag_value(key_tags, "k").lowercase();
        if (!key_type.empty() && key_type != "rsa") {
            return dkim_error(dkim_status::permerror, domain, selector, "unsupported key type");
        }
        if (tag_present(key_tags, "h")) {
            bool algorithm_allowed = false;
            for (const string& item: tag_value(key_tags, "h").split(':')) {
                const string hash_name = item.trim().lowercase();
                if (hash_name == (use_sha1 ? "sha1" : "sha256")) {
                    algorithm_allowed = true;
                    break;
                }
            }
            if (!algorithm_allowed) {
                return dkim_error(dkim_status::permerror, domain, selector, "hash algorithm not allowed by key record");
            }
        }
        if (tag_present(key_tags, "t")) {
            bool strict_identity = false;
            for (const string& flag: tag_value(key_tags, "t").split(':')) {
                if (flag.trim().compare_ignore_case("s")) {
                    strict_identity = true;
                    break;
                }
            }
            if (strict_identity && !identity.empty()) {
                const size_t at = identity.rfind('@');
                const string identity_domain =
                        normalize_domain(at == string::npos ? identity : identity.substr(at + 1));
                if (!identity_domain.empty() && identity_domain != domain) {
                    return dkim_error(dkim_status::permerror, domain, selector, "strict identity flag violation");
                }
            }
        }

        byte_vector public_key;
        if (!base64_decode_loose(tag_value(key_tags, "p"), public_key)) {
            return dkim_error(dkim_status::permerror, domain, selector, "invalid p= public key");
        }
        if (public_key.empty()) {
            return dkim_error(dkim_status::permerror, domain, selector, "revoked public key");
        }

        vector<uint8_t> used(mail.headers.size(), 0);
        used[signature_index] = 1;
        const string header_list = tag_value(tags, "h");
        if (header_list.empty()) {
            return dkim_error(dkim_status::permerror, domain, selector, "missing h= tag");
        }
        string header_data;
        for (const string& item: header_list.split(':')) {
            const string name = item.trim().lowercase();
            if (name.empty()) {
                return dkim_error(dkim_status::permerror, domain, selector, "empty h= entry");
            }
            bool found = false;
            for (size_t i = mail.headers.size(); i-- > 0;) {
                if (used[i] == 0 && mail.headers[i].name == name) {
                    used[i] = 1;
                    header_data += canonicalize_header(mail.headers[i], relaxed_header);
                    found = true;
                    break;
                }
            }
            (void) found;
        }

        mail_header signature_without_b;
        signature_without_b.name = signature.name;
        signature_without_b.raw = modify_signature_b(signature);
        signature_without_b.value = signature_without_b.raw.substr(signature_without_b.raw.find(':') + 1);
        string canonical_signature = canonicalize_header(signature_without_b, relaxed_header);
        if (canonical_signature.size() >= 2) {
            canonical_signature = canonical_signature.substr(0, canonical_signature.size() - 2);
        }
        header_data += canonical_signature;

        if (!verify_rsa_signature(public_key, digest, signature_value, header_data)) {
            return dkim_error(dkim_status::fail, domain, selector, "signature verification failed");
        }
        dkim_result result;
        result.status = dkim_status::pass;
        result.domain = domain;
        result.selector = selector;
        return result;
    }

    dkim_result verify_message(const string_view raw_message, const dkim_lookup& lookup) {
        const mail_layout mail = parse_mail(raw_message);
        vector<size_t> signatures;
        for (size_t i = 0; i < mail.headers.size(); ++i) {
            if (mail.headers[i].name == "dkim-signature" && signatures.size() < dkim_signature_limit) {
                signatures.push_back(i);
            }
        }
        if (signatures.empty()) {
            return dkim_error(dkim_status::none, "", "", "no DKIM-Signature header");
        }

        dkim_result temp_result;
        dkim_result fail_result;
        dkim_result perm_result;
        bool has_temp = false;
        bool has_fail = false;
        bool has_perm = false;
        for (const size_t index: signatures) {
            dkim_result current;
            try {
                current = verify_single_signature(mail, index, lookup);
            } catch (...) {
                current = dkim_error(dkim_status::temperror, "", "", "signature evaluation failed");
            }
            if (current.status == dkim_status::pass) {
                return current;
            }
            if (current.status == dkim_status::temperror && !has_temp) {
                temp_result = current;
                has_temp = true;
            } else if (current.status == dkim_status::fail && !has_fail) {
                fail_result = current;
                has_fail = true;
            } else if (current.status == dkim_status::permerror && !has_perm) {
                perm_result = current;
                has_perm = true;
            }
        }
        if (has_temp) {
            return temp_result;
        }
        if (has_fail) {
            return fail_result;
        }
        return perm_result;
    }

    struct dmarc_tags {
        dmarc_policy policy{dmarc_policy::none};
        dmarc_policy subdomain_policy{dmarc_policy::none};
        bool has_subdomain_policy{false};
        dmarc_alignment_mode dkim_mode{dmarc_alignment_mode::relaxed};
        dmarc_alignment_mode spf_mode{dmarc_alignment_mode::relaxed};
    };

    bool parse_dmarc_policy(const string_view text, dmarc_policy& policy) {
        string value = text.trim();
        value.lowercase();
        if (value == "none") {
            policy = dmarc_policy::none;
            return true;
        }
        if (value == "quarantine") {
            policy = dmarc_policy::quarantine;
            return true;
        }
        if (value == "reject") {
            policy = dmarc_policy::reject;
            return true;
        }
        return false;
    }

    bool parse_dmarc_policy(const string& text, dmarc_policy& policy) {
        return parse_dmarc_policy(text.view(), policy);
    }

    string organizational_domain(const string_view domain) {
        const size_t last = domain.rfind('.');
        if (last == string::npos) {
            return string(domain);
        }
        const size_t previous = domain.rfind('.', last - 1);
        if (previous == string::npos) {
            return string(domain);
        }
        return string(domain.substr(previous + 1));
    }

    string organizational_domain(const string& domain) { return organizational_domain(domain.view()); }

    bool domains_aligned(const string_view authenticated, const string_view from, const dmarc_alignment_mode mode) {
        const string left = normalize_domain(authenticated);
        const string right = normalize_domain(from);
        if (left.empty() || right.empty()) {
            return false;
        }
        if (mode == dmarc_alignment_mode::strict) {
            return left == right;
        }
        return organizational_domain(left) == organizational_domain(right);
    }

    bool domains_aligned(const string& authenticated, const string& from, const dmarc_alignment_mode mode) {
        return domains_aligned(authenticated.view(), from.view(), mode);
    }

    struct spam_analysis {
        int score{0};
        bool blocked{false};
    };

    bool is_blocked_address(const string_view address, const spam_filter::config& config) {
        const string normalized = normalize_address(address);
        if (normalized.empty()) {
            return false;
        }
        const string domain = address_domain(normalized);
        const string candidate_domain = domain.empty() ? normalized : domain;
        for (const string& blocked: config.blocked_addresses) {
            if (normalized == normalize_address(blocked)) {
                return true;
            }
        }
        for (const string& blocked: config.blocked_domains) {
            if (candidate_domain == normalize_domain(blocked)) {
                return true;
            }
        }
        return false;
    }

    bool is_blocked_address(const string& address, const spam_filter::config& config) {
        return is_blocked_address(address.view(), config);
    }

    spam_analysis analyze_spam(const smtp_transaction& transaction, const spam_filter::config& config) {
        spam_analysis result;
        const mail_layout mail = parse_mail(transaction.data);

        if (transaction.recipients.size() > config.max_recipients) {
            result.score += config.excess_recipients_score;
        }
        if (find_header(mail, "date") == nullptr) {
            result.score += config.missing_date_score;
        }
        if (find_header(mail, "message-id") == nullptr) {
            result.score += config.missing_message_id_score;
        }

        string subject;
        if (const mail_header* header = find_header(mail, "subject")) {
            subject = header->value.trim();
        }
        size_t letters = 0;
        size_t uppercase = 0;
        for (const char chr: subject) {
            if (chr >= 'a' && chr <= 'z') {
                ++letters;
            } else if (chr >= 'A' && chr <= 'Z') {
                ++letters;
                ++uppercase;
            }
        }
        if (letters >= 4 && uppercase == letters) {
            result.score += config.uppercase_subject_score;
        }

        bool dangerous_attachment = false;
        for (const mail_header& header: mail.headers) {
            if (header.name != "content-disposition" && header.name != "content-type") {
                continue;
            }
            const string value = header.value.lowercase();
            for (const string& extension: config.dangerous_extensions) {
                const string normalized_extension = extension.lowercase();
                if (!normalized_extension.empty() && value.contains(normalized_extension)) {
                    dangerous_attachment = true;
                    break;
                }
            }
            if (dangerous_attachment) {
                break;
            }
        }
        if (dangerous_attachment) {
            result.score += config.dangerous_attachment_score;
        }

        string searchable = subject;
        searchable += ' ';
        const size_t body_limit = transaction.data.size() < 16384 ? transaction.data.size() : 16384;
        searchable += transaction.data.substr(0, body_limit);
        for (const string& keyword: config.keywords) {
            if (!keyword.empty() && find_icase(searchable, keyword) != string::npos) {
                result.score += config.keyword_score;
            }
        }

        if (is_blocked_address(transaction.from, config)) {
            result.blocked = true;
        }
        for (const string& recipient: transaction.recipients) {
            if (is_blocked_address(recipient, config)) {
                result.blocked = true;
            }
        }
        if (is_blocked_address(transaction.helo_domain, config)) {
            result.blocked = true;
        }
        if (result.blocked) {
            result.score += config.blocked_score;
        }
        if (result.score < 0) {
            result.score = 0;
        }
        return result;
    }

} // namespace


struct spf_checker::eval_state {
    ip_bytes ip;
    string helo;
    string mail_from;
    int lookups{0};
    int depth{0};
    vector<string> stack;
};

spf_checker::spf_checker(dns::dns_resolver& resolver) :
resolver_(&resolver) {}

spf_checker::spf_checker(dns::dns_resolver& resolver, spf_record_provider provider) :
resolver_(&resolver),
provider_(move(provider)) {}

optional<string> spf_checker::lookup(const string_view name, const dns::dns_record::raw type) const {
    if (provider_) {
        return provider_(name, type);
    }
    if (resolver_ == nullptr) {
        return optional<string>();
    }
    vector<string> values;
    switch (type) {
        case dns::dns_record::TXT:
            values = resolver_->resolve_txt(name);
            break;
        case dns::dns_record::A:
            values = resolver_->resolve_a(name);
            break;
        case dns::dns_record::AAAA:
            values = resolver_->resolve_aaaa(name);
            break;
        case dns::dns_record::MX:
            values = resolver_->resolve_mx(name);
            break;
        default:
            return optional<string>();
    }
    if (values.empty()) {
        return optional<string>();
    }
    string joined;
    for (size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            joined += '\n';
        }
        joined += values[i];
    }
    return optional<string>(joined);
}

spf_result spf_checker::check(const string_view client_ip, const string_view helo, const string_view mail_from) const {
    spf_result result;
    const ip_bytes ip = parse_ip(client_ip.trim());
    if (!ip.valid) {
        result.status = spf_status::permerror;
        result.explanation = "invalid SMTP client IP address";
        return result;
    }

    string sender_domain;
    const string normalized_from = mail_from.trim();
    if (normalized_from.empty() || normalized_from == "<>") {
        sender_domain = normalize_domain(helo);
    } else {
        sender_domain = address_domain(normalized_from);
    }
    result.domain = sender_domain;
    if (sender_domain.empty()) {
        result.status = spf_status::none;
        result.explanation = "no usable sender domain";
        return result;
    }

    eval_state state;
    state.ip = ip;
    state.helo = normalize_domain(helo);
    state.mail_from = normalized_from;
    result = evaluate(sender_domain, state);
    result.domain = sender_domain;
    return result;
}

spf_result spf_checker::evaluate(const string& domain, eval_state& state) const {
    spf_result result;
    result.domain = domain;

    if (state.depth >= spf_max_recursion_depth) {
        result.status = spf_status::permerror;
        result.explanation = "SPF recursion limit exceeded";
        return result;
    }
    for (const string& active: state.stack) {
        if (active == domain) {
            result.status = spf_status::permerror;
            result.explanation = "SPF include/redirect loop detected at " + domain;
            return result;
        }
    }

    optional<string> record_text;
    try {
        record_text = lookup(domain.view(), dns::dns_record::TXT);
    } catch (...) {
        result.status = spf_status::temperror;
        result.explanation = "SPF record lookup failed for " + domain;
        return result;
    }
    if (!record_text) {
        result.status = spf_status::none;
        result.explanation = "no SPF record for " + domain;
        return result;
    }

    vector<string> spf_records;
    for (const string& line: record_text->split_line()) {
        const string trimmed = line.trim();
        if (istarts_with(trimmed, "v=spf1") && (trimmed.size() == 6 || is_space(trimmed[6]))) {
            spf_records.push_back(trimmed);
        }
    }
    if (spf_records.empty()) {
        result.status = spf_status::none;
        result.explanation = "no SPF record for " + domain;
        return result;
    }
    if (spf_records.size() > 1) {
        result.status = spf_status::permerror;
        result.explanation = "multiple SPF records for " + domain;
        return result;
    }

    const string& record = spf_records.front();
    vector<spf_term> terms;
    string redirect_target;
    string exp_target;
    bool has_all = false;
    for (const string& token: split_ws(record)) {
        if (token.compare_ignore_case("v=spf1")) {
            continue;
        }
        spf_term term;
        if (!parse_spf_term(token, term)) {
            result.status = spf_status::permerror;
            result.explanation = "invalid SPF term: " + token;
            return result;
        }
        if (term.kind == spf_term_kind::redirect) {
            if (!redirect_target.empty()) {
                result.status = spf_status::permerror;
                result.explanation = "multiple redirect modifiers";
                return result;
            }
            redirect_target = term.argument;
        } else if (term.kind == spf_term_kind::exp) {
            if (!exp_target.empty()) {
                result.status = spf_status::permerror;
                result.explanation = "multiple exp modifiers";
                return result;
            }
            exp_target = term.argument;
        } else if (term.kind != spf_term_kind::ignored) {
            if (term.kind == spf_term_kind::all) {
                has_all = true;
            }
            terms.push_back(term);
        }
    }
    if (has_all) {
        redirect_target.clear();
    }

    state.stack.push_back(domain);
    ++state.depth;

    bool matched = false;
    bool direct_match = false;
    auto matched_status = spf_status::neutral;
    string matched_term;
    bool evaluation_error = false;
    for (const spf_term& term: terms) {
        if (evaluation_error) {
            break;
        }
        switch (term.kind) {
            case spf_term_kind::all: {
                matched = true;
                direct_match = true;
                matched_term = term.raw;
                matched_status = spf_status_from_qualifier(term.qualifier, spf_status::pass);
                break;
            }
            case spf_term_kind::ip4:
            case spf_term_kind::ip6: {
                const bool want_ipv6 = term.kind == spf_term_kind::ip6;
                if (want_ipv6 != state.ip.ipv6) {
                    break;
                }
                const size_t slash = term.argument.find('/');
                const string address_text = slash == string::npos ? term.argument : term.argument.substr(0, slash);
                const ip_bytes network = parse_ip(address_text);
                if (!network.valid || network.ipv6 != want_ipv6) {
                    result.status = spf_status::permerror;
                    result.explanation = "invalid address in SPF term: " + term.raw;
                    evaluation_error = true;
                    break;
                }
                uint8_t prefix = want_ipv6 ? 128 : 32;
                if (slash != string::npos) {
                    uint64_t parsed_prefix = 0;
                    if (!parse_uint(term.argument.substr(slash + 1), parsed_prefix) ||
                        parsed_prefix > (want_ipv6 ? 128U : 32U)) {
                        result.status = spf_status::permerror;
                        result.explanation = "invalid prefix in SPF term: " + term.raw;
                        evaluation_error = true;
                        break;
                    }
                    prefix = static_cast<uint8_t>(parsed_prefix);
                }
                if (prefix_matches(state.ip.bytes, network.bytes, prefix)) {
                    matched = true;
                    direct_match = true;
                    matched_term = term.raw;
                    matched_status = spf_status_from_qualifier(term.qualifier, spf_status::pass);
                }
                break;
            }
            case spf_term_kind::a: {
                const spf_a_spec spec = parse_spf_a_spec(term.argument, domain);
                if (!spec.valid) {
                    result.status = spf_status::permerror;
                    result.explanation = "invalid a mechanism: " + term.raw;
                    evaluation_error = true;
                    break;
                }
                if (++state.lookups > spf_max_dns_lookups) {
                    result.status = spf_status::permerror;
                    result.explanation = "SPF DNS lookup limit exceeded";
                    evaluation_error = true;
                    break;
                }
                optional<string> records;
                try {
                    records = lookup(spec.target.view(), state.ip.ipv6 ? dns::dns_record::AAAA : dns::dns_record::A);
                } catch (...) {
                    result.status = spf_status::temperror;
                    result.explanation = "SPF address lookup failed for " + spec.target;
                    evaluation_error = true;
                    break;
                }
                if (match_address_records(records, state.ip, spec.cidr4, spec.cidr6)) {
                    matched = true;
                    direct_match = true;
                    matched_term = term.raw;
                    matched_status = spf_status_from_qualifier(term.qualifier, spf_status::pass);
                }
                break;
            }
            case spf_term_kind::mx: {
                const spf_a_spec spec = parse_spf_a_spec(term.argument, domain);
                if (!spec.valid) {
                    result.status = spf_status::permerror;
                    result.explanation = "invalid mx mechanism: " + term.raw;
                    evaluation_error = true;
                    break;
                }
                if (++state.lookups > spf_max_dns_lookups) {
                    result.status = spf_status::permerror;
                    result.explanation = "SPF DNS lookup limit exceeded";
                    evaluation_error = true;
                    break;
                }
                optional<string> mx_records;
                try {
                    mx_records = lookup(spec.target.view(), dns::dns_record::MX);
                } catch (...) {
                    result.status = spf_status::temperror;
                    result.explanation = "SPF MX lookup failed for " + spec.target;
                    evaluation_error = true;
                    break;
                }
                if (!mx_records) {
                    break;
                }
                size_t host_count = 0;
                for (const string& line: mx_records->split_line()) {
                    if (host_count >= 10) {
                        result.status = spf_status::permerror;
                        result.explanation = "too many MX records for " + spec.target;
                        evaluation_error = true;
                        break;
                    }
                    const vector<string> fields = split_ws(line);
                    if (fields.empty()) {
                        continue;
                    }
                    const string& host = fields.size() >= 2 ? fields[1] : fields[0];
                    ++host_count;
                    optional<string> addresses;
                    try {
                        addresses = lookup(normalize_domain(host).view(),
                                           state.ip.ipv6 ? dns::dns_record::AAAA : dns::dns_record::A);
                    } catch (...) {
                        result.status = spf_status::temperror;
                        result.explanation = "SPF MX address lookup failed for " + host;
                        evaluation_error = true;
                        break;
                    }
                    if (match_address_records(addresses, state.ip, spec.cidr4, spec.cidr6)) {
                        matched = true;
                        direct_match = true;
                        matched_term = term.raw;
                        matched_status = spf_status_from_qualifier(term.qualifier, spf_status::pass);
                        break;
                    }
                }
                break;
            }
            case spf_term_kind::exists: {
                if (!valid_domain_spec(term.argument)) {
                    result.status = spf_status::permerror;
                    result.explanation = "invalid exists mechanism: " + term.raw;
                    evaluation_error = true;
                    break;
                }
                if (++state.lookups > spf_max_dns_lookups) {
                    result.status = spf_status::permerror;
                    result.explanation = "SPF DNS lookup limit exceeded";
                    evaluation_error = true;
                    break;
                }
                optional<string> addresses;
                try {
                    addresses = lookup(normalize_domain(term.argument).view(), dns::dns_record::A);
                } catch (...) {
                    result.status = spf_status::temperror;
                    result.explanation = "SPF exists lookup failed for " + term.argument;
                    evaluation_error = true;
                    break;
                }
                if (addresses && !addresses->empty()) {
                    matched = true;
                    direct_match = true;
                    matched_term = term.raw;
                    matched_status = spf_status_from_qualifier(term.qualifier, spf_status::pass);
                }
                break;
            }
            case spf_term_kind::include: {
                if (!valid_domain_spec(term.argument)) {
                    result.status = spf_status::permerror;
                    result.explanation = "invalid include mechanism: " + term.raw;
                    evaluation_error = true;
                    break;
                }
                if (++state.lookups > spf_max_dns_lookups) {
                    result.status = spf_status::permerror;
                    result.explanation = "SPF DNS lookup limit exceeded";
                    evaluation_error = true;
                    break;
                }
                const spf_result included = evaluate(normalize_domain(term.argument), state);
                if (included.status == spf_status::temperror) {
                    result.status = spf_status::temperror;
                    result.explanation = included.explanation;
                    evaluation_error = true;
                } else if (included.status == spf_status::permerror) {
                    result.status = spf_status::permerror;
                    result.explanation = included.explanation;
                    evaluation_error = true;
                } else if (included.status == spf_status::none) {
                    result.status = spf_status::permerror;
                    result.explanation = "include domain has no SPF record: " + term.argument;
                    evaluation_error = true;
                } else if (included.status == spf_status::pass) {
                    matched = true;
                    direct_match = true;
                    matched_term = term.raw;
                    matched_status = spf_status_from_qualifier(term.qualifier, spf_status::pass);
                }
                break;
            }
            default:
                break;
        }
        if (matched && !evaluation_error) {
            break;
        }
    }

    if (!evaluation_error && !matched && !redirect_target.empty()) {
        if (!valid_domain_spec(redirect_target)) {
            result.status = spf_status::permerror;
            result.explanation = "invalid redirect modifier";
            evaluation_error = true;
        } else if (++state.lookups > spf_max_dns_lookups) {
            result.status = spf_status::permerror;
            result.explanation = "SPF DNS lookup limit exceeded";
            evaluation_error = true;
        } else {
            const spf_result redirected = evaluate(normalize_domain(redirect_target), state);
            if (redirected.status == spf_status::none) {
                result.status = spf_status::permerror;
                result.explanation = "redirect domain has no SPF record: " + redirect_target;
                evaluation_error = true;
            } else {
                result = redirected;
                result.domain = domain;
                matched = true;
            }
        }
    }

    if (!evaluation_error) {
        if (direct_match) {
            result.status = matched_status;
            result.explanation =
                    "SPF " + spf_status_text(matched_status) + " for " + domain + " (" + matched_term + ")";
        } else if (!matched) {
            result.status = spf_status::neutral;
            result.explanation = "no SPF mechanism matched; default neutral for " + domain;
        }
    }

    if (result.status == spf_status::fail && !exp_target.empty() && valid_domain_spec(exp_target)) {
        try {
            const optional<string> explanation = lookup(normalize_domain(exp_target).view(), dns::dns_record::TXT);
            if (explanation) {
                const vector<string> lines = explanation->split_line();
                if (!lines.empty() && !lines.front().trim().empty()) {
                    result.explanation = lines.front().trim();
                }
            }
        } catch (...) {
        }
    }

    --state.depth;
    state.stack.pop_back();
    return result;
}

dkim_verifier::dkim_verifier(dns::dns_resolver& resolver) :
resolver_(&resolver) {}

dkim_verifier::dkim_verifier(dns::dns_resolver& resolver, dkim_key_provider provider) :
resolver_(&resolver),
provider_(move(provider)) {}

optional<string> dkim_verifier::lookup_key(const string_view name) const {
    if (provider_) {
        return provider_(name);
    }
    if (resolver_ == nullptr) {
        return optional<string>();
    }
    const vector<string> values = resolver_->resolve_txt(name);
    if (values.empty()) {
        return optional<string>();
    }
    string joined;
    for (size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            joined += '\n';
        }
        joined += values[i];
    }
    return optional<string>(joined);
}

dkim_result dkim_verifier::verify(const string_view raw_message) const {
    const dkim_lookup lookup = [this](const string_view name) -> optional<string> { return lookup_key(name); };
    return verify_message(raw_message, lookup);
}

dkim_result verify_dkim(const string_view raw_message, dns::dns_resolver& resolver) {
    dkim_verifier verifier(resolver);
    return verifier.verify(raw_message);
}

dmarc_evaluator::dmarc_evaluator(dns::dns_resolver& resolver) :
resolver_(&resolver) {}

dmarc_evaluator::dmarc_evaluator(dns::dns_resolver& resolver, dmarc_record_provider provider) :
resolver_(&resolver),
provider_(move(provider)) {}

optional<string> dmarc_evaluator::lookup(const string_view name) const {
    if (provider_) {
        return provider_(name);
    }
    if (resolver_ == nullptr) {
        return optional<string>();
    }
    const vector<string> values = resolver_->resolve_txt(name);
    if (values.empty()) {
        return optional<string>();
    }
    string joined;
    for (size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            joined += '\n';
        }
        joined += values[i];
    }
    return optional<string>(joined);
}

dmarc_result dmarc_evaluator::evaluate(const string_view from_domain, const spf_result& spf,
                                       const dkim_result& dkim) const {
    dmarc_result result;
    const string domain = normalize_domain(from_domain);
    result.domain = domain;
    if (domain.empty()) {
        result.reason = "empty From domain";
        return result;
    }

    optional<string> record_text;
    string record_name;
    string current = domain;
    bool lookup_failed = false;
    for (size_t depth = 0; depth < dns_name_walk_limit; ++depth) {
        try {
            record_text = lookup(string("_dmarc." + current).view());
        } catch (...) {
            lookup_failed = true;
            break;
        }
        if (record_text) {
            record_name = current;
            break;
        }
        const size_t dot = current.find('.');
        if (dot == string::npos) {
            break;
        }
        current = current.substr(dot + 1);
    }

    if (lookup_failed) {
        result.reason = "DMARC record lookup failed";
    }

    dmarc_tags tags;
    bool record_found = false;
    if (record_text) {
        for (const string& line: record_text->split_line()) {
            const string trimmed = line.trim();
            if (!istarts_with(trimmed, "v=DMARC1") ||
                (trimmed.size() > 8 && !is_space(trimmed[8]) && trimmed[8] != ';')) {
                continue;
            }
            map<string, string> values;
            if (!parse_tag_list(trimmed, values)) {
                break;
            }
            const string policy_text = tag_value(values, "p");
            auto policy = dmarc_policy::none;
            if (policy_text.empty() || !parse_dmarc_policy(policy_text, policy)) {
                break;
            }
            tags.policy = policy;
            const string subdomain_policy_text = tag_value(values, "sp");
            if (!subdomain_policy_text.empty()) {
                auto subdomain_policy = dmarc_policy::none;
                if (parse_dmarc_policy(subdomain_policy_text, subdomain_policy)) {
                    tags.subdomain_policy = subdomain_policy;
                    tags.has_subdomain_policy = true;
                }
            }
            const string adkim = tag_value(values, "adkim").lowercase();
            const string aspf = tag_value(values, "aspf").lowercase();
            if (adkim == "s") {
                tags.dkim_mode = dmarc_alignment_mode::strict;
            }
            if (aspf == "s") {
                tags.spf_mode = dmarc_alignment_mode::strict;
            }
            record_found = true;
            break;
        }
    }

    result.spf_aligned = spf.status == spf_status::pass && domains_aligned(spf.domain, domain, tags.spf_mode);
    result.dkim_aligned = dkim.status == dkim_status::pass && domains_aligned(dkim.domain, domain, tags.dkim_mode);
    result.aligned = result.spf_aligned || result.dkim_aligned;

    if (!record_found) {
        result.domain = record_name.empty() ? domain : record_name;
        result.reason = lookup_failed ? "DMARC record lookup failed" : "no DMARC record";
        return result;
    }

    result.domain = record_name;
    if (record_name != domain && tags.has_subdomain_policy) {
        result.policy = tags.subdomain_policy;
    } else {
        result.policy = tags.policy;
    }

    if (result.aligned) {
        result.reason = result.spf_aligned && result.dkim_aligned
                                ? "SPF and DKIM aligned"
                                : (result.spf_aligned ? "SPF aligned" : "DKIM aligned");
    } else {
        result.reason = "neither SPF nor DKIM aligned";
    }
    return result;
}

spam_filter::spam_filter() = default;

spam_filter::spam_filter(config cfg) :
config_(move(cfg)) {}

int spam_filter::score(const smtp_transaction& transaction) const { return analyze_spam(transaction, config_).score; }

bool spam_filter::is_spam(const smtp_transaction& transaction) const {
    const spam_analysis analysis = analyze_spam(transaction, config_);
    if (analysis.blocked) {
        return true;
    }
    return analysis.score >= config_.spam_threshold;
}

NEFORCE_END_NAMESPACE__
