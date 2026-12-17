#include "../../../../src/core/system/stacktrace_dwarf.hpp"
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/system/stacktrace.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    stacktrace capture_stack_from_helper() { return stacktrace::current(0, 8); }

    void put_u16(byte_vector& data, const size_t offset, const uint64_t value, const bool little) {
        if (little) {
            data[offset] = static_cast<byte_t>(value & 0xFF);
            data[offset + 1] = static_cast<byte_t>((value >> 8) & 0xFF);
        } else {
            data[offset] = static_cast<byte_t>((value >> 8) & 0xFF);
            data[offset + 1] = static_cast<byte_t>(value & 0xFF);
        }
    }

    void put_u32(byte_vector& data, const size_t offset, const uint64_t value, const bool little) {
        for (size_t index = 0; index < 4; ++index) {
            const size_t shift = (little ? index : 3 - index) * 8;
            data[offset + index] = static_cast<byte_t>((value >> shift) & 0xFF);
        }
    }

    void put_u64(byte_vector& data, const size_t offset, const uint64_t value, const bool little) {
        for (size_t index = 0; index < 8; ++index) {
            const size_t shift = (little ? index : 7 - index) * 8;
            data[offset + index] = static_cast<byte_t>((value >> shift) & 0xFF);
        }
    }

    byte_vector elf64_module(const bool little, const uint16_t elf_type, const bool with_symbols,
                             const byte_vector& debug_info) {
        const string names("\0.shstrtab\0.strtab\0.symtab\0.debug_info\0", 39);
        const string strtab("\0func\0other\0data\0", 17);
        byte_vector symbols(144, 0);
        if (with_symbols) {
            const uint64_t base = elf_type == 3 ? 0x1000 : 0x401000;
            put_u32(symbols, 24, 1, little);
            symbols[24 + 4] = 0x12;
            put_u16(symbols, 24 + 6, 1, little);
            put_u64(symbols, 24 + 8, base, little);
            put_u64(symbols, 24 + 16, 0x40, little);
            put_u32(symbols, 48, 6, little);
            symbols[48 + 4] = 0x12;
            put_u16(symbols, 48 + 6, 1, little);
            put_u64(symbols, 48 + 8, base + 0x100, little);
            put_u32(symbols, 72, 12, little);
            symbols[72 + 4] = 0x01;
            put_u16(symbols, 72 + 6, 1, little);
            put_u64(symbols, 72 + 8, base + 0x200, little);
            symbols[96 + 4] = 0x12;
            put_u16(symbols, 96 + 6, 1, little);
            put_u64(symbols, 96 + 8, base + 0x300, little);
            put_u32(symbols, 120, 1, little);
            symbols[120 + 4] = 0x12;
            put_u16(symbols, 120 + 6, 1, little);
            put_u64(symbols, 120 + 8, 0, little);
        }
        const size_t names_offset = 64;
        const size_t strtab_offset = names_offset + names.size();
        const size_t symbols_offset = strtab_offset + strtab.size();
        const size_t debug_offset = symbols_offset + symbols.size();
        const size_t shoff = debug_offset + debug_info.size();
        byte_vector data(shoff + 5 * 64, 0);
        data[0] = 0x7F;
        data[1] = 'E';
        data[2] = 'L';
        data[3] = 'F';
        data[4] = 2;
        data[5] = little ? 1 : 2;
        data[6] = 1;
        put_u16(data, 16, elf_type, little);
        put_u16(data, 18, 0x3E, little);
        put_u32(data, 20, 1, little);
        put_u64(data, 40, shoff, little);
        put_u16(data, 52, 64, little);
        put_u16(data, 58, 64, little);
        put_u16(data, 60, 5, little);
        put_u16(data, 62, 1, little);
        for (size_t index = 0; index < names.size(); ++index) {
            data[names_offset + index] = static_cast<byte_t>(names[index]);
        }
        for (size_t index = 0; index < strtab.size(); ++index) {
            data[strtab_offset + index] = static_cast<byte_t>(strtab[index]);
        }
        for (size_t index = 0; index < symbols.size(); ++index) {
            data[symbols_offset + index] = symbols[index];
        }
        for (size_t index = 0; index < debug_info.size(); ++index) {
            data[debug_offset + index] = debug_info[index];
        }
        const auto put_shdr = [&](const size_t index, const uint32_t name, const uint32_t type, const uint64_t offset,
                                  const uint64_t size, const uint32_t link, const uint64_t entsize) {
            const size_t base = shoff + index * 64;
            put_u32(data, base + 0, name, little);
            put_u32(data, base + 4, type, little);
            put_u64(data, base + 24, offset, little);
            put_u64(data, base + 32, size, little);
            put_u32(data, base + 40, link, little);
            put_u64(data, base + 56, entsize, little);
        };
        put_shdr(1, 1, 3, names_offset, names.size(), 0, 0);
        put_shdr(2, 11, 3, strtab_offset, strtab.size(), 0, 0);
        put_shdr(3, 19, 2, symbols_offset, symbols.size(), 2, 24);
        put_shdr(4, 27, 1, debug_offset, debug_info.size(), 0, 0);
        return data;
    }

    byte_vector elf32_module() {
        const string names("\0.shstrtab\0.strtab\0.symtab\0.debug_info\0", 39);
        const string strtab("\0func\0", 7);
        byte_vector symbols(32, 0);
        put_u32(symbols, 16, 1, true);
        put_u32(symbols, 16 + 4, 0x401000, true);
        put_u32(symbols, 16 + 8, 0x20, true);
        symbols[16 + 12] = 0x12;
        const size_t names_offset = 52;
        const size_t strtab_offset = names_offset + names.size();
        const size_t symbols_offset = strtab_offset + strtab.size();
        const size_t shoff = symbols_offset + symbols.size();
        byte_vector data(shoff + 5 * 40, 0);
        data[0] = 0x7F;
        data[1] = 'E';
        data[2] = 'L';
        data[3] = 'F';
        data[4] = 1;
        data[5] = 1;
        data[6] = 1;
        put_u16(data, 16, 2, true);
        put_u16(data, 18, 3, true);
        put_u32(data, 20, 1, true);
        put_u32(data, 32, shoff, true);
        put_u16(data, 40, 52, true);
        put_u16(data, 46, 40, true);
        put_u16(data, 48, 5, true);
        put_u16(data, 50, 1, true);
        for (size_t index = 0; index < names.size(); ++index) {
            data[names_offset + index] = static_cast<byte_t>(names[index]);
        }
        for (size_t index = 0; index < strtab.size(); ++index) {
            data[strtab_offset + index] = static_cast<byte_t>(strtab[index]);
        }
        for (size_t index = 0; index < symbols.size(); ++index) {
            data[symbols_offset + index] = symbols[index];
        }
        const auto put_shdr = [&](const size_t index, const uint32_t name, const uint32_t type, const uint64_t offset,
                                  const uint64_t size, const uint32_t link, const uint32_t entsize) {
            const size_t base = shoff + index * 40;
            put_u32(data, base + 0, name, true);
            put_u32(data, base + 4, type, true);
            put_u32(data, base + 16, offset, true);
            put_u32(data, base + 20, size, true);
            put_u32(data, base + 24, link, true);
            put_u32(data, base + 36, entsize, true);
        };
        put_shdr(1, 1, 3, names_offset, names.size(), 0, 0);
        put_shdr(2, 11, 3, strtab_offset, strtab.size(), 0, 0);
        put_shdr(3, 19, 2, symbols_offset, symbols.size(), 2, 0);
        put_shdr(4, 27, 1, 0, 0, 0, 0);
        return data;
    }

    string temporary_module_name(const char* suffix) { return string("test_stacktrace_dwarf_") + suffix; }

    path write_module(const string& name, const byte_vector& bytes) {
        const path target = path::current_path() / path(name);
        filesystem::remove(target);
        const string content(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        if (!filesystem::create_and_write(target, content)) {
            return path{};
        }
        return target;
    }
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

TEST_F(StacktraceTest, NullFrameFormatsAsEmptyMarker) {
    const stacktrace::frame empty;
    EXPECT_EQ(empty.address(), nullptr);
    EXPECT_EQ(empty.name(), "<empty>");
    EXPECT_TRUE(empty.source_file().empty());
    EXPECT_EQ(empty.source_line(), 0u);
    EXPECT_EQ(empty.to_string(), "<empty>");
    const stacktrace::frame other(nullptr);
    EXPECT_TRUE(empty == other);
    EXPECT_FALSE(empty != other);
}

TEST_F(StacktraceTest, ShowSourceFormattingIncludesAtLocationWhenAvailable) {
    const stacktrace st = stacktrace::current(0, 64);
    bool has_source = false;
    for (const stacktrace::frame& frame: st) {
        if (!frame.source_file().empty()) {
            has_source = true;
            EXPECT_FALSE(frame.source_file().empty());
            break;
        }
    }
    if (!has_source) {
        GTEST_SKIP() << "debug info unavailable";
    }
    const string with_source = st.to_string(stacktrace::FMT_SHOW_SOURCE | stacktrace::FMT_NO_ADDRESS);
    EXPECT_NE(with_source.find(" at "), string::npos);
    EXPECT_EQ(with_source.find("0x"), string::npos);
    const string default_result = st.to_string();
    const string no_address = st.to_string(stacktrace::FMT_NO_ADDRESS);
    EXPECT_LT(no_address.size(), default_result.size());
    EXPECT_EQ((stacktrace::FMT_SHOW_SOURCE | stacktrace::FMT_NO_ADDRESS) & stacktrace::FMT_NO_ADDRESS,
              stacktrace::FMT_NO_ADDRESS);
}

TEST_F(StacktraceTest, FrameSymbolLookupIsStableAcrossRepeatedCalls) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto address = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&neforce::stacktrace::current));
    const stacktrace::frame frame(address);
    const string first = frame.name();
    const string second = frame.name();
    EXPECT_FALSE(first.empty());
    EXPECT_EQ(first, second);
    EXPECT_NE(first, "<unknown>");
    const string first_source = frame.source_file();
    const string second_source = frame.source_file();
    EXPECT_EQ(first_source, second_source);
    EXPECT_EQ(frame.source_line(), frame.source_line());
