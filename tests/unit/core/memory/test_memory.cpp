#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/memory/memory.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    void reference_move(char* dest, const char* src, const size_t count) {
        if (dest < src) {
            for (size_t i = 0; i < count; ++i) {
                dest[i] = src[i];
            }
        } else if (dest > src) {
            for (size_t i = count; i > 0; --i) {
                dest[i - 1] = src[i - 1];
            }
        }
    }

    const size_t move_counts[] = {0,    1,    2,    3,    7,    8,    9,    15,   16,   17,   23,   31,
                                  32,   33,   47,   63,   64,   65,   127,  128,  129,  255,  256,  257,
                                  1023, 1024, 1025, 2047, 2048, 2049, 4095, 4096, 4097, 8192, 12345};

} // namespace


TEST(MemoryCopy, Basic) {
    char src[] = "hello";
    char dest[10] = {};
    EXPECT_EQ(memory_copy(dest, src, 5), dest);
    EXPECT_EQ(memory_compare(dest, src, 5), 0);
}

TEST(MemoryCopy, Nullptr) {
    char buf[10];
    EXPECT_EQ(memory_copy(nullptr, buf, 10), nullptr);
    EXPECT_EQ(memory_copy(buf, nullptr, 10), nullptr);
}

TEST(MemoryCopy, ZeroCount) {
    char dest = 'A', src = 'B';
    EXPECT_EQ(memory_copy(&dest, &src, 0), &dest);
    EXPECT_EQ(dest, 'A');
}

TEST(MemoryCopy, Template) {
    int src = 42, dest = 0;
    EXPECT_EQ(memory_copy(&dest, &src), &dest);
    EXPECT_EQ(dest, 42);
}

TEST(MemoryCopyOffset, Basic) {
    char src[] = "world", dest[10];
    void* end = memory_copy_offset(dest, src, 5);
    EXPECT_EQ(end, dest + 5);
    EXPECT_EQ(memory_compare(dest, src, 5), 0);
}

TEST(MemoryCopyOffset, Nullptr) {
    char buf[10];
    EXPECT_EQ(memory_copy_offset(nullptr, buf, 5), nullptr);
    EXPECT_EQ(memory_copy_offset(buf, nullptr, 5), nullptr);
}

TEST(MemoryCopyUntil, Found) {
    const char src[] = "abcXdef";
    char dest[10];
    void* pos = memory_copy_until(dest, src, 'X', 7);
    EXPECT_EQ(pos, dest + 4);
    EXPECT_EQ(dest[3], 'X');
}

TEST(MemoryCopyUntil, NotFound) {
    const char src[] = "abcdef";
    char dest[10];
    void* pos = memory_copy_until(dest, src, 'z', 6);
    EXPECT_EQ(pos, nullptr);
}

TEST(MemoryCopyUntil, Nullptr) {
    char buf[10];
    EXPECT_EQ(memory_copy_until(nullptr, buf, 'a', 1), nullptr);
    EXPECT_EQ(memory_copy_until(buf, nullptr, 'a', 1), nullptr);
}

TEST(MemoryCompare, Equal) {
    char a[] = "test", b[] = "test";
    EXPECT_EQ(memory_compare(a, b, 4), 0);
}

TEST(MemoryCompare, Less) {
    char a = 0, b = 1;
    EXPECT_LT(memory_compare(&a, &b, 1), 0);
}

TEST(MemoryCompare, Greater) {
    char a = 2, b = 1;
    EXPECT_GT(memory_compare(&a, &b, 1), 0);
}

TEST(MemoryCompare, BothNull) { EXPECT_EQ(memory_compare(nullptr, nullptr, 1), 0); }

TEST(MemoryCompare, LeftNull) {
    char x = 0;
    EXPECT_LT(memory_compare(nullptr, &x, 1), 0);
}

TEST(MemoryCompare, RightNull) {
    char x = 0;
    EXPECT_GT(memory_compare(&x, nullptr, 1), 0);
}

TEST(MemoryCompare, Template) {
    int a = 100, b = 200;
    EXPECT_LT(memory_compare(a, b), 0);
}

TEST(MemoryMove, NoOverlap) {
    char src[] = "move", dest[10] = {};
    EXPECT_EQ(memory_move(dest, src, 4), dest);
    EXPECT_STREQ(dest, "move");
}

TEST(MemoryMove, OverlapDestBeforeSrc) {
    char buf[] = "abcdef";
    memory_move(buf, buf + 2, 4);
    EXPECT_EQ(memory_compare(buf, "cdefef", 6), 0);
}

TEST(MemoryMove, OverlapDestAfterSrc) {
    char buf[] = "abcdef";
    memory_move(buf + 2, buf, 4);
    EXPECT_EQ(memory_compare(buf, "ababcd", 6), 0);
}

TEST(MemoryMove, Nullptr) {
    char buf[10];
    EXPECT_EQ(memory_move(nullptr, buf, 4), nullptr);
    EXPECT_EQ(memory_move(buf, nullptr, 4), nullptr);
}

TEST(MemoryMove, LargeOverlapDestBeforeSrc) {
    constexpr size_t n = 100000;
    vector<int> buf(n);
    for (size_t i = 0; i < n; ++i) {
        buf[i] = static_cast<int>(i);
    }

    memory_move(buf.data(), buf.data() + 1, (n - 1) * sizeof(int));

    for (size_t i = 0; i + 1 < n; ++i) {
        if (buf[i] != static_cast<int>(i + 1)) {
            ADD_FAILURE() << "mismatch at " << i;
            break;
        }
    }
}

TEST(MemoryMove, LargeOverlapDestBeforeSrcUnaligned) {
    constexpr size_t n = 65536;
    vector<char> storage(n + 64);
    char* const buf = storage.data() + 1;
    for (size_t i = 0; i < n; ++i) {
        buf[i] = static_cast<char>(i & 0x7F);
    }

    memory_move(buf, buf + 7, n - 7);

    for (size_t i = 0; i + 7 < n; ++i) {
        if (buf[i] != static_cast<char>((i + 7) & 0x7F)) {
            ADD_FAILURE() << "mismatch at " << i;
            break;
        }
    }
}

