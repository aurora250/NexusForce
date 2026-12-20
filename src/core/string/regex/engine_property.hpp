#ifndef NEFORCE_CORE_STRING_REGEX_ENGINE_PROPERTY_SRC__
#define NEFORCE_CORE_STRING_REGEX_ENGINE_PROPERTY_SRC__
#include "engine_types.hpp"
NEFORCE_BEGIN_NAMESPACE__

NEFORCE_NODISCARD inline bool property_categories(const string& name, uint32_t& mask) noexcept {
    if (name == "l" || name == "letter") {
        mask = cat_letters;
    } else if (name == "lu" || name == "uppercaseletter") {
        mask = cat_lu;
    } else if (name == "ll" || name == "lowercaseletter") {
        mask = cat_ll;
    } else if (name == "lt" || name == "titlecaseletter") {
        mask = cat_lt;
    } else if (name == "lm" || name == "modifierletter") {
        mask = cat_lm;
    } else if (name == "lo" || name == "otherletter") {
        mask = cat_lo;
    } else if (name == "lc" || name == "casedletter") {
        mask = cat_lu | cat_ll | cat_lt;
    } else if (name == "m" || name == "mark") {
        mask = cat_marks;
    } else if (name == "mn" || name == "nonspacingmark") {
        mask = cat_mn;
    } else if (name == "mc" || name == "spacingmark") {
        mask = cat_mc;
    } else if (name == "me" || name == "enclosingmark") {
        mask = cat_me;
    } else if (name == "n" || name == "number") {
        mask = cat_numbers;
    } else if (name == "nd" || name == "decimalnumber") {
        mask = cat_nd;
    } else if (name == "nl" || name == "letternumber") {
        mask = cat_nl;
    } else if (name == "no" || name == "othernumber") {
        mask = cat_no;
    } else if (name == "p" || name == "punctuation") {
        mask = cat_punctuation;
    } else if (name == "pc" || name == "connectorpunctuation") {
        mask = cat_pc;
    } else if (name == "pd" || name == "dashpunctuation") {
        mask = cat_pd;
    } else if (name == "ps" || name == "openpunctuation") {
        mask = cat_ps;
    } else if (name == "pe" || name == "closepunctuation") {
        mask = cat_pe;
    } else if (name == "pi" || name == "initialpunctuation") {
        mask = cat_pi;
    } else if (name == "pf" || name == "finalpunctuation") {
        mask = cat_pf;
    } else if (name == "po" || name == "otherpunctuation") {
        mask = cat_po;
    } else if (name == "s" || name == "symbol") {
        mask = cat_symbols;
    } else if (name == "sm" || name == "mathsymbol") {
        mask = cat_sm;
    } else if (name == "sc" || name == "currencysymbol") {
        mask = cat_sc;
    } else if (name == "sk" || name == "modifiersymbol") {
        mask = cat_sk;
    } else if (name == "so" || name == "othersymbol") {
        mask = cat_so;
    } else if (name == "z" || name == "separator") {
        mask = cat_separators;
    } else if (name == "zs" || name == "spaceseparator") {
        mask = cat_zs;
    } else if (name == "zl" || name == "lineseparator") {
        mask = cat_zl;
    } else if (name == "zp" || name == "paragraphseparator") {
        mask = cat_zp;
    } else if (name == "c" || name == "other") {
        mask = cat_others;
    } else if (name == "cc" || name == "control") {
        mask = cat_cc;
    } else if (name == "cf" || name == "format") {
        mask = cat_cf;
    } else if (name == "co" || name == "privateuse") {
        mask = cat_co;
    } else if (name == "cs" || name == "surrogate") {
        mask = cat_cs;
    } else if (name == "cn" || name == "unassigned") {
        mask = cat_cn;
    } else {
        return false;
    }

    return true;
}

NEFORCE_NODISCARD inline int property_script(const string& name) noexcept {
    if (name == "han") {
        return 1;
    }
    if (name == "hiragana") {
        return 2;
    }
    if (name == "katakana") {
        return 3;
    }
    if (name == "hangul") {
        return 4;
    }
    if (name == "latin") {
        return 5;
    }
    if (name == "greek") {
        return 6;
    }
    if (name == "cyrillic") {
        return 7;
    }
    if (name == "arabic") {
        return 8;
    }
    if (name == "thai") {
        return 9;
    }
    if (name == "devanagari") {
        return 10;
    }
    if (name == "armenian") {
        return 11;
    }
    if (name == "hebrew") {
        return 12;
    }
    if (name == "common" || name == "zyyy") {
        return 13;
    }
    if (name == "inherited" || name == "zinh") {
        return 14;
    }
    if (name == "mongolian" || name == "mong") {
        return 15;
    }
    return 0;
}

