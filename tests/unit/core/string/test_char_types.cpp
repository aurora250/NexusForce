#include <NeForce/core/string/char_types.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class IsPunctTest : public ::testing::Test {};
class IsCntrlTest : public ::testing::Test {};
class IsPrintTest : public ::testing::Test {};
class IsBlankTest : public ::testing::Test {};
class IsGraphTest : public ::testing::Test {};
class IsAsciiTest : public ::testing::Test {};
class IsSpaceTest : public ::testing::Test {};
class IsAlphaTest : public ::testing::Test {};
class IsDigitTest : public ::testing::Test {};
class IsXdigitTest : public ::testing::Test {};
class IsAlphaOrDigitTest : public ::testing::Test {};
class IsDigitOrAlphaTest : public ::testing::Test {};

TEST_F(IsPunctTest, ValidPunctuation) {
    EXPECT_TRUE(is_punct('!'));
    EXPECT_TRUE(is_punct('"'));
    EXPECT_TRUE(is_punct('#'));
    EXPECT_TRUE(is_punct('$'));
    EXPECT_TRUE(is_punct('%'));
    EXPECT_TRUE(is_punct('&'));
    EXPECT_TRUE(is_punct('\''));
    EXPECT_TRUE(is_punct('('));
    EXPECT_TRUE(is_punct(')'));
    EXPECT_TRUE(is_punct('*'));
    EXPECT_TRUE(is_punct('+'));
    EXPECT_TRUE(is_punct(','));
    EXPECT_TRUE(is_punct('-'));
    EXPECT_TRUE(is_punct('.'));
    EXPECT_TRUE(is_punct('/'));
}

TEST_F(IsPunctTest, ValidPunctuationExtended) {
    EXPECT_TRUE(is_punct(':'));
    EXPECT_TRUE(is_punct(';'));
    EXPECT_TRUE(is_punct('<'));
    EXPECT_TRUE(is_punct('='));
    EXPECT_TRUE(is_punct('>'));
    EXPECT_TRUE(is_punct('?'));
    EXPECT_TRUE(is_punct('@'));
    EXPECT_TRUE(is_punct('['));
    EXPECT_TRUE(is_punct('\\'));
    EXPECT_TRUE(is_punct(']'));
    EXPECT_TRUE(is_punct('^'));
    EXPECT_TRUE(is_punct('_'));
    EXPECT_TRUE(is_punct('`'));
    EXPECT_TRUE(is_punct('{'));
    EXPECT_TRUE(is_punct('|'));
    EXPECT_TRUE(is_punct('}'));
    EXPECT_TRUE(is_punct('~'));
}

TEST_F(IsPunctTest, InvalidAlphabetic) {
    EXPECT_FALSE(is_punct('A'));
    EXPECT_FALSE(is_punct('Z'));
    EXPECT_FALSE(is_punct('a'));
    EXPECT_FALSE(is_punct('z'));
}

TEST_F(IsPunctTest, InvalidDigits) {
    EXPECT_FALSE(is_punct('0'));
    EXPECT_FALSE(is_punct('5'));
    EXPECT_FALSE(is_punct('9'));
}

TEST_F(IsPunctTest, InvalidSpace) {
    EXPECT_FALSE(is_punct(' '));
    EXPECT_FALSE(is_punct('\t'));
    EXPECT_FALSE(is_punct('\n'));
}

TEST_F(IsPunctTest, InvalidControl) {
    EXPECT_FALSE(is_punct('\0'));
    EXPECT_FALSE(is_punct('\x1F'));
    EXPECT_FALSE(is_punct('\x7F'));
}

TEST_F(IsPunctTest, WideChar) {
    EXPECT_FALSE(is_punct(L'A'));
    EXPECT_TRUE(is_punct(L'!'));
    EXPECT_TRUE(is_punct(static_cast<char>('!')));
}

