#include <NeForce/core/string/string.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class BasicStringConstructionTest : public ::testing::Test {};
class BasicStringIteratorsTest : public ::testing::Test {};
class BasicStringCapacityTest : public ::testing::Test {};
class BasicStringElementAccessTest : public ::testing::Test {};
class BasicStringModifiersTest : public ::testing::Test {};
class BasicStringAppendTest : public ::testing::Test {};
class BasicStringAssignTest : public ::testing::Test {};
class BasicStringInsertTest : public ::testing::Test {};
class BasicStringEraseTest : public ::testing::Test {};
class BasicStringReplaceTest : public ::testing::Test {};
class BasicStringFindTest : public ::testing::Test {};
class BasicStringRfindTest : public ::testing::Test {};
class BasicStringFindFirstOfTest : public ::testing::Test {};
class BasicStringFindLastOfTest : public ::testing::Test {};
class BasicStringFindFirstNotOfTest : public ::testing::Test {};
class BasicStringFindLastNotOfTest : public ::testing::Test {};
class BasicStringCompareTest : public ::testing::Test {};
class BasicStringStartsEndsWithTest : public ::testing::Test {};
class BasicStringContainsTest : public ::testing::Test {};
class BasicStringTrimTest : public ::testing::Test {};
class BasicStringOperatorsTest : public ::testing::Test {};
class BasicStringOtherTest : public ::testing::Test {};

TEST_F(BasicStringConstructionTest, DefaultConstructor) {
    string s;
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.size(), 0u);
}

TEST_F(BasicStringConstructionTest, FromCString) {
    string s("Hello");
    EXPECT_EQ(s.size(), 5u);
    EXPECT_EQ(s[0], 'H');
    EXPECT_EQ(s[4], 'o');
}

TEST_F(BasicStringConstructionTest, FromPointerAndSize) {
    string s("Hello World", 5);
    EXPECT_EQ(s.size(), 5u);
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringConstructionTest, FromSizeAndChar) {
    string s(5, 'X');
    EXPECT_EQ(s.size(), 5u);
    EXPECT_EQ(s, "XXXXX");
}

TEST_F(BasicStringConstructionTest, FromSizeAndInt) {
    string s(3, static_cast<int32_t>('A'));
    EXPECT_EQ(s, "AAA");
}

TEST_F(BasicStringConstructionTest, CopyConstructor) {
    string s1("Hello");
    string s2(s1);
    EXPECT_EQ(s2, "Hello");
}

TEST_F(BasicStringConstructionTest, CopyAssignment) {
    string s1("Hello");
    string s2;
    s2 = s1;
    EXPECT_EQ(s2, "Hello");
}

TEST_F(BasicStringConstructionTest, MoveConstructor) {
    string s1("Hello");
    string s2(move(s1));
    EXPECT_EQ(s2, "Hello");
    EXPECT_TRUE(s1.empty());
}

TEST_F(BasicStringConstructionTest, MoveAssignment) {
    string s1("Hello");
    string s2;
    s2 = move(s1);
    EXPECT_EQ(s2, "Hello");
    EXPECT_TRUE(s1.empty());
}

TEST_F(BasicStringConstructionTest, FromStringView) {
    string_view view("Hello World");
    string s(view);
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringConstructionTest, FromStringViewWithSize) {
    string_view view("Hello World");
    string s(view, 5);
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringConstructionTest, FromSubstr) {
    string s1("Hello World");
    string s2(s1, 6);
    EXPECT_EQ(s2, "World");
}

TEST_F(BasicStringConstructionTest, FromSubstrWithCount) {
    string s1("Hello World");
    string s2(s1, 0, 5);
    EXPECT_EQ(s2, "Hello");
}

TEST_F(BasicStringConstructionTest, FromIteratorRange) {
    string tmp = "Hello";
    string s(tmp.begin(), tmp.end());
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringConstructionTest, FromInitializerList) {
    string s({'H', 'e', 'l', 'l', 'o'});
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringConstructionTest, InitializerListAssignment) {
    string s;
    s = {'W', 'o', 'r', 'l', 'd'};
    EXPECT_EQ(s, "World");
}

TEST_F(BasicStringConstructionTest, SelfCopyAssignment) {
    string s("Hello");
    s = s;
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringConstructionTest, SelfMoveAssignment) {
    string s("Hello");
    s = move(s);
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringIteratorsTest, BeginEnd) {
    string s("Hello");
    auto it = s.begin();
    EXPECT_EQ(*it, 'H');
    ++it;
    EXPECT_EQ(*it, 'e');
    it = s.end();
    --it;
    EXPECT_EQ(*it, 'o');
}

TEST_F(BasicStringIteratorsTest, ConstBeginEnd) {
    const string s("Hello");
    auto it = s.begin();
    EXPECT_EQ(*it, 'H');
    it = s.end();
    --it;
    EXPECT_EQ(*it, 'o');
}

TEST_F(BasicStringIteratorsTest, CBeginCEnd) {
    const string s("Hello");
    auto it = s.cbegin();
    EXPECT_EQ(*it, 'H');
    it = s.cend();
    --it;
    EXPECT_EQ(*it, 'o');
}

TEST_F(BasicStringIteratorsTest, ReverseIterators) {
    string s("ABC");
    string result;
    for (auto rit = s.rbegin(); rit != s.rend(); ++rit) {
        result += *rit;
    }
    EXPECT_EQ(result, "CBA");
}

TEST_F(BasicStringIteratorsTest, ConstReverseIterators) {
    const string s("XYZ");
    string result;
    for (auto rit = s.rbegin(); rit != s.rend(); ++rit) {
        result += *rit;
    }
    EXPECT_EQ(result, "ZYX");
}

