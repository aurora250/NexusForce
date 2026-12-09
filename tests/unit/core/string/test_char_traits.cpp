#include <NeForce/core/string/char_traits.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class CharTraitsCharTest : public ::testing::Test {};
class CharTraitsWcharTest : public ::testing::Test {};
class CharTraitsChar16Test : public ::testing::Test {};
class CharTraitsChar32Test : public ::testing::Test {};
class CharTraitsEqualTest : public ::testing::Test {};
class CharTraitsCompareTest : public ::testing::Test {};
class CharTraitsFindTest : public ::testing::Test {};
class CharTraitsFindCharTest : public ::testing::Test {};
class CharTraitsRfindTest : public ::testing::Test {};
class CharTraitsRfindCharTest : public ::testing::Test {};
class CharTraitsFindFirstOfTest : public ::testing::Test {};
class CharTraitsFindLastOfTest : public ::testing::Test {};
class CharTraitsFindFirstNotOfTest : public ::testing::Test {};
class CharTraitsFindNotCharTest : public ::testing::Test {};
class CharTraitsFindLastNotOfTest : public ::testing::Test {};
class CharTraitsRfindNotCharTest : public ::testing::Test {};

TEST_F(CharTraitsCharTest, Copy) {
    const char src[] = "Hello";
    char dest[6] = {};
    char_traits<char>::copy(dest, src, 5);
    EXPECT_STREQ(dest, "Hello");
}

TEST_F(CharTraitsCharTest, Move) {
    char data[] = "Hello";
    char_traits<char>::move(data + 2, data, 3);
    EXPECT_EQ(data[2], 'H');
    EXPECT_EQ(data[3], 'e');
    EXPECT_EQ(data[4], 'l');
}

TEST_F(CharTraitsCharTest, MoveOverlap) {
    char data[] = "ABCDEF";
    char_traits<char>::move(data, data + 2, 4);
    EXPECT_EQ(data[0], 'C');
    EXPECT_EQ(data[1], 'D');
    EXPECT_EQ(data[2], 'E');
    EXPECT_EQ(data[3], 'F');
}

TEST_F(CharTraitsCharTest, CompareEqual) {
    EXPECT_EQ(char_traits<char>::compare("abc", "abc", 3), 0);
    EXPECT_EQ(char_traits<char>::compare("", "", 0), 0);
}

TEST_F(CharTraitsCharTest, CompareLess) {
    EXPECT_LT(char_traits<char>::compare("abc", "abd", 3), 0);
    EXPECT_LT(char_traits<char>::compare("abc", "bbc", 3), 0);
}

TEST_F(CharTraitsCharTest, CompareGreater) {
    EXPECT_GT(char_traits<char>::compare("abd", "abc", 3), 0);
    EXPECT_GT(char_traits<char>::compare("bbc", "abc", 3), 0);
}

TEST_F(CharTraitsCharTest, Length) {
    EXPECT_EQ(char_traits<char>::length("Hello"), 5u);
    EXPECT_EQ(char_traits<char>::length(""), 0u);
    EXPECT_EQ(char_traits<char>::length("A"), 1u);
}

TEST_F(CharTraitsCharTest, LengthLongString) {
    const char* str = "This is a longer string for length testing";
    EXPECT_EQ(char_traits<char>::length(str), string_length(str));
}

TEST_F(CharTraitsCharTest, FindFound) {
    const char str[] = "Hello World";
    const char* result = char_traits<char>::find(str, 11, 'W');
    EXPECT_NE(result, nullptr);
    EXPECT_EQ(*result, 'W');
    EXPECT_EQ(result - str, 6);
}

TEST_F(CharTraitsCharTest, FindFirst) {
    const char str[] = "Hello";
    const char* result = char_traits<char>::find(str, 5, 'H');
    EXPECT_EQ(result - str, 0);
}

TEST_F(CharTraitsCharTest, FindLast) {
    const char str[] = "Hello";
    const char* result = char_traits<char>::find(str, 5, 'o');
    EXPECT_EQ(result - str, 4);
}

TEST_F(CharTraitsCharTest, FindNotFound) {
    const char str[] = "Hello";
    const char* result = char_traits<char>::find(str, 5, 'z');
    EXPECT_EQ(result, nullptr);
}

TEST_F(CharTraitsCharTest, FindEmpty) {
    const char str[] = "";
    const char* result = char_traits<char>::find(str, 0, 'a');
    EXPECT_EQ(result, nullptr);
}

TEST_F(CharTraitsCharTest, AssignArray) {
    char data[5];
    char_traits<char>::assign(data, 5, 'X');
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(data[i], 'X');
    }
}

