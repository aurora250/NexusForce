#include <NeForce/core/algorithm/type_erase.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class BasicStringViewConstructionTest : public ::testing::Test {};
class BasicStringViewIteratorsTest : public ::testing::Test {};
class BasicStringViewOperationsTest : public ::testing::Test {};
class BasicStringViewFindTest : public ::testing::Test {};
class BasicStringViewRfindTest : public ::testing::Test {};
class BasicStringViewFindFirstOfTest : public ::testing::Test {};
class BasicStringViewFindLastOfTest : public ::testing::Test {};
class BasicStringViewFindFirstNotOfTest : public ::testing::Test {};
class BasicStringViewFindLastNotOfTest : public ::testing::Test {};
class BasicStringViewCompareTest : public ::testing::Test {};
class BasicStringViewStartsEndsWithTest : public ::testing::Test {};
class BasicStringViewContainsTest : public ::testing::Test {};
class BasicStringViewTrimTest : public ::testing::Test {};
class BasicStringViewCountTest : public ::testing::Test {};
class BasicStringViewSwapTest : public ::testing::Test {};
class BasicStringViewHashTest : public ::testing::Test {};

TEST_F(BasicStringViewConstructionTest, DefaultConstructor) {
    string_view view{""};
    EXPECT_EQ(view.size(), 0u);
    EXPECT_TRUE(view.empty());
    EXPECT_NE(view.data(), nullptr);
}

TEST_F(BasicStringViewConstructionTest, FromCString) {
    string_view view("Hello");
    EXPECT_EQ(view.size(), 5u);
    EXPECT_EQ(view[0], 'H');
    EXPECT_EQ(view[4], 'o');
}

TEST_F(BasicStringViewConstructionTest, FromPointerAndSize) {
    const char* str = "Hello World";
    string_view view(str, 5);
    EXPECT_EQ(view.size(), 5u);
    EXPECT_EQ(view[0], 'H');
    EXPECT_EQ(view[4], 'o');
}

TEST_F(BasicStringViewConstructionTest, FromPointerAndSizeWithEmbeddedNull) {
    const char str[] = {'H', 'i', '\0', 'T', 'h', 'e', 'r', 'e'};
    string_view view(str, 8);
    EXPECT_EQ(view.size(), 8u);
    EXPECT_EQ(view[0], 'H');
    EXPECT_EQ(view[2], '\0');
    EXPECT_EQ(view[3], 'T');
}

TEST_F(BasicStringViewConstructionTest, FromIteratorRange) {
    const char str[] = "Hello";
    string_view view(begin(str), end(str) - 1);
    EXPECT_EQ(view.size(), 5u);
    EXPECT_EQ(view[0], 'H');
}

TEST_F(BasicStringViewConstructionTest, CopyConstructor) {
    string_view view1("Hello");
    string_view view2(view1);
    EXPECT_EQ(view2.size(), 5u);
    EXPECT_EQ(view2[0], 'H');
}

TEST_F(BasicStringViewConstructionTest, CopyAssignment) {
    string_view view1("Hello");
    string_view view2;
    view2 = view1;
    EXPECT_EQ(view2.size(), 5u);
    EXPECT_EQ(view2[0], 'H');
}

TEST_F(BasicStringViewConstructionTest, EmptyString) {
    string_view view("");
    EXPECT_EQ(view.size(), 0u);
    EXPECT_TRUE(view.empty());
}

TEST_F(BasicStringViewConstructionTest, NullptrString) {
    string_view view(nullptr, 0);
    EXPECT_EQ(view.size(), 0u);
}

TEST_F(BasicStringViewIteratorsTest, BeginEnd) {
    string_view view("Hello");
    auto it = view.begin();
    EXPECT_EQ(*it, 'H');
    ++it;
    EXPECT_EQ(*it, 'e');
    it = view.end();
    --it;
    EXPECT_EQ(*it, 'o');
}