TEST(MemoryMove, LargeOverlapDestAfterSrc) {
    constexpr size_t n = 100000;
    vector<int> buf(n);
    for (size_t i = 0; i < n; ++i) {
        buf[i] = static_cast<int>(i);
    }

    memory_move(buf.data() + 1, buf.data(), (n - 1) * sizeof(int));

    for (size_t i = 1; i < n; ++i) {
        if (buf[i] != static_cast<int>(i - 1)) {
            ADD_FAILURE() << "mismatch at " << i;
            break;
        }
    }
}

TEST(MemoryMove, LargeDisjointBothDirections) {
    constexpr size_t n = 40000;
    vector<char> work(3 * n);
    vector<char> expect(3 * n);

    for (size_t i = 0; i < work.size(); ++i) {
        work[i] = static_cast<char>(static_cast<unsigned>(i * 2654435761U) >> 11);
    }

    expect = work;
    memory_copy(expect.data() + n, expect.data(), n);
    memory_move(work.data() + n, work.data(), n);
    EXPECT_EQ(memory_compare(work.data(), expect.data(), work.size()), 0);

    expect = work;
    memory_copy(expect.data(), expect.data() + 2 * n, n);
    memory_move(work.data(), work.data() + 2 * n, n);
    EXPECT_EQ(memory_compare(work.data(), expect.data(), work.size()), 0);
}

TEST(MemoryMove, OverlapSweepMatchesReference) {
    constexpr size_t kSpan = 16384;
    constexpr size_t kGuard = 64;
    vector<char> work(kSpan + 2 * kGuard);
    vector<char> expect(work.size());

    for (size_t i = 0; i < work.size(); ++i) {
        work[i] = static_cast<char>(static_cast<unsigned>(i * 2654435761U) >> 13);
    }

    for (size_t pad = 0; pad < 32; ++pad) {
        for (size_t delta = 1; delta <= 33; ++delta) {
            for (const size_t count: move_counts) {
                if (count == 0) {
                    continue;
                }

                for (int backward = 0; backward < 2; ++backward) {
                    const size_t base = kGuard + pad;
                    const size_t dest_off = backward != 0 ? base + kGuard : base;
                    const size_t src_off = backward != 0 ? base : base + delta;

                    const size_t lo = dest_off < src_off ? dest_off : src_off;
                    const size_t hi = (dest_off > src_off ? dest_off : src_off) + count;

                    memory_copy(expect.data() + lo, work.data() + lo, hi - lo);
                    reference_move(expect.data() + dest_off, expect.data() + src_off, count);
                    memory_move(work.data() + dest_off, work.data() + src_off, count);

                    if (memory_compare(work.data() + lo, expect.data() + lo, hi - lo) != 0) {
                        for (size_t i = lo; i < hi; ++i) {
                            if (work[i] != expect[i]) {
                                ADD_FAILURE() << "pad=" << pad << " delta=" << delta << " count=" << count
                                              << " backward=" << backward << " mismatch at " << i;
                                break;
                            }
                        }
                        return;
                    }
                }
            }
        }
    }
}

TEST(MemorySet, Basic) {
    char buf[5];
    EXPECT_EQ(memory_set(buf, 'X', 5), buf);
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(buf[i], 'X');
    }
}

TEST(MemorySet, Nullptr) { EXPECT_EQ(memory_set(nullptr, 'X', 5), nullptr); }

TEST(MemoryZero, VoidSize) {
    int x = 0x12345678;
    memory_zero(&x, sizeof(x));
    EXPECT_EQ(x, 0);
}

TEST(MemoryZero, Nullptr) { memory_zero(nullptr, 10); }

TEST(MemoryZero, Template) {
    double d = 3.14;
    memory_zero(&d);
    EXPECT_EQ(d, 0.0);
}

TEST(MemoryFind, Found) {
    char buf[] = "find_me";
    const void* p = memory_find(buf, '_', 7);
    EXPECT_EQ(static_cast<const char*>(p), buf + 4);
}

TEST(MemoryFind, NotFound) {
    char buf[] = "hello";
    EXPECT_EQ(memory_find(buf, 'z', 5), nullptr);
}

TEST(MemoryFind, Nullptr) { EXPECT_EQ(memory_find(nullptr, 'a', 1), nullptr); }

TEST(MemoryFindPattern, Found) {
    const char data[] = "abracadabra";
    const char pat[] = "cad";
    const void* r = memory_find_pattern(data, 11, pat, 3);
    EXPECT_EQ(static_cast<const char*>(r), data + 4);
}

TEST(MemoryFindPattern, NotFound) {
    const char data[] = "hello";
    EXPECT_EQ(memory_find_pattern(data, 5, "z", 1), nullptr);
}

TEST(MemoryFindPattern, PatternTooLong) {
    const char data[] = "abc";
    EXPECT_EQ(memory_find_pattern(data, 3, "abcd", 4), nullptr);
}

TEST(MemoryFindPattern, Nullptr) {
    EXPECT_EQ(memory_find_pattern(nullptr, 1, "a", 1), nullptr);
    EXPECT_EQ(memory_find_pattern("a", 1, nullptr, 1), nullptr);
}

TEST(MemoryCast, IntToFloat) {
    int x = 0x3f800000;
    float f = memory_cast<float>(x);
    EXPECT_FLOAT_EQ(f, 1.0f);
}

TEST(MemoryCast, FloatToInt) {
    float f = 1.0f;
    int x = memory_cast<int>(f);
    EXPECT_EQ(x, 0x3f800000);
}

TEST(ToLowercase, Uppercase) {
    EXPECT_EQ(to_lowercase('A'), 'a');
    EXPECT_EQ(to_lowercase('Z'), 'z');
}

TEST(ToLowercase, AlreadyLower) {
    EXPECT_EQ(to_lowercase('a'), 'a');
    EXPECT_EQ(to_lowercase('z'), 'z');
}

TEST(ToLowercase, NonAlpha) {
    EXPECT_EQ(to_lowercase('1'), '1');
    EXPECT_EQ(to_lowercase('@'), '@');
}

