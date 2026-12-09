#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/memory/memory.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(MemoryCopy, Basic) {
    char src[] = "hello";
    char dest[10] = {};
    EXPECT_EQ(_NEFORCE memory_copy(dest, src, 5), dest);
    EXPECT_EQ(memory_compare(dest, src, 5), 0);
}

TEST(MemoryCopy, Nullptr) {
    char buf[10];
    EXPECT_EQ(_NEFORCE memory_copy(nullptr, buf, 10), nullptr);
    EXPECT_EQ(_NEFORCE memory_copy(buf, nullptr, 10), nullptr);
}

TEST(MemoryCopy, ZeroCount) {
    char dest = 'A', src = 'B';
    EXPECT_EQ(_NEFORCE memory_copy(&dest, &src, 0), &dest);
    EXPECT_EQ(dest, 'A');
}

TEST(MemoryCopy, Template) {
    int src = 42, dest = 0;
    EXPECT_EQ(_NEFORCE memory_copy(&dest, &src), &dest);
    EXPECT_EQ(dest, 42);
}

TEST(MemoryCopyOffset, Basic) {
    char src[] = "world", dest[10];
    void* end = _NEFORCE memory_copy_offset(dest, src, 5);
    EXPECT_EQ(end, dest + 5);
    EXPECT_EQ(memory_compare(dest, src, 5), 0);
}

TEST(MemoryCopyOffset, Nullptr) {
    char buf[10];
    EXPECT_EQ(_NEFORCE memory_copy_offset(nullptr, buf, 5), nullptr);
    EXPECT_EQ(_NEFORCE memory_copy_offset(buf, nullptr, 5), nullptr);
}

TEST(MemoryCopyUntil, Found) {
    const char src[] = "abcXdef";
    char dest[10];
    void* pos = _NEFORCE memory_copy_until(dest, src, 'X', 7);
    EXPECT_EQ(pos, dest + 4);
    EXPECT_EQ(dest[3], 'X');
}

TEST(MemoryCopyUntil, NotFound) {
    const char src[] = "abcdef";
    char dest[10];
    void* pos = _NEFORCE memory_copy_until(dest, src, 'z', 6);
    EXPECT_EQ(pos, nullptr);
}

TEST(MemoryCopyUntil, Nullptr) {
    char buf[10];
    EXPECT_EQ(_NEFORCE memory_copy_until(nullptr, buf, 'a', 1), nullptr);
    EXPECT_EQ(_NEFORCE memory_copy_until(buf, nullptr, 'a', 1), nullptr);
}

TEST(MemoryCompare, Equal) {
    char a[] = "test", b[] = "test";
    EXPECT_EQ(_NEFORCE memory_compare(a, b, 4), 0);
}

TEST(MemoryCompare, Less) {
    char a = 0, b = 1;
    EXPECT_LT(_NEFORCE memory_compare(&a, &b, 1), 0);
}

TEST(MemoryCompare, Greater) {
    char a = 2, b = 1;
    EXPECT_GT(_NEFORCE memory_compare(&a, &b, 1), 0);
}

TEST(MemoryCompare, BothNull) { EXPECT_EQ(_NEFORCE memory_compare(nullptr, nullptr, 1), 0); }

TEST(MemoryCompare, LeftNull) {
    char x = 0;
    EXPECT_LT(_NEFORCE memory_compare(nullptr, &x, 1), 0);
}

TEST(MemoryCompare, RightNull) {
    char x = 0;
    EXPECT_GT(_NEFORCE memory_compare(&x, nullptr, 1), 0);
}

TEST(MemoryCompare, Template) {
    int a = 100, b = 200;
    EXPECT_LT(_NEFORCE memory_compare(a, b), 0);
}

TEST(MemoryMove, NoOverlap) {
    char src[] = "move", dest[10] = {};
    EXPECT_EQ(_NEFORCE memory_move(dest, src, 4), dest);
    EXPECT_STREQ(dest, "move");
}

TEST(MemoryMove, OverlapDestBeforeSrc) {
    char buf[] = "abcdef";
    _NEFORCE memory_move(buf, buf + 2, 4);
    EXPECT_EQ(memory_compare(buf, "cdefef", 6), 0);
}

TEST(MemoryMove, OverlapDestAfterSrc) {
    char buf[] = "abcdef";
    _NEFORCE memory_move(buf + 2, buf, 4);
    EXPECT_EQ(memory_compare(buf, "ababcd", 6), 0);
}