TEST_F(BasicStringViewIteratorsTest, CBeginCEnd) {
    const string_view view("Hello");
    auto it = view.cbegin();
    EXPECT_EQ(*it, 'H');
    it = view.cend();
    --it;
    EXPECT_EQ(*it, 'o');
}

TEST_F(BasicStringViewIteratorsTest, ReverseIterators) {
    string_view view("Hello");
    auto rit = view.rbegin();
    EXPECT_EQ(*rit, 'o');
    ++rit;
    EXPECT_EQ(*rit, 'l');
    rit = view.rend();
    --rit;
    EXPECT_EQ(*rit, 'H');
}

TEST_F(BasicStringViewIteratorsTest, CRbeginCRend) {
    const string_view view("Hello");
    auto rit = view.crbegin();
    EXPECT_EQ(*rit, 'o');
    rit = view.crend();
    --rit;
    EXPECT_EQ(*rit, 'H');
}

TEST_F(BasicStringViewIteratorsTest, IteratorLoop) {
    string_view view("ABC");
    string result;
    for (auto it = view.begin(); it != view.end(); ++it) {
        result += *it;
    }
    EXPECT_EQ(result, "ABC");
}

TEST_F(BasicStringViewIteratorsTest, ReverseIteratorLoop) {
    string_view view("ABC");
    string result;
    for (auto rit = view.rbegin(); rit != view.rend(); ++rit) {
        result += *rit;
    }
    EXPECT_EQ(result, "CBA");
}

TEST_F(BasicStringViewIteratorsTest, IteratorRandomAccess) {
    string_view view("Hello World");
    auto it = view.begin();
    it += 6;
    EXPECT_EQ(*it, 'W');
    it -= 4;
    EXPECT_EQ(*it, 'l');
    EXPECT_EQ(it[2], 'o');
}


TEST_F(BasicStringViewOperationsTest, Substr) {
    string_view view("Hello World");
    string_view sub = view.substr(0, 5);
    EXPECT_EQ(sub.size(), 5u);
    EXPECT_EQ(sub[0], 'H');
    EXPECT_EQ(sub[4], 'o');
}

TEST_F(BasicStringViewOperationsTest, SubstrWithDefaultArgs) {
    string_view view("Hello World");
    string_view sub = view.substr(6);
    EXPECT_EQ(sub.size(), 5u);
    EXPECT_EQ(sub[0], 'W');
}

TEST_F(BasicStringViewOperationsTest, SubstrEntireString) {
    string_view view("Hello");
    string_view sub = view.substr();
    EXPECT_EQ(sub.size(), 5u);
    EXPECT_EQ(sub[0], 'H');
}

TEST_F(BasicStringViewOperationsTest, SubstrNpos) {
    string_view view("Hello");
    string_view sub = view.substr(2, string_view::npos);
    EXPECT_EQ(sub.size(), 3u);
    EXPECT_EQ(sub[0], 'l');
}

TEST_F(BasicStringViewOperationsTest, Head) {
    string_view view("Hello World");
    string_view h = view.head(5);
    EXPECT_EQ(h.size(), 5u);
    EXPECT_EQ(h[0], 'H');
}

TEST_F(BasicStringViewOperationsTest, Tail) {
    string_view view("Hello World");
    string_view t = view.tail(6);
    EXPECT_EQ(t.size(), 5u);
    EXPECT_EQ(t[0], 'W');
}

TEST_F(BasicStringViewOperationsTest, View) {
    string_view view("Hello World");
    string_view v = view.view(6, 3);
    EXPECT_EQ(v.size(), 3u);
    EXPECT_EQ(v[0], 'W');
    EXPECT_EQ(v[2], 'r');
}

TEST_F(BasicStringViewCompareTest, CompareEqual) {
    string_view view1("Hello");
    string_view view2("Hello");
    EXPECT_EQ(view1.compare(view2), 0);
}