TEST_F(CharTraitsCharTest, AssignArrayEmpty) {
    char data[1] = {'A'};
    char_traits<char>::assign(data, 0, 'X');
    EXPECT_EQ(data[0], 'A');
}

TEST_F(CharTraitsCharTest, AssignSingleChar) {
    char lhs = 'A';
    char_traits<char>::assign(lhs, 'B');
    EXPECT_EQ(lhs, 'B');
}

TEST_F(CharTraitsCharTest, Eq) {
    EXPECT_TRUE(char_traits<char>::eq('A', 'A'));
    EXPECT_FALSE(char_traits<char>::eq('A', 'B'));
    EXPECT_TRUE(char_traits<char>::eq('\0', '\0'));
}

TEST_F(CharTraitsCharTest, Lt) {
    EXPECT_TRUE(char_traits<char>::lt('A', 'B'));
    EXPECT_FALSE(char_traits<char>::lt('B', 'A'));
    EXPECT_FALSE(char_traits<char>::lt('A', 'A'));
    EXPECT_TRUE(char_traits<char>::lt('\0', 'A'));
}

TEST_F(CharTraitsCharTest, Eof) {
    EXPECT_EQ(char_traits<char>::eof(), -1);
    EXPECT_EQ(char_traits<char>::eof(), static_cast<int32_t>(-1));
}

TEST_F(CharTraitsCharTest, NotEof) {
    EXPECT_EQ(char_traits<char>::not_eof('A'), 'A');
    EXPECT_EQ(char_traits<char>::not_eof(-1), 0);
    EXPECT_EQ(char_traits<char>::not_eof(0), 0);
}

TEST_F(CharTraitsWcharTest, Copy) {
    const wchar_t src[] = L"Hello";
    wchar_t dest[6] = {};
    char_traits<wchar_t>::copy(dest, src, 5);
    EXPECT_EQ(dest[0], L'H');
    EXPECT_EQ(dest[4], L'o');
    EXPECT_EQ(dest[5], L'\0');
}

TEST_F(CharTraitsWcharTest, Length) {
    EXPECT_EQ(char_traits<wchar_t>::length(L"Hello"), 5u);
    EXPECT_EQ(char_traits<wchar_t>::length(L""), 0u);
}

TEST_F(CharTraitsWcharTest, CompareEqual) { EXPECT_EQ(char_traits<wchar_t>::compare(L"abc", L"abc", 3), 0); }

TEST_F(CharTraitsWcharTest, CompareLess) { EXPECT_LT(char_traits<wchar_t>::compare(L"abc", L"abd", 3), 0); }

TEST_F(CharTraitsWcharTest, FindFound) {
    const wchar_t str[] = L"Hello World";
    const wchar_t* result = char_traits<wchar_t>::find(str, 11, L'W');
    EXPECT_NE(result, nullptr);
    EXPECT_EQ(*result, L'W');
}

TEST_F(CharTraitsWcharTest, FindNotFound) {
    const wchar_t str[] = L"Hello";
    const wchar_t* result = char_traits<wchar_t>::find(str, 5, L'z');
    EXPECT_EQ(result, nullptr);
}

TEST_F(CharTraitsWcharTest, AssignArray) {
    wchar_t data[5];
    char_traits<wchar_t>::assign(data, 5, L'X');
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(data[i], L'X');
    }
}

TEST_F(CharTraitsWcharTest, Eq) {
    EXPECT_TRUE(char_traits<wchar_t>::eq(L'A', L'A'));
    EXPECT_FALSE(char_traits<wchar_t>::eq(L'A', L'B'));
}

TEST_F(CharTraitsWcharTest, Lt) {
    EXPECT_TRUE(char_traits<wchar_t>::lt(L'A', L'B'));
    EXPECT_FALSE(char_traits<wchar_t>::lt(L'B', L'A'));
}

TEST_F(CharTraitsWcharTest, Eof) { EXPECT_EQ(char_traits<wchar_t>::eof(), static_cast<uint32_t>(-1)); }

TEST_F(CharTraitsChar16Test, BasicOperations) {
    const char16_t src[] = u"Hello";
    EXPECT_EQ(char_traits<char16_t>::length(src), 5u);

    char16_t dest[6] = {};
    char_traits<char16_t>::copy(dest, src, 5);
    EXPECT_EQ(dest[0], u'H');

    EXPECT_EQ(char_traits<char16_t>::compare(src, src, 5), 0);
}