TEST_F(IsCntrlTest, ControlCharactersLow) {
    for (int i = 0; i <= 31; ++i) {
        EXPECT_TRUE(is_cntrl(static_cast<char>(i)));
    }
}

TEST_F(IsCntrlTest, ControlCharacterDel) { EXPECT_TRUE(is_cntrl('\x7F')); }

TEST_F(IsCntrlTest, NonControlCharacters) {
    EXPECT_FALSE(is_cntrl(' '));
    EXPECT_FALSE(is_cntrl('A'));
    EXPECT_FALSE(is_cntrl('z'));
    EXPECT_FALSE(is_cntrl('0'));
    EXPECT_FALSE(is_cntrl('!'));
    EXPECT_FALSE(is_cntrl('~'));
}

TEST_F(IsCntrlTest, AboveAscii) {
    EXPECT_FALSE(is_cntrl('\x80'));
    EXPECT_FALSE(is_cntrl('\xFF'));
}

TEST_F(IsPrintTest, PrintableCharacters) {
    EXPECT_TRUE(is_print(' '));
    EXPECT_TRUE(is_print('A'));
    EXPECT_TRUE(is_print('z'));
    EXPECT_TRUE(is_print('0'));
    EXPECT_TRUE(is_print('!'));
    EXPECT_TRUE(is_print('~'));
}

TEST_F(IsPrintTest, NonPrintableLow) {
    for (int i = 0; i <= 31; ++i) {
        EXPECT_FALSE(is_print(static_cast<char>(i)));
    }
}

TEST_F(IsPrintTest, NonPrintableDel) { EXPECT_FALSE(is_print('\x7F')); }

TEST_F(IsPrintTest, AboveAscii) {
    EXPECT_FALSE(is_print('\x80'));
    EXPECT_FALSE(is_print('\xFF'));
}

TEST_F(IsBlankTest, BlankCharacters) {
    EXPECT_TRUE(is_blank(' '));
    EXPECT_TRUE(is_blank('\t'));
}

TEST_F(IsBlankTest, NonBlankWhitespace) {
    EXPECT_FALSE(is_blank('\n'));
    EXPECT_FALSE(is_blank('\v'));
    EXPECT_FALSE(is_blank('\f'));
    EXPECT_FALSE(is_blank('\r'));
}

TEST_F(IsBlankTest, NonBlankPrintable) {
    EXPECT_FALSE(is_blank('A'));
    EXPECT_FALSE(is_blank('0'));
    EXPECT_FALSE(is_blank('!'));
    EXPECT_FALSE(is_blank('.'));
}

TEST_F(IsBlankTest, ControlCharacters) {
    EXPECT_FALSE(is_blank('\0'));
    EXPECT_FALSE(is_blank('\x1F'));
}

TEST_F(IsBlankTest, ExtendedAscii) { EXPECT_FALSE(is_blank('\x80')); }

TEST_F(IsGraphTest, GraphCharacters) {
    EXPECT_TRUE(is_graph('A'));
    EXPECT_TRUE(is_graph('z'));
    EXPECT_TRUE(is_graph('0'));
    EXPECT_TRUE(is_graph('!'));
    EXPECT_TRUE(is_graph('~'));
    EXPECT_TRUE(is_graph('@'));
    EXPECT_TRUE(is_graph('#'));
}

TEST_F(IsGraphTest, NonGraphSpace) { EXPECT_FALSE(is_graph(' ')); }

TEST_F(IsGraphTest, NonGraphControl) {
    EXPECT_FALSE(is_graph('\t'));
    EXPECT_FALSE(is_graph('\n'));
    EXPECT_FALSE(is_graph('\0'));
    EXPECT_FALSE(is_graph('\x7F'));
}

TEST_F(IsGraphTest, ExtendedAscii) { EXPECT_FALSE(is_graph('\x80')); }

TEST_F(IsAsciiTest, AsciiCharacters) {
    for (int i = 0; i <= 127; ++i) {
        EXPECT_TRUE(is_ascii(static_cast<char>(i)));
    }
}