TEST_F(BasicStringViewCompareTest, CompareLess) {
    string_view view1("abc");
    string_view view2("abd");
    EXPECT_LT(view1.compare(view2), 0);
}

TEST_F(BasicStringViewCompareTest, CompareGreater) {
    string_view view1("abd");
    string_view view2("abc");
    EXPECT_GT(view1.compare(view2), 0);
}

TEST_F(BasicStringViewCompareTest, CompareShorterLess) {
    string_view view1("ab");
    string_view view2("abc");
    EXPECT_LT(view1.compare(view2), 0);
}

TEST_F(BasicStringViewCompareTest, CompareLongerGreater) {
    string_view view1("abc");
    string_view view2("ab");
    EXPECT_GT(view1.compare(view2), 0);
}

TEST_F(BasicStringViewCompareTest, CompareWithOffset) {
    string_view view("Hello World");
    EXPECT_EQ(view.compare(6, 5, string_view("World")), 0);
}

TEST_F(BasicStringViewCompareTest, CompareWithOffsetAndSubstring) {
    string_view view("Hello World");
    EXPECT_EQ(view.compare(0, 5, string_view("Hello World"), 0, 5), 0);
}

TEST_F(BasicStringViewCompareTest, CompareWithCString) {
    string_view view("Hello");
    EXPECT_EQ(view.compare("Hello"), 0);
    EXPECT_LT(view.compare("Hellp"), 0);
}

TEST_F(BasicStringViewCompareTest, CompareWithCStringAndOffset) {
    string_view view("Hello World");
    EXPECT_EQ(view.compare(6, 5, "World"), 0);
}

TEST_F(BasicStringViewCompareTest, CompareWithCStringAndCount) {
    string_view view("Hello");
    EXPECT_EQ(view.compare(0, 3, "HelXXX", 3), 0);
}

TEST_F(BasicStringViewCompareTest, CompareIgnoreCase) {
    string_view view1("Hello");
    string_view view2("hello");
    EXPECT_EQ(view1.compare_ignore_case(view2), 0);
    string_view view3("HELLO");
    EXPECT_EQ(view1.compare_ignore_case(view3), 0);
}

TEST_F(BasicStringViewCompareTest, CompareIgnoreCaseLess) {
    string_view view1("abc");
    string_view view2("ABD");
    EXPECT_LT(view1.compare_ignore_case(view2), 0);
}

TEST_F(BasicStringViewCompareTest, CompareIgnoreCaseCString) {
    string_view view("Hello");
    EXPECT_EQ(view.compare_ignore_case("hello"), 0);
    EXPECT_EQ(view.compare_ignore_case("HELLO"), 0);
}

TEST_F(BasicStringViewCompareTest, EqualTo) {
    string_view view1("Hello");
    string_view view2("Hello");
    EXPECT_TRUE(view1.equal_to(view2));
    string_view view3("World");
    EXPECT_FALSE(view1.equal_to(view3));
}

TEST_F(BasicStringViewCompareTest, EqualToCString) {
    string_view view("Hello");
    EXPECT_TRUE(view.equal_to("Hello"));
    EXPECT_FALSE(view.equal_to("World"));
}

TEST_F(BasicStringViewCompareTest, LessThan) {
    string_view view1("abc");
    string_view view2("abd");
    EXPECT_TRUE(view1.less_than(view2));
    EXPECT_FALSE(view2.less_than(view1));
}

TEST_F(BasicStringViewFindTest, FindSubstring) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.find(string_view("World")), 6u);
}

TEST_F(BasicStringViewFindTest, FindSubstringWithOffset) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.find(string_view("Hello"), 5), 12u);
}

TEST_F(BasicStringViewFindTest, FindSubstringNotFound) {
    string_view view("Hello World");
    EXPECT_EQ(view.find(string_view("xyz")), string_view::npos);
}