TEST(ToUppercase, Lowercase) {
    EXPECT_EQ(to_uppercase('a'), 'A');
    EXPECT_EQ(to_uppercase('z'), 'Z');
}

TEST(ToUppercase, AlreadyUpper) {
    EXPECT_EQ(to_uppercase('A'), 'A');
    EXPECT_EQ(to_uppercase('Z'), 'Z');
}

TEST(ToUppercase, NonAlpha) {
    EXPECT_EQ(to_uppercase('3'), '3');
    EXPECT_EQ(to_uppercase('!'), '!');
}

TEST(StringCopy, Basic) {
    const char src[] = "hello";
    char dest[10] = {};
    EXPECT_EQ(string_copy(dest, src), dest);
    EXPECT_STREQ(dest, src);
}

TEST(StringCopy, Nullptr) {
    char buf[10];
    EXPECT_EQ(string_copy<char>(nullptr, buf), nullptr);
    EXPECT_EQ(string_copy<char>(buf, nullptr), nullptr);
}

TEST(StringCopy, WithCount) {
    const char src[] = "hello";
    char dest[10] = {};
    string_copy(dest, src, 3);
    EXPECT_EQ(memory_compare(dest, "hel", 3), 0);
    for (int i = 3; i < 10; ++i) {
        EXPECT_EQ(dest[i], '\0');
    }
}

TEST(StringCopy, CountGreaterThanSrc) {
    const char src[] = "hi";
    char dest[5] = {};
    string_copy(dest, src, 4);
    EXPECT_EQ(dest[0], 'h');
    EXPECT_EQ(dest[1], 'i');
    EXPECT_EQ(dest[2], '\0');
    EXPECT_EQ(dest[3], '\0');
}

TEST(StringCopyOffset, Basic) {
    const char src[] = "world";
    char dest[10];
    char* end = string_copy_offset(dest, src);
    EXPECT_EQ(end, dest + 4);
    EXPECT_STREQ(dest, "world");
}

TEST(StringCopyOffset, WithCount) {
    const char src[] = "abcdef";
    char dest[10];
    char* end = string_copy_offset(dest, src, 4);
    EXPECT_EQ(end, dest + 4);
}

TEST(StringCompare, Equal) { EXPECT_EQ(string_compare("abc", "abc"), 0); }

TEST(StringCompare, Greater) { EXPECT_GT(string_compare("b", "a"), 0); }

TEST(StringCompare, Less) { EXPECT_LT(string_compare("a", "b"), 0); }

TEST(StringCompare, Nullptrs) {
    EXPECT_EQ(string_compare<char>(nullptr, nullptr), 0);
    EXPECT_LT(string_compare<char>(nullptr, "a"), 0);
    EXPECT_GT(string_compare<char>("a", nullptr), 0);
}

TEST(StringCompare, WithCount) {
    EXPECT_EQ(string_compare("abc", "abd", 2), 0);
    EXPECT_LT(string_compare("abc", "abd", 3), 0);
}

TEST(StringCompareIgnoreCase, Equal) { EXPECT_EQ(string_compare_ignore_case("AbC", "aBc"), 0); }

TEST(StringCompareIgnoreCase, Greater) { EXPECT_GT(string_compare_ignore_case("b", "A"), 0); }

TEST(StringCompareIgnoreCase, WithCount) {
    EXPECT_EQ(string_compare_ignore_case("AbCd", "abce", 3), 0);
    EXPECT_EQ(string_compare_ignore_case("AbCd", "abce", 4), 0);
}

TEST(StringLength, Basic) { EXPECT_EQ(string_length("hello"), 5u); }

TEST(StringLength, Empty) { EXPECT_EQ(string_length(""), 0u); }

TEST(StringLength, Nullptr) { EXPECT_EQ(string_length<char>(nullptr), 0u); }

TEST(StringLength, WithMaxLen) {
    EXPECT_EQ(string_length("hello", 3), 3u);
    EXPECT_EQ(string_length("hello", 10), 5u);
}

TEST(StringFind, CharFound) {
    const char* p = string_find("hello", 'l');
    EXPECT_STREQ(p, "llo");
}

TEST(StringFind, CharNotFound) { EXPECT_EQ(string_find("hello", 'z'), nullptr); }

TEST(StringFind, NullTerminator) {
    const char* p = string_find("", 'a');
    EXPECT_EQ(p, nullptr);
}

TEST(StringFind, WithCount) {
    const char s[] = "hello";
    const char* p = string_find(s, 'l', 3);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p, s + 2);
}

TEST(StringFindLast, Found) {
    char s[] = "abca";
    const char* p = string_find_last(s, 'a');
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p, s + 3);
}

TEST(StringFindLast, NotFound) { EXPECT_EQ(string_find_last("abc", 'z'), nullptr); }

TEST(StringFindAny, Found) {
    char str[] = "abcdef";
    const char* accept = "xd";
    EXPECT_EQ(string_find_any(str, accept), str + 3);
}

TEST(StringFindAny, NotFound) {
    char str[] = "abc";
    EXPECT_EQ(string_find_any(str, "xyz"), nullptr);
}

TEST(StringFindAny, EmptyAccept) {
    char str[] = "abc";
    EXPECT_EQ(string_find_any(str, ""), nullptr);
}

TEST(StringFindPattern, Found) {
    const char* p = string_find_pattern("hello world", "wor");
    EXPECT_STREQ(p, "world");
}

TEST(StringFindPattern, NotFound) { EXPECT_EQ(string_find_pattern("hello", "z"), nullptr); }

TEST(StringFindPatternIgnoredCase, Found) {
    const char* p = string_find_pattern_ignored_case("Hello WORLD", "wor");
    EXPECT_STREQ(p, "WORLD");
}

TEST(StringFindPatternIgnoredCase, NotFound) { EXPECT_EQ(string_find_pattern_ignored_case("Hello", "xyz"), nullptr); }

TEST(StringSpanIn, Basic) {
    const char* str = "abc123";
    EXPECT_EQ(string_span_in(str, "cba"), 3u);
}