TEST_F(BasicStringIteratorsTest, CRbeginCRend) {
    const string s("123");
    string result;
    for (auto rit = s.crbegin(); rit != s.crend(); ++rit) {
        result += *rit;
    }
    EXPECT_EQ(result, "321");
}

TEST_F(BasicStringIteratorsTest, IteratorLoop) {
    string s("ABC");
    string result;
    for (auto c: s) {
        result += c;
    }
    EXPECT_EQ(result, "ABC");
}

TEST_F(BasicStringCapacityTest, SizeAndLength) {
    string s("Hello");
    EXPECT_EQ(s.size(), 5u);
    EXPECT_EQ(s.length(), 5u);
}

TEST_F(BasicStringCapacityTest, Empty) {
    string s;
    EXPECT_TRUE(s.empty());
    string s2("Hi");
    EXPECT_FALSE(s2.empty());
}

TEST_F(BasicStringCapacityTest, MaxSize) {
    string s;
    EXPECT_GT(s.max_size(), 0u);
}

TEST_F(BasicStringCapacityTest, Capacity) {
    string s;
    EXPECT_GE(s.capacity(), s.size());
    s = "Hello World This Is A Longer String";
    EXPECT_GE(s.capacity(), s.size());
}

TEST_F(BasicStringCapacityTest, Reserve) {
    string s;
    s.reserve(100);
    EXPECT_GE(s.capacity(), 100u);
}

TEST_F(BasicStringCapacityTest, ReserveSmaller) {
    string s("Hello World");
    size_t old_cap = s.capacity();
    s.reserve(5);
    EXPECT_EQ(s.capacity(), old_cap);
}

TEST_F(BasicStringCapacityTest, Clear) {
    string s("Hello");
    s.clear();
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.size(), 0u);
}

TEST_F(BasicStringCapacityTest, ClearKeepsLongCapacity) {
    string s(256, 'x');
    const size_t cap = s.capacity();
    EXPECT_GE(cap, 256u);
    s.clear();
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.capacity(), cap);
    EXPECT_EQ(s.data()[0], '\0');
    s.append("abc");
    EXPECT_EQ(s, "abc");
    EXPECT_EQ(s.capacity(), cap);
}

TEST_F(BasicStringCapacityTest, ShrinkToFit) {
    string s("Hello");
    s.reserve(1000);
    EXPECT_GE(s.capacity(), 1000u);
    s.shrink_to_fit();
    EXPECT_LE(s.capacity(), 1000u);
}

TEST_F(BasicStringElementAccessTest, SubscriptOperator) {
    string s("Hello");
    EXPECT_EQ(s[0], 'H');
    EXPECT_EQ(s[4], 'o');
    s[1] = 'a';
    EXPECT_EQ(s, "Hallo");
}

TEST_F(BasicStringElementAccessTest, ConstSubscriptOperator) {
    const string s("Hello");
    EXPECT_EQ(s[0], 'H');
    EXPECT_EQ(s[4], 'o');
}

TEST_F(BasicStringElementAccessTest, At) {
    string s("Hello");
    EXPECT_EQ(s.at(0), 'H');
    EXPECT_EQ(s.at(4), 'o');
}

TEST_F(BasicStringElementAccessTest, ConstAt) {
    const string s("Hello");
    EXPECT_EQ(s.at(0), 'H');
    EXPECT_EQ(s.at(4), 'o');
}

TEST_F(BasicStringElementAccessTest, Front) {
    string s("Hello");
    EXPECT_EQ(s.front(), 'H');
    s.front() = 'X';
    EXPECT_EQ(s, "Xello");
}

TEST_F(BasicStringElementAccessTest, ConstFront) {
    const string s("Hello");
    EXPECT_EQ(s.front(), 'H');
}

TEST_F(BasicStringElementAccessTest, Back) {
    string s("Hello");
    EXPECT_EQ(s.back(), 'o');
    s.back() = 'X';
    EXPECT_EQ(s, "HellX");
}

TEST_F(BasicStringElementAccessTest, ConstBack) {
    const string s("Hello");
    EXPECT_EQ(s.back(), 'o');
}

TEST_F(BasicStringElementAccessTest, Data) {
    string s("Hello");
    EXPECT_EQ(s.data()[0], 'H');
    EXPECT_EQ(s.data()[4], 'o');
}

TEST_F(BasicStringElementAccessTest, ConstData) {
    const string s("Hello");
    EXPECT_EQ(s.data()[0], 'H');
    EXPECT_EQ(s.data()[4], 'o');
}

TEST_F(BasicStringModifiersTest, PushBack) {
    string s("Hello");
    s.push_back('!');
    EXPECT_EQ(s, "Hello!");
}

TEST_F(BasicStringModifiersTest, PopBack) {
    string s("Hello!");
    s.pop_back();
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringModifiersTest, ResizeLarger) {
    string s("Hi");
    s.resize(5, 'x');
    EXPECT_EQ(s, "Hixxx");
}

TEST_F(BasicStringModifiersTest, ResizeSmaller) {
    string s("Hello");
    s.resize(3);
    EXPECT_EQ(s, "Hel");
}

TEST_F(BasicStringModifiersTest, ResizeDefault) {
    string s("Hello");
    s.resize(8);
    EXPECT_EQ(s.size(), 8u);
    EXPECT_EQ(s[0], 'H');
    EXPECT_EQ(s[7], '\0');
}

TEST_F(BasicStringModifiersTest, Reverse) {
    string s("Hello");
    s.reverse();
    EXPECT_EQ(s, "olleH");
}

