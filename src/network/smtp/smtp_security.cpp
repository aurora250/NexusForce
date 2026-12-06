#include <NeForce/core/container/map.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/network/smtp/smtp_security.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

namespace {
    constexpr size_t dkim_signature_limit = 32;
    constexpr size_t dkim_max_ptrs = 10;
    constexpr size_t dkim_max_mx_addresses = 10;
    constexpr auto transaction_data_limit = 16_KB;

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

    // TODO: using struct base64 instead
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
        ptr,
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
        if (name == "a" || name == "mx" || name == "ptr") {
            term.kind = name == "a" ? spf_term_kind::a : (name == "mx" ? spf_term_kind::mx : spf_term_kind::ptr);
            term.argument = string(body.substr(name_end));
            return term.kind != spf_term_kind::ptr || term.argument.empty() || term.argument.front() == ':';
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
                is_blank(header.value[i + 2])) {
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
            if (is_blank(chr)) {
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
                    if (is_blank(chr)) {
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
        const const_byte_view view{reinterpret_cast<const byte_t*>(data.data()), data.size()};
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

    bool verify_ed25519_signature(const byte_vector& public_key, const byte_vector& signature, string_view data);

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
        bool use_ed25519 = false;
        const ::EVP_MD* digest = nullptr;
        if (algorithm == "rsa-sha256") {
            digest = EVP_sha256();
        } else if (algorithm == "rsa-sha1") {
            digest = EVP_sha1();
            use_sha1 = true;
        } else if (algorithm == "ed25519-sha256") {
            use_ed25519 = true;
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
                if (method.trim().compare_ignore_case("dns/txt") == 0) {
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
        if (!key_version.empty() && key_version.compare_ignore_case("DKIM1") != 0) {
            return dkim_error(dkim_status::permerror, domain, selector, "unsupported key record version");
        }
        const string key_type = tag_value(key_tags, "k").lowercase();
        if (!key_type.empty() && key_type != "rsa" && key_type != "ed25519") {
            return dkim_error(dkim_status::permerror, domain, selector, "unsupported key type");
        }
        if (use_ed25519 && !key_type.empty() && key_type != "ed25519") {
            return dkim_error(dkim_status::permerror, domain, selector, "key type does not match algorithm");
        }
        if (!use_ed25519 && key_type == "ed25519") {
            return dkim_error(dkim_status::permerror, domain, selector, "key type does not match algorithm");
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
                if (flag.trim().compare_ignore_case("s") == 0) {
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

        const bool verified = use_ed25519 ? verify_ed25519_signature(public_key, signature_value, header_data.view())
                                          : verify_rsa_signature(public_key, digest, signature_value, header_data);
        if (!verified) {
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
        const auto body_limit = min<size_t>(transaction.data.size(), transaction_data_limit.bytes());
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
        result.score = max(result.score, 0);
        return result;
    }

} // namespace


namespace {

    /// Context shared by every SPF macro expansion in one check_host() run.
    struct spf_macro_context {
        string sender;
        string local;
        string sender_domain;
        string helo;
        string ip_text;
        string ip_dotted;
        bool ipv6{false};
    };

    bool is_macro_delimiter(const char chr) noexcept {
        return chr == '.' || chr == '-' || chr == '+' || chr == ',' || chr == '/' || chr == '_' || chr == '=';
    }

    bool is_unreserved_macro_char(const unsigned char chr) noexcept {
        return (chr >= 'a' && chr <= 'z') || (chr >= 'A' && chr <= 'Z') || (chr >= '0' && chr <= '9') || chr == '-' ||
               chr == '.' || chr == '_' || chr == '~';
    }

    string macro_url_escape(const string_view text) {
        string escaped;
        escaped.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i) {
            const auto chr = static_cast<unsigned char>(text[i]);
            if (is_unreserved_macro_char(chr)) {
                escaped += static_cast<char>(chr);
            } else {
                escaped += '%';
                escaped += hex_char(static_cast<uint8_t>((chr >> 4) & 0x0FU), hex_case::upper);
                escaped += hex_char(static_cast<uint8_t>(chr & 0x0FU), hex_case::upper);
            }
        }
        return escaped;
    }

    string dotted_ip(const ip_bytes& address) {
        string text;
        if (!address.ipv6) {
            for (size_t i = 0; i < address.bytes.size(); ++i) {
                if (i != 0) {
                    text += '.';
                }
                text += to_string(static_cast<unsigned>(address.bytes[i]));
            }
            return text;
        }
        for (size_t i = address.bytes.size(); i-- > 0;) {
            if (!text.empty()) {
                text += '.';
            }
            text += hex_char(static_cast<uint8_t>(address.bytes[i] & 0x0FU));
            text += '.';
            text += hex_char(static_cast<uint8_t>((address.bytes[i] >> 4) & 0x0FU));
        }
        return text;
    }

    bool split_macro_parts(const string_view value, const vector<char>& delimiters, vector<string>& parts) {
        parts.clear();
        vector<char> effective = delimiters;
        if (effective.empty()) {
            effective.push_back('.');
        }
        string current;
        for (size_t i = 0; i < value.size(); ++i) {
            bool split = false;
            for (const char delimiter: effective) {
                if (value[i] == delimiter) {
                    split = true;
                    break;
                }
            }
            if (split) {
                parts.push_back(current);
                current.clear();
            } else {
                current += value[i];
            }
        }
        parts.push_back(current);
        return true;
    }

    bool apply_macro_transformers(const string& value, const int64_t count, const bool reverse,
                                  const vector<char>& delimiters, string& output) {
        vector<string> parts;
        split_macro_parts(value.view(), delimiters, parts);
        if (reverse) {
            for (size_t i = 0; i < parts.size() / 2; ++i) {
                const string temporary = parts[i];
                parts[i] = parts[parts.size() - 1 - i];
                parts[parts.size() - 1 - i] = temporary;
            }
        }
        size_t offset = 0;
        if (count > 0 && static_cast<size_t>(count) < parts.size()) {
            offset = parts.size() - static_cast<size_t>(count);
        }
        output.clear();
        for (size_t i = offset; i < parts.size(); ++i) {
            if (i != offset) {
                output += '.';
            }
            output += parts[i];
        }
        return true;
    }

    string select_validated_domain(const vector<string>& validated, const string& current_domain) {
        for (const string& candidate: validated) {
            if (candidate == current_domain) {
                return candidate;
            }
        }
        for (const string& candidate: validated) {
            if (candidate.ends_with(string(".") + current_domain)) {
                return candidate;
            }
        }
        if (!validated.empty()) {
            return validated.front();
        }
        return "unknown";
    }

    bool expand_spf_macro_text(const string_view text, const spf_macro_context& context, const string& current_domain,
                               const vector<string>& validated, const bool explain, string& output, string& error) {
        output.clear();
        output.reserve(text.size() + 16);
        size_t position = 0;
        while (position < text.size()) {
            const char chr = text[position];
            if (chr != '%') {
                output += chr;
                ++position;
                continue;
            }
            if (position + 1 >= text.size()) {
                error = "dangling % in SPF macro string";
                return false;
            }
            const char next = text[position + 1];
            if (next == '%') {
                output += '%';
                position += 2;
                continue;
            }
            if (next == '_') {
                output += ' ';
                position += 2;
                continue;
            }
            if (next == '-') {
                output += "%20";
                position += 2;
                continue;
            }
            if (next != '{') {
                error = "invalid SPF macro escape";
                return false;
            }
            const size_t close = text.find('}', position + 2);
            if (close == string::npos) {
                error = "unterminated SPF macro";
                return false;
            }
            const string inner(text.substr(position + 2, close - position - 2));
            if (inner.empty()) {
                error = "empty SPF macro";
                return false;
            }
            const char letter = inner[0];
            const char lower = to_lowercase(letter);
            const bool uppercase = letter >= 'A' && letter <= 'Z';
            const bool explain_only = lower == 'c' || lower == 'r' || lower == 't';
            const bool known = lower == 's' || lower == 'l' || lower == 'o' || lower == 'd' || lower == 'i' ||
                               lower == 'p' || lower == 'h' || lower == 'v' || explain_only;
            if (!known) {
                error = "unsupported SPF macro letter";
                return false;
            }
            if (explain_only && !explain) {
                error = "SPF macro letter is only valid in exp text";
                return false;
            }

            size_t cursor = 1;
            int64_t count = -1;
            if (cursor < inner.size() && inner[cursor] >= '0' && inner[cursor] <= '9') {
                uint64_t digits = 0;
                while (cursor < inner.size() && inner[cursor] >= '0' && inner[cursor] <= '9') {
                    if (digits > (numeric_traits<uint64_t>::max() - 9U) / 10U) {
                        error = "SPF macro transformer overflow";
                        return false;
                    }
                    digits = digits * 10U + static_cast<uint64_t>(inner[cursor] - '0');
                    ++cursor;
                }
                if (digits == 0) {
                    error = "SPF macro transformer must be nonzero";
                    return false;
                }
                count = static_cast<int64_t>(digits > 1000U ? 1000U : digits);
            }
            bool reverse = false;
            if (cursor < inner.size() && inner[cursor] == 'r') {
                reverse = true;
                ++cursor;
            }
            vector<char> delimiters;
            while (cursor < inner.size()) {
                const char delimiter = inner[cursor];
                if (!is_macro_delimiter(delimiter)) {
                    error = "invalid SPF macro delimiter or transformer";
                    return false;
                }
                delimiters.push_back(delimiter);
                ++cursor;
            }

            string value;
            switch (lower) {
                case 's':
                    value = context.sender;
                    break;
                case 'l':
                    value = context.local;
                    break;
                case 'o':
                    value = context.sender_domain;
                    break;
                case 'd':
                    value = current_domain;
                    break;
                case 'i':
                    value = context.ip_dotted;
                    break;
                case 'v':
                    value = context.ipv6 ? "ip6" : "in-addr";
                    break;
                case 'h':
                    value = context.helo;
                    break;
                case 'p':
                    value = select_validated_domain(validated, current_domain);
                    break;
                case 'c':
                    value = context.ip_text;
                    break;
                case 'r':
                    value = "unknown";
                    break;
                case 't':
                    value = to_string(system_clock::now().since_epoch().to_sec().count());
                    break;
                default:
                    error = "unsupported SPF macro letter";
                    return false;
            }
            if (value.empty() && lower != 'p') {
                error = "SPF macro value is unavailable";
                return false;
            }
            string transformed;
            if (!apply_macro_transformers(value, count, reverse, delimiters, transformed)) {
                error = "SPF macro transformer failed";
                return false;
            }
            if (uppercase) {
                output += macro_url_escape(transformed.view());
            } else {
                output += transformed;
            }
            position = close + 1;
        }
        return true;
    }

    bool expand_spf_domain_spec(const string_view spec, const spf_macro_context& context, const string& current_domain,
                                const vector<string>& validated, string& target, string& error) {
        if (!expand_spf_macro_text(spec, context, current_domain, validated, false, target, error)) {
            return false;
        }
        while (target.size() > 253) {
            const size_t dot = target.find('.');
            if (dot == string::npos) {
                break;
            }
            target = target.substr(dot + 1);
        }
        if (target.empty() || !valid_domain_spec(target)) {
            error = "expanded SPF domain is invalid: " + target;
            return false;
        }
        return true;
    }

    bool expand_spf_explain_text(const string_view text, const spf_macro_context& context, const string& current_domain,
                                 const vector<string>& validated, string& output) {
        string error;
        return expand_spf_macro_text(text, context, current_domain, validated, true, output, error);
    }

    bool spec_uses_p_macro(const string_view spec) {
        for (size_t i = 0; i + 3 <= spec.size(); ++i) {
            if (spec[i] == '%' && spec[i + 1] == '{' && (spec[i + 2] == 'p' || spec[i + 2] == 'P')) {
                return true;
            }
        }
        return false;
    }

    bool parse_spf_host_argument(const string_view argument, string& domain_spec, string& cidr_suffix) {
        domain_spec.clear();
        cidr_suffix.clear();
        if (argument.empty()) {
            return true;
        }
        if (argument[0] == ':') {
            size_t depth = 0;
            size_t slash = string::npos;
            for (size_t i = 1; i < argument.size(); ++i) {
                const char chr = argument[i];
                if (chr == '{') {
                    ++depth;
                } else if (chr == '}') {
                    if (depth > 0) {
                        --depth;
                    }
                } else if (chr == '/' && depth == 0) {
                    slash = i;
                    break;
                }
            }
            domain_spec = string(argument.substr(1, slash == string::npos ? string::npos : slash - 1));
            if (slash != string::npos) {
                cidr_suffix = string(argument.substr(slash));
            }
            return true;
        }
        if (argument[0] == '/') {
            cidr_suffix = string(argument);
            return true;
        }
        return false;
    }

    constexpr string_view builtin_public_suffixes[] = {
            "co.uk",  "org.uk", "me.uk",  "ac.uk",  "gov.uk", "net.uk", "sch.uk", "com.cn", "net.cn", "org.cn",
            "gov.cn", "edu.cn", "ac.cn",  "com.hk", "com.tw", "com.sg", "com.my", "com.ph", "com.vn", "com.pk",
            "com.sa", "com.ua", "com.tr", "com.br", "net.br", "org.br", "com.ar", "com.mx", "com.au", "net.au",
            "org.au", "edu.au", "gov.au", "co.nz",  "net.nz", "org.nz", "co.jp",  "ne.jp",  "or.jp",  "ac.jp",
            "go.jp",  "co.kr",  "or.kr",  "ne.kr",  "co.in",  "net.in", "org.in", "co.za",  "org.za", "co.id",
            "co.il",  "co.th",  "in.th",  "or.th",  "ac.th",  "com.co", "net.co", "org.co", "com.pe", "com.ve",
            "com.ec", "com.uy", "com.py", "com.bo", "com.do", "com.gt", "com.sv", "com.hn", "com.ni", "com.pa",
            "com.eg", "com.ng", "co.ke",  "co.tz",  "co.ug",  "com.gh", "com.dz", "com.ma", "com.tn", "com.lb",
            "com.jo", "com.kw", "com.qa", "com.om", "com.bh", "com.np", "com.bd", "com.lk", "com.mm", "com.kh"};

    optional<string> builtin_public_suffix(const string_view domain) {
        string value(domain);
        value.lowercase();
        string best;
        for (string_view candidate: builtin_public_suffixes) {
            if (value.size() < candidate.size()) {
                continue;
            }
            if (!value.ends_with(candidate)) {
                continue;
            }
            if (value.size() != candidate.size() && value[value.size() - candidate.size() - 1] != '.') {
                continue;
            }
            if (candidate.size() > best.size()) {
                best = candidate;
            }
        }
        if (best.empty()) {
            const size_t dot = value.rfind('.');
            if (dot == string::npos) {
                return optional<string>(value);
            }
            best = value.substr(dot + 1);
        }
        return optional<string>(best);
    }

    string organizational_domain_with_psl(const string_view domain,
                                          const dmarc_options::public_suffix_provider& provider) {
        string value = normalize_domain(domain);
        if (value.empty()) {
            return {};
        }
        optional<string> suffix;
        if (provider) {
            try {
                suffix = provider(value.view());
            } catch (...) {
                suffix = optional<string>();
            }
        }
        if (suffix) {
            string candidate = *suffix;
            candidate.trim();
            suffix = candidate.empty() ? optional<string>() : optional<string>(candidate);
        }
        if (!suffix) {
            suffix = builtin_public_suffix(value.view());
        }
        if (!suffix) {
            return value;
        }
        const string suffix_text = normalize_domain(*suffix);
        if (suffix_text.empty() || suffix_text.size() >= value.size()) {
            return value;
        }
        const string suffix_with_dot = "." + suffix_text;
        if (!value.ends_with(suffix_with_dot.view())) {
            return value;
        }
        const size_t boundary = value.size() - suffix_text.size() - 1;
        const size_t previous = boundary == 0 ? string::npos : value.rfind('.', boundary - 1);
        return value.substr(previous == string::npos ? 0 : previous + 1);
    }

    bool domains_aligned_with_psl(const string_view authenticated, const string_view from,
                                  const dmarc_alignment_mode mode,
                                  const dmarc_options::public_suffix_provider& provider) {
        const string left = normalize_domain(authenticated);
        const string right = normalize_domain(from);
        if (left.empty() || right.empty()) {
            return false;
        }
        if (left.view() == right.view()) {
            return true;
        }
        if (mode == dmarc_alignment_mode::strict) {
            return false;
        }
        const string left_organizational = organizational_domain_with_psl(left.view(), provider);
        const string right_organizational = organizational_domain_with_psl(right.view(), provider);
        return left_organizational.view() == right_organizational.view();
    }

    vector<string> split_list(const string_view text, const char delimiter) {
        vector<string> items;
        size_t position = 0;
        while (position <= text.size()) {
            const size_t next = text.find(delimiter, position);
            const size_t end = next == string::npos ? text.size() : next;
            string item(text.substr(position, end - position));
            item.trim();
            if (!item.empty()) {
                items.push_back(item);
            }
            if (next == string::npos) {
                break;
            }
            position = next + 1;
        }
        return items;
    }

    struct dmarc_policy_tags {
        dmarc_policy policy{dmarc_policy::none};
        dmarc_policy subdomain_policy{dmarc_policy::none};
        bool has_subdomain_policy{false};
        dmarc_alignment_mode dkim_mode{dmarc_alignment_mode::relaxed};
        dmarc_alignment_mode spf_mode{dmarc_alignment_mode::relaxed};
        uint8_t pct{100};
        dmarc_fo_options fo;
        vector<string> rf;
        seconds ri{86400};
        vector<string> rua;
        vector<string> ruf;
    };

    dmarc_alignment_mode parse_dmarc_alignment(const string& text) {
        string value = text;
        value.trim();
        value.lowercase();
        return value == "s" ? dmarc_alignment_mode::strict : dmarc_alignment_mode::relaxed;
    }

    void parse_dmarc_fo(const string& text, dmarc_fo_options& options) {
        const vector<string> tokens = split_list(text.view(), ':');
        if (tokens.empty()) {
            return;
        }
        dmarc_fo_options parsed;
        parsed.on_all_fail = false;
        bool valid = false;
        for (const string& token: tokens) {
            string value = token;
            value.lowercase();
            if (value == "0") {
                parsed.on_all_fail = true;
                valid = true;
            } else if (value == "1") {
                parsed.on_any_fail = true;
                valid = true;
            } else if (value == "d") {
                parsed.on_dkim_fail = true;
                valid = true;
            } else if (value == "s") {
                parsed.on_spf_fail = true;
                valid = true;
            }
        }
        if (valid) {
            options = parsed;
        }
    }

    void parse_dmarc_tags(const map<string, string>& values, dmarc_policy_tags& tags) {
        tags.rf.clear();
        tags.rf.push_back("afrf");
        const string subdomain_policy_text = tag_value(values, "sp");
        if (!subdomain_policy_text.empty()) {
            auto policy = dmarc_policy::none;
            if (parse_dmarc_policy(subdomain_policy_text, policy)) {
                tags.subdomain_policy = policy;
                tags.has_subdomain_policy = true;
            }
        }
        tags.dkim_mode = parse_dmarc_alignment(tag_value(values, "adkim"));
        tags.spf_mode = parse_dmarc_alignment(tag_value(values, "aspf"));
        const string pct_text = tag_value(values, "pct");
        if (!pct_text.empty()) {
            uint64_t pct = 0;
            if (parse_uint(pct_text, pct) && pct <= 100) {
                tags.pct = static_cast<uint8_t>(pct);
            }
        }
        if (tag_present(values, "fo")) {
            parse_dmarc_fo(tag_value(values, "fo"), tags.fo);
        }
        const string rf_text = tag_value(values, "rf");
        if (!rf_text.empty()) {
            const vector<string> formats = split_list(rf_text.view(), ':');
            if (!formats.empty()) {
                tags.rf.clear();
                for (const string& format: formats) {
                    string value = format;
                    value.lowercase();
                    tags.rf.push_back(value);
                }
            }
        }
        const string ri_text = tag_value(values, "ri");
        if (!ri_text.empty()) {
            uint64_t interval = 0;
            if (parse_uint(ri_text, interval) && interval <= numeric_traits<uint32_t>::max()) {
                tags.ri = seconds(interval);
            }
        }
        tags.rua = split_list(tag_value(values, "rua").view(), ',');
        tags.ruf = split_list(tag_value(values, "ruf").view(), ',');
    }

    dmarc_policy downgrade_policy(const dmarc_policy policy) noexcept {
        switch (policy) {
            case dmarc_policy::reject:
                return dmarc_policy::quarantine;
            case dmarc_policy::quarantine:
                return dmarc_policy::none;
            default:
                return dmarc_policy::none;
        }
    }

    uint32_t deterministic_pct_sample(const string_view domain) {
        uint32_t hash = 2166136261U;
        for (size_t i = 0; i < domain.size(); ++i) {
            hash ^= static_cast<uint8_t>(domain[i]);
            hash *= 16777619U;
        }
        return hash % 100U;
    }

    string dmarc_policy_text(const dmarc_policy policy) {
        switch (policy) {
            case dmarc_policy::quarantine:
                return "quarantine";
            case dmarc_policy::reject:
                return "reject";
            default:
                return "none";
        }
    }

    string dmarc_alignment_text(const dmarc_alignment_mode mode) {
        return mode == dmarc_alignment_mode::strict ? "s" : "r";
    }

    string xml_escape(const string_view text) {
        string escaped;
        escaped.reserve(text.size() + 16);
        for (size_t i = 0; i < text.size(); ++i) {
            switch (text[i]) {
                case '&':
                    escaped += "&amp;";
                    break;
                case '<':
                    escaped += "&lt;";
                    break;
                case '>':
                    escaped += "&gt;";
                    break;
                case '"':
                    escaped += "&quot;";
                    break;
                case '\'':
                    escaped += "&apos;";
                    break;
                default:
                    escaped += text[i];
                    break;
            }
        }
        return escaped;
    }

    void xml_indent(string& xml, const int indent) {
        for (int i = 0; i < indent; ++i) {
            xml += "  ";
        }
    }

    void xml_element(string& xml, const int indent, const char* name, const string& value) {
        xml_indent(xml, indent);
        xml += '<';
        xml += name;
        xml += '>';
        xml += xml_escape(value.view());
        xml += "</";
        xml += name;
        xml += ">\n";
    }

    unique_ptr<::EVP_PKEY, pkey_deleter> load_dkim_private_key(const string_view pem) {
        if (pem.empty()) {
            return unique_ptr<::EVP_PKEY, pkey_deleter>();
        }
        ::BIO* bio = ::BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
        if (bio == nullptr) {
            return unique_ptr<::EVP_PKEY, pkey_deleter>();
        }
        ::EVP_PKEY* raw = ::PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
        ::BIO_free(bio);
        if (raw == nullptr) {
            return unique_ptr<::EVP_PKEY, pkey_deleter>();
        }
        unique_ptr<::EVP_PKEY, pkey_deleter> key(raw);
        const int type = ::EVP_PKEY_base_id(key.get());
        if (type != EVP_PKEY_RSA) {
#if OPENSSL_VERSION_NUMBER >= 0x10101000L
            if (type == EVP_PKEY_ED25519) {
                return key;
            }
#endif
            return unique_ptr<::EVP_PKEY, pkey_deleter>();
        }
        return key;
    }

    bool is_ed25519_key(const ::EVP_PKEY* key) noexcept {
#if OPENSSL_VERSION_NUMBER >= 0x10101000L
        return key != nullptr && ::EVP_PKEY_base_id(key) == EVP_PKEY_ED25519;
#else
        (void) key;
        return false;
#endif
    }

    byte_vector sign_dkim_data(const ::EVP_PKEY* key, const bool ed25519, const string_view data) {
        unique_ptr<::EVP_MD_CTX, md_ctx_deleter> context(::EVP_MD_CTX_new());
        if (!context) {
            return {};
        }
        auto* mutable_key = const_cast<::EVP_PKEY*>(key);
        byte_vector digest;
        const auto* input = reinterpret_cast<const byte_t*>(data.data());
        size_t input_size = data.size();
        if (ed25519) {
            const const_byte_view view{input, input_size};
            digest = SHA256::hash(view);
            if (::EVP_DigestSignInit(context.get(), nullptr, nullptr, nullptr, mutable_key) != 1) {
                return {};
            }
            input = digest.data();
            input_size = digest.size();
        } else {
            if (::EVP_DigestSignInit(context.get(), nullptr, ::EVP_sha256(), nullptr, mutable_key) != 1) {
                return {};
            }
        }
        byte_vector signature(static_cast<size_t>(::EVP_PKEY_size(mutable_key)));
        if (signature.empty()) {
            return {};
        }
        size_t length = signature.size();
        if (::EVP_DigestSign(context.get(), signature.data(), &length, input, input_size) != 1) {
            return {};
        }
        signature.resize(length);
        return signature;
    }

    bool verify_ed25519_signature(const byte_vector& public_key, const byte_vector& signature, const string_view data) {
#if OPENSSL_VERSION_NUMBER >= 0x10101000L
        if (public_key.empty() || signature.size() != 64) {
            return false;
        }
        unique_ptr<::EVP_PKEY, pkey_deleter> key;
        if (public_key.size() == 32) {
            key = unique_ptr<::EVP_PKEY, pkey_deleter>(
                    ::EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, public_key.data(), public_key.size()));
        }
        if (!key) {
            const unsigned char* cursor = public_key.data();
            ::EVP_PKEY* decoded = ::d2i_PUBKEY(nullptr, &cursor, static_cast<long>(public_key.size()));
            if (decoded == nullptr || cursor != public_key.data() + public_key.size()) {
                if (decoded != nullptr) {
                    ::EVP_PKEY_free(decoded);
                }
                return false;
            }
            if (::EVP_PKEY_base_id(decoded) != EVP_PKEY_ED25519) {
                ::EVP_PKEY_free(decoded);
                return false;
            }
            key = unique_ptr<::EVP_PKEY, pkey_deleter>(decoded);
        }
        const const_byte_view view{reinterpret_cast<const byte_t*>(data.data()), data.size()};
        const byte_vector digest = SHA256::hash(view);
        unique_ptr<::EVP_MD_CTX, md_ctx_deleter> context(::EVP_MD_CTX_new());
        if (!context) {
            return false;
        }
        if (::EVP_DigestVerifyInit(context.get(), nullptr, nullptr, nullptr, key.get()) != 1) {
            return false;
        }
        return ::EVP_DigestVerify(context.get(), signature.data(), signature.size(), digest.data(), digest.size()) == 1;
#else
        (void) public_key;
        (void) signature;
        (void) data;
        return false;
#endif
    }

    vector<string> default_signed_headers() {
        vector<string> headers;
        headers.push_back("from");
        headers.push_back("to");
        headers.push_back("subject");
        headers.push_back("date");
        headers.push_back("message-id");
        return headers;
    }

} // namespace


struct spf_checker::eval_state {
    ip_bytes ip;
    spf_macro_context context;
    int lookups{0};
    int void_lookups{0};
    int depth{0};
    bool limit_exceeded{false};
    bool validated_loaded{false};
    vector<string> validated_domains;
    vector<string> stack;
};

spf_checker::spf_checker(dns::dns_resolver& resolver) :
resolver_(&resolver) {}

spf_checker::spf_checker(dns::dns_resolver& resolver, spf_record_provider provider) :
resolver_(&resolver),
provider_(move(provider)) {}

spf_checker::spf_checker(dns::dns_resolver& resolver, spf_options options) :
resolver_(&resolver),
options_(move(options)) {}

spf_checker::spf_checker(dns::dns_resolver& resolver, spf_record_provider provider, spf_options options) :
resolver_(&resolver),
provider_(move(provider)),
options_(move(options)) {}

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
        case dns::dns_record::PTR: {
            const dns::dns_query_result result = resolver_->query(name, dns::dns_record::PTR);
            for (const dns::dns_record& record: result.answers) {
                if (record.type == dns::dns_record::PTR && !record.data.empty()) {
                    values.push_back(record.data);
                }
            }
            break;
        }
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

vector<string> spf_checker::collect_validated_domains(eval_state& state, const bool count_lookup) const {
    vector<string> validated;
    if (!options_.enable_ptr) {
        return validated;
    }
    if (state.validated_loaded) {
        return state.validated_domains;
    }
    if (count_lookup) {
        ++state.lookups;
        if (state.lookups > options_.max_dns_lookups) {
            state.limit_exceeded = true;
            return validated;
        }
    }
    string reverse_name;
    try {
        reverse_name = dns::dns_resolver::reverse_name(state.context.ip_text.view());
    } catch (...) {
        state.validated_loaded = true;
        return validated;
    }
    optional<string> ptr_records;
    try {
        ptr_records = lookup(reverse_name.view(), dns::dns_record::PTR);
    } catch (...) {
        state.validated_loaded = true;
        return validated;
    }
    if (!ptr_records || ptr_records->empty()) {
        if (++state.void_lookups > options_.max_void_lookups) {
            state.limit_exceeded = true;
        }
        state.validated_loaded = true;
        return validated;
    }
    size_t ptr_count = 0;
    for (const string& line: ptr_records->split_line()) {
        if (ptr_count >= dkim_max_ptrs) {
            break;
        }
        ++ptr_count;
        const string host = normalize_domain(line);
        if (host.empty() || !valid_domain_spec(host)) {
            continue;
        }
        optional<string> addresses;
        try {
            addresses = lookup(host.view(), state.ip.ipv6 ? dns::dns_record::AAAA : dns::dns_record::A);
        } catch (...) {
            continue;
        }
        if (!addresses) {
            continue;
        }
        size_t address_count = 0;
        for (const string& address: addresses->split_line()) {
            if (address_count >= dkim_max_mx_addresses) {
                break;
            }
            ++address_count;
            if (match_address_text(address, state.ip, 32, 128)) {
                validated.push_back(host);
                break;
            }
        }
    }
    state.validated_domains = validated;
    state.validated_loaded = true;
    return validated;
}

spf_result spf_checker::check(const string_view client_ip, const string_view helo, const string_view mail_from) const {
    spf_result result;
    const ip_bytes ip = parse_ip(client_ip.trim());
    if (!ip.valid) {
        result.status = spf_status::permerror;
        result.explanation = "invalid SMTP client IP address";
        return result;
    }

    string normalized_from = mail_from.trim();
    string sender_address;
    string sender_domain;
    if (normalized_from.empty() || normalized_from == "<>") {
        sender_domain = normalize_domain(helo);
        if (!sender_domain.empty()) {
            sender_address = "postmaster@" + sender_domain;
        }
    } else {
        sender_address = normalize_address(normalized_from);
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
    state.context.sender = sender_address;
    const size_t at = sender_address.rfind('@');
    state.context.local = at == string::npos ? string("postmaster") : sender_address.substr(0, at);
    state.context.sender_domain = sender_domain;
    state.context.helo = normalize_domain(helo);
    state.context.ipv6 = ip.ipv6;
    state.context.ip_text = string(client_ip.trim());
    state.context.ip_dotted = dotted_ip(ip);
    result = evaluate(sender_domain, state);
    result.domain = sender_domain;
    return result;
}

const spf_options& spf_checker::options() const noexcept { return options_; }

void spf_checker::set_options(spf_options options) noexcept { options_ = move(options); }

spf_result spf_checker::evaluate(const string& domain, eval_state& state) const {
    spf_result result;
    result.domain = domain;

    if (state.depth >= options_.max_recursion_depth) {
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
        if (token.compare_ignore_case("v=spf1") == 0) {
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
    bool evaluation_error = false;
    auto matched_status = spf_status::neutral;
    string matched_term;

    auto set_error = [&result, &evaluation_error](const spf_status status, const string& text) {
        if (!evaluation_error) {
            result.status = status;
            result.explanation = text;
            evaluation_error = true;
        }
    };
    auto count_lookup = [this, &state, &set_error]() -> bool {
        ++state.lookups;
        if (state.lookups > options_.max_dns_lookups) {
            set_error(spf_status::permerror, "SPF DNS lookup limit exceeded");
            state.limit_exceeded = true;
            return false;
        }
        return true;
    };
    auto count_void = [this, &state, &set_error]() -> bool {
        if (++state.void_lookups > options_.max_void_lookups) {
            set_error(spf_status::permerror, "SPF void lookup limit exceeded");
            state.limit_exceeded = true;
            return false;
        }
        return true;
    };
    auto expand_spec = [this, &state, &domain, &set_error](const string& spec, string& target) -> bool {
        if (!state.validated_loaded && spec_uses_p_macro(spec.view())) {
            collect_validated_domains(state, true);
            if (state.limit_exceeded) {
                set_error(spf_status::permerror, "SPF DNS lookup limit exceeded");
                return false;
            }
        }
        string error;
        if (!expand_spf_domain_spec(spec.view(), state.context, domain, state.validated_domains, target, error)) {
            set_error(spf_status::permerror, error);
            return false;
        }
        return true;
    };
    auto match_term = [&matched, &direct_match, &matched_term, &matched_status](const spf_term& term,
                                                                                const spf_status status) {
        matched = true;
        direct_match = true;
        matched_term = term.raw;
        matched_status = status;
    };

    for (const spf_term& term: terms) {
        if (evaluation_error) {
            break;
        }
        switch (term.kind) {
            case spf_term_kind::all: {
                match_term(term, spf_status_from_qualifier(term.qualifier, spf_status::pass));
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
                    set_error(spf_status::permerror, "invalid address in SPF term: " + term.raw);
                    break;
                }
                uint8_t prefix = want_ipv6 ? 128 : 32;
                if (slash != string::npos) {
                    uint64_t parsed_prefix = 0;
                    if (!parse_uint(term.argument.substr(slash + 1), parsed_prefix) ||
                        parsed_prefix > (want_ipv6 ? 128U : 32U)) {
                        set_error(spf_status::permerror, "invalid prefix in SPF term: " + term.raw);
                        break;
                    }
                    prefix = static_cast<uint8_t>(parsed_prefix);
                }
                if (prefix_matches(state.ip.bytes, network.bytes, prefix)) {
                    match_term(term, spf_status_from_qualifier(term.qualifier, spf_status::pass));
                }
                break;
            }
            case spf_term_kind::a: {
                string target = domain;
                string cidr;
                string spec_domain;
                if (!parse_spf_host_argument(term.argument.view(), spec_domain, cidr)) {
                    set_error(spf_status::permerror, "invalid a mechanism: " + term.raw);
                    break;
                }
                if (!spec_domain.empty()) {
                    if (!expand_spec(spec_domain, target)) {
                        break;
                    }
                }
                uint8_t cidr4 = 32;
                uint8_t cidr6 = 128;
                bool has4 = false;
                bool has6 = false;
                if (!parse_cidr_suffix(cidr, cidr4, cidr6, has4, has6)) {
                    set_error(spf_status::permerror, "invalid CIDR in SPF term: " + term.raw);
                    break;
                }
                if (!count_lookup()) {
                    break;
                }
                optional<string> records;
                try {
                    records = lookup(target.view(), state.ip.ipv6 ? dns::dns_record::AAAA : dns::dns_record::A);
                } catch (...) {
                    set_error(spf_status::temperror, "SPF address lookup failed for " + target);
                    break;
                }
                if (!records || records->empty()) {
                    if (!count_void()) {
                        break;
                    }
                    break;
                }
                if (match_address_records(records, state.ip, cidr4, cidr6)) {
                    match_term(term, spf_status_from_qualifier(term.qualifier, spf_status::pass));
                }
                break;
            }
            case spf_term_kind::mx: {
                string target = domain;
                string cidr;
                string spec_domain;
                if (!parse_spf_host_argument(term.argument.view(), spec_domain, cidr)) {
                    set_error(spf_status::permerror, "invalid mx mechanism: " + term.raw);
                    break;
                }
                if (!spec_domain.empty()) {
                    if (!expand_spec(spec_domain, target)) {
                        break;
                    }
                }
                uint8_t cidr4 = 32;
                uint8_t cidr6 = 128;
                bool has4 = false;
                bool has6 = false;
                if (!parse_cidr_suffix(cidr, cidr4, cidr6, has4, has6)) {
                    set_error(spf_status::permerror, "invalid CIDR in SPF term: " + term.raw);
                    break;
                }
                if (!count_lookup()) {
                    break;
                }
                optional<string> mx_records;
                try {
                    mx_records = lookup(target.view(), dns::dns_record::MX);
                } catch (...) {
                    set_error(spf_status::temperror, "SPF MX lookup failed for " + target);
                    break;
                }
                if (!mx_records || mx_records->empty()) {
                    if (!count_void()) {
                        break;
                    }
                    break;
                }
                size_t host_count = 0;
                for (const string& line: mx_records->split_line()) {
                    if (host_count >= dkim_max_mx_addresses) {
                        set_error(spf_status::permerror, "too many MX records for " + target);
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
                        set_error(spf_status::temperror, "SPF MX address lookup failed for " + host);
                        break;
                    }
                    if (match_address_records(addresses, state.ip, cidr4, cidr6)) {
                        match_term(term, spf_status_from_qualifier(term.qualifier, spf_status::pass));
                        break;
                    }
                }
                break;
            }
            case spf_term_kind::ptr: {
                if (!options_.enable_ptr) {
                    break;
                }
                string target = domain;
                string spec_domain;
                string cidr;
                if (!parse_spf_host_argument(term.argument.view(), spec_domain, cidr) || !cidr.empty()) {
                    set_error(spf_status::permerror, "invalid ptr mechanism: " + term.raw);
                    break;
                }
                if (!spec_domain.empty()) {
                    if (!expand_spec(spec_domain, target)) {
                        break;
                    }
                }
                const vector<string> validated = collect_validated_domains(state, true);
                if (state.limit_exceeded) {
                    set_error(spf_status::permerror, "SPF DNS lookup limit exceeded");
                    break;
                }
                for (const string& host: validated) {
                    const string target_suffix = "." + target;
                    if (host.view() == target.view() || host.ends_with(target_suffix.view())) {
                        match_term(term, spf_status_from_qualifier(term.qualifier, spf_status::pass));
                        break;
                    }
                }
                break;
            }
            case spf_term_kind::exists: {
                string target;
                if (!expand_spec(term.argument, target)) {
                    break;
                }
                if (!count_lookup()) {
                    break;
                }
                optional<string> addresses;
                try {
                    addresses = lookup(target.view(), dns::dns_record::A);
                } catch (...) {
                    set_error(spf_status::temperror, "SPF exists lookup failed for " + target);
                    break;
                }
                if (!addresses || addresses->empty()) {
                    if (!count_void()) {
                        break;
                    }
                    break;
                }
                match_term(term, spf_status_from_qualifier(term.qualifier, spf_status::pass));
                break;
            }
            case spf_term_kind::include: {
                string target;
                if (!expand_spec(term.argument, target)) {
                    break;
                }
                if (!count_lookup()) {
                    break;
                }
                const spf_result included = evaluate(target, state);
                if (included.status == spf_status::temperror) {
                    set_error(spf_status::temperror, included.explanation);
                } else if (included.status == spf_status::permerror) {
                    set_error(spf_status::permerror, included.explanation);
                } else if (included.status == spf_status::none) {
                    if (!count_void()) {
                        break;
                    }
                    set_error(spf_status::permerror, "include domain has no SPF record: " + target);
                } else if (included.status == spf_status::pass) {
                    match_term(term, spf_status_from_qualifier(term.qualifier, spf_status::pass));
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
        string target;
        if (!expand_spec(redirect_target, target)) {
            // expand_spec already reported a permerror
        } else if (!count_lookup()) {
            // count_lookup already reported a permerror
        } else {
            const spf_result redirected = evaluate(target, state);
            if (redirected.status == spf_status::none) {
                if (count_void()) {
                    set_error(spf_status::permerror, "redirect domain has no SPF record: " + target);
                }
            } else if (redirected.status == spf_status::permerror) {
                set_error(spf_status::permerror, redirected.explanation);
            } else if (redirected.status == spf_status::temperror) {
                set_error(spf_status::temperror, redirected.explanation);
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

    if (!evaluation_error && direct_match && result.status == spf_status::fail && options_.enable_exp &&
        !exp_target.empty()) {
        string target;
        string error;
        vector<string> validated = state.validated_domains;
        if (!state.validated_loaded && spec_uses_p_macro(exp_target.view())) {
            collect_validated_domains(state, false);
            validated = state.validated_domains;
        }
        if (expand_spf_domain_spec(exp_target.view(), state.context, domain, validated, target, error)) {
            try {
                const optional<string> explanation = lookup(target.view(), dns::dns_record::TXT);
                if (explanation) {
                    const vector<string> lines = explanation->split_line();
                    if (lines.size() == 1) {
                        string text;
                        if (expand_spf_explain_text(lines.front().view(), state.context, domain, validated, text) &&
                            !text.empty()) {
                            result.explanation = text;
                        }
                    }
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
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


struct dkim_signer::impl {
    unique_ptr<::EVP_PKEY, pkey_deleter> key;
    bool ed25519{false};
};

dkim_signer::dkim_signer(const string_view private_key_pem) :
impl_(new impl()) {
    impl_->key = load_dkim_private_key(private_key_pem);
    if (!impl_->key) {
        NEFORCE_THROW_EXCEPTION(value_exception("DKIM private key is not a usable PEM RSA or Ed25519 key"));
    }
    impl_->ed25519 = is_ed25519_key(impl_->key.get());
}

dkim_signer::~dkim_signer() = default;

dkim_signer::dkim_signer(dkim_signer&& other) noexcept = default;

dkim_signer& dkim_signer::operator=(dkim_signer&& other) noexcept = default;

bool dkim_signer::valid() const noexcept { return impl_ && impl_->key; }

string dkim_signer::algorithm() const { return impl_ && impl_->ed25519 ? "ed25519-sha256" : "rsa-sha256"; }

string dkim_signer::sign_header(const string_view raw_message, const dkim_signing_options& options) const {
    if (!valid()) {
        NEFORCE_THROW_EXCEPTION(value_exception("DKIM signer has no private key"));
    }
    const string domain = normalize_domain(options.domain);
    const string selector = normalize_domain(options.selector);
    if (domain.empty() || selector.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("DKIM signing requires non-empty d= and s="));
    }
    if (!options.identity.empty()) {
        const size_t at = options.identity.rfind('@');
        const string identity_domain =
                normalize_domain(at == string::npos ? options.identity : options.identity.substr(at + 1));
        const string domain_suffix = "." + domain;
        if (!identity_domain.empty() && identity_domain != domain && !identity_domain.ends_with(domain_suffix.view())) {
            NEFORCE_THROW_EXCEPTION(value_exception("DKIM i= domain is outside d="));
        }
    }

    const mail_layout mail = parse_mail(raw_message);
    vector<string> requested = options.signed_headers.empty() ? default_signed_headers() : options.signed_headers;
    vector<string> header_names;
    bool has_from = false;
    for (const string& item: requested) {
        string name = item;
        name.trim();
        name.lowercase();
        if (name.empty()) {
            NEFORCE_THROW_EXCEPTION(value_exception("DKIM h= contains an empty header name"));
        }
        if (name == "from") {
            has_from = true;
        }
        header_names.push_back(name);
    }
    if (!has_from) {
        NEFORCE_THROW_EXCEPTION(value_exception("DKIM h= must include From"));
    }

    vector<uint8_t> used(mail.headers.size(), 0);
    vector<size_t> chosen;
    for (const string& name: header_names) {
        for (size_t i = mail.headers.size(); i-- > 0;) {
            if (used[i] == 0 && mail.headers[i].name == name) {
                used[i] = 1;
                chosen.push_back(i);
                break;
            }
        }
    }
    if (chosen.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("DKIM h= does not match any message header"));
    }

    string header_list;
    for (size_t i = 0; i < chosen.size(); ++i) {
        if (i != 0) {
            header_list += ':';
        }
        header_list += mail.headers[chosen[i]].name;
    }

    const bool relaxed_header = options.header_canonicalization == dkim_canonicalization::relaxed;
    const bool relaxed_body = options.body_canonicalization == dkim_canonicalization::relaxed;
    string canonical_body = canonicalize_body(mail.body, relaxed_body);
    if (options.body_length) {
        const uint64_t length = *options.body_length;
        if (length > canonical_body.size()) {
            NEFORCE_THROW_EXCEPTION(value_exception("DKIM l= exceeds the canonical body length"));
        }
        canonical_body = canonical_body.substr(0, static_cast<size_t>(length));
    }
    const const_byte_view body_view{reinterpret_cast<const byte_t*>(canonical_body.data()), canonical_body.size()};
    const byte_vector body_digest = SHA256::hash(body_view);
    const string body_hash = base64::encode(body_digest.view());

    const uint64_t now = options.timestamp ? *options.timestamp
                                           : static_cast<uint64_t>(system_clock::now().since_epoch().to_sec().count());
    string tags = "v=1; a=" + algorithm() + "; c=" + (relaxed_header ? "relaxed" : "simple") + "/" +
                  (relaxed_body ? "relaxed" : "simple") + "; d=" + domain + "; s=" + selector + "; q=dns/txt";
    if (options.include_timestamp) {
        tags += "; t=" + to_string(now);
    }
    if (options.expiration) {
        tags += "; x=" + to_string(*options.expiration);
    }
    if (!options.identity.empty()) {
        tags += "; i=" + options.identity;
    }
    tags += "; h=" + header_list;
    tags += "; bh=" + body_hash;
    if (options.body_length) {
        tags += "; l=" + to_string(*options.body_length);
    }
    tags += "; b=";

    mail_header signature;
    signature.name = "dkim-signature";
    signature.value = " " + tags;
    signature.raw = "DKIM-Signature:" + signature.value;

    string header_data;
    for (const size_t index: chosen) {
        header_data += canonicalize_header(mail.headers[index], relaxed_header);
    }
    string canonical_signature = canonicalize_header(signature, relaxed_header);
    if (canonical_signature.size() >= 2) {
        canonical_signature.resize(canonical_signature.size() - 2);
    }
    header_data += canonical_signature;

    const byte_vector signature_bytes = sign_dkim_data(impl_->key.get(), impl_->ed25519, header_data.view());
    if (signature_bytes.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("DKIM signature computation failed"));
    }
    return "DKIM-Signature: " + tags + base64::encode(signature_bytes.view());
}

string dkim_signer::sign(const string_view raw_message, const dkim_signing_options& options) const {
    string message = sign_header(raw_message, options);
    message += "\r\n";
    message += string(raw_message);
    return message;
}

string sign_dkim(const string_view raw_message, const string_view private_key_pem,
                 const dkim_signing_options& options) {
    dkim_signer signer(private_key_pem);
    return signer.sign(raw_message, options);
}

namespace {

    vector<string> collect_dmarc_records(const optional<string>& text) {
        vector<string> records;
        if (!text) {
            return records;
        }
        for (const string& line: text->split_line()) {
            const string trimmed = line.trim();
            if (!istarts_with(trimmed, "v=DMARC1") ||
                (trimmed.size() > 8 && !is_space(trimmed[8]) && trimmed[8] != ';')) {
                continue;
            }
            records.push_back(trimmed);
        }
        return records;
    }

} // namespace

dmarc_evaluator::dmarc_evaluator(dns::dns_resolver& resolver) :
resolver_(&resolver) {}

dmarc_evaluator::dmarc_evaluator(dns::dns_resolver& resolver, record_provider provider) :
resolver_(&resolver),
provider_(move(provider)) {}

dmarc_evaluator::dmarc_evaluator(dns::dns_resolver& resolver, dmarc_options options) :
resolver_(&resolver),
options_(move(options)) {}

dmarc_evaluator::dmarc_evaluator(dns::dns_resolver& resolver, record_provider provider, dmarc_options options) :
resolver_(&resolver),
provider_(move(provider)),
options_(move(options)) {}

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

dmarc_result dmarc_evaluator::evaluate(const string_view from, const spf_result& spf, const dkim_result& dkim) const {
    dmarc_result result;
    const string domain = normalize_domain(from);
    result.from_domain = domain;
    result.domain = domain;
    if (domain.empty()) {
        result.reason = "empty From domain";
        return result;
    }

    const string organizational = organizational_domain_with_psl(domain.view(), options_.public_suffix);
    result.organizational_domain = organizational;

    bool lookup_failed = false;
    optional<string> record_text;
    try {
        record_text = lookup(string("_dmarc." + domain).view());
    } catch (...) {
        lookup_failed = true;
    }
    string record_name = domain;
    vector<string> dmarc_records = collect_dmarc_records(record_text);
    if (dmarc_records.empty() && !lookup_failed && organizational != domain) {
        try {
            const optional<string> organizational_text = lookup(string("_dmarc." + organizational).view());
            const vector<string> organizational_records = collect_dmarc_records(organizational_text);
            if (!organizational_records.empty()) {
                dmarc_records = organizational_records;
                record_name = organizational;
            }
        } catch (...) {
            lookup_failed = true;
        }
    }
    const bool multiple_records = dmarc_records.size() > 1;
    dmarc_policy_tags tags;

    bool record_found = false;
    if (!multiple_records && dmarc_records.size() == 1) {
        map<string, string> values;
        if (parse_tag_list(dmarc_records.front(), values)) {
            const string policy_text = tag_value(values, "p");
            auto policy = dmarc_policy::none;
            const bool policy_valid = parse_dmarc_policy(policy_text, policy);
            parse_dmarc_tags(values, tags);
            if (policy_valid) {
                tags.policy = policy;
                record_found = true;
            } else if (!tags.rua.empty()) {
                // RFC 7489 §6.6.3: an invalid p= with a usable rua= is treated as p=none.
                tags.policy = dmarc_policy::none;
                record_found = true;
            }
        }
    }

    result.dkim_alignment = tags.dkim_mode;
    result.spf_alignment = tags.spf_mode;
    result.spf_aligned =
            spf.status == spf_status::pass &&
            domains_aligned_with_psl(spf.domain.view(), domain.view(), tags.spf_mode, options_.public_suffix);
    result.dkim_aligned =
            dkim.status == dkim_status::pass &&
            domains_aligned_with_psl(dkim.domain.view(), domain.view(), tags.dkim_mode, options_.public_suffix);
    result.aligned = result.spf_aligned || result.dkim_aligned;

    if (!record_found) {
        result.domain = record_name;
        if (multiple_records) {
            result.reason = "multiple DMARC records";
        } else if (lookup_failed) {
            result.reason = "DMARC record lookup failed";
        } else {
            result.reason = "no DMARC record";
        }
        return result;
    }

    result.domain = record_name;
    dmarc_policy published = tags.policy;
    if (record_name != domain && record_name == organizational && tags.has_subdomain_policy) {
        published = tags.subdomain_policy;
    }
    result.published_policy = published;
    result.pct = tags.pct;
    result.fo = tags.fo;
    result.rf = tags.rf;
    result.ri = tags.ri;
    result.rua = tags.rua;
    result.ruf = tags.ruf;

    uint32_t sample = 0;
    if (options_.pct_sampler) {
        sample = options_.pct_sampler() % 100U;
    } else {
        sample = deterministic_pct_sample(domain.view());
    }
    result.pct_sampled = tags.pct >= 100 || sample < tags.pct;
    result.policy = result.pct_sampled ? published : downgrade_policy(published);

    if (result.aligned) {
        result.reason = result.spf_aligned && result.dkim_aligned
                                ? "SPF and DKIM aligned"
                                : (result.spf_aligned ? "SPF aligned" : "DKIM aligned");
    } else {
        result.reason = "neither SPF nor DKIM aligned";
    }
    if (!result.pct_sampled) {
        result.reason += " (sampled out by pct)";
    }
    return result;
}

const dmarc_options& dmarc_evaluator::options() const noexcept { return options_; }

void dmarc_evaluator::set_options(dmarc_options options) noexcept { options_ = move(options); }

string build_dmarc_aggregate_report_xml(const dmarc_aggregate_report& report) {
    string xml;
    xml += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml += "<feedback>\n";
    xml += "  <report_metadata>\n";
    xml_element(xml, 2, "org_name", report.org_name);
    xml_element(xml, 2, "email", report.email);
    if (!report.extra_contact_info.empty()) {
        xml_element(xml, 2, "extra_contact_info", report.extra_contact_info);
    }
    xml_element(xml, 2, "report_id", report.report_id);
    xml += "    <date_range>\n";
    xml_element(xml, 3, "begin", to_string(report.date_begin));
    xml_element(xml, 3, "end", to_string(report.date_end));
    xml += "    </date_range>\n";
    xml += "  </report_metadata>\n";
    xml += "  <policy_published>\n";
    xml_element(xml, 2, "domain", report.domain);
    xml_element(xml, 2, "adkim", dmarc_alignment_text(report.adkim));
    xml_element(xml, 2, "aspf", dmarc_alignment_text(report.aspf));
    xml_element(xml, 2, "p", dmarc_policy_text(report.policy));
    xml_element(xml, 2, "sp", dmarc_policy_text(report.subdomain_policy));
    xml_element(xml, 2, "pct", to_string(static_cast<unsigned>(report.pct)));
    xml_element(xml, 2, "fo", report.fo);
    xml += "  </policy_published>\n";
    for (const dmarc_report_record& record: report.records) {
        xml += "  <record>\n";
        xml += "    <row>\n";
        xml_element(xml, 3, "source_ip", record.source_ip);
        xml_element(xml, 3, "count", to_string(record.count));
        xml += "      <policy_evaluated>\n";
        xml_element(xml, 4, "disposition", dmarc_policy_text(record.disposition));
        xml_element(xml, 4, "dkim", record.dkim_result);
        xml_element(xml, 4, "spf", record.spf_result);
        xml += "      </policy_evaluated>\n";
        xml += "    </row>\n";
        xml += "    <identifiers>\n";
        xml_element(xml, 3, "header_from", record.header_from);
        xml += "    </identifiers>\n";
        xml += "    <auth_results>\n";
        for (const dmarc_report_dkim_auth& auth: record.dkim_auth) {
            xml += "      <dkim>\n";
            xml_element(xml, 4, "domain", auth.domain);
            if (!auth.selector.empty()) {
                xml_element(xml, 4, "selector", auth.selector);
            }
            xml_element(xml, 4, "result", auth.result);
            xml += "      </dkim>\n";
        }
        for (const dmarc_report_spf_auth& auth: record.spf_auth) {
            xml += "      <spf>\n";
            xml_element(xml, 4, "domain", auth.domain);
            xml_element(xml, 4, "result", auth.result);
            xml += "      </spf>\n";
        }
        xml += "    </auth_results>\n";
        xml += "  </record>\n";
    }
    xml += "</feedback>\n";
    return xml;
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

const spam_filter::config& spam_filter::configuration() const noexcept { return config_; }

void spam_filter::set_config(config cfg) noexcept { config_ = move(cfg); }

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