TEST(StringSpanIn, None) { EXPECT_EQ(string_span_in("123", "abc"), 0u); }

TEST(StringSpanNotIn, Basic) {
    const char* str = "123abc";
    EXPECT_EQ(string_span_not_in(str, "abc"), 3u);
}

TEST(StringSpanNotIn, All) { EXPECT_EQ(string_span_not_in("abc", "123"), 3u); }

TEST(StringSpanNotIn, EmptyReject) { EXPECT_EQ(string_span_not_in("abc", ""), 3u); }

TEST(StringSet, SetAll) {
    char str[] = "hello";
    string_set(str, 'X');
    EXPECT_STREQ(str, "XXXXX");
}

TEST(StringSet, SetCount) {
    char str[] = "hello";
    string_set(str, 'Y', 3);
    EXPECT_STREQ(str, "YYYlo");
}

TEST(StringSet, Nullptr) { EXPECT_EQ(string_set<char>(nullptr, 'X'), nullptr); }

TEST(StringReverse, Basic) {
    char str[] = "abcde";
    string_reverse(str);
    EXPECT_STREQ(str, "edcba");
}

TEST(StringReverse, Empty) {
    char str[] = "";
    string_reverse(str);
    EXPECT_STREQ(str, "");
}

TEST(StringConcatenate, Basic) {
    char dest[20] = "Hello ";
    string_concatenate(dest, "World");
    EXPECT_STREQ(dest, "Hello World");
}

TEST(StringConcatenate, WithCount) {
    char dest[20] = "AB";
    string_concatenate(dest, "CDEF", 2);
    EXPECT_STREQ(dest, "ABCD");
}

TEST(StringConcatenate, Nullptrs) {
    EXPECT_EQ(string_concatenate<char>(nullptr, "src"), nullptr);
    string dst = "dst";
    EXPECT_EQ(string_concatenate<char>(dst.data(), nullptr), nullptr);
}

TEST(MemoryConstantTimeEqual, MatchesContent) {
    const byte_t lhs[] = {0x01, 0x02, 0x03};
    const byte_t rhs[] = {0x01, 0x02, 0x03};
    const byte_t other[] = {0x01, 0x02, 0x04};
    EXPECT_TRUE(constant_time_equal(lhs, rhs, 3));
    EXPECT_FALSE(constant_time_equal(lhs, other, 3));
    EXPECT_TRUE(constant_time_equal(lhs, nullptr, 0));
    EXPECT_TRUE(constant_time_equal(nullptr, nullptr, 0));
}

TEST(MemoryConstantTimeEqual, DetectsEveryDifferingPosition) {
    byte_t lhs[32] = {};
    byte_t rhs[32] = {};
    EXPECT_TRUE(constant_time_equal(lhs, rhs, 32));
    for (size_t index = 0; index < 32; ++index) {
        rhs[index] = 0x5A;
        EXPECT_FALSE(constant_time_equal(lhs, rhs, 32)) << index;
        rhs[index] = 0;
    }
}

TEST(StringCopy, CountOverloadRejectsNullPointers) {
    char buf[8] = {};
    const char src[] = "abc";
    EXPECT_EQ(string_copy<char>(nullptr, src, 3), nullptr);
    EXPECT_EQ(string_copy<char>(buf, nullptr, 3), nullptr);
}

TEST(StringCopyOffset, NullptrsAndZeroPadding) {
    char buf[8] = {};
    const char src[] = "hi";
    EXPECT_EQ(string_copy_offset<char>(nullptr, src), nullptr);
    EXPECT_EQ(string_copy_offset<char>(buf, nullptr), nullptr);
    EXPECT_EQ(string_copy_offset<char>(nullptr, src, 4), nullptr);
    EXPECT_EQ(string_copy_offset<char>(buf, nullptr, 4), nullptr);
    char out[6] = {'X', 'X', 'X', 'X', 'X', 'X'};
    char* end = string_copy_offset(out, src, 4);
    EXPECT_EQ(end, out + 4);
    EXPECT_EQ(out[0], 'h');
    EXPECT_EQ(out[1], 'i');
    EXPECT_EQ(out[2], '\0');
    EXPECT_EQ(out[3], '\0');
}

TEST(StringCompareIgnoreCase, NullptrsAndOrdering) {
    EXPECT_EQ(string_compare_ignore_case<char>(nullptr, nullptr), 0);
    EXPECT_LT(string_compare_ignore_case<char>(nullptr, "a"), 0);
    EXPECT_GT(string_compare_ignore_case<char>("a", nullptr), 0);
    EXPECT_LT(string_compare_ignore_case("a", "B"), 0);
    EXPECT_GT(string_compare_ignore_case("B", "a"), 0);
    EXPECT_EQ(string_compare_ignore_case<char>(nullptr, nullptr, 5), 0);
    EXPECT_LT(string_compare_ignore_case<char>(nullptr, "abc", 5), 0);
    EXPECT_GT(string_compare_ignore_case<char>("abc", nullptr, 5), 0);
    EXPECT_EQ(string_compare_ignore_case("abc", "xyz", 0), 0);
    EXPECT_LT(string_compare_ignore_case("a", "B", 2), 0);
    EXPECT_GT(string_compare_ignore_case("B", "a", 2), 0);
    EXPECT_GT(string_compare_ignore_case("abc", "ab", 5), 0);
    EXPECT_LT(string_compare_ignore_case("ab", "abc", 5), 0);
}

TEST(StringFindLast, NullptrIsSafe) { EXPECT_EQ(string_find_last<char>(nullptr, 'a'), nullptr); }

TEST(StringFindPattern, NullptrInputsAreSafe) {
    EXPECT_EQ(string_find_pattern<char>(nullptr, "a"), nullptr);
    EXPECT_EQ(string_find_pattern<char>("a", nullptr), nullptr);
}

