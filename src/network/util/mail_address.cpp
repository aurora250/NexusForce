#include <NeForce/core/string/char_types.hpp>
#include <NeForce/network/util/mail_address.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    bool is_atext(const char chr) noexcept {
        if (is_alpha_or_digit(chr)) {
            return true;
        }
        switch (chr) {
            case '!':
            case '#':
            case '$':
            case '%':
            case '&':
            case '\'':
            case '*':
            case '+':
            case '-':
            case '/':
            case '=':
            case '?':
            case '^':
            case '_':
            case '`':
            case '{':
            case '|':
            case '}':
            case '~':
                return true;
            default:
                return false;
        }
    }

    bool is_dot_atom(const string_view local) noexcept {
        if (local.empty() || local.front() == '.' || local.back() == '.') {
            return false;
        }
        bool previous_dot = false;
        for (const char chr: local) {
            if (chr == '.') {
                if (previous_dot) {
                    return false;
                }
                previous_dot = true;
                continue;
            }
            if (!is_atext(chr)) {
                return false;
            }
            previous_dot = false;
        }
        return true;
    }

    bool is_quoted_local(const string_view local) noexcept {
        if (local.size() < 2 || local.front() != '"' || local.back() != '"') {
            return false;
        }
        for (size_t index = 1; index + 1 < local.size(); ++index) {
            const char chr = local[index];
            if (chr == '\\') {
                if (index + 2 >= local.size()) {
                    return false;
                }
                ++index;
                if (is_cntrl(local[index])) {
                    return false;
                }
                continue;
            }
            if (chr == '"' || is_cntrl(chr)) {
                return false;
            }
        }
        return true;
    }

    bool is_domain_label(const string_view label) noexcept {
        if (label.empty() || label.size() > 63) {
            return false;
        }
        if (!is_alpha(label.front()) && !is_digit(label.front())) {
            return false;
        }
        if (!is_alpha(label.back()) && !is_digit(label.back())) {
            return false;
        }
        for (const char chr: label) {
            if (!is_alpha(chr) && !is_digit(chr) && chr != '-') {
                return false;
            }
        }
        return true;
    }

    bool is_domain(const string_view domain) noexcept {
        if (domain.empty() || domain.size() > 253 || domain.front() == '.' || domain.back() == '.') {
            return false;
        }
        size_t start = 0;
        while (start < domain.size()) {
            const size_t dot = domain.find('.', start);
            const size_t end = dot == string_view::npos ? domain.size() : dot;
            if (!is_domain_label(domain.substr(start, end - start))) {
                return false;
            }
            if (dot == string_view::npos) {
                break;
            }
            start = dot + 1;
        }
        return true;
    }
} // namespace


optional<mail_address> mail_address::parse(string_view text) {
    text = text.trim();
    if (text.empty()) {
        return none;
    }
    if (text.size() >= 2 && text.front() == '<' && text.back() == '>') {
        text = text.substr(1, text.size() - 2);
    } else if (text.front() == '<' || text.back() == '>') {
        return none;
    }
    if (text.empty() || text.size() > 254) {
        return none;
    }

    const size_t at_pos = text.rfind('@');
    if (at_pos == string_view::npos || at_pos == 0 || at_pos + 1 >= text.size()) {
        return none;
    }
    const string_view local = text.head(at_pos);
    const string_view domain = text.tail(at_pos + 1);
    if (local.size() > 64 || !is_domain(domain)) {
        return none;
    }
    if (local.front() == '"') {
        if (!is_quoted_local(local)) {
            return none;
        }
    } else if (!is_dot_atom(local)) {
        return none;
    }

    mail_address result;
    result.local_part_ = string(local);
    result.domain_ = string(domain);
    result.domain_.lowercase();
    return result;
}

mail_address mail_address::from_string(const string_view text) {
    auto parsed = parse(text);
    if (!parsed) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid email address"));
    }
    return move(*parsed);
}

string mail_address::to_string() const { return local_part_ + "@" + domain_; }

NEFORCE_END_NAMESPACE__