TEST_F(BasicStringModifiersTest, ReverseEmpty) {
    string s;
    s.reverse();
    EXPECT_TRUE(s.empty());
}

TEST_F(BasicStringModifiersTest, ReverseSingle) {
    string s("A");
    s.reverse();
    EXPECT_EQ(s, "A");
}

TEST_F(BasicStringAppendTest, AppendString) {
    string s1("Hello");
    string s2(" World");
    s1.append(s2);
    EXPECT_EQ(s1, "Hello World");
}

TEST_F(BasicStringAppendTest, AppendSubstr) {
    string s1("Hello");
    string s2(" World!");
    s1.append(s2, 0, 6);
    EXPECT_EQ(s1, "Hello World");
}

TEST_F(BasicStringAppendTest, AppendSubstrWithPosition) {
    string s1("Hello");
    string s2("xx World");
    s1.append(s2, 2);
    EXPECT_EQ(s1, "Hello World");
}

TEST_F(BasicStringAppendTest, AppendMoveString) {
    string s1("Hello");
    string s2(" World");
    s1.append(move(s2));
    EXPECT_EQ(s1, "Hello World");
    EXPECT_TRUE(s2.empty());
}

TEST_F(BasicStringAppendTest, AppendMoveSubstr) {
    string s1("Hello");
    string s2(" World!");
    s1.append(move(s2), 0, 6);
    EXPECT_EQ(s1, "Hello World");
    EXPECT_TRUE(s2.empty());
}

TEST_F(BasicStringAppendTest, AppendCString) {
    string s("Hello");
    s.append(" World");
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringAppendTest, AppendCStringWithCount) {
    string s("Hello");
    s.append(" World!", 6);
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringAppendTest, AppendChar) {
    string s("Hello");
    s.append('!');
    EXPECT_EQ(s, "Hello!");
}

TEST_F(BasicStringAppendTest, AppendMultipleChars) {
    string s("Hello");
    s.append(3, '!');
    EXPECT_EQ(s, "Hello!!!");
}

TEST_F(BasicStringAppendTest, AppendStringView) {
    string s("Hello");
    string_view view(" World");
    s.append(view);
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringAppendTest, AppendStringViewWithCount) {
    string s("Hello");
    string_view view(" World!");
    s.append(view, 6);
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringAppendTest, AppendIteratorRange) {
    string s("Hello");
    string tmp = " World";
    s.append(tmp.begin(), tmp.end());
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringAppendTest, AppendInitializerList) {
    string s("Hello");
    s.append({' ', 'W', 'o', 'r', 'l', 'd'});
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringAppendTest, OperatorPlusEquals) {
    string s("Hello");
    s += " World";
    s += '!';
    string s2(" More");
    s += s2;
    EXPECT_EQ(s, "Hello World! More");
}

TEST_F(BasicStringAssignTest, AssignString) {
    string s;
    string s2("Hello");
    s.assign(s2);
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringAssignTest, AssignMoveString) {
    string s;
    string s2("Hello");
    s.assign(move(s2));
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringAssignTest, AssignCString) {
    string s;
    s.assign("Hello");
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringAssignTest, AssignCStringWithCount) {
    string s;
    s.assign("Hello World", 5);
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringAssignTest, AssignMultipleChars) {
    string s;
    s.assign(5, 'X');
    EXPECT_EQ(s, "XXXXX");
}

TEST_F(BasicStringAssignTest, AssignIteratorRange) {
    string s;
    string tmp = "Hello";
    s.assign(tmp.begin(), tmp.end());
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringAssignTest, AssignInitializerList) {
    string s;
    s.assign({'H', 'e', 'l', 'l', 'o'});
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringAssignTest, AssignStringView) {
    string s;
    string_view view("Hello");
    s.assign(view);
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringInsertTest, InsertChar) {
    string s("Hello");
    auto it = s.insert(s.begin() + 2, 'X');
    EXPECT_EQ(s, "HeXllo");
    EXPECT_EQ(*it, 'X');
}

TEST_F(BasicStringInsertTest, InsertMultipleChars) {
    string s("Hello");
    s.insert(2, 3, 'X');
    EXPECT_EQ(s, "HeXXXllo");
}

TEST_F(BasicStringInsertTest, InsertCString) {
    string s("Hello");
    s.insert(2, 2, 'X');
    EXPECT_EQ(s, "HeXXllo");
}

TEST_F(BasicStringInsertTest, InsertIteratorRange) {
    string s("Hello");
    string tmp = "XX";
    s.insert(s.begin() + 2, tmp.begin(), tmp.end());
    EXPECT_EQ(s, "HeXXllo");
}

TEST_F(BasicStringInsertTest, InsertAtEnd) {
    string s("Hello");
    s.insert(s.size(), 2, '!');
    EXPECT_EQ(s, "Hello!!");
}

TEST_F(BasicStringInsertTest, InsertAtBegin) {
    string s("Hello");
    s.insert(0, 2, '!');
    EXPECT_EQ(s, "!!Hello");
}

TEST_F(BasicStringEraseTest, ErasePosition) {
    string s("Hello");
    auto it = s.erase(s.begin() + 1);
    EXPECT_EQ(s, "Hllo");
    EXPECT_EQ(*it, 'l');
}

TEST_F(BasicStringEraseTest, ErasePositionLength) {
    string s("Hello World");
    s.erase(5);
    EXPECT_EQ(s, "Hello");
}

TEST_F(BasicStringEraseTest, EraseRange) {
    string s("Hello World");
    s.erase(0, 6);
    EXPECT_EQ(s, "World");
}