#endif
}

TEST_F(StacktraceTest, ExcessiveSkipAndZeroDepthYieldEmptyTrace) {
    const stacktrace skipped = stacktrace::current(100000, 4);
    EXPECT_TRUE(skipped.empty());
    EXPECT_EQ(skipped.size(), 0u);
    const stacktrace zero_depth = stacktrace::current(0, 0);
    EXPECT_TRUE(zero_depth.empty());
    EXPECT_EQ(zero_depth.to_string(), "");
}

TEST_F(StacktraceTest, DwarfResolverRejectsMissingAndInvalidModules) {
    inner::stacktrace_symbol symbol;
    symbol.name = "stale";
    EXPECT_FALSE(inner::resolve_stacktrace_symbol("/nonexistent/neforce/module.so", 0x401000, 0, symbol));
    EXPECT_TRUE(symbol.name.empty());
    EXPECT_FALSE(symbol.has_name);
    EXPECT_FALSE(symbol.has_location);
    EXPECT_FALSE(inner::resolve_stacktrace_symbol("/nonexistent/neforce/module.so", 0x401000, 0, symbol));

    const path short_file = write_module(temporary_module_name("short.bin"), byte_vector(32, 0));
    ASSERT_FALSE(short_file.empty());
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(short_file.to_string(), 0x401000, 0, symbol));
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(short_file.to_string(), 0x401000, 0, symbol));
    filesystem::remove(short_file);

    const byte_vector bad_magic(128, 0x11);
    const path magic_file = write_module(temporary_module_name("magic.bin"), bad_magic);
    ASSERT_FALSE(magic_file.empty());
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(magic_file.to_string(), 0x401000, 0, symbol));
    filesystem::remove(magic_file);
}