TEST(MemoryMove, Nullptr) {
    char buf[10];
    EXPECT_EQ(_NEFORCE memory_move(nullptr, buf, 4), nullptr);
    EXPECT_EQ(_NEFORCE memory_move(buf, nullptr, 4), nullptr);
}

TEST(MemoryMove, LargeOverlapDestBeforeSrc) {
    constexpr size_t n = 100000;
    vector<int> buf(n);
    for (size_t i = 0; i < n; ++i) {
        buf[i] = static_cast<int>(i);
    }

    _NEFORCE memory_move(buf.data(), buf.data() + 1, (n - 1) * sizeof(int));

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

    _NEFORCE memory_move(buf, buf + 7, n - 7);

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

    _NEFORCE memory_move(buf.data() + 1, buf.data(), (n - 1) * sizeof(int));

    for (size_t i = 1; i < n; ++i) {
        if (buf[i] != static_cast<int>(i - 1)) {
            ADD_FAILURE() << "mismatch at " << i;
            break;
        }
    }
}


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
    EXPECT_EQ(_NEFORCE memory_set(buf, 'X', 5), buf);
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(buf[i], 'X');
    }
}

TEST(MemorySet, Nullptr) { EXPECT_EQ(_NEFORCE memory_set(nullptr, 'X', 5), nullptr); }

TEST(MemoryZero, VoidSize) {
    int x = 0x12345678;
    _NEFORCE memory_zero(&x, sizeof(x));
    EXPECT_EQ(x, 0);
}

TEST(MemoryZero, Nullptr) { _NEFORCE memory_zero(nullptr, 10); }

TEST(MemoryZero, Template) {
    double d = 3.14;
    _NEFORCE memory_zero(&d);
    EXPECT_EQ(d, 0.0);
}

TEST(MemoryFind, Found) {
    char buf[] = "find_me";
    const void* p = _NEFORCE memory_find(buf, '_', 7);
    EXPECT_EQ(static_cast<const char*>(p), buf + 4);
}

TEST(MemoryFind, NotFound) {
    char buf[] = "hello";
    EXPECT_EQ(_NEFORCE memory_find(buf, 'z', 5), nullptr);
}

TEST(MemoryFind, Nullptr) { EXPECT_EQ(_NEFORCE memory_find(nullptr, 'a', 1), nullptr); }

TEST(MemoryFindPattern, Found) {
    const char data[] = "abracadabra";
    const char pat[] = "cad";
    const void* r = _NEFORCE memory_find_pattern(data, 11, pat, 3);
    EXPECT_EQ(static_cast<const char*>(r), data + 4);
}

TEST(MemoryFindPattern, NotFound) {
    const char data[] = "hello";
    EXPECT_EQ(_NEFORCE memory_find_pattern(data, 5, "z", 1), nullptr);
}

TEST(MemoryFindPattern, PatternTooLong) {
    const char data[] = "abc";
    EXPECT_EQ(_NEFORCE memory_find_pattern(data, 3, "abcd", 4), nullptr);
}

TEST(MemoryFindPattern, Nullptr) {
    EXPECT_EQ(_NEFORCE memory_find_pattern(nullptr, 1, "a", 1), nullptr);
    EXPECT_EQ(_NEFORCE memory_find_pattern("a", 1, nullptr, 1), nullptr);
}

TEST(MemoryCast, IntToFloat) {
    int x = 0x3f800000;
    float f = _NEFORCE memory_cast<float>(x);
    EXPECT_FLOAT_EQ(f, 1.0f);
}

TEST(MemoryCast, FloatToInt) {
    float f = 1.0f;
    int x = _NEFORCE memory_cast<int>(f);
    EXPECT_EQ(x, 0x3f800000);
}

TEST(ToLowercase, Uppercase) {
    EXPECT_EQ(_NEFORCE to_lowercase('A'), 'a');
    EXPECT_EQ(_NEFORCE to_lowercase('Z'), 'z');
}

TEST(ToLowercase, AlreadyLower) {
    EXPECT_EQ(_NEFORCE to_lowercase('a'), 'a');
    EXPECT_EQ(_NEFORCE to_lowercase('z'), 'z');
}

TEST(ToLowercase, NonAlpha) {
    EXPECT_EQ(_NEFORCE to_lowercase('1'), '1');
    EXPECT_EQ(_NEFORCE to_lowercase('@'), '@');
}