TEST_F(BasicStringEraseTest, EraseIteratorRange) {
    string s("Hello World");
    auto it = s.erase(s.begin(), s.begin() + 6);
    EXPECT_EQ(s, "World");
    EXPECT_EQ(*it, 'W');
}

TEST_F(BasicStringEraseTest, EraseToEnd) {
    string s("Hello");
    s.erase(s.begin() + 2, s.end());
    EXPECT_EQ(s, "He");
}

TEST_F(BasicStringReplaceTest, ReplaceWithString) {
    string s("Hello World");
    s.replace(6, 5, string("Universe"));
    EXPECT_EQ(s, "Hello Universe");
}

TEST_F(BasicStringReplaceTest, ReplaceIteratorRangeWithString) {
    string s("Hello World");
    s.replace(s.begin() + 6, s.end(), string("Universe"));
    EXPECT_EQ(s, "Hello Universe");
}

TEST_F(BasicStringReplaceTest, ReplaceWithCString) {
    string s("Hello World");
    s.replace(6, 5, "Earth");
    EXPECT_EQ(s, "Hello Earth");
}

TEST_F(BasicStringReplaceTest, ReplaceWithCStringCount) {
    string s("Hello World");
    s.replace(6, 5, "UniverseX", 8);
    EXPECT_EQ(s, "Hello Universe");
}

TEST_F(BasicStringReplaceTest, ReplaceWithMultipleChars) {
    string s("Hello World");
    s.replace(6, 5, 3, 'X');
    EXPECT_EQ(s, "Hello XXX");
}

TEST_F(BasicStringReplaceTest, ReplaceWithSubstr) {
    string s("Hello World");
    string s2("ABC Universe XYZ");
    s.replace(6, 5, s2, 4, 8);
    EXPECT_EQ(s, "Hello Universe");
}

TEST_F(BasicStringReplaceTest, ReplaceWithIteratorRange) {
    string s("Hello World");
    string tmp = "Universe";
    s.replace(s.begin() + 6, s.end(), tmp.begin(), tmp.end());
    EXPECT_EQ(s, "Hello Universe");
}

TEST_F(BasicStringFindTest, FindString) {
    string s("Hello World Hello");
    EXPECT_EQ(s.find(string("World")), 6u);
    EXPECT_EQ(s.find(string("Hello")), 0u);
    EXPECT_EQ(s.find(string("xyz")), string::npos);
}

TEST_F(BasicStringFindTest, FindStringWithOffset) {
    string s("Hello World Hello");
    EXPECT_EQ(s.find(string("Hello"), 5), 12u);
}

TEST_F(BasicStringFindTest, FindChar) {
    string s("Hello World");
    EXPECT_EQ(s.find('W'), 6u);
    EXPECT_EQ(s.find('o'), 4u);
    EXPECT_EQ(s.find('z'), string::npos);
}

TEST_F(BasicStringFindTest, FindCharWithOffset) {
    string s("Hello World");
    EXPECT_EQ(s.find('o', 5), 7u);
}

TEST_F(BasicStringFindTest, FindCString) {
    string s("Hello World");
    EXPECT_EQ(s.find("World"), 6u);
    EXPECT_EQ(s.find("Hello", 3), string::npos);
}

TEST_F(BasicStringFindTest, FindCStringWithCount) {
    string s("Hello World");
    EXPECT_EQ(s.find("WorldX", 0, 5), 6u);
}

TEST_F(BasicStringFindTest, FindStringView) {
    string s("Hello World");
    EXPECT_EQ(s.find(string_view("World")), 6u);
    EXPECT_EQ(s.find(string_view("Hello"), 1), string::npos);
}

TEST_F(BasicStringRfindTest, RfindString) {
    string s("Hello World Hello");
    EXPECT_EQ(s.rfind(string("Hello")), 12u);
    EXPECT_EQ(s.rfind(string("World")), 6u);
}

TEST_F(BasicStringRfindTest, RfindChar) {
    string s("Hello World Hello");
    EXPECT_EQ(s.rfind('o'), 16u);
    EXPECT_EQ(s.rfind('H'), 12u);
}

TEST_F(BasicStringRfindTest, RfindCString) {
    string s("Hello World Hello");
    EXPECT_EQ(s.rfind("Hello"), 12u);
}

TEST_F(BasicStringRfindTest, RfindStringView) {
    string s("Hello World Hello");
    EXPECT_EQ(s.rfind(string_view("Hello")), 12u);
}

TEST_F(BasicStringFindFirstOfTest, FindFirstOfString) {
    string s("Hello World");
    EXPECT_EQ(s.find_first_of("oe"_s), 1u);
}

TEST_F(BasicStringFindFirstOfTest, FindFirstOfChar) {
    string s("Hello World");
    EXPECT_EQ(s.find_first_of('W'), 6u);
}

TEST_F(BasicStringFindFirstOfTest, FindFirstOfCString) {
    string s("Hello World");
    EXPECT_EQ(s.find_first_of("oe"), 1u);
}

TEST_F(BasicStringFindFirstOfTest, FindFirstOfStringView) {
    string s("Hello World");
    EXPECT_EQ(s.find_first_of("xyz"_sv), string::npos);
}

TEST_F(BasicStringFindLastOfTest, FindLastOfString) {
    string s("Hello World Hello");
    EXPECT_EQ(s.find_last_of(string("oe")), 16u);
}

TEST_F(BasicStringFindLastOfTest, FindLastOfChar) {
    string s("Hello World Hello");
    EXPECT_EQ(s.find_last_of('o'), 16u);
}

