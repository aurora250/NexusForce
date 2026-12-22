#ifndef NEFORCE_CORE_STRING_REGEX_ENGINE_TYPES_SRC__
#define NEFORCE_CORE_STRING_REGEX_ENGINE_TYPES_SRC__
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/string/string.hpp>
#include "engine_common.hpp"
NEFORCE_BEGIN_NAMESPACE__

struct code_range {
    uint32_t first;
    uint32_t last;
};

struct char_class {
    bool negate = false;
    bool caseless = false;
    bool ascii_ready = false;
    uint8_t ascii[32] = {}; // TODO: use charset instead
    vector<code_range> ranges;

    void add(const uint32_t first, const uint32_t last) { ranges.push_back(code_range{first, last}); }

    void add_ascii_class(char kind);
    void add_categories(uint32_t mask);
    void add_script(int script);
    void normalize();
    void build_ascii() noexcept;
    NEFORCE_NODISCARD bool contains(uint32_t code_point) const noexcept;
};

struct child_list {
    const int32_t* data = nullptr;
    int32_t count = 0;

    NEFORCE_NODISCARD size_t size() const noexcept { return static_cast<size_t>(count); }
    NEFORCE_NODISCARD bool empty() const noexcept { return count == 0; }
    NEFORCE_NODISCARD int32_t operator[](const size_t index) const noexcept { return data[index]; }
    NEFORCE_NODISCARD int32_t back() const noexcept { return data[count - 1]; }
    NEFORCE_NODISCARD const int32_t* begin() const noexcept { return data; }
    NEFORCE_NODISCARD const int32_t* end() const noexcept { return data + count; }
};

struct node {
    enum class kind : uint8_t {
        empty,
        literal,
        any,
        char_class,
        concat,
        alternate,
        repeat,
        capture,
        group,
        look,
        atomic,
        keep,
        begin_search,
        conditional,
        backref,
        begin_line,
        end_line,
        begin_subject,
        end_subject,
        end_subject_final,
        word_boundary,
        non_word_boundary,
        cluster,
        call,
        code_unit,
        accept,
        prune,
        skip_verb,
        then_verb,
        fail_verb,
    };

    enum class repeat_mode : uint8_t {
        greedy = 0,
        lazy = 1,
        possessive = 2,
    };

    kind type = kind::empty;
    uint32_t code_point = 0;
    int32_t class_index = -1;
    int32_t capture = -1;
    int32_t minimum = 0;
    int32_t maximum = -1;
    repeat_mode mode = repeat_mode::greedy;
    bool caseless = false;
    bool dotall = false;
    bool multiline = false;
    bool ucp = false;
    bool posix = false;
    int32_t look_kind = 0;
    int32_t group = 0;
    size_t offset = 0;
    child_list children;
};

enum class op : uint8_t {
    fail = 0,
    match,
    accept,
    code_unit,
    prune,
    skip,
    char_match,
    any,
    char_class,
    run_char,
    repeat_char,
    split,
    jump,
    save,
    begin_line,
    end_line,
    begin_subject,
    end_subject,
    end_subject_final,
    word_boundary,
    non_word_boundary,
    backref,
    look,
    atomic,
    call,
    cluster,
    keep,
    begin_search,
    branch_group,
    loop_enter,
    loop_check,
    then,
    sub_return,
    repeat_bounded_char,
};

struct instruction {
    op code = op::fail;
    int32_t a = 0;
    int32_t b = 0;
    int32_t c = 0;
    int32_t d = 0;
    int32_t e = 0;
    int32_t f = 0;
};

inline void char_class::normalize() {
    if (ranges.empty()) {
        return;
    }

    sort(ranges.begin(), ranges.end(),
         [](const code_range& left, const code_range& right) { return left.first < right.first; });

    size_t merged = 1;
    for (size_t index = 1; index < ranges.size(); ++index) {
        if (ranges[index].first <= ranges[merged - 1].last + 1) {
            ranges[merged - 1].last = max(ranges[index].last, ranges[merged - 1].last);
        } else {
            ranges[merged++] = ranges[index];
        }
    }

    ranges.resize(merged);
}