TEST_F(StacktraceTest, DwarfResolverExtractsElf64SymbolsAndHandlesPieBias) {
#ifdef NEFORCE_PLATFORM_POSIX
    const byte_vector module = elf64_module(true, 2, true, byte_vector());
    const path file = write_module(temporary_module_name("elf64.bin"), module);
    ASSERT_FALSE(file.empty());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401010, 0, symbol));
    EXPECT_TRUE(symbol.has_name);
    EXPECT_FALSE(symbol.has_location);
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401105, 0, symbol));
    EXPECT_EQ(symbol.name, "other");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.to_string(), 0x400000, 0, symbol));
    EXPECT_FALSE(symbol.has_name);
    EXPECT_FALSE(symbol.has_location);
    filesystem::remove(file);

    const byte_vector pie = elf64_module(true, 3, true, byte_vector());
    const path pie_file = write_module(temporary_module_name("elf64pie.bin"), pie);
    ASSERT_FALSE(pie_file.empty());
    inner::stacktrace_symbol pie_symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(pie_file.to_string(), 0x101010, 0x100000, pie_symbol));
    EXPECT_EQ(pie_symbol.name, "func");
    filesystem::remove(pie_file);

    const byte_vector big_endian = elf64_module(false, 2, true, byte_vector());
    const path be_file = write_module(temporary_module_name("elf64be.bin"), big_endian);
    ASSERT_FALSE(be_file.empty());
    inner::stacktrace_symbol be_symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(be_file.to_string(), 0x401001, 0, be_symbol));
    EXPECT_EQ(be_symbol.name, "func");
    filesystem::remove(be_file);