TEST_F(BasicStringFindLastOfTest, FindLastOfCString) {
    string s("Hello World Hello");
    EXPECT_EQ(s.find_last_of("le"), 15u);
}

TEST_F(BasicStringFindFirstNotOfTest, FindFirstNotOfString) {
    string s("aaabc");
    EXPECT_EQ(s.find_first_not_of(string("a")), 3u);
}

TEST_F(BasicStringFindFirstNotOfTest, FindFirstNotOfChar) {
    string s("aaaab");
    EXPECT_EQ(s.find_first_not_of('a'), 4u);
}

TEST_F(BasicStringFindFirstNotOfTest, FindFirstNotOfCString) {
    string s("aaabc");
    EXPECT_EQ(s.find_first_not_of("a"), 3u);
}

TEST_F(BasicStringFindLastNotOfTest, FindLastNotOfString) {
    string s("aaabcaa");
    EXPECT_EQ(s.find_last_not_of(string("a")), 4u);
}

TEST_F(BasicStringFindLastNotOfTest, FindLastNotOfChar) {
    string s("baaaa");
    EXPECT_EQ(s.find_last_not_of('a'), 0u);
}

TEST_F(BasicStringFindLastNotOfTest, FindLastNotOfCString) {
    string s("aaabcaa");
    EXPECT_EQ(s.find_last_not_of("a"), 4u);
}

TEST_F(BasicStringCompareTest, CompareString) {
    string s1("abc");
    string s2("abc");
    EXPECT_EQ(s1.compare(s2), 0);
    string s3("abd");
    EXPECT_LT(s1.compare(s3), 0);
    EXPECT_GT(s3.compare(s1), 0);
}

TEST_F(BasicStringCompareTest, CompareSubstr) {
    string s1("Hello World");
    string s2("World");
    EXPECT_EQ(s1.compare(6, 5, s2), 0);
}

TEST_F(BasicStringCompareTest, CompareSubstrWithSubstr) {
    string s1("Hello World");
    string s2("Hello World");
    EXPECT_EQ(s1.compare(0, 5, s2, 0, 5), 0);
}

TEST_F(BasicStringCompareTest, CompareCString) {
    string s("Hello");
    EXPECT_EQ(s.compare("Hello"), 0);
    EXPECT_LT(s.compare("Hellp"), 0);
}

TEST_F(BasicStringCompareTest, CompareSubstrCString) {
    string s("Hello World");
    EXPECT_EQ(s.compare(6, 5, "World"), 0);
}

TEST_F(BasicStringCompareTest, CompareSubstrCStringCount) {
    string s("Hello");
    EXPECT_EQ(s.compare(0, 3, "HelXXX", 3), 0);
}

TEST_F(BasicStringCompareTest, CompareStringView) {
    string s("Hello");
    EXPECT_EQ(s.compare(string_view("Hello")), 0);
    EXPECT_LT(s.compare(string_view("Hellp")), 0);
}

TEST_F(BasicStringCompareTest, CompareIgnoreCase) {
    string s("Hello");
    EXPECT_EQ(s.compare_ignore_case(string("hello")), 0);
    EXPECT_EQ(s.compare_ignore_case(string("HELLO")), 0);
}

TEST_F(BasicStringCompareTest, CompareIgnoreCaseCString) {
    string s("Hello");
    EXPECT_EQ(s.compare_ignore_case("hello"), 0);
}

TEST_F(BasicStringCompareTest, CompareIgnoreCaseView) {
    string s("Hello");
    EXPECT_EQ(s.compare_ignore_case(string_view("HELLO")), 0);
}

TEST_F(BasicStringStartsEndsWithTest, StartsWithString) {
    string s("Hello World");
    EXPECT_TRUE(s.starts_with(string("Hello")));
    EXPECT_FALSE(s.starts_with(string("World")));
}

TEST_F(BasicStringStartsEndsWithTest, StartsWithChar) {
    string s("Hello World");
    EXPECT_TRUE(s.starts_with('H'));
    EXPECT_FALSE(s.starts_with('W'));
}

TEST_F(BasicStringStartsEndsWithTest, StartsWithCString) {
    string s("Hello World");
    EXPECT_TRUE(s.starts_with("Hello"));
    EXPECT_FALSE(s.starts_with("World"));
}

TEST_F(BasicStringStartsEndsWithTest, StartsWithView) {
    string s("Hello World");
    EXPECT_TRUE(s.starts_with(string_view("Hello")));
    EXPECT_FALSE(s.starts_with(string_view("World")));
}

TEST_F(BasicStringStartsEndsWithTest, EndsWithString) {
    string s("Hello World");
    EXPECT_TRUE(s.ends_with(string("World")));
    EXPECT_FALSE(s.ends_with(string("Hello")));
}

TEST_F(BasicStringStartsEndsWithTest, EndsWithChar) {
    string s("Hello World");
    EXPECT_TRUE(s.ends_with('d'));
    EXPECT_FALSE(s.ends_with('o'));
}

TEST_F(BasicStringStartsEndsWithTest, EndsWithCString) {
    string s("Hello World");
    EXPECT_TRUE(s.ends_with("World"));
    EXPECT_FALSE(s.ends_with("Hello"));
}

TEST_F(BasicStringStartsEndsWithTest, EndsWithView) {
    string s("Hello World");
    EXPECT_TRUE(s.ends_with(string_view("World")));
    EXPECT_FALSE(s.ends_with(string_view("Hello")));
}

TEST_F(BasicStringContainsTest, ContainsString) {
    string s("Hello World");
    EXPECT_TRUE(s.contains(string("Hello")));
    EXPECT_TRUE(s.contains(string("World")));
    EXPECT_FALSE(s.contains(string("xyz")));
}