inline void apply_property(char_class& target, const string& name) {
    if (name == "any") {
        target.add(0, 0x10FFFF);
        return;
    }
    if (name == "ascii") {
        target.add(0, 0x7F);
        return;
    }

    const int script = property_script(name);
    if (script != 0) {
        target.add_script(script);
        return;
    }

    uint32_t mask = 0;
    if (property_categories(name, mask)) {
        target.add_categories(mask);
        return;
    }

    if (name == "xan" || name == "alnum") {
        target.add_categories(cat_letters | cat_numbers);
        return;
    }
    if (name == "xwd" || name == "word") {
        target.add_categories(cat_letters | cat_marks | cat_numbers | cat_pc);
        target.add(0x200C, 0x200D);
        return;
    }
    if (name == "xsp" || name == "space") {
        target.add_categories(cat_separators);
        target.add_ascii_class('s');
        target.add(0x85, 0x85);
        return;
    }
    if (name == "alpha") {
        target.add_categories(cat_letters);
        return;
    }
    if (name == "digit") {
        target.add_categories(cat_nd);
        return;
    }
    if (name == "upper") {
        target.add_categories(cat_lu);
        return;
    }
    if (name == "lower") {
        target.add_categories(cat_ll);
        return;
    }
    if (name == "punct") {
        target.add_categories(cat_punctuation | cat_symbols);
        return;
    }
    if (name == "graph") {
        target.add(0x21, 0x7E);
        return;
    }
    if (name == "print") {
        target.add(0x20, 0x7E);
        return;
    }
    if (name == "blank") {
        target.add(' ', ' ');
        target.add('\t', '\t');
        return;
    }
    if (name == "cntrl") {
        target.add_categories(cat_cc);
        return;
    }
    if (name == "xdigit") {
        target.add('0', '9');
        target.add('a', 'f');
        target.add('A', 'F');
        return;
    }
    if (name == "alphabetic") {
        target.add_categories(cat_letters | cat_nl);
        return;
    }
    if (name == "whitespace") {
        target.add(0x09, 0x0D);
        target.add(' ', ' ');
        target.add(0x85, 0x85);
        target.add(0xA0, 0xA0);
        target.add(0x1680, 0x1680);
        target.add(0x2000, 0x200A);
        target.add(0x2028, 0x2029);
        target.add(0x202F, 0x202F);
        target.add(0x205F, 0x205F);
        target.add(0x3000, 0x3000);
        return;
    }
    if (name == "xps") {
        target.add_ascii_class('s');
        return;
    }
    if (name == "xuc") {
        target.add(0, 0xD7FF);
        target.add(0xE000, 0x10FFFF);
        return;
    }
    if (name == "emoji") {
        target.add(0x23, 0x23);
        target.add(0x2A, 0x2A);
        target.add(0x30, 0x39);
        target.add(0xA9, 0xA9);
        target.add(0xAE, 0xAE);
        target.add(0x203C, 0x203C);
        target.add(0x2049, 0x2049);
        target.add(0x2122, 0x2122);
        target.add(0x2139, 0x2139);
        target.add(0x2194, 0x2199);
        target.add(0x21A9, 0x21AA);
        target.add(0x231A, 0x231B);
        target.add(0x2328, 0x2328);
        target.add(0x23CF, 0x23CF);
        target.add(0x23E9, 0x23F3);
        target.add(0x23F8, 0x23FA);
        target.add(0x24C2, 0x24C2);
        target.add(0x25AA, 0x25AB);
        target.add(0x25B6, 0x25B6);
        target.add(0x25C0, 0x25C0);
        target.add(0x25FB, 0x25FE);
        target.add(0x2600, 0x27BF);
        target.add(0x2934, 0x2935);
        target.add(0x2B05, 0x2B07);
        target.add(0x2B1B, 0x2B1C);
        target.add(0x2B50, 0x2B50);
        target.add(0x2B55, 0x2B55);
        target.add(0x3030, 0x3030);
        target.add(0x303D, 0x303D);
        target.add(0x3297, 0x3297);
        target.add(0x3299, 0x3299);
        target.add(0x1F000, 0x1F0FF);
        target.add(0x1F10D, 0x1F10F);
        target.add(0x1F12F, 0x1F12F);
        target.add(0x1F16C, 0x1F171);
        target.add(0x1F17E, 0x1F17F);
        target.add(0x1F18E, 0x1F18E);
        target.add(0x1F191, 0x1F19A);
        target.add(0x1F1AD, 0x1F1E5);
        target.add(0x1F201, 0x1F20F);
        target.add(0x1F21A, 0x1F21A);
        target.add(0x1F22F, 0x1F22F);
        target.add(0x1F232, 0x1F23A);
        target.add(0x1F23C, 0x1F23F);
        target.add(0x1F249, 0x1F3FA);
        target.add(0x1F400, 0x1F53D);
        target.add(0x1F546, 0x1F64F);
        target.add(0x1F680, 0x1F6FF);
        target.add(0x1F774, 0x1F77F);
        target.add(0x1F7D5, 0x1F7FF);
        target.add(0x1F80C, 0x1F80F);
        target.add(0x1F848, 0x1F84F);
        target.add(0x1F85A, 0x1F85F);
        target.add(0x1F888, 0x1F88F);
        target.add(0x1F8AE, 0x1F8FF);
        target.add(0x1F90C, 0x1F93A);
        target.add(0x1F93C, 0x1F945);
        target.add(0x1F947, 0x1FAFF);
        target.add(0x1FC00, 0x1FFFD);
        return;
    }

    throw compile_failure{err_unknown_property, invalid_offset};
}

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_STRING_REGEX_ENGINE_PROPERTY_SRC__