TEST_F(CharTraitsChar32Test, BasicOperations) {
    const char32_t src[] = U"Hello";
    EXPECT_EQ(char_traits<char32_t>::length(src), 5u);

    char32_t dest[6] = {};
    char_traits<char32_t>::copy(dest, src, 5);
    EXPECT_EQ(dest[0], U'H');

    EXPECT_EQ(char_traits<char32_t>::compare(src, src, 5), 0);
}

TEST_F(CharTraitsEqualTest, EqualStrings) {
    EXPECT_TRUE(char_traits_equal<char_traits<char>>("abc", 3, "abc", 3));
    EXPECT_TRUE(char_traits_equal<char_traits<char>>("", 0, "", 0));
}

TEST_F(CharTraitsEqualTest, NotEqualStrings) {
    EXPECT_FALSE(char_traits_equal<char_traits<char>>("abc", 3, "abd", 3));
    EXPECT_FALSE(char_traits_equal<char_traits<char>>("abc", 3, "ab", 2));
}

TEST_F(CharTraitsEqualTest, DifferentLengths) {
    EXPECT_FALSE(char_traits_equal<char_traits<char>>("abc", 3, "abcd", 4));
}

TEST_F(CharTraitsCompareTest, EqualStrings) {
    EXPECT_EQ(char_traits_compare<char_traits<char>>("abc", 3, "abc", 3), 0);
}

TEST_F(CharTraitsCompareTest, LeftLess) { EXPECT_LT(char_traits_compare<char_traits<char>>("abc", 3, "abd", 3), 0); }

TEST_F(CharTraitsCompareTest, RightLess) { EXPECT_GT(char_traits_compare<char_traits<char>>("abd", 3, "abc", 3), 0); }

TEST_F(CharTraitsCompareTest, LeftShorter) { EXPECT_LT(char_traits_compare<char_traits<char>>("ab", 2, "abc", 3), 0); }

TEST_F(CharTraitsCompareTest, LeftLonger) { EXPECT_GT(char_traits_compare<char_traits<char>>("abc", 3, "ab", 2), 0); }

TEST_F(CharTraitsFindTest, FindSubstring) {
    const char dest[] = "Hello World";
    EXPECT_EQ(char_traits_find<char_traits<char>>(dest, 11, 0, "World", 5), 6u);
}

TEST_F(CharTraitsFindTest, FindAtStart) {
    const char dest[] = "Hello World";
    EXPECT_EQ(char_traits_find<char_traits<char>>(dest, 11, 0, "Hello", 5), 0u);
}

TEST_F(CharTraitsFindTest, FindWithStartOffset) {
    const char dest[] = "Hello Hello";
    EXPECT_EQ(char_traits_find<char_traits<char>>(dest, 11, 3, "Hello", 5), 6u);
}

TEST_F(CharTraitsFindTest, FindEmptySubstring) {
    const char dest[] = "Hello";
    EXPECT_EQ(char_traits_find<char_traits<char>>(dest, 5, 0, "", 0), 0u);
    EXPECT_EQ(char_traits_find<char_traits<char>>(dest, 5, 2, "", 0), 2u);
}