TEST(StringFindPatternIgnoredCase, NullptrsEmptyAndMatch) {
    EXPECT_EQ(string_find_pattern_ignored_case<char>(nullptr, "a"), nullptr);
    EXPECT_EQ(string_find_pattern_ignored_case<char>("a", nullptr), nullptr);
    const char text[] = "Hello World";
    EXPECT_EQ(string_find_pattern_ignored_case(text, ""), text);
    const char* found = string_find_pattern_ignored_case(text, "WORLD");
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found, text + 6);
    EXPECT_EQ(string_find_pattern_ignored_case(text, "absent"), nullptr);
}

TEST(StringSpanIn, NullAndFullConsumption) {
    EXPECT_EQ(string_span_in<char>(nullptr, "abc"), 0u);
    EXPECT_EQ(string_span_in<char>("", "abc"), 0u);
    EXPECT_EQ(string_span_in<char>("abc", nullptr), 0u);
    EXPECT_EQ(string_span_in("abcabc", "abc"), 6u);
    EXPECT_EQ(string_span_in("abz", "ab"), 2u);
}

TEST(StringSpanNotIn, NullAndEmptyInputs) {
    EXPECT_EQ(string_span_not_in<char>(nullptr, "abc"), 0u);
    EXPECT_EQ(string_span_not_in<char>("", "abc"), 0u);
    EXPECT_EQ(string_span_not_in<char>("abc", nullptr), 3u);
    EXPECT_EQ(string_span_not_in("abc", ""), 3u);
    EXPECT_EQ(string_span_not_in("abc123", "123"), 3u);
    EXPECT_EQ(string_span_not_in("123abc", "123"), 0u);
}

TEST(StringSet, CountZeroAndNullKeepInput) {
    char text[] = "abc";
    EXPECT_EQ(string_set(text, 'X', 0), text);
    EXPECT_EQ(text[0], 'a');
    EXPECT_EQ(string_set<char>(nullptr, 'X', 3), nullptr);
    char partial[] = "abcd";
    EXPECT_EQ(string_set(partial, 'Z', 2), partial);
    EXPECT_EQ(partial[0], 'Z');
    EXPECT_EQ(partial[1], 'Z');
    EXPECT_EQ(partial[2], 'c');
}

TEST(StringConcatenate, CountOverloadNullsAndZero) {
    char buf[16] = "abc";
    const char src[] = "def";
    EXPECT_EQ(string_concatenate<char>(nullptr, src, 2), nullptr);
    EXPECT_EQ(string_concatenate<char>(buf, nullptr, 2), nullptr);
    EXPECT_EQ(string_concatenate(buf, src, 0), buf);
    EXPECT_STREQ(buf, "abc");
    EXPECT_EQ(string_concatenate(buf, src, 2), buf);
    EXPECT_STREQ(buf, "abcde");
}

TEST(MemoryCopy, SizeBoundariesPreserveTrailingBytes) {
    const size_t counts[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 23, 31, 32, 33, 63, 64, 127, 128, 255, 256, 257};
    byte_t src[300];
    byte_t dest[300];
    for (size_t i = 0; i < 300; ++i) {
        src[i] = static_cast<byte_t>((i * 37 + 11) & 0xFF);
    }
    for (const size_t count: counts) {
        for (size_t i = 0; i < 300; ++i) {
            dest[i] = static_cast<byte_t>(0x5A);
        }
        EXPECT_EQ(memory_copy(dest, src, count), dest);
        for (size_t i = 0; i < count; ++i) {
            ASSERT_EQ(dest[i], src[i]) << "count=" << count << " index=" << i;
        }
        ASSERT_EQ(dest[count], static_cast<byte_t>(0x5A)) << "count=" << count;
    }
}

TEST(MemoryCopy, NullWithZeroAndSmallCount) {
    byte_t buf[16] = {};
    EXPECT_EQ(memory_copy(nullptr, buf, 0), nullptr);
    EXPECT_EQ(memory_copy(buf, nullptr, 0), nullptr);
    EXPECT_EQ(memory_copy(nullptr, nullptr, 0), nullptr);
    EXPECT_EQ(memory_copy(nullptr, buf, 15), nullptr);
    EXPECT_EQ(memory_copy(buf, nullptr, 15), nullptr);
}

TEST(MemoryCopyOffset, SizeBoundariesPreserveTrailingBytes) {
    const size_t counts[] = {0, 1, 2, 3, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 127, 128, 257};
    byte_t src[300];
    byte_t dest[300];
    for (size_t i = 0; i < 300; ++i) {
        src[i] = static_cast<byte_t>((i * 29 + 5) & 0xFF);
    }
    for (const size_t count: counts) {
        for (size_t i = 0; i < 300; ++i) {
            dest[i] = static_cast<byte_t>(0x5A);
        }
        EXPECT_EQ(memory_copy_offset(dest, src, count), dest + count);
        for (size_t i = 0; i < count; ++i) {
            ASSERT_EQ(dest[i], src[i]) << "count=" << count << " index=" << i;
        }
        ASSERT_EQ(dest[count], static_cast<byte_t>(0x5A)) << "count=" << count;
    }
    EXPECT_EQ(memory_copy_offset(nullptr, src, 0), nullptr);
    EXPECT_EQ(memory_copy_offset(dest, nullptr, 0), nullptr);
}

TEST(MemorySet, SizeBoundariesPreserveTrailingBytes) {
    const size_t counts[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 12, 15, 16, 17, 31, 32, 33, 63, 64, 127, 128, 255, 256, 257};
    byte_t dest[300];
    for (const size_t count: counts) {
        for (size_t i = 0; i < 300; ++i) {
            dest[i] = static_cast<byte_t>(0x5A);
        }
        EXPECT_EQ(memory_set(dest, static_cast<byte_t>(0xC3), count), dest);
        for (size_t i = 0; i < count; ++i) {
            ASSERT_EQ(dest[i], static_cast<byte_t>(0xC3)) << "count=" << count << " index=" << i;
        }
        ASSERT_EQ(dest[count], static_cast<byte_t>(0x5A)) << "count=" << count;
    }
    EXPECT_EQ(memory_set(nullptr, static_cast<byte_t>(0xC3), 0), nullptr);
    EXPECT_EQ(memory_set(nullptr, static_cast<byte_t>(0xC3), 15), nullptr);
}