TEST_F(IsAsciiTest, NonAsciiCharacters) {
    EXPECT_FALSE(is_ascii('\x80'));
    EXPECT_FALSE(is_ascii('\xFF'));
    EXPECT_FALSE(is_ascii(static_cast<char>(128)));
    EXPECT_FALSE(is_ascii(static_cast<char>(255)));
}

TEST_F(IsAsciiTest, WideChar) {
    EXPECT_TRUE(is_ascii(L'A'));
    EXPECT_FALSE(is_ascii(L'\x80'));
    EXPECT_FALSE(is_ascii(L'\xFF'));
    EXPECT_FALSE(is_ascii(L'\x100'));
}

TEST_F(IsSpaceTest, SpaceCharacters) {
    EXPECT_TRUE(is_space(' '));
    EXPECT_TRUE(is_space('\t'));
    EXPECT_TRUE(is_space('\n'));
    EXPECT_TRUE(is_space('\v'));
    EXPECT_TRUE(is_space('\f'));
    EXPECT_TRUE(is_space('\r'));
}

TEST_F(IsSpaceTest, NonSpacePrintable) {
    EXPECT_FALSE(is_space('A'));
    EXPECT_FALSE(is_space('z'));
    EXPECT_FALSE(is_space('0'));
    EXPECT_FALSE(is_space('!'));
    EXPECT_FALSE(is_space('.'));
}

TEST_F(IsSpaceTest, NonSpaceControl) {
    EXPECT_FALSE(is_space('\0'));
    EXPECT_FALSE(is_space('\x1F'));
    EXPECT_FALSE(is_space('\x7F'));
}

TEST_F(IsSpaceTest, ExtendedAscii) {
    EXPECT_FALSE(is_space('\x80'));
    EXPECT_FALSE(is_space('\xA0'));
}

TEST_F(IsAlphaTest, UppercaseLetters) {
    for (char c = 'A'; c <= 'Z'; ++c) {
        EXPECT_TRUE(is_alpha(c));
    }
}

TEST_F(IsAlphaTest, LowercaseLetters) {
    for (char c = 'a'; c <= 'z'; ++c) {
        EXPECT_TRUE(is_alpha(c));
    }
}

TEST_F(IsAlphaTest, NonAlphaDigits) {
    for (char c = '0'; c <= '9'; ++c) {
        EXPECT_FALSE(is_alpha(c));
    }
}

TEST_F(IsAlphaTest, NonAlphaPunctuation) {
    EXPECT_FALSE(is_alpha('!'));
    EXPECT_FALSE(is_alpha('@'));
    EXPECT_FALSE(is_alpha('#'));
    EXPECT_FALSE(is_alpha('['));
    EXPECT_FALSE(is_alpha('`'));
    EXPECT_FALSE(is_alpha('{'));
    EXPECT_FALSE(is_alpha('~'));
}

TEST_F(IsAlphaTest, NonAlphaSpace) {
    EXPECT_FALSE(is_alpha(' '));
    EXPECT_FALSE(is_alpha('\t'));
    EXPECT_FALSE(is_alpha('\n'));
}

TEST_F(IsAlphaTest, NonAlphaControl) {
    EXPECT_FALSE(is_alpha('\0'));
    EXPECT_FALSE(is_alpha('\x1F'));
    EXPECT_FALSE(is_alpha('\x7F'));
}

TEST_F(IsAlphaTest, NonAlphaExtended) {
    EXPECT_FALSE(is_alpha('\x80'));
    EXPECT_FALSE(is_alpha('\xFF'));
}

TEST_F(IsAlphaTest, BoundaryLetters) {
    EXPECT_TRUE(is_alpha('A'));
    EXPECT_TRUE(is_alpha('Z'));
    EXPECT_TRUE(is_alpha('a'));
    EXPECT_TRUE(is_alpha('z'));
}