inline void char_class::build_ascii() noexcept {
    for (size_t index = 0; index < sizeof(ascii); ++index) {
        ascii[index] = 0;
    }

    for (const code_range& range: ranges) {
        if (range.first >= 0x80U) {
            continue;
        }

        const uint32_t last = range.last < 0x7FU ? range.last : 0x7FU;
        const uint32_t first_byte = range.first >> 3;
        const uint32_t last_byte = last >> 3;

        if (first_byte == last_byte) {
            const uint32_t width = last - range.first + 1U;
            ascii[first_byte] |= static_cast<uint8_t>(((1U << width) - 1U) << (range.first & 7U));
        } else {
            ascii[first_byte] |= static_cast<uint8_t>(0xFFU << (range.first & 7U));
            for (uint32_t byte = first_byte + 1; byte < last_byte; ++byte) {
                ascii[byte] = 0xFFU;
            }
            ascii[last_byte] |= static_cast<uint8_t>((1U << ((last & 7U) + 1U)) - 1U);
        }
    }

    if (caseless) {
        for (uint32_t value = 'a'; value <= 'z'; ++value) {
            if ((ascii[value >> 3] & static_cast<uint8_t>(1U << (value & 7U))) != 0) {
                const uint32_t upper = value - 32U;
                ascii[upper >> 3] |= static_cast<uint8_t>(1U << (upper & 7U));
            }
        }

        for (uint32_t value = 'A'; value <= 'Z'; ++value) {
            if ((ascii[value >> 3] & static_cast<uint8_t>(1U << (value & 7U))) != 0) {
                const uint32_t lower = value + 32U;
                ascii[lower >> 3] |= static_cast<uint8_t>(1U << (lower & 7U));
            }
        }
    }

    ascii_ready = true;
}

inline bool char_class::contains(const uint32_t code_point) const noexcept {
    if (ascii_ready && code_point < 0x80U) {
        const bool hit = (ascii[code_point >> 3] & static_cast<uint8_t>(1U << (code_point & 7U))) != 0;
        return negate ? !hit : hit;
    }

    const auto search = [this](const uint32_t value) noexcept -> bool {
        size_t low = 0;
        size_t high = ranges.size();

        while (low < high) {
            const size_t middle = low + (high - low) / 2;

            if (value < ranges[middle].first) {
                high = middle;
            } else if (value > ranges[middle].last) {
                low = middle + 1;
            } else {
                return true;
            }
        }

        return false;
    };

    bool hit = search(code_point);

    if (!hit && caseless) {
        hit = search(to_lower(code_point)) || search(to_upper(code_point));
    }

    return hit != negate;
}

inline void char_class::add_ascii_class(const char kind) {
    switch (kind) {
        case 'd':
            add('0', '9');
            break;
        case 'w':
            add('a', 'z');
            add('A', 'Z');
            add('0', '9');
            add('_', '_');
            break;
        default:
            add(0x09, 0x0D);
            add(' ', ' ');
            break;
    }
}

inline void char_class::add_categories(const uint32_t mask) {
    for (const auto& entry: regex_ucd::ranges) {
        if ((mask & (1U << (entry.category - 1U))) != 0U) {
            add(entry.start, entry.end);
        }
    }
}