TEST(MemoryZero, CountBoundariesPreserveTrailingBytes) {
    const size_t counts[] = {0, 1, 2, 3, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129};
    byte_t dest[200];
    for (const size_t count: counts) {
        for (size_t i = 0; i < 200; ++i) {
            dest[i] = static_cast<byte_t>(0x5A);
        }
        memory_zero(dest, count);
        for (size_t i = 0; i < count; ++i) {
            ASSERT_EQ(dest[i], static_cast<byte_t>(0)) << "count=" << count << " index=" << i;
        }
        ASSERT_EQ(dest[count], static_cast<byte_t>(0x5A)) << "count=" << count;
    }
    memory_zero(nullptr, 0);
    memory_zero(nullptr, 10);
}

TEST(MemoryCompare, SizeBoundaries) {
    const size_t counts[] = {0, 1, 2, 3, 4, 7, 8, 15, 16, 17, 23, 31, 32, 33, 63, 64, 65, 127, 128, 129};
    byte_t lhs[200];
    byte_t rhs[200];
    for (size_t i = 0; i < 200; ++i) {
        lhs[i] = static_cast<byte_t>((i * 13 + 7) & 0xFF);
        rhs[i] = lhs[i];
    }
    for (const size_t count: counts) {
        EXPECT_EQ(memory_compare(lhs, rhs, count), 0) << "count=" << count;
        if (count == 0) {
            continue;
        }
        const byte_t old_lhs = lhs[count - 1];
        const byte_t old_rhs = rhs[count - 1];
        lhs[count - 1] = static_cast<byte_t>(0x10);
        rhs[count - 1] = static_cast<byte_t>(0x20);
        EXPECT_LT(memory_compare(lhs, rhs, count), 0) << "count=" << count;
        lhs[count - 1] = static_cast<byte_t>(0x30);
        EXPECT_GT(memory_compare(lhs, rhs, count), 0) << "count=" << count;
        lhs[count - 1] = old_lhs;
        rhs[count - 1] = old_rhs;
    }
}

TEST(MemoryFind, SizeBoundaries) {
    const size_t counts[] = {0, 1, 2, 3, 4, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129, 255, 256, 257};
    byte_t buf[300];
    for (size_t i = 0; i < 300; ++i) {
        buf[i] = static_cast<byte_t>(0x11);
    }
    for (const size_t count: counts) {
        EXPECT_EQ(static_cast<const byte_t*>(memory_find(buf, static_cast<byte_t>(0xEE), count)), nullptr)
                << "count=" << count;
        if (count == 0) {
            continue;
        }
        buf[0] = static_cast<byte_t>(0x77);
        EXPECT_EQ(static_cast<const byte_t*>(memory_find(buf, static_cast<byte_t>(0x77), count)), buf)
                << "count=" << count;
        buf[0] = static_cast<byte_t>(0x11);
        buf[count - 1] = static_cast<byte_t>(0x77);
        EXPECT_EQ(static_cast<const byte_t*>(memory_find(buf, static_cast<byte_t>(0x77), count)), buf + count - 1)
                << "count=" << count;
        buf[count - 1] = static_cast<byte_t>(0x11);
        if (count > 2) {
            const size_t mid = count / 2;
            buf[mid] = static_cast<byte_t>(0x77);
            EXPECT_EQ(static_cast<const byte_t*>(memory_find(buf, static_cast<byte_t>(0x77), count)), buf + mid)
                    << "count=" << count;
            buf[mid] = static_cast<byte_t>(0x11);
        }
        buf[count] = static_cast<byte_t>(0x77);
        EXPECT_EQ(static_cast<const byte_t*>(memory_find(buf, static_cast<byte_t>(0x77), count)), nullptr)
                << "count=" << count;
        buf[count] = static_cast<byte_t>(0x11);
    }
}

TEST(MemoryFindPattern, RuntimeBoundaryMatches) {
    char data[] = "xxabracadabraxx";
    char pattern[] = "abra";
    const void* found = memory_find_pattern(data, 15, pattern, 4);
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(static_cast<const char*>(found), data + 2);
    EXPECT_EQ(memory_find_pattern(data, 15, pattern, 0), nullptr);
    EXPECT_EQ(memory_find_pattern(data, 0, pattern, 4), nullptr);
    EXPECT_EQ(memory_find_pattern(data, 15, pattern, 16), nullptr);
    EXPECT_EQ(memory_find_pattern(nullptr, 15, pattern, 4), nullptr);
    EXPECT_EQ(memory_find_pattern(data, 15, nullptr, 4), nullptr);
    char tail[] = "zzzaab";
    char tail_pattern[] = "aab";
    found = memory_find_pattern(tail, 6, tail_pattern, 3);
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(static_cast<const char*>(found), tail + 3);
    char exact[] = "abcd";
    found = memory_find_pattern(exact, 4, exact, 4);
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(static_cast<const char*>(found), exact);
    char miss[] = "aaaa";
    char miss_pattern[] = "aab";
    EXPECT_EQ(memory_find_pattern(miss, 4, miss_pattern, 3), nullptr);
    char long_data[64];
    for (size_t i = 0; i < 64; ++i) {
        long_data[i] = 'x';
    }
    char long_pattern[17];
    for (size_t i = 0; i < 17; ++i) {
        long_pattern[i] = 'y';
    }
    memory_set(long_data + 20, static_cast<byte_t>('y'), 17);
    found = memory_find_pattern(long_data, 64, long_pattern, 17);
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(static_cast<const char*>(found), long_data + 20);
}