TEST_F(BasicStringContainsTest, ContainsChar) {
    string s("Hello World");
    EXPECT_TRUE(s.contains('H'));
    EXPECT_TRUE(s.contains('d'));
    EXPECT_FALSE(s.contains('z'));
}

TEST_F(BasicStringContainsTest, ContainsCString) {
    string s("Hello World");
    EXPECT_TRUE(s.contains("World"));
    EXPECT_FALSE(s.contains("xyz"));
}

TEST_F(BasicStringContainsTest, ContainsView) {
    string s("Hello World");
    EXPECT_TRUE(s.contains(string_view("lo Wo")));
    EXPECT_FALSE(s.contains(string_view("xyz")));
}

TEST_F(BasicStringTrimTest, TrimLeft) {
    string s("  Hello World");
    s.trim_left();
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringTrimTest, TrimRight) {
    string s("Hello World  ");
    s.trim_right();
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringTrimTest, Trim) {
    string s("  Hello World  ");
    s.trim();
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringTrimTest, TrimAllSpaces) {
    string s("   ");
    s.trim();
    EXPECT_TRUE(s.empty());
}

TEST_F(BasicStringTrimTest, TrimIf) {
    string s("xxHello Worldxx");
    s.trim_if([](char c) { return c == 'x'; });
    EXPECT_EQ(s, "Hello World");
}

TEST_F(BasicStringOperatorsTest, OperatorEqualsString) {
    string s1("Hello");
    string s2("Hello");
    string s3("World");
    EXPECT_TRUE(s1 == s2);
    EXPECT_FALSE(s1 == s3);
}

TEST_F(BasicStringOperatorsTest, OperatorEqualsCString) {
    string s("Hello");
    EXPECT_TRUE(s == "Hello");
    EXPECT_FALSE(s == "World");
    EXPECT_TRUE("Hello" == s);
    EXPECT_FALSE("World" == s);
}

TEST_F(BasicStringOperatorsTest, OperatorEqualsView) {
    string s("Hello");
    EXPECT_TRUE(s == string_view("Hello"));
    EXPECT_FALSE(s == string_view("World"));
    EXPECT_TRUE(string_view("Hello") == s);
    EXPECT_FALSE(string_view("World") == s);
}

TEST_F(BasicStringOperatorsTest, OperatorNotEquals) {
    string s("Hello");
    EXPECT_TRUE(s != "World");
    EXPECT_FALSE(s != "Hello");
    EXPECT_TRUE("World" != s);
    EXPECT_FALSE("Hello" != s);
}

TEST_F(BasicStringOperatorsTest, OperatorLess) {
    string s1("abc");
    string s2("abd");
    EXPECT_TRUE(s1 < s2);
    EXPECT_FALSE(s2 < s1);
    EXPECT_TRUE(s1 < "abd");
    EXPECT_FALSE(s2 < "abc");
}

TEST_F(BasicStringOperatorsTest, OperatorGreater) {
    string s1("abd");
    string s2("abc");
    EXPECT_TRUE(s1 > s2);
    EXPECT_FALSE(s2 > s1);
}

TEST_F(BasicStringOperatorsTest, OperatorLessEqual) {
    string s1("abc");
    string s2("abc");
    EXPECT_TRUE(s1 <= s2);
    string s3("abd");
    EXPECT_TRUE(s1 <= s3);
    EXPECT_FALSE(s3 <= s1);
}

TEST_F(BasicStringOperatorsTest, OperatorGreaterEqual) {
    string s1("abd");
    string s2("abc");
    EXPECT_TRUE(s1 >= s2);
    string s3("abd");
    EXPECT_TRUE(s1 >= s3);
    EXPECT_FALSE(s2 >= s1);
}

TEST_F(BasicStringOperatorsTest, OperatorPlus) {
    string s1("Hello");
    string s2(" World");
    string result = s1 + s2;
    EXPECT_EQ(result, "Hello World");
}

TEST_F(BasicStringOperatorsTest, OperatorPlusCString) {
    string s(" World");
    string result = "Hello" + s;
    EXPECT_EQ(result, "Hello World");
    string result2 = s + "Hello";
    EXPECT_EQ(result2, " WorldHello");
}

TEST_F(BasicStringOperatorsTest, OperatorPlusChar) {
    string s("ello");
    string result = 'H' + s;
    EXPECT_EQ(result, "Hello");
    string result2 = s + '!';
    EXPECT_EQ(result2, "ello!");
}

TEST_F(BasicStringOperatorsTest, OperatorPlusMove) {
    string s1("Hello");
    string s2(" World");
    string result = move(s1) + s2;
    EXPECT_EQ(result, "Hello World");
}

TEST_F(BasicStringOtherTest, Substr) {
    string s("Hello World");
    EXPECT_EQ(s.substr(0, 5), "Hello");
    EXPECT_EQ(s.substr(6), "World");
}

TEST_F(BasicStringOtherTest, Head) {
    string s("Hello World");
    EXPECT_EQ(s.head(5), "Hello");
}

TEST_F(BasicStringOtherTest, Tail) {
    string s("Hello World");
    EXPECT_EQ(s.tail(6), "World");
}

TEST_F(BasicStringOtherTest, View) {
    string s("Hello World");
    string_view v = s.view();
    EXPECT_EQ(v, "Hello World");
    string_view v2 = s.view(6, 5);
    EXPECT_EQ(v2, "World");
}