inline void char_class::add_script(const int script) {
    switch (script) {
        case 1: // Han
            add(0x2E80, 0x2EF3);
            add(0x2F00, 0x2FD5);
            add(0x3005, 0x3005);
            add(0x3007, 0x3007);
            add(0x3021, 0x3029);
            add(0x3038, 0x303B);
            add(0x3400, 0x4DBF);
            add(0x4E00, 0x9FFF);
            add(0xF900, 0xFAFF);
            add(0x20000, 0x2A6DF);
            add(0x2A700, 0x2EBEF);
            add(0x2F800, 0x2FA1F);
            add(0x30000, 0x3134F);
            break;
        case 2: // Hiragana
            add(0x3041, 0x309F);
            add(0x1B001, 0x1B11F);
            break;
        case 3: // Katakana
            add(0x30A1, 0x30FF);
            add(0x31F0, 0x31FF);
            add(0xFF66, 0xFF9D);
            add(0x1B000, 0x1B000);
            break;
        case 4: // Hangul
            add(0x1100, 0x11FF);
            add(0x3131, 0x318E);
            add(0xA960, 0xA97F);
            add(0xAC00, 0xD7A3);
            add(0xD7B0, 0xD7FF);
            break;
        case 5: // Latin
            add(0x41, 0x5A);
            add(0x61, 0x7A);
            add(0xAA, 0xAA);
            add(0xBA, 0xBA);
            add(0xC0, 0xD6);
            add(0xD8, 0xF6);
            add(0xF8, 0x2B8);
            add(0x2E0, 0x2E4);
            add(0x1D00, 0x1D25);
            add(0x1D2C, 0x1D5C);
            add(0x1D62, 0x1D65);
            add(0x1D6B, 0x1D77);
            add(0x1D79, 0x1DBE);
            add(0x1E00, 0x1EFF);
            add(0x2071, 0x2071);
            add(0x207F, 0x207F);
            add(0x2090, 0x209C);
            add(0x212A, 0x212B);
            add(0x2132, 0x2132);
            add(0x214E, 0x214E);
            add(0x2160, 0x2188);
            add(0x2C60, 0x2C7F);
            add(0xA722, 0xA787);
            add(0xA78B, 0xA7CA);
            add(0xA7D0, 0xA7D9);
            add(0xA7F2, 0xA7FF);
            add(0xAB30, 0xAB5A);
            add(0xAB5C, 0xAB69);
            add(0xFB00, 0xFB06);
            add(0xFF21, 0xFF3A);
            add(0xFF41, 0xFF5A);
            add(0x10780, 0x107BA);
            add(0x1DF00, 0x1DF1E);
            break;
        case 6: // Greek
            add(0x370, 0x373);
            add(0x375, 0x377);
            add(0x37A, 0x37D);
            add(0x37F, 0x37F);
            add(0x384, 0x384);
            add(0x386, 0x386);
            add(0x388, 0x38A);
            add(0x38C, 0x38C);
            add(0x38E, 0x3A1);
            add(0x3A3, 0x3E1);
            add(0x3F0, 0x3FF);
            add(0x1D26, 0x1D2A);
            add(0x1D5D, 0x1D61);
            add(0x1D66, 0x1D6A);
            add(0x1DBF, 0x1DBF);
            add(0x1F00, 0x1F15);
            add(0x1F18, 0x1F1D);
            add(0x1F20, 0x1F45);
            add(0x1F48, 0x1F4D);
            add(0x1F50, 0x1F57);
            add(0x1F59, 0x1F59);
            add(0x1F5B, 0x1F5B);
            add(0x1F5D, 0x1F5D);
            add(0x1F5F, 0x1F7D);
            add(0x1F80, 0x1FB4);
            add(0x1FB6, 0x1FC4);
            add(0x1FC6, 0x1FD3);
            add(0x1FD6, 0x1FDB);
            add(0x1FDD, 0x1FEF);
            add(0x1FF2, 0x1FF4);
            add(0x1FF6, 0x1FFE);
            add(0x2126, 0x2126);
            add(0xAB65, 0xAB65);
            add(0x10140, 0x1018E);
            add(0x101A0, 0x101A0);
            add(0x1D200, 0x1D245);
            break;
        case 7: // Cyrillic
            add(0x400, 0x484);
            add(0x487, 0x52F);
            add(0x1C80, 0x1C88);
            add(0x1D2B, 0x1D2B);
            add(0x1D78, 0x1D78);
            add(0x2DE0, 0x2DFF);
            add(0xA640, 0xA69F);
            add(0xFE2E, 0xFE2F);
            break;
        case 8: // Arabic
            add(0x600, 0x604);
            add(0x606, 0x60B);
            add(0x60D, 0x61A);
            add(0x61C, 0x61E);
            add(0x620, 0x63F);
            add(0x641, 0x64A);
            add(0x656, 0x66F);
            add(0x671, 0x6DC);
            add(0x6DE, 0x6FF);
            add(0x750, 0x77F);
            add(0x870, 0x88E);
            add(0x890, 0x891);
            add(0x898, 0x8E1);
            add(0x8E3, 0x8FF);
            add(0xFB50, 0xFBC2);
            add(0xFBD3, 0xFD3D);
            add(0xFD40, 0xFD8F);
            add(0xFD92, 0xFDC7);
            add(0xFDCF, 0xFDCF);
            add(0xFDF0, 0xFDFF);
            add(0xFE70, 0xFE74);
            add(0xFE76, 0xFEFC);
            add(0x10E60, 0x10E7E);
            add(0x1EE00, 0x1EEBB);
            break;
        case 9: // Thai
            add(0xE01, 0xE3A);
            add(0xE40, 0xE5B);
            break;
        case 10: // Devanagari
            add(0x900, 0x950);
            add(0x955, 0x963);
            add(0x966, 0x97F);
            add(0xA8E0, 0xA8FF);
            add(0x11B00, 0x11B09);
            break;
        case 11: // Armenian
            add(0x531, 0x556);
            add(0x559, 0x58A);
            add(0x58D, 0x58F);
            add(0xFB13, 0xFB17);
            break;
        case 12: // Hebrew
            add(0x591, 0x5C7);
            add(0x5D0, 0x5EA);
            add(0x5EF, 0x5F4);
            add(0xFB1D, 0xFB36);
            add(0xFB38, 0xFB3C);
            add(0xFB3E, 0xFB3E);
            add(0xFB40, 0xFB41);
            add(0xFB43, 0xFB44);
            add(0xFB46, 0xFB4F);
            break;
        case 13: // Common (curated: punctuation, symbols, digits and format characters)
            add(0x00, 0x40);
            add(0x5B, 0x60);
            add(0x7B, 0xBF);
            add(0x2000, 0x206F);
            add(0x20A0, 0x20CF);
            add(0x2100, 0x2125);
            add(0x2190, 0x23FF);
            add(0x2400, 0x2426);
            add(0x2440, 0x244A);
            add(0x2460, 0x27EF);
            add(0x2900, 0x2BFF);
            add(0x3000, 0x3004);
            add(0x3006, 0x3006);
            add(0x3008, 0x3020);
            add(0x3030, 0x3037);
            add(0x303C, 0x303F);
            add(0xFE10, 0xFE19);
            add(0xFE30, 0xFE52);
            add(0xFE54, 0xFE66);
            add(0xFF01, 0xFF20);
            add(0xFF3B, 0xFF40);
            add(0xFF5B, 0xFF65);
            break;
        case 14: // Inherited (combining marks shared across scripts)
            add(0x300, 0x36F);
            add(0x483, 0x486);
            add(0x1AB0, 0x1ACE);
            add(0x1DC0, 0x1DFF);
            add(0x20D0, 0x20F0);
            add(0xFE00, 0xFE0F);
            add(0xFE20, 0xFE2D);
            add(0x101FD, 0x101FD);
            add(0x1D167, 0x1D169);
            add(0xE0100, 0xE01EF);
            break;
        case 15: // Mongolian
            add(0x1800, 0x1801);
            add(0x1804, 0x1804);
            add(0x1806, 0x1806);
            add(0x1807, 0x180A);
            add(0x180B, 0x180D);
            add(0x180E, 0x180E);
            add(0x1810, 0x1819);
            add(0x1820, 0x1842);
            add(0x1843, 0x1843);
            add(0x1844, 0x1878);
            add(0x1880, 0x1884);
            add(0x1885, 0x1886);
            add(0x1887, 0x18A8);
            add(0x18A9, 0x18A9);
            add(0x18AA, 0x18AA);
            add(0x11660, 0x1166C);
            break;
        default:
            break;
    }
}