TEST(MemoryCopyUntil, BoundaryPositions) {
    const byte_t src[] = {static_cast<byte_t>(0x10), static_cast<byte_t>(0x20), static_cast<byte_t>(0x30),
                          static_cast<byte_t>(0x40)};
    byte_t dest[8];
    for (size_t i = 0; i < 8; ++i) {
        dest[i] = static_cast<byte_t>(0x5A);
    }
    EXPECT_EQ(memory_copy_until(dest, src, static_cast<byte_t>(0x10), 4), dest + 1);
    EXPECT_EQ(dest[0], static_cast<byte_t>(0x10));
    EXPECT_EQ(dest[1], static_cast<byte_t>(0x5A));
    for (size_t i = 0; i < 8; ++i) {
        dest[i] = static_cast<byte_t>(0x5A);
    }
    EXPECT_EQ(memory_copy_until(dest, src, static_cast<byte_t>(0x40), 4), dest + 4);
    for (size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(dest[i], src[i]);
    }
    EXPECT_EQ(dest[4], static_cast<byte_t>(0x5A));
    for (size_t i = 0; i < 8; ++i) {
        dest[i] = static_cast<byte_t>(0x5A);
    }
    EXPECT_EQ(memory_copy_until(dest, src, static_cast<byte_t>(0x99), 4), nullptr);
    for (size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(dest[i], src[i]);
    }
    EXPECT_EQ(dest[4], static_cast<byte_t>(0x5A));
    for (size_t i = 0; i < 8; ++i) {
        dest[i] = static_cast<byte_t>(0x5A);
    }
    EXPECT_EQ(memory_copy_until(dest, src, static_cast<byte_t>(0x10), 0), nullptr);
    EXPECT_EQ(dest[0], static_cast<byte_t>(0x5A));
    EXPECT_EQ(memory_copy_until(nullptr, src, static_cast<byte_t>(0x10), 4), nullptr);
    EXPECT_EQ(memory_copy_until(dest, nullptr, static_cast<byte_t>(0x10), 4), nullptr);
}

TEST(MemoryMove, ZeroCountAndSameBuffer) {
    byte_t buf[32];
    byte_t copy[32];
    for (size_t i = 0; i < 32; ++i) {
        buf[i] = static_cast<byte_t>((i * 5 + 1) & 0xFF);
    }
    memory_copy(copy, buf, 32);
    EXPECT_EQ(memory_move(buf, buf, 32), buf);
    EXPECT_EQ(memory_compare(buf, copy, 32), 0);
    EXPECT_EQ(memory_move(buf, copy, 0), buf);
    EXPECT_EQ(memory_compare(buf, copy, 32), 0);
}

TEST(ToLowercase, RangeBoundaries) {
    EXPECT_EQ(to_lowercase('@'), '@');
    EXPECT_EQ(to_lowercase('A'), 'a');
    EXPECT_EQ(to_lowercase('Z'), 'z');
    EXPECT_EQ(to_lowercase('['), '[');
    EXPECT_EQ(to_lowercase('`'), '`');
}

TEST(ToUppercase, RangeBoundaries) {
    EXPECT_EQ(to_uppercase('`'), '`');
    EXPECT_EQ(to_uppercase('a'), 'A');
    EXPECT_EQ(to_uppercase('z'), 'Z');
    EXPECT_EQ(to_uppercase('{'), '{');
}

TEST(StringCopy, CountLeavesTrailingBytesUntouched) {
    char src[] = "abcdef";
    char short_src[] = "ab";
    char out[8];
    for (size_t i = 0; i < 8; ++i) {
        out[i] = 'Z';
    }
    EXPECT_EQ(string_copy(out, src, 3), out);
    EXPECT_EQ(out[0], 'a');
    EXPECT_EQ(out[1], 'b');
    EXPECT_EQ(out[2], 'c');
    EXPECT_EQ(out[3], 'Z');
    for (size_t i = 0; i < 8; ++i) {
        out[i] = 'Z';
    }
    EXPECT_EQ(string_copy(out, short_src, 4), out);
    EXPECT_EQ(out[0], 'a');
    EXPECT_EQ(out[1], 'b');
    EXPECT_EQ(out[2], '\0');
    EXPECT_EQ(out[3], '\0');
    EXPECT_EQ(out[4], 'Z');
    for (size_t i = 0; i < 8; ++i) {
        out[i] = 'Z';
    }
    EXPECT_EQ(string_copy(out, src, 0), out);
    EXPECT_EQ(out[0], 'Z');
    for (size_t i = 0; i < 8; ++i) {
        out[i] = 'Z';
    }
    EXPECT_EQ(string_copy(out, src, 4), out);
    EXPECT_EQ(memory_compare(out, src, 4), 0);
    EXPECT_EQ(out[4], 'Z');
}

TEST(StringCopyOffset, CountBoundariesAndTrailingBytes) {
    char src[] = "abcdef";
    char short_src[] = "hi";
    char out[8];
    for (size_t i = 0; i < 8; ++i) {
        out[i] = 'Z';
    }
    EXPECT_EQ(string_copy_offset(out, src, 0), out);
    EXPECT_EQ(out[0], 'Z');
    for (size_t i = 0; i < 8; ++i) {
        out[i] = 'Z';
    }
    char* end = string_copy_offset(out, src, 4);
    EXPECT_EQ(end, out + 4);
    EXPECT_EQ(memory_compare(out, src, 4), 0);
    EXPECT_EQ(out[4], 'Z');
    for (size_t i = 0; i < 8; ++i) {
        out[i] = 'Z';
    }
    end = string_copy_offset(out, short_src, 4);
    EXPECT_EQ(end, out + 4);
    EXPECT_EQ(out[0], 'h');
    EXPECT_EQ(out[1], 'i');
    EXPECT_EQ(out[2], '\0');
    EXPECT_EQ(out[3], '\0');
    EXPECT_EQ(out[4], 'Z');
}

TEST(StringCompareIgnoreCase, RuntimeTerminatorOrdering) {
    char equal_left[] = "AbCdEf";
    char equal_right[] = "aBcDeF";
    EXPECT_EQ(string_compare_ignore_case(equal_left, equal_right), 0);
    char longer[] = "abc";
    char shorter[] = "ab";
    EXPECT_GT(string_compare_ignore_case(longer, shorter), 0);
    EXPECT_LT(string_compare_ignore_case(shorter, longer), 0);
    char lower[] = "abc";
    char upper[] = "ABD";
    EXPECT_LT(string_compare_ignore_case(lower, upper), 0);
    EXPECT_GT(string_compare_ignore_case(upper, lower), 0);
}