TEST(ToUppercase, Lowercase) {
    EXPECT_EQ(_NEFORCE to_uppercase('a'), 'A');
    EXPECT_EQ(_NEFORCE to_uppercase('z'), 'Z');
}

TEST(ToUppercase, AlreadyUpper) {
    EXPECT_EQ(_NEFORCE to_uppercase('A'), 'A');
    EXPECT_EQ(_NEFORCE to_uppercase('Z'), 'Z');
}

TEST(ToUppercase, NonAlpha) {
    EXPECT_EQ(_NEFORCE to_uppercase('3'), '3');
    EXPECT_EQ(_NEFORCE to_uppercase('!'), '!');
}

TEST(StringCopy, Basic) {
    const char src[] = "hello";
    char dest[10] = {};
    EXPECT_EQ(_NEFORCE string_copy(dest, src), dest);
    EXPECT_STREQ(dest, src);
}

TEST(StringCopy, Nullptr) {
    char buf[10];
    EXPECT_EQ(_NEFORCE string_copy<char>(nullptr, buf), nullptr);
    EXPECT_EQ(_NEFORCE string_copy<char>(buf, nullptr), nullptr);
}

TEST(StringCopy, WithCount) {
    const char src[] = "hello";
    char dest[10] = {};
    _NEFORCE string_copy(dest, src, 3);
    EXPECT_EQ(memory_compare(dest, "hel", 3), 0);
    for (int i = 3; i < 10; ++i) {
        EXPECT_EQ(dest[i], '\0');
    }
}

TEST(StringCopy, CountGreaterThanSrc) {
    const char src[] = "hi";
    char dest[5] = {};
    _NEFORCE string_copy(dest, src, 4);
    EXPECT_EQ(dest[0], 'h');
    EXPECT_EQ(dest[1], 'i');
    EXPECT_EQ(dest[2], '\0');
    EXPECT_EQ(dest[3], '\0');
}

TEST(StringCopyOffset, Basic) {
    const char src[] = "world";
    char dest[10];
    char* end = _NEFORCE string_copy_offset(dest, src);
    EXPECT_EQ(end, dest + 4);
    EXPECT_STREQ(dest, "world");
}

TEST(StringCopyOffset, WithCount) {
    const char src[] = "abcdef";
    char dest[10];
    char* end = _NEFORCE string_copy_offset(dest, src, 4);
    EXPECT_EQ(end, dest + 4);
}

TEST(StringCompare, Equal) { EXPECT_EQ(_NEFORCE string_compare("abc", "abc"), 0); }

TEST(StringCompare, Greater) { EXPECT_GT(_NEFORCE string_compare("b", "a"), 0); }

TEST(StringCompare, Less) { EXPECT_LT(_NEFORCE string_compare("a", "b"), 0); }

TEST(StringCompare, Nullptrs) {
    EXPECT_EQ(_NEFORCE string_compare<char>(nullptr, nullptr), 0);
    EXPECT_LT(_NEFORCE string_compare<char>(nullptr, "a"), 0);
    EXPECT_GT(_NEFORCE string_compare<char>("a", nullptr), 0);
}

TEST(StringCompare, WithCount) {
    EXPECT_EQ(_NEFORCE string_compare("abc", "abd", 2), 0);
    EXPECT_LT(_NEFORCE string_compare("abc", "abd", 3), 0);
}

TEST(StringCompareIgnoreCase, Equal) { EXPECT_EQ(_NEFORCE string_compare_ignore_case("AbC", "aBc"), 0); }

TEST(StringCompareIgnoreCase, Greater) { EXPECT_GT(_NEFORCE string_compare_ignore_case("b", "A"), 0); }

TEST(StringCompareIgnoreCase, WithCount) {
    EXPECT_EQ(_NEFORCE string_compare_ignore_case("AbCd", "abce", 3), 0);
    EXPECT_EQ(_NEFORCE string_compare_ignore_case("AbCd", "abce", 4), 0);
}

TEST(StringLength, Basic) { EXPECT_EQ(_NEFORCE string_length("hello"), 5u); }

TEST(StringLength, Empty) { EXPECT_EQ(_NEFORCE string_length(""), 0u); }

TEST(StringLength, Nullptr) { EXPECT_EQ(_NEFORCE string_length<char>(nullptr), 0u); }

TEST(StringLength, WithMaxLen) {
    EXPECT_EQ(_NEFORCE string_length("hello", 3), 3u);
    EXPECT_EQ(_NEFORCE string_length("hello", 10), 5u);
}