TEST_F(BasicStringViewFindTest, FindEmptySubstring) {
    string_view view("Hello");
    EXPECT_EQ(view.find(string_view("")), 0u);
    EXPECT_EQ(view.find(string_view(""), 3), 3u);
}

TEST_F(BasicStringViewFindTest, FindChar) {
    string_view view("Hello World");
    EXPECT_EQ(view.find('W'), 6u);
    EXPECT_EQ(view.find('o'), 4u);
}

TEST_F(BasicStringViewFindTest, FindCharWithOffset) {
    string_view view("Hello World");
    EXPECT_EQ(view.find('o', 5), 7u);
}

TEST_F(BasicStringViewFindTest, FindCharNotFound) {
    string_view view("Hello");
    EXPECT_EQ(view.find('z'), string_view::npos);
}

TEST_F(BasicStringViewFindTest, FindCStringWithCount) {
    string_view view("Hello World");
    EXPECT_EQ(view.find("WorldX", 0, 5), 6u);
}

TEST_F(BasicStringViewFindTest, FindCString) {
    string_view view("Hello World");
    EXPECT_EQ(view.find("World"), 6u);
    EXPECT_EQ(view.find("Hello", 3), string_view::npos);
}

TEST_F(BasicStringViewRfindTest, RfindSubstring) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.rfind(string_view("Hello")), 12u);
}

TEST_F(BasicStringViewRfindTest, RfindSubstringWithOffset) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.rfind(string_view("Hello"), 10), 0u);
}

TEST_F(BasicStringViewRfindTest, RfindSubstringNotFound) {
    string_view view("Hello World");
    EXPECT_EQ(view.rfind(string_view("xyz")), string_view::npos);
}

TEST_F(BasicStringViewRfindTest, RfindEmptySubstring) {
    string_view view("Hello");
    EXPECT_EQ(view.rfind(string_view("")), 5u);
    EXPECT_EQ(view.rfind(string_view(""), 3), 3u);
}

TEST_F(BasicStringViewRfindTest, RfindChar) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.rfind('o'), 16u);
    EXPECT_EQ(view.rfind('H'), 12u);
}

TEST_F(BasicStringViewRfindTest, RfindCharWithOffset) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.rfind('o', 10), 7u);
}

TEST_F(BasicStringViewRfindTest, RfindCharNotFound) {
    string_view view("Hello");
    EXPECT_EQ(view.rfind('z'), string_view::npos);
}

TEST_F(BasicStringViewRfindTest, RfindCStringWithCount) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.rfind("HelloX", 16, 5), 12u);
}

TEST_F(BasicStringViewRfindTest, RfindCString) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.rfind("Hello"), 12u);
}

TEST_F(BasicStringViewFindFirstOfTest, FindFirstOfSubstring) {
    string_view view("Hello World");
    EXPECT_EQ(view.find_first_of(string_view("oe")), 1u);
}

TEST_F(BasicStringViewFindFirstOfTest, FindFirstOfWithOffset) {
    string_view view("Hello World");
    EXPECT_EQ(view.find_first_of(string_view("oe"), 3), 4u);
}

TEST_F(BasicStringViewFindFirstOfTest, FindFirstOfNotFound) {
    string_view view("Hello");
    EXPECT_EQ(view.find_first_of(string_view("xyz")), string_view::npos);
}

TEST_F(BasicStringViewFindFirstOfTest, FindFirstOfChar) {
    string_view view("Hello World");
    EXPECT_EQ(view.find_first_of('W'), 6u);
}

TEST_F(BasicStringViewFindFirstOfTest, FindFirstOfCStringWithCount) {
    string_view view("Hello World");
    EXPECT_EQ(view.find_first_of("oeX", 0, 2), 1u);
}

TEST_F(BasicStringViewFindFirstOfTest, FindFirstOfCString) {
    string_view view("Hello World");
    EXPECT_EQ(view.find_first_of("oe"), 1u);
}

TEST_F(BasicStringViewFindLastOfTest, FindLastOfSubstring) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.find_last_of(string_view("oe")), 16u);
}