TEST_F(IsAlphaTest, CharactersAroundBoundaries) {
    EXPECT_FALSE(is_alpha('@'));
    EXPECT_FALSE(is_alpha('['));
    EXPECT_FALSE(is_alpha('`'));
    EXPECT_FALSE(is_alpha('{'));
}

TEST_F(IsDigitTest, Digits) {
    for (char c = '0'; c <= '9'; ++c) {
        EXPECT_TRUE(is_digit(c));
    }
}

TEST_F(IsDigitTest, NonDigitLetters) {
    EXPECT_FALSE(is_digit('A'));
    EXPECT_FALSE(is_digit('Z'));
    EXPECT_FALSE(is_digit('a'));
    EXPECT_FALSE(is_digit('z'));
}

TEST_F(IsDigitTest, NonDigitPunctuation) {
    EXPECT_FALSE(is_digit('!'));
    EXPECT_FALSE(is_digit('/'));
    EXPECT_FALSE(is_digit(':'));
    EXPECT_FALSE(is_digit('@'));
}

TEST_F(IsDigitTest, NonDigitSpace) {
    EXPECT_FALSE(is_digit(' '));
    EXPECT_FALSE(is_digit('\t'));
}

TEST_F(IsDigitTest, NonDigitExtended) {
    EXPECT_FALSE(is_digit('\x80'));
    EXPECT_FALSE(is_digit('\xFF'));
}

TEST_F(IsDigitTest, BoundaryDigits) {
    EXPECT_TRUE(is_digit('0'));
    EXPECT_TRUE(is_digit('9'));
}

TEST_F(IsDigitTest, CharactersAroundBoundaries) {
    EXPECT_FALSE(is_digit('/'));
    EXPECT_FALSE(is_digit(':'));
}

TEST_F(IsXdigitTest, DecimalDigits) {
    for (char c = '0'; c <= '9'; ++c) {
        EXPECT_TRUE(is_xdigit(c));
    }
}

TEST_F(IsXdigitTest, UppercaseHexLetters) {
    for (char c = 'A'; c <= 'F'; ++c) {
        EXPECT_TRUE(is_xdigit(c));
    }
}

TEST_F(IsXdigitTest, LowercaseHexLetters) {
    for (char c = 'a'; c <= 'f'; ++c) {
        EXPECT_TRUE(is_xdigit(c));
    }
}

TEST_F(IsXdigitTest, NonHexUppercase) {
    EXPECT_FALSE(is_xdigit('G'));
    EXPECT_FALSE(is_xdigit('H'));
    EXPECT_FALSE(is_xdigit('Z'));
}

TEST_F(IsXdigitTest, NonHexLowercase) {
    EXPECT_FALSE(is_xdigit('g'));
    EXPECT_FALSE(is_xdigit('h'));
    EXPECT_FALSE(is_xdigit('z'));
}

TEST_F(IsXdigitTest, NonHexPunctuation) {
    EXPECT_FALSE(is_xdigit('!'));
    EXPECT_FALSE(is_xdigit('@'));
    EXPECT_FALSE(is_xdigit('`'));
}

TEST_F(IsXdigitTest, NonHexSpace) {
    EXPECT_FALSE(is_xdigit(' '));
    EXPECT_FALSE(is_xdigit('\t'));
}

TEST_F(IsXdigitTest, NonHexExtended) { EXPECT_FALSE(is_xdigit('\x80')); }

TEST_F(IsXdigitTest, HexBoundaries) {
    EXPECT_TRUE(is_xdigit('0'));
    EXPECT_TRUE(is_xdigit('9'));
    EXPECT_TRUE(is_xdigit('A'));
    EXPECT_TRUE(is_xdigit('F'));
    EXPECT_TRUE(is_xdigit('a'));
    EXPECT_TRUE(is_xdigit('f'));
}

TEST_F(IsXdigitTest, NonHexBoundaries) {
    EXPECT_FALSE(is_xdigit('/'));
    EXPECT_FALSE(is_xdigit(':'));
    EXPECT_FALSE(is_xdigit('@'));
    EXPECT_FALSE(is_xdigit('G'));
    EXPECT_FALSE(is_xdigit('`'));
    EXPECT_FALSE(is_xdigit('g'));
}