#endif
}

TEST_F(StacktraceTest, DwarfResolverExtractsElf32Symbols) {
#ifdef NEFORCE_PLATFORM_POSIX
    const byte_vector module = elf32_module();
    const path file = write_module(temporary_module_name("elf32.bin"), module);
    ASSERT_FALSE(file.empty());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401008, 0, symbol));
    EXPECT_TRUE(symbol.has_name);
    EXPECT_EQ(symbol.name, "func");
    filesystem::remove(file);
#endif
}

TEST_F(StacktraceTest, DwarfResolverRejectsMalformedElfHeadersAndSections) {
#ifdef NEFORCE_PLATFORM_POSIX
    const byte_vector base = elf64_module(true, 2, true, byte_vector());
    const size_t shoff = 40;
    const auto expect_rejected = [&](const char* name, const size_t offset, const uint64_t value, const size_t width) {
        byte_vector mutated = base;
        if (width == 2) {
            put_u16(mutated, offset, value, true);
        } else if (width == 4) {
            put_u32(mutated, offset, value, true);
        } else {
            put_u64(mutated, offset, value, true);
        }
        const path file = write_module(temporary_module_name(name), mutated);
        ASSERT_FALSE(file.empty());
        inner::stacktrace_symbol symbol;
        EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401000, 0, symbol));
        filesystem::remove(file);
    };
    expect_rejected("badclass.bin", 4, 3, 1);
    expect_rejected("baddata.bin", 5, 3, 1);
    expect_rejected("badentsize.bin", 58, 32, 2);
    expect_rejected("zeroshnum.bin", 60, 0, 2);
    expect_rejected("badshnum.bin", 60, 60000, 2);
    expect_rejected("badshoff.bin", 40, 0x100000, 8);
    expect_rejected("badshstrndx.bin", 62, 9, 2);

    byte_vector section_offset = base;
    uint64_t read_shoff = 0;
    for (size_t index = 0; index < 8; ++index) {
        read_shoff |= static_cast<uint64_t>(section_offset[shoff + index]) << (8 * index);
    }
    put_u64(section_offset, static_cast<size_t>(read_shoff + 64 + 24), 0x100000, true);
    const path offset_file = write_module(temporary_module_name("badnameoff.bin"), section_offset);
    ASSERT_FALSE(offset_file.empty());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(offset_file.to_string(), 0x401010, 0, symbol));
    filesystem::remove(offset_file);
#endif
}

TEST_F(StacktraceTest, DwarfResolverFallsBackToSymbolsWhenDebugInfoMalformed) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto expect_fallback = [](const char* name, const byte_vector& debug_info) {
        const byte_vector module = elf64_module(true, 2, true, debug_info);
        const path file = write_module(temporary_module_name(name), module);
        ASSERT_FALSE(file.empty());
        inner::stacktrace_symbol symbol;
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401010, 0, symbol));
        EXPECT_EQ(symbol.name, "func");
        EXPECT_FALSE(symbol.has_location);
        filesystem::remove(file);
    };
    expect_fallback("dwarf64.bin", byte_vector{0xFF, 0xFF, 0xFF, 0xFF});
    expect_fallback("dwarfres.bin", byte_vector{0xF0, 0xFF, 0xFF, 0xFF});
    expect_fallback("dwarfver.bin", byte_vector{8, 0, 0, 0, 6, 0, 0, 0, 0, 0, 8, 0});
    expect_fallback("dwarfunit.bin", byte_vector{8, 0, 0, 0, 4, 0, 0, 0, 0, 0, 8, 0});
    const byte_vector module = elf64_module(true, 2, true, byte_vector());
    const path file = write_module(temporary_module_name("nosym.bin"), elf64_module(true, 2, false, byte_vector()));
    ASSERT_FALSE(file.empty());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401010, 0, symbol));
    filesystem::remove(file);
    static_cast<void>(module);
#endif
}