TEST_F(BasicStringViewFindLastOfTest, FindLastOfWithOffset) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.find_last_of(string_view("oe"), 8), 7u);
}

TEST_F(BasicStringViewFindLastOfTest, FindLastOfNotFound) {
    string_view view("Hello");
    EXPECT_EQ(view.find_last_of(string_view("xyz")), string_view::npos);
}

TEST_F(BasicStringViewFindLastOfTest, FindLastOfChar) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.find_last_of('o'), 16u);
}

TEST_F(BasicStringViewFindLastOfTest, FindLastOfCStringWithCount) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.find_last_of("oeX", 10, 2), 7u);
}

TEST_F(BasicStringViewFindLastOfTest, FindLastOfCString) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.find_last_of("oe"), 16u);
}

TEST_F(BasicStringViewFindFirstNotOfTest, FindFirstNotOfSubstring) {
    string_view view("aaabc");
    EXPECT_EQ(view.find_first_not_of(string_view("a")), 3u);
}

TEST_F(BasicStringViewFindFirstNotOfTest, FindFirstNotOfWithOffset) {
    string_view view("aaabcaaa");
    EXPECT_EQ(view.find_first_not_of(string_view("a"), 4), 4u);
}

TEST_F(BasicStringViewFindFirstNotOfTest, FindFirstNotOfAllMatch) {
    string_view view("aaaa");
    EXPECT_EQ(view.find_first_not_of(string_view("a")), string_view::npos);
}

TEST_F(BasicStringViewFindFirstNotOfTest, FindFirstNotOfChar) {
    string_view view("aaaab");
    EXPECT_EQ(view.find_first_not_of('a'), 4u);
}

TEST_F(BasicStringViewFindFirstNotOfTest, FindFirstNotOfCStringWithCount) {
    string_view view("aaabc");
    EXPECT_EQ(view.find_first_not_of("aX", 0, 1), 3u);
}

TEST_F(BasicStringViewFindFirstNotOfTest, FindFirstNotOfCString) {
    string_view view("aaabc");
    EXPECT_EQ(view.find_first_not_of("a"), 3u);
}

TEST_F(BasicStringViewFindLastNotOfTest, FindLastNotOfSubstring) {
    string_view view("aaabcaa");
    EXPECT_EQ(view.find_last_not_of(string_view("a")), 4u);
}

TEST_F(BasicStringViewFindLastNotOfTest, FindLastNotOfWithOffset) {
    string_view view("aaabcaaa");
    EXPECT_EQ(view.find_last_not_of(string_view("a"), 4), 4u);
}

TEST_F(BasicStringViewFindLastNotOfTest, FindLastNotOfAllMatch) {
    string_view view("aaaa");
    EXPECT_EQ(view.find_last_not_of(string_view("a")), string_view::npos);
}

TEST_F(BasicStringViewFindLastNotOfTest, FindLastNotOfChar) {
    string_view view("baaaa");
    EXPECT_EQ(view.find_last_not_of('a'), 0u);
}

TEST_F(BasicStringViewFindLastNotOfTest, FindLastNotOfCStringWithCount) {
    string_view view("aaabcaa");
    EXPECT_EQ(view.find_last_not_of("aX", 6, 1), 4u);
}

TEST_F(BasicStringViewFindLastNotOfTest, FindLastNotOfCString) {
    string_view view("aaabcaa");
    EXPECT_EQ(view.find_last_not_of("a"), 4u);
}

TEST_F(BasicStringViewStartsEndsWithTest, StartsWithView) {
    string_view view("Hello World");
    EXPECT_TRUE(view.starts_with(string_view("Hello")));
    EXPECT_FALSE(view.starts_with(string_view("World")));
}

TEST_F(BasicStringViewStartsEndsWithTest, StartsWithChar) {
    string_view view("Hello World");
    EXPECT_TRUE(view.starts_with('H'));
    EXPECT_FALSE(view.starts_with('W'));
}