enum : uint32_t {
    cat_lu = 1U << 0U,
    cat_ll = 1U << 1U,
    cat_lt = 1U << 2U,
    cat_lm = 1U << 3U,
    cat_lo = 1U << 4U,
    cat_mn = 1U << 5U,
    cat_mc = 1U << 6U,
    cat_me = 1U << 7U,
    cat_nd = 1U << 8U,
    cat_nl = 1U << 9U,
    cat_no = 1U << 10U,
    cat_pc = 1U << 11U,
    cat_pd = 1U << 12U,
    cat_ps = 1U << 13U,
    cat_pe = 1U << 14U,
    cat_pi = 1U << 15U,
    cat_pf = 1U << 16U,
    cat_po = 1U << 17U,
    cat_sm = 1U << 18U,
    cat_sc = 1U << 19U,
    cat_sk = 1U << 20U,
    cat_so = 1U << 21U,
    cat_zs = 1U << 22U,
    cat_zl = 1U << 23U,
    cat_zp = 1U << 24U,
    cat_cc = 1U << 25U,
    cat_cf = 1U << 26U,
    cat_co = 1U << 27U,
    cat_cs = 1U << 28U,
    cat_cn = 1U << 29U,
};

constexpr uint32_t cat_letters = cat_lu | cat_ll | cat_lt | cat_lm | cat_lo;
constexpr uint32_t cat_numbers = cat_nd | cat_nl | cat_no;
constexpr uint32_t cat_marks = cat_mn | cat_mc | cat_me;
constexpr uint32_t cat_punctuation = cat_pc | cat_pd | cat_ps | cat_pe | cat_pi | cat_pf | cat_po;
constexpr uint32_t cat_symbols = cat_sm | cat_sc | cat_sk | cat_so;
constexpr uint32_t cat_separators = cat_zs | cat_zl | cat_zp;
constexpr uint32_t cat_others = cat_cc | cat_cf | cat_co | cat_cs | cat_cn;

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_STRING_REGEX_ENGINE_TYPES_SRC__
