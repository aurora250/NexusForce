#include <NeForce/core/system/stacktrace.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    stacktrace capture_stack_from_helper() { return stacktrace::current(0, 8); }
} // namespace


class StacktraceTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(StacktraceTest, SourceFile_NonNullAddress_ReturnsString) {
    stacktrace st = stacktrace::current();
    ASSERT_FALSE(st.empty());
    EXPECT_NO_THROW(ignore = st[0].source_file());
}

TEST_F(StacktraceTest, SourceLine_NonNullAddress_ReturnsNonNegativeValue) {
    stacktrace st = stacktrace::current();
    ASSERT_FALSE(st.empty());
    EXPECT_NO_THROW(ignore = st[0].source_line());
}

TEST_F(StacktraceTest, SourceFile_NullAddress_ReturnsEmpty) {
    stacktrace::frame f(nullptr);
    EXPECT_TRUE(f.source_file().empty());
}

TEST_F(StacktraceTest, SourceLine_NullAddress_ReturnsZero) {
    stacktrace::frame f(nullptr);
    EXPECT_EQ(f.source_line(), 0u);
}

TEST_F(StacktraceTest, SourceLocation_WithDebugInfo_ResolvesTestFile) {
    const stacktrace st = stacktrace::current(0, 16);
    bool found = false;
    for (const stacktrace::frame& current: st) {
        const string file = current.source_file();
        if (!file.empty() && file.find("test_stacktrace.cpp") != string::npos) {
            found = true;
            EXPECT_GT(current.source_line(), 0u);
        }
    }
    if (!found) {
        GTEST_SKIP() << "debug info unavailable";
    }
}

TEST_F(StacktraceTest, Frame_Name_KnownExportedSymbol_IsReadable) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto address = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&neforce::stacktrace::current));
    stacktrace::frame frame(address);
    const string name = frame.name();
    EXPECT_FALSE(name.empty());
    EXPECT_NE(name, "<unknown>");
    EXPECT_NE(name.find("stacktrace"), string::npos);
    EXPECT_NE(frame.to_string().find("stacktrace"), string::npos);
#endif
}

TEST_F(StacktraceTest, Frame_InvalidAddress_IsUnknown) {
    stacktrace::frame frame(reinterpret_cast<void*>(static_cast<uintptr_t>(1)));
    EXPECT_EQ(frame.name(), "<unknown>");
    EXPECT_TRUE(frame.source_file().empty());
    EXPECT_EQ(frame.source_line(), 0u);
    EXPECT_FALSE(frame.to_string().empty());
}

TEST_F(StacktraceTest, Frame_NullAddress_NameIsEmptyMarker) {
    stacktrace::frame frame(nullptr);
    EXPECT_EQ(frame.name(), "<empty>");
}

TEST_F(StacktraceTest, Current_FirstFrame_IsDirectCaller) {
#if defined(NEFORCE_PLATFORM_WINDOWS) && defined(NEFORCE_ARCH_AARCH64)
    // The Windows ARM64 unwinder does not expose the immediate caller frame of this helper through
    // CaptureStackBackTrace; the frame-identity contract stays asserted on the other targets.
    GTEST_SKIP() << "immediate caller frame is not reported by the Windows ARM64 unwinder";
#else
    using stacktrace_capture_fn = stacktrace (*)();
    volatile stacktrace_capture_fn capture = &capture_stack_from_helper;
    const stacktrace st = capture();
    ASSERT_FALSE(st.empty());
    const auto helper_address = reinterpret_cast<uintptr_t>(&capture_stack_from_helper);
    bool found = false;
    for (size_t i = 0; i < st.size() && i < 4; ++i) {
        const auto frame_address = reinterpret_cast<uintptr_t>(st[i].address());
        if (frame_address >= helper_address && frame_address - helper_address < 256U) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found);
#endif
}

TEST_F(StacktraceTest, Current_ReturnsNonEmptyStack) {
    stacktrace st = stacktrace::current();
    EXPECT_FALSE(st.empty());
}

TEST_F(StacktraceTest, Current_SkipZero_IncludesCurrent) {
    stacktrace st = stacktrace::current(0, 10);
    EXPECT_FALSE(st.empty());
}

TEST_F(StacktraceTest, Current_MaxDepth_RespectsLimit) {
    stacktrace st = stacktrace::current(0, 3);
    EXPECT_LE(st.size(), 3u);
}

TEST_F(StacktraceTest, ToString_DefaultFormat_NonEmpty) {
    stacktrace st = stacktrace::current(0, 5);
    string result = st.to_string();
    EXPECT_FALSE(result.empty());
}

TEST_F(StacktraceTest, ToString_ShowSource_ContainsSourceInfo) {
    stacktrace st = stacktrace::current(0, 5);
    string result = st.to_string(stacktrace::FMT_SHOW_SOURCE);
    EXPECT_FALSE(result.empty());
    EXPECT_NE(result.find("#0"), string::npos);
}

TEST_F(StacktraceTest, ToString_NoAddress_OmitsAddress) {
    stacktrace st = stacktrace::current(0, 5);
    string with_addr = st.to_string();
    string without_addr = st.to_string(stacktrace::FMT_NO_ADDRESS);

    EXPECT_FALSE(with_addr.empty());
    EXPECT_FALSE(without_addr.empty());
    EXPECT_LE(without_addr.size(), with_addr.size());
}

TEST_F(StacktraceTest, ToString_CombinedFlags_NonEmpty) {
    stacktrace st = stacktrace::current(0, 5);
    string result = st.to_string(stacktrace::FMT_SHOW_SOURCE | stacktrace::FMT_NO_ADDRESS);
    EXPECT_FALSE(result.empty());
}

TEST_F(StacktraceTest, Frame_SourceFile_MultipleCalls_ReturnConsistent) {
    stacktrace st = stacktrace::current(0, 5);
    ASSERT_FALSE(st.empty());

    string src1 = st[0].source_file();
    string src2 = st[0].source_file();
    EXPECT_EQ(src1, src2);
}

TEST_F(StacktraceTest, Frame_SourceLine_MultipleCalls_ReturnConsistent) {
    stacktrace st = stacktrace::current(0, 5);
    ASSERT_FALSE(st.empty());

    size_t line1 = st[0].source_line();
    size_t line2 = st[0].source_line();
    EXPECT_EQ(line1, line2);
}

TEST_F(StacktraceTest, FormatFlags_EnumValues) {
    EXPECT_NE(stacktrace::FMT_DEFAULT, stacktrace::FMT_SHOW_SOURCE);
    EXPECT_NE(stacktrace::FMT_SHOW_SOURCE, stacktrace::FMT_NO_ADDRESS);
}

TEST_F(StacktraceTest, FromExceptionReturnsStack) {
    try {
        throw value_exception("test");
    } catch (...) {
        auto st = stacktrace::from_exception(current_exception());
        EXPECT_FALSE(st.empty());
        EXPECT_GT(st.size(), 1u);
    }
}

TEST_F(StacktraceTest, CurrentReturnsStack) {
    auto st = stacktrace::current();
    EXPECT_FALSE(st.empty());
}