TEST_F(BasicStringOtherTest, Copy) {
    string s("Hello World");
    char buf[20] = {};
    size_t n = s.copy(buf, 5);
    EXPECT_EQ(n, 5u);
    EXPECT_EQ(string(buf, 5), "Hello");
}

TEST_F(BasicStringOtherTest, CopyWithPosition) {
    string s("Hello World");
    char buf[20] = {};
    size_t n = s.copy(buf, 5, 6);
    EXPECT_EQ(n, 5u);
    EXPECT_EQ(string(buf, 5), "World");
}

TEST_F(BasicStringOtherTest, Count) {
    string s("Hello World Hello");
    EXPECT_EQ(s.count('l'), 5u);
    EXPECT_EQ(s.count('o'), 3u);
    EXPECT_EQ(s.count('z'), 0u);
}

TEST_F(BasicStringOtherTest, CountWithOffset) {
    string s("Hello World Hello");
    EXPECT_EQ(s.count('l', 3), 4u);
}

TEST_F(BasicStringOtherTest, Swap) {
    string s1("Hello");
    string s2("World");
    s1.swap(s2);
    EXPECT_EQ(s1, "World");
    EXPECT_EQ(s2, "Hello");
}

TEST_F(BasicStringOtherTest, Lowercase) {
    string s("Hello WORLD");
    s.lowercase();
    EXPECT_EQ(s, "hello world");
}

TEST_F(BasicStringOtherTest, Uppercase) {
    string s("Hello world");
    s.uppercase();
    EXPECT_EQ(s, "HELLO WORLD");
}

TEST_F(BasicStringOtherTest, EqualTo) {
    string s1("Hello");
    string s2("Hello");
    EXPECT_TRUE(s1.equal_to(s2));
    EXPECT_TRUE(s1.equal_to("Hello"));
    EXPECT_TRUE(s1.equal_to(string_view("Hello")));
    EXPECT_FALSE(s1.equal_to("World"));
}

TEST_F(BasicStringOtherTest, Hash) {
    string s1("Hello");
    string s2("Hello");
    string s3("World");
    EXPECT_EQ(s1.to_hash(), s2.to_hash());
    EXPECT_NE(s1.to_hash(), s3.to_hash());
}

TEST_F(BasicStringOtherTest, Repeat) {
    string s("Hi");
    string result = s.repeat(3);
    EXPECT_EQ(result, "HiHiHi");
}

class BasicStringSplitTest : public ::testing::Test {
protected:
    void SetUp() override {}
};

TEST_F(BasicStringSplitTest, SplitBasicFunctionality) {
    string str("hello,world,test");
    auto result = str.split(",");

    ASSERT_EQ(result.size(), 3);
    EXPECT_EQ(result[0], "hello");
    EXPECT_EQ(result[1], "world");
    EXPECT_EQ(result[2], "test");
}

TEST_F(BasicStringSplitTest, SplitMultipleDelimiters) {
    string str("apple,banana;orange:grape");
    auto result = str.split(",;:");

    ASSERT_EQ(result.size(), 4);
    EXPECT_EQ(result[0], "apple");
    EXPECT_EQ(result[1], "banana");
    EXPECT_EQ(result[2], "orange");
    EXPECT_EQ(result[3], "grape");
}

TEST_F(BasicStringSplitTest, SplitEmptyString) {
    string str("");

    auto result1 = str.split(",");
    EXPECT_TRUE(result1.empty());

    auto result2 = str.split(",", false);
    ASSERT_EQ(result2.size(), 1);
    EXPECT_TRUE(result2[0].empty());
}

TEST_F(BasicStringSplitTest, SplitEmptyDelimiter) {
    string str("hello");
    auto result = str.split("");

    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0], "hello");
}

TEST_F(BasicStringSplitTest, SplitOnlyDelimiters) {
    string str(",,,");

    auto result1 = str.split(",");
    EXPECT_TRUE(result1.empty());

    auto result2 = str.split(",", false);
    ASSERT_EQ(result2.size(), 4);
    for (const auto& token: result2) {
        EXPECT_TRUE(token.empty());
    }
}

TEST_F(BasicStringSplitTest, SplitStartingWithDelimiter) {
    string str(",hello,world");

    auto result1 = str.split(",");
    ASSERT_EQ(result1.size(), 2);
    EXPECT_EQ(result1[0], "hello");
    EXPECT_EQ(result1[1], "world");

    auto result2 = str.split(",", false);
    ASSERT_EQ(result2.size(), 3);
    EXPECT_TRUE(result2[0].empty());
    EXPECT_EQ(result2[1], "hello");
    EXPECT_EQ(result2[2], "world");
}

TEST_F(BasicStringSplitTest, SplitEndingWithDelimiter) {
    string str("hello,world,");

    auto result1 = str.split(",");
    ASSERT_EQ(result1.size(), 2);
    EXPECT_EQ(result1[0], "hello");
    EXPECT_EQ(result1[1], "world");

    auto result2 = str.split(",", false);
    ASSERT_EQ(result2.size(), 3);
    EXPECT_EQ(result2[0], "hello");
    EXPECT_EQ(result2[1], "world");
    EXPECT_TRUE(result2[2].empty());
}

TEST_F(BasicStringSplitTest, SplitConsecutiveDelimiters) {
    string str("hello,,world");

    auto result1 = str.split(",");
    ASSERT_EQ(result1.size(), 2);
    EXPECT_EQ(result1[0], "hello");
    EXPECT_EQ(result1[1], "world");

    auto result2 = str.split(",", false);
    ASSERT_EQ(result2.size(), 3);
    EXPECT_EQ(result2[0], "hello");
    EXPECT_TRUE(result2[1].empty());
    EXPECT_EQ(result2[2], "world");
}