TEST(StringFind, CharFound) {
    const char* p = _NEFORCE string_find("hello", 'l');
    EXPECT_STREQ(p, "llo");
}

TEST(StringFind, CharNotFound) { EXPECT_EQ(_NEFORCE string_find("hello", 'z'), nullptr); }

TEST(StringFind, NullTerminator) {
    const char* p = _NEFORCE string_find("", 'a');
    EXPECT_EQ(p, nullptr);
}

TEST(StringFind, WithCount) {
    const char s[] = "hello";
    const char* p = _NEFORCE string_find(s, 'l', 3);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p, s + 2);
}

TEST(StringFindLast, Found) {
    char s[] = "abca";
    const char* p = _NEFORCE string_find_last(s, 'a');
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p, s + 3);
}

TEST(StringFindLast, NotFound) { EXPECT_EQ(_NEFORCE string_find_last("abc", 'z'), nullptr); }

TEST(StringFindAny, Found) {
    char str[] = "abcdef";
    const char* accept = "xd";
    EXPECT_EQ(_NEFORCE string_find_any(str, accept), str + 3);
}

TEST(StringFindAny, NotFound) {
    char str[] = "abc";
    EXPECT_EQ(_NEFORCE string_find_any(str, "xyz"), nullptr);
}

TEST(StringFindAny, EmptyAccept) {
    char str[] = "abc";
    EXPECT_EQ(_NEFORCE string_find_any(str, ""), nullptr);
}

TEST(StringFindPattern, Found) {
    const char* p = _NEFORCE string_find_pattern("hello world", "wor");
    EXPECT_STREQ(p, "world");
}

TEST(StringFindPattern, NotFound) { EXPECT_EQ(_NEFORCE string_find_pattern("hello", "z"), nullptr); }

TEST(StringFindPatternIgnoredCase, Found) {
    const char* p = _NEFORCE string_find_pattern_ignored_case("Hello WORLD", "wor");
    EXPECT_STREQ(p, "WORLD");
}

TEST(StringFindPatternIgnoredCase, NotFound) {
    EXPECT_EQ(_NEFORCE string_find_pattern_ignored_case("Hello", "xyz"), nullptr);
}

TEST(StringSpanIn, Basic) {
    const char* str = "abc123";
    EXPECT_EQ(_NEFORCE string_span_in(str, "cba"), 3u);
}

TEST(StringSpanIn, None) { EXPECT_EQ(_NEFORCE string_span_in("123", "abc"), 0u); }

TEST(StringSpanNotIn, Basic) {
    const char* str = "123abc";
    EXPECT_EQ(_NEFORCE string_span_not_in(str, "abc"), 3u);
}

TEST(StringSpanNotIn, All) { EXPECT_EQ(_NEFORCE string_span_not_in("abc", "123"), 3u); }

TEST(StringSpanNotIn, EmptyReject) { EXPECT_EQ(_NEFORCE string_span_not_in("abc", ""), 3u); }

TEST(StringSet, SetAll) {
    char str[] = "hello";
    _NEFORCE string_set(str, 'X');
    EXPECT_STREQ(str, "XXXXX");
}

TEST(StringSet, SetCount) {
    char str[] = "hello";
    _NEFORCE string_set(str, 'Y', 3);
    EXPECT_STREQ(str, "YYYlo");
}

TEST(StringSet, Nullptr) { EXPECT_EQ(_NEFORCE string_set<char>(nullptr, 'X'), nullptr); }

TEST(StringReverse, Basic) {
    char str[] = "abcde";
    _NEFORCE string_reverse(str);
    EXPECT_STREQ(str, "edcba");
}

TEST(StringReverse, Empty) {
    char str[] = "";
    _NEFORCE string_reverse(str);
    EXPECT_STREQ(str, "");
}

TEST(StringConcatenate, Basic) {
    char dest[20] = "Hello ";
    _NEFORCE string_concatenate(dest, "World");
    EXPECT_STREQ(dest, "Hello World");
}

TEST(StringConcatenate, WithCount) {
    char dest[20] = "AB";
    _NEFORCE string_concatenate(dest, "CDEF", 2);
    EXPECT_STREQ(dest, "ABCD");
}

TEST(StringConcatenate, Nullptrs) {
    EXPECT_EQ(_NEFORCE string_concatenate<char>(nullptr, "src"), nullptr);
    string dst = "dst";
    EXPECT_EQ(_NEFORCE string_concatenate<char>(dst.data(), nullptr), nullptr);
}