TEST_F(CharTraitsFindTest, NotFound) {
    const char dest[] = "Hello";
    EXPECT_EQ(char_traits_find<char_traits<char>>(dest, 5, 0, "xyz", 3), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindTest, SubstringLongerThanDest) {
    const char dest[] = "Hi";
    EXPECT_EQ(char_traits_find<char_traits<char>>(dest, 2, 0, "LongSubstring", 13), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindTest, StartBeyondBounds) {
    const char dest[] = "Hello";
    EXPECT_EQ(char_traits_find<char_traits<char>>(dest, 5, 10, "lo", 2), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindCharTest, FindChar) {
    const char dest[] = "Hello World";
    EXPECT_EQ(char_traits_find_char<char_traits<char>>(dest, 11, 0, 'W'), 6u);
    EXPECT_EQ(char_traits_find_char<char_traits<char>>(dest, 11, 0, 'H'), 0u);
    EXPECT_EQ(char_traits_find_char<char_traits<char>>(dest, 11, 0, 'o'), 4u);
}

TEST_F(CharTraitsFindCharTest, NotFound) {
    const char dest[] = "Hello";
    EXPECT_EQ(char_traits_find_char<char_traits<char>>(dest, 5, 0, 'z'), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindCharTest, StartBeyondSize) {
    const char dest[] = "Hello";
    EXPECT_EQ(char_traits_find_char<char_traits<char>>(dest, 5, 10, 'H'), static_cast<size_t>(-1));
}

TEST_F(CharTraitsRfindTest, RfindSubstring) {
    const char dest[] = "Hello World Hello";
    EXPECT_EQ(char_traits_rfind<char_traits<char>>(dest, 17, 16, "Hello", 5), 12u);
}

TEST_F(CharTraitsRfindTest, RfindAtStart) {
    const char dest[] = "Hello World";
    EXPECT_EQ(char_traits_rfind<char_traits<char>>(dest, 11, 10, "Hello", 5), 0u);
}

TEST_F(CharTraitsRfindTest, RfindEmptySubstring) {
    const char dest[] = "Hello";
    EXPECT_EQ(char_traits_rfind<char_traits<char>>(dest, 5, 4, "", 0), 4u);
    EXPECT_EQ(char_traits_rfind<char_traits<char>>(dest, 5, 2, "", 0), 2u);
}

TEST_F(CharTraitsRfindTest, NotFound) {
    const char dest[] = "Hello";
    EXPECT_EQ(char_traits_rfind<char_traits<char>>(dest, 5, 4, "xyz", 3), static_cast<size_t>(-1));
}

TEST_F(CharTraitsRfindTest, SubstringLongerThanDest) {
    const char dest[] = "Hi";
    EXPECT_EQ(char_traits_rfind<char_traits<char>>(dest, 2, 1, "LongString", 10), static_cast<size_t>(-1));
}

TEST_F(CharTraitsRfindCharTest, RfindChar) {
    const char dest[] = "Hello World Hello";
    EXPECT_EQ(char_traits_rfind_char<char_traits<char>>(dest, 17, 16, 'o'), 16u);
    EXPECT_EQ(char_traits_rfind_char<char_traits<char>>(dest, 17, 16, 'H'), 12u);
}

TEST_F(CharTraitsRfindCharTest, NotFound) {
    const char dest[] = "Hello";
    EXPECT_EQ(char_traits_rfind_char<char_traits<char>>(dest, 5, 4, 'z'), static_cast<size_t>(-1));
}

TEST_F(CharTraitsRfindCharTest, EmptyDest) {
    const char dest[] = "";
    EXPECT_EQ(char_traits_rfind_char<char_traits<char>>(dest, 0, 0, 'a'), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindFirstOfTest, FindFirstOf) {
    const char dest[] = "Hello World";
    const char charset[] = "oe";
    EXPECT_EQ(char_traits_find_first_of<char_traits<char>>(dest, 11, 0, charset, 2), 1u);
}

TEST_F(CharTraitsFindFirstOfTest, FindFirstOfWithStart) {
    const char dest[] = "Hello World";
    const char charset[] = "oe";
    EXPECT_EQ(char_traits_find_first_of<char_traits<char>>(dest, 11, 3, charset, 2), 4u);
}

TEST_F(CharTraitsFindFirstOfTest, NotFound) {
    const char dest[] = "Hello";
    const char charset[] = "xyz";
    EXPECT_EQ(char_traits_find_first_of<char_traits<char>>(dest, 5, 0, charset, 3), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindFirstOfTest, EmptyCharset) {
    const char dest[] = "Hello";
    const char charset[] = "";
    EXPECT_EQ(char_traits_find_first_of<char_traits<char>>(dest, 5, 0, charset, 0), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindFirstOfTest, StartBeyondSize) {
    const char dest[] = "Hello";
    const char charset[] = "H";
    EXPECT_EQ(char_traits_find_first_of<char_traits<char>>(dest, 5, 10, charset, 1), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindLastOfTest, FindLastOf) {
    const char dest[] = "Hello World Hello";
    const char charset[] = "oe";
    EXPECT_EQ(char_traits_find_last_of<char_traits<char>>(dest, 17, 16, charset, 2), 16u);
}

TEST_F(CharTraitsFindLastOfTest, FindLastOfWithStart) {
    const char dest[] = "Hello World Hello";
    const char charset[] = "oe";
    EXPECT_EQ(char_traits_find_last_of<char_traits<char>>(dest, 17, 6, charset, 2), 4u);
}

TEST_F(CharTraitsFindLastOfTest, NotFound) {
    const char dest[] = "Hello";
    const char charset[] = "xyz";
    EXPECT_EQ(char_traits_find_last_of<char_traits<char>>(dest, 5, 4, charset, 3), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindLastOfTest, EmptyCharset) {
    const char dest[] = "Hello";
    const char charset[] = "";
    EXPECT_EQ(char_traits_find_last_of<char_traits<char>>(dest, 5, 4, charset, 0), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindLastOfTest, EmptyDest) {
    const char dest[] = "";
    const char charset[] = "a";
    EXPECT_EQ(char_traits_find_last_of<char_traits<char>>(dest, 0, 0, charset, 1), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindFirstNotOfTest, FindFirstNotOf) {
    const char dest[] = "Hello World";
    const char charset[] = "Helo Wrd";
    EXPECT_EQ(char_traits_find_first_not_of<char_traits<char>>(dest, 11, 0, charset, 9), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindFirstNotOfTest, FindFirstNotOfFound) {
    const char dest[] = "aaabcaaa";
    const char charset[] = "a";
    EXPECT_EQ(char_traits_find_first_not_of<char_traits<char>>(dest, 8, 0, charset, 1), 3u);
}

TEST_F(CharTraitsFindFirstNotOfTest, WithStart) {
    const char dest[] = "aaabcaaa";
    const char charset[] = "a";
    EXPECT_EQ(char_traits_find_first_not_of<char_traits<char>>(dest, 8, 4, charset, 1), 4u);
}

TEST_F(CharTraitsFindFirstNotOfTest, EmptyCharset) {
    const char dest[] = "Hello";
    const char charset[] = "";
    EXPECT_EQ(char_traits_find_first_not_of<char_traits<char>>(dest, 5, 0, charset, 0), 0u);
}

TEST_F(CharTraitsFindFirstNotOfTest, StartBeyondSize) {
    const char dest[] = "Hello";
    const char charset[] = "H";
    EXPECT_EQ(char_traits_find_first_not_of<char_traits<char>>(dest, 5, 10, charset, 1), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindNotCharTest, FindNotChar) {
    const char dest[] = "aaabcaaa";
    EXPECT_EQ(char_traits_find_not_char<char_traits<char>>(dest, 8, 0, 'a'), 3u);
}

TEST_F(CharTraitsFindNotCharTest, NotFound) {
    const char dest[] = "aaaa";
    EXPECT_EQ(char_traits_find_not_char<char_traits<char>>(dest, 4, 0, 'a'), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindNotCharTest, StartBeyondSize) {
    const char dest[] = "abc";
    EXPECT_EQ(char_traits_find_not_char<char_traits<char>>(dest, 3, 10, 'a'), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindNotCharTest, StartAtEnd) {
    const char dest[] = "abc";
    EXPECT_EQ(char_traits_find_not_char<char_traits<char>>(dest, 3, 3, 'a'), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindLastNotOfTest, FindLastNotOf) {
    const char dest[] = "aaabcaaa";
    const char charset[] = "a";
    EXPECT_EQ(char_traits_find_last_not_of<char_traits<char>>(dest, 8, 7, charset, 1), 4u);
}

TEST_F(CharTraitsFindLastNotOfTest, NotFound) {
    const char dest[] = "aaaa";
    const char charset[] = "a";
    EXPECT_EQ(char_traits_find_last_not_of<char_traits<char>>(dest, 4, 3, charset, 1), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindLastNotOfTest, EmptyCharset) {
    const char dest[] = "Hello";
    const char charset[] = "";
    EXPECT_EQ(char_traits_find_last_not_of<char_traits<char>>(dest, 5, 4, charset, 0), 4u);
}

TEST_F(CharTraitsFindLastNotOfTest, EmptyDest) {
    const char dest[] = "";
    const char charset[] = "a";
    EXPECT_EQ(char_traits_find_last_not_of<char_traits<char>>(dest, 0, 0, charset, 1), static_cast<size_t>(-1));
}

TEST_F(CharTraitsFindLastNotOfTest, WithStart) {
    const char dest[] = "aaabcaaa";
    const char charset[] = "a";
    EXPECT_EQ(char_traits_find_last_not_of<char_traits<char>>(dest, 8, 3, charset, 1), 3u);
}

TEST_F(CharTraitsRfindNotCharTest, RfindNotChar) {
    const char dest[] = "aaabcaaa";
    EXPECT_EQ(char_traits_rfind_not_char<char_traits<char>>(dest, 8, 7, 'a'), 4u);
}

TEST_F(CharTraitsRfindNotCharTest, NotFound) {
    const char dest[] = "aaaa";
    EXPECT_EQ(char_traits_rfind_not_char<char_traits<char>>(dest, 4, 3, 'a'), static_cast<size_t>(-1));
}

TEST_F(CharTraitsRfindNotCharTest, EmptyDest) {
    const char dest[] = "";
    EXPECT_EQ(char_traits_rfind_not_char<char_traits<char>>(dest, 0, 0, 'a'), static_cast<size_t>(-1));
}

TEST_F(CharTraitsRfindNotCharTest, WithStart) {
    const char dest[] = "aabcaaa";
    EXPECT_EQ(char_traits_rfind_not_char<char_traits<char>>(dest, 7, 4, 'a'), 3u);
}