TEST(StringCompareIgnoreCase, CountTerminatorAndEquality) {
    char left[] = "Match";
    char right[] = "MATCH";
    EXPECT_EQ(string_compare_ignore_case(left, right, 8), 0);
    EXPECT_EQ(string_compare_ignore_case(left, right, 32), 0);
    char short_left[] = "ab";
    char long_right[] = "abc";
    EXPECT_LT(string_compare_ignore_case(short_left, long_right, 16), 0);
    EXPECT_GT(string_compare_ignore_case(long_right, short_left, 16), 0);
    char lower[] = "abc";
    char upper[] = "ABD";
    EXPECT_LT(string_compare_ignore_case(lower, upper, 16), 0);
}

TEST(StringReverse, ReturnPointerAndNull) {
    char odd[] = "abcde";
    EXPECT_EQ(string_reverse(odd), odd + 2);
    EXPECT_STREQ(odd, "edcba");
    char even[] = "abcd";
    EXPECT_EQ(string_reverse(even), even + 2);
    EXPECT_STREQ(even, "dcba");
    char single[] = "a";
    EXPECT_EQ(string_reverse(single), single);
    EXPECT_STREQ(single, "a");
    char empty[] = "";
    EXPECT_EQ(string_reverse(empty), empty);
    EXPECT_EQ(string_reverse<char>(nullptr), nullptr);
}

TEST(StringFindAny, NullAndEmptyBoundaries) {
    char text[] = "abc";
    char empty[] = "";
    EXPECT_EQ(string_find_any<char>(nullptr, "abc"), nullptr);
    EXPECT_EQ(string_find_any<char>(text, nullptr), nullptr);
    EXPECT_EQ(string_find_any<char>(nullptr, nullptr), nullptr);
    EXPECT_EQ(string_find_any(empty, "abc"), nullptr);
    EXPECT_EQ(string_find_any(text, empty), nullptr);
}

TEST(StringSpanIn, EmptyAcceptBoundary) {
    char text[] = "abc";
    char empty[] = "";
    EXPECT_EQ(string_span_in(text, empty), 0u);
    EXPECT_EQ(string_span_in(text, "a"), 1u);
    EXPECT_EQ(string_span_in(text, "ab"), 2u);
}

TEST(StringFindPattern, RuntimeMatchPaths) {
    char text[] = "hello world";
    char pattern[] = "world";
    const char* found = string_find_pattern(text, pattern);
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found, text + 6);
    char partial[] = "aaab";
    char partial_pattern[] = "aab";
    found = string_find_pattern(partial, partial_pattern);
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found, partial + 1);
    char start[] = "pattern";
    char start_pattern[] = "pat";
    EXPECT_EQ(string_find_pattern(start, start_pattern), start);
    char absent[] = "abcdef";
    char absent_pattern[] = "xyz";
    EXPECT_EQ(string_find_pattern(absent, absent_pattern), nullptr);
    char empty[] = "";
    EXPECT_EQ(string_find_pattern(text, empty), text);
    EXPECT_EQ(string_find_pattern(empty, empty), nullptr);
}

TEST(StringFindPatternIgnoredCase, RuntimeBoundaryMatches) {
    char text[] = "Hello World";
    char pattern[] = "WORLD";
    const char* found = string_find_pattern_ignored_case(text, pattern);
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found, text + 6);
    char mismatch[] = "HeLLo";
    char missing[] = "xyz";
    EXPECT_EQ(string_find_pattern_ignored_case(mismatch, missing), nullptr);
    char start[] = "aBc";
    char start_pattern[] = "abc";
    EXPECT_EQ(string_find_pattern_ignored_case(start, start_pattern), start);
    char empty_text[] = "";
    char empty_pattern[] = "";
    EXPECT_EQ(string_find_pattern_ignored_case(empty_text, empty_pattern), empty_text);
}

TEST(StringFind, NullAndZeroCountBoundaries) {
    char text[] = "hello";
    EXPECT_EQ(string_find(text, 'h'), text);
    EXPECT_EQ(string_find(text, 'o'), text + 4);
    EXPECT_EQ(string_find(text, 'z'), nullptr);
    EXPECT_EQ(string_find(text, 'h', 0), nullptr);
    EXPECT_EQ(string_find(text, 'o', 4), nullptr);
    EXPECT_EQ(string_find(text, 'o', 5), text + 4);
    EXPECT_EQ(string_find<char>(nullptr, 'h'), nullptr);
    EXPECT_EQ(string_find<char>(nullptr, 'h', 3), nullptr);
}

TEST(StringConcatenate, CountExceedingSourceLength) {
    char dest[16] = "AB";
    char src[] = "CD";
    EXPECT_EQ(string_concatenate(dest, src, 10), dest);
    EXPECT_STREQ(dest, "ABCD");
    EXPECT_EQ(string_concatenate(dest, src, 1), dest);
    EXPECT_STREQ(dest, "ABCDC");
}

TEST(MemoryConstantTimeEqual, SizeBoundaries) {
    const size_t counts[] = {0, 1, 2, 3, 7, 8, 15, 16, 17, 31, 32, 63, 64, 127, 128, 255, 256, 257};
    byte_t lhs[300];
    byte_t rhs[300];
    for (size_t i = 0; i < 300; ++i) {
        lhs[i] = static_cast<byte_t>((i * 17 + 3) & 0xFF);
        rhs[i] = lhs[i];
    }
    for (const size_t count: counts) {
        EXPECT_TRUE(constant_time_equal(lhs, rhs, count)) << "count=" << count;
        if (count == 0) {
            continue;
        }
        rhs[count - 1] = static_cast<byte_t>(rhs[count - 1] ^ 0x01U);
        EXPECT_FALSE(constant_time_equal(lhs, rhs, count)) << "count=" << count;
        rhs[count - 1] = static_cast<byte_t>(rhs[count - 1] ^ 0x01U);
        rhs[0] = static_cast<byte_t>(rhs[0] ^ 0x80U);
        EXPECT_FALSE(constant_time_equal(lhs, rhs, count)) << "count=" << count;
        rhs[0] = static_cast<byte_t>(rhs[0] ^ 0x80U);
    }
}