TEST_F(BasicStringSplitTest, SplitNoDelimiterFound) {
    string str("hello");
    auto result = str.split(",");

    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0], "hello");
}

TEST_F(BasicStringSplitTest, SplitSingleCharacter) {
    string str1("a");
    auto result1 = str1.split(",");
    ASSERT_EQ(result1.size(), 1);
    EXPECT_EQ(result1[0], "a");

    string str2(",");

    auto result2 = str2.split(",");
    EXPECT_TRUE(result2.empty());

    auto result3 = str2.split(",", false);
    ASSERT_EQ(result3.size(), 2);
    EXPECT_TRUE(result3[0].empty());
    EXPECT_TRUE(result3[1].empty());
}

TEST_F(BasicStringSplitTest, SplitWithUnicode) {
    string str("你好,世界,测试");
    auto result = str.split(",");

    ASSERT_EQ(result.size(), 3);
    EXPECT_EQ(result[0], "你好");
    EXPECT_EQ(result[1], "世界");
    EXPECT_EQ(result[2], "测试");
}

TEST_F(BasicStringSplitTest, SplitLargeData) {
    string base = "token";
    string large_str;
    const int count = 10000;

    for (int i = 0; i < count; ++i) {
        if (i != 0) {
            large_str += ",";
        }
        large_str += base + to_string(i);
    }

    string str(large_str.data());
    auto result = str.split(",");

    ASSERT_EQ(result.size(), count);
    for (int i = 0; i < count; ++i) {
        EXPECT_EQ(result[i], base + to_string(i));
    }
}

class BasicStringJoinTest : public ::testing::Test {
protected:
    void SetUp() override {}
};

TEST_F(BasicStringJoinTest, JoinBasicFunctionality) {
    vector<string> vec = {"hello", "world", "test"};
    auto result = string::join(vec, ",");

    EXPECT_EQ(result, "hello,world,test");
}

TEST_F(BasicStringJoinTest, JoinEmptyVector) {
    vector<string> vec;
    auto result = string::join(vec, ",");

    EXPECT_TRUE(result.empty());
}

TEST_F(BasicStringJoinTest, JoinSingleElement) {
    vector<string> vec = {"hello"};
    auto result = string::join(vec, ",");

    EXPECT_EQ(result, "hello");
}

TEST_F(BasicStringJoinTest, JoinEmptyDelimiter) {
    vector<string> vec = {"a", "b", "c"};
    auto result = string::join(vec, "");

    EXPECT_EQ(result, "abc");
}

TEST_F(BasicStringJoinTest, JoinWithEmptyElements) {
    vector<string> vec = {"hello", "", "world"};
    auto result = string::join(vec, ",");

    EXPECT_EQ(result, "hello,,world");
}

TEST_F(BasicStringJoinTest, JoinAllEmptyElements) {
    vector<string> vec = {"", "", ""};
    auto result = string::join(vec, ",");

    EXPECT_EQ(result, ",,");
}

TEST_F(BasicStringJoinTest, JoinLongDelimiter) {
    vector<string> vec = {"hello", "world"};
    auto result = string::join(vec, " | ");

    EXPECT_EQ(result, "hello | world");
}

class BasicStringJoinViewTest : public ::testing::Test {
protected:
    void SetUp() override {}
};

TEST_F(BasicStringJoinViewTest, JoinViewBasicFunctionality) {
    vector<typename string::view_type> vec = {"hello", "world", "test"};
    auto result = string::join(vec, ",");

    EXPECT_EQ(result, "hello,world,test");
}

TEST_F(BasicStringJoinViewTest, JoinViewEmptyVector) {
    vector<typename string::view_type> vec;
    auto result = string::join(vec, ",");

    EXPECT_TRUE(result.empty());
}

TEST_F(BasicStringJoinViewTest, JoinViewSingleElement) {
    vector<typename string::view_type> vec = {"hello"};
    auto result = string::join(vec, ",");

    EXPECT_EQ(result, "hello");
}

TEST_F(BasicStringJoinViewTest, JoinViewEmptyDelimiter) {
    vector<typename string::view_type> vec = {"a", "b", "c"};
    auto result = string::join(vec, "");

    EXPECT_EQ(result, "abc");
}

class BasicStringSplitJoinTest : public ::testing::Test {};

TEST_F(BasicStringSplitJoinTest, SplitJoinRoundTrip) {
    string original("hello,world,test");
    auto split_result = original.split(",");
    auto joined = string::join(split_result, ",");

    EXPECT_EQ(original, joined);
}

TEST_F(BasicStringSplitJoinTest, SplitJoinRoundTripWithEmpty) {
    string original(",hello,,world,");
    auto split_result = original.split(",", false);
    auto joined = string::join(split_result, ",");

    EXPECT_EQ(original, joined);
}

TEST_F(BasicStringSplitJoinTest, MultipleSplitJoin) {
    string original("a|b|c|d|e");

    auto split1 = original.split("|");
    auto joined1 = string::join(split1, "|");
    EXPECT_EQ(original, joined1);

    auto split2 = joined1.split("|");
    auto joined2 = string::join(split2, "|");
    EXPECT_EQ(original, joined2);
}

TEST_F(BasicStringSplitJoinTest, LargeDataSplitJoin) {
    string base = "token";
    string large_str;
    const int count = 1000;

    for (int i = 0; i < count; ++i) {
        if (i != 0) {
            large_str += ",";
        }
        large_str += base + to_string(i);
    }

    string original(large_str.data());
    auto split_result = original.split(",");
    auto joined = string::join(split_result, ",");

    EXPECT_EQ(original, joined);
}