TEST_F(BasicStringViewStartsEndsWithTest, StartsWithCString) {
    string_view view("Hello World");
    EXPECT_TRUE(view.starts_with("Hello"));
    EXPECT_FALSE(view.starts_with("World"));
}

TEST_F(BasicStringViewStartsEndsWithTest, StartsWithEmpty) {
    string_view view("Hello");
    EXPECT_TRUE(view.starts_with(string_view("")));
}

TEST_F(BasicStringViewStartsEndsWithTest, StartsWithLonger) {
    string_view view("Hi");
    EXPECT_FALSE(view.starts_with(string_view("Hi!")));
}

TEST_F(BasicStringViewStartsEndsWithTest, StartsWithEmptyView) {
    string_view view{""};
    EXPECT_FALSE(view.starts_with('H'));
    EXPECT_TRUE(view.starts_with(string_view("")));
}

TEST_F(BasicStringViewStartsEndsWithTest, EndsWithView) {
    string_view view("Hello World");
    EXPECT_TRUE(view.ends_with(string_view("World")));
    EXPECT_FALSE(view.ends_with(string_view("Hello")));
}

TEST_F(BasicStringViewStartsEndsWithTest, EndsWithChar) {
    string_view view("Hello World");
    EXPECT_TRUE(view.ends_with('d'));
    EXPECT_FALSE(view.ends_with('o'));
}

TEST_F(BasicStringViewStartsEndsWithTest, EndsWithCString) {
    string_view view("Hello World");
    EXPECT_TRUE(view.ends_with("World"));
    EXPECT_FALSE(view.ends_with("Hello"));
}

TEST_F(BasicStringViewStartsEndsWithTest, EndsWithEmpty) {
    string_view view("Hello");
    EXPECT_TRUE(view.ends_with(string_view("")));
}

TEST_F(BasicStringViewStartsEndsWithTest, EndsWithLonger) {
    string_view view("Hi");
    EXPECT_FALSE(view.ends_with(string_view("Hi!")));
}

TEST_F(BasicStringViewContainsTest, ContainsView) {
    string_view view("Hello World");
    EXPECT_TRUE(view.contains(string_view("Hello")));
    EXPECT_TRUE(view.contains(string_view("World")));
    EXPECT_TRUE(view.contains(string_view("lo Wo")));
    EXPECT_FALSE(view.contains(string_view("xyz")));
}

TEST_F(BasicStringViewContainsTest, ContainsChar) {
    string_view view("Hello World");
    EXPECT_TRUE(view.contains('H'));
    EXPECT_TRUE(view.contains('d'));
    EXPECT_TRUE(view.contains(' '));
    EXPECT_FALSE(view.contains('z'));
}

TEST_F(BasicStringViewContainsTest, ContainsCString) {
    string_view view("Hello World");
    EXPECT_TRUE(view.contains("Hello"));
    EXPECT_TRUE(view.contains("World"));
    EXPECT_FALSE(view.contains("xyz"));
}

TEST_F(BasicStringViewContainsTest, ContainsEmpty) {
    string_view view("Hello");
    EXPECT_TRUE(view.contains(string_view("")));
}

TEST_F(BasicStringViewTrimTest, TrimLeft) {
    string_view view("  \t\nHello World");
    string_view trimmed = view.trim_left();
    EXPECT_EQ(trimmed[0], 'H');
    EXPECT_EQ(trimmed.size(), 11u);
}

TEST_F(BasicStringViewTrimTest, TrimRight) {
    string_view view("Hello World  \t\n");
    string_view trimmed = view.trim_right();
    EXPECT_EQ(trimmed[trimmed.size() - 1], 'd');
    EXPECT_EQ(trimmed.size(), 11u);
}