TEST_F(IsAlphaOrDigitTest, AlphanumericCharacters) {
    EXPECT_TRUE(is_alpha_or_digit('A'));
    EXPECT_TRUE(is_alpha_or_digit('Z'));
    EXPECT_TRUE(is_alpha_or_digit('a'));
    EXPECT_TRUE(is_alpha_or_digit('z'));
    EXPECT_TRUE(is_alpha_or_digit('0'));
    EXPECT_TRUE(is_alpha_or_digit('5'));
    EXPECT_TRUE(is_alpha_or_digit('9'));
}

TEST_F(IsAlphaOrDigitTest, NonAlphanumericPunctuation) {
    EXPECT_FALSE(is_alpha_or_digit('!'));
    EXPECT_FALSE(is_alpha_or_digit('@'));
    EXPECT_FALSE(is_alpha_or_digit('['));
    EXPECT_FALSE(is_alpha_or_digit('`'));
}

TEST_F(IsAlphaOrDigitTest, NonAlphanumericSpace) {
    EXPECT_FALSE(is_alpha_or_digit(' '));
    EXPECT_FALSE(is_alpha_or_digit('\t'));
    EXPECT_FALSE(is_alpha_or_digit('\n'));
}

TEST_F(IsAlphaOrDigitTest, NonAlphanumericControl) {
    EXPECT_FALSE(is_alpha_or_digit('\0'));
    EXPECT_FALSE(is_alpha_or_digit('\x7F'));
}

TEST_F(IsAlphaOrDigitTest, NonAlphanumericExtended) { EXPECT_FALSE(is_alpha_or_digit('\x80')); }

TEST_F(IsDigitOrAlphaTest, AlphanumericCharacters) {
    EXPECT_TRUE(is_alpha_or_digit('0'));
    EXPECT_TRUE(is_alpha_or_digit('5'));
    EXPECT_TRUE(is_alpha_or_digit('9'));
    EXPECT_TRUE(is_alpha_or_digit('A'));
    EXPECT_TRUE(is_alpha_or_digit('Z'));
    EXPECT_TRUE(is_alpha_or_digit('a'));
    EXPECT_TRUE(is_alpha_or_digit('z'));
}

TEST_F(IsDigitOrAlphaTest, NonAlphanumericPunctuation) {
    EXPECT_FALSE(is_alpha_or_digit('!'));
    EXPECT_FALSE(is_alpha_or_digit('@'));
    EXPECT_FALSE(is_alpha_or_digit('['));
    EXPECT_FALSE(is_alpha_or_digit('`'));
}

TEST_F(IsDigitOrAlphaTest, NonAlphanumericSpace) {
    EXPECT_FALSE(is_alpha_or_digit(' '));
    EXPECT_FALSE(is_alpha_or_digit('\t'));
    EXPECT_FALSE(is_alpha_or_digit('\n'));
}

TEST_F(IsDigitOrAlphaTest, NonAlphanumericControl) {
    EXPECT_FALSE(is_alpha_or_digit('\0'));
    EXPECT_FALSE(is_alpha_or_digit('\x7F'));
}

TEST_F(IsDigitOrAlphaTest, NonAlphanumericExtended) { EXPECT_FALSE(is_alpha_or_digit('\x80')); }

TEST_F(IsDigitOrAlphaTest, AllHexCharacters) {
    for (char c = '0'; c <= '9'; ++c) {
        EXPECT_TRUE(is_alpha_or_digit(c));
    }
    for (char c = 'A'; c <= 'F'; ++c) {
        EXPECT_TRUE(is_alpha_or_digit(c));
    }
    for (char c = 'a'; c <= 'f'; ++c) {
        EXPECT_TRUE(is_alpha_or_digit(c));
    }
}