TEST_F(BasicStringViewTrimTest, Trim) {
    string_view view("  \tHello World  \n");
    string_view trimmed = view.trim();
    EXPECT_EQ(trimmed[0], 'H');
    EXPECT_EQ(trimmed[trimmed.size() - 1], 'd');
    EXPECT_EQ(trimmed.size(), 11u);
}

TEST_F(BasicStringViewTrimTest, TrimAllSpaces) {
    string_view view("     ");
    string_view trimmed = view.trim();
    EXPECT_TRUE(trimmed.empty());
    EXPECT_EQ(trimmed.size(), 0u);
}

TEST_F(BasicStringViewTrimTest, TrimEmpty) {
    string_view view;
    string_view trimmed = view.trim();
    EXPECT_TRUE(trimmed.empty());
}

TEST_F(BasicStringViewTrimTest, TrimLeftIf) {
    string_view view("xxHello Worldxx");
    string_view trimmed = view.trim_left_if([](char c) { return c == 'x'; });
    EXPECT_EQ(trimmed[0], 'H');
    EXPECT_EQ(trimmed.size(), 13u);
}

TEST_F(BasicStringViewTrimTest, TrimRightIf) {
    string_view view("xxHello Worldxx");
    string_view trimmed = view.trim_right_if([](char c) { return c == 'x'; });
    EXPECT_EQ(trimmed[trimmed.size() - 1], 'd');
    EXPECT_EQ(trimmed.size(), 13u);
}

TEST_F(BasicStringViewTrimTest, TrimIf) {
    string_view view("xxHello Worldxx");
    string_view trimmed = view.trim_if([](char c) { return c == 'x'; });
    EXPECT_EQ(trimmed[0], 'H');
    EXPECT_EQ(trimmed[trimmed.size() - 1], 'd');
    EXPECT_EQ(trimmed.size(), 11u);
}

TEST_F(BasicStringViewTrimTest, TrimIfNoMatch) {
    string_view view("Hello World");
    string_view trimmed = view.trim_if([](char c) { return c == 'x'; });
    EXPECT_EQ(trimmed.size(), 11u);
}

TEST_F(BasicStringViewCountTest, CountChar) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.count('l'), 5u);
    EXPECT_EQ(view.count('o'), 3u);
    EXPECT_EQ(view.count('z'), 0u);
}

TEST_F(BasicStringViewCountTest, CountCharWithPosition) {
    string_view view("Hello World Hello");
    EXPECT_EQ(view.count('l', 3), 4u);
    EXPECT_EQ(view.count('H', 1), 1u);
}

TEST_F(BasicStringViewCountTest, CountInEmptyView) {
    string_view view;
    EXPECT_EQ(view.count('a'), 0u);
}

TEST_F(BasicStringViewSwapTest, Swap) {
    string_view view1("Hello");
    string_view view2("World");
    view1.swap(view2);
    EXPECT_EQ(view1[0], 'W');
    EXPECT_EQ(view1.size(), 5u);
    EXPECT_EQ(view2[0], 'H');
    EXPECT_EQ(view2.size(), 5u);
}

TEST_F(BasicStringViewSwapTest, SwapWithEmpty) {
    string_view view1("Hello");
    string_view view2;
    view1.swap(view2);
    EXPECT_TRUE(view1.empty());
    EXPECT_EQ(view2.size(), 5u);
    EXPECT_EQ(view2[0], 'H');
}

TEST_F(BasicStringViewHashTest, Hash) {
    string_view view1("Hello");
    string_view view2("Hello");
    string_view view3("World");
    EXPECT_EQ(view1.to_hash(), view2.to_hash());
    EXPECT_NE(view1.to_hash(), view3.to_hash());
}

TEST_F(BasicStringViewHashTest, HashEmpty) {
    string_view view1;
    string_view view2;
    EXPECT_EQ(view1.to_hash(), view2.to_hash());
}

class BasicStringViewElementAccessTest : public ::testing::Test {};
class BasicStringViewCapacityTest : public ::testing::Test {};
class BasicStringViewModifiersTest : public ::testing::Test {};

TEST_F(BasicStringViewElementAccessTest, SubscriptOperator) {
    string_view view("Hello");
    EXPECT_EQ(view[0], 'H');
    EXPECT_EQ(view[1], 'e');
    EXPECT_EQ(view[4], 'o');
}

TEST_F(BasicStringViewElementAccessTest, AtMethod) {
    string_view view("Hello");
    EXPECT_EQ(view.at(0), 'H');
    EXPECT_EQ(view.at(4), 'o');
    EXPECT_EQ(view.at(2), 'l');
}

TEST_F(BasicStringViewElementAccessTest, Front) {
    string_view view("Hello");
    EXPECT_EQ(view.front(), 'H');
}

TEST_F(BasicStringViewElementAccessTest, Back) {
    string_view view("Hello");
    EXPECT_EQ(view.back(), 'o');
}

TEST_F(BasicStringViewElementAccessTest, Data) {
    string_view view("Hello");
    EXPECT_EQ(view.data()[0], 'H');
    EXPECT_EQ(view.data()[4], 'o');
}

TEST_F(BasicStringViewCapacityTest, Size) {
    string_view view1;
    EXPECT_EQ(view1.size(), 0u);
    string_view view2("Hello");
    EXPECT_EQ(view2.size(), 5u);
    string_view view3("Hello World");
    EXPECT_EQ(view3.size(), 11u);
}

TEST_F(BasicStringViewCapacityTest, Length) {
    string_view view("Hello");
    EXPECT_EQ(view.length(), 5u);
}

TEST_F(BasicStringViewCapacityTest, MaxSize) {
    string_view view;
    EXPECT_GT(view.max_size(), 0u);
}

TEST_F(BasicStringViewCapacityTest, Empty) {
    string_view view1;
    EXPECT_TRUE(view1.empty());
    string_view view2("Hello");
    EXPECT_FALSE(view2.empty());
    string_view view3("");
    EXPECT_TRUE(view3.empty());
}

TEST_F(BasicStringViewModifiersTest, RemovePrefix) {
    string_view view("Hello World");
    view.remove_prefix(6);
    EXPECT_EQ(view.size(), 5u);
    EXPECT_EQ(view[0], 'W');
}

TEST_F(BasicStringViewModifiersTest, RemovePrefixEntireString) {
    string_view view("Hi");
    view.remove_prefix(2);
    EXPECT_EQ(view.size(), 0u);
    EXPECT_TRUE(view.empty());
}

TEST_F(BasicStringViewModifiersTest, RemoveSuffix) {
    string_view view("Hello World");
    view.remove_suffix(6);
    EXPECT_EQ(view.size(), 5u);
    EXPECT_EQ(view[4], 'o');
}

TEST_F(BasicStringViewModifiersTest, RemoveSuffixEntireString) {
    string_view view("Hi");
    view.remove_suffix(2);
    EXPECT_EQ(view.size(), 0u);
    EXPECT_TRUE(view.empty());
}

TEST_F(BasicStringViewModifiersTest, Copy) {
    string_view view("Hello");
    char buffer[10] = {};
    size_t copied = view.copy(buffer, 5);
    EXPECT_EQ(copied, 5u);
    EXPECT_STREQ(buffer, "Hello");
}

TEST_F(BasicStringViewModifiersTest, CopyWithOffset) {
    string_view view("Hello World");
    char buffer[10] = {};
    size_t copied = view.copy(buffer, 5, 6);
    EXPECT_EQ(copied, 5u);
    EXPECT_STREQ(buffer, "World");
}

TEST_F(BasicStringViewModifiersTest, CopyPartial) {
    string_view view("Hello");
    char buffer[10] = {};
    size_t copied = view.copy(buffer, 3);
    EXPECT_EQ(copied, 3u);
    buffer[3] = '\0';
    EXPECT_STREQ(buffer, "Hel");
}
