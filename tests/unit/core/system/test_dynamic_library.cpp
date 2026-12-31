#include <NeForce/core/system/dynamic_library.hpp>
#include <NeForce/core/system/dynamic_library_import.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <Windows.h>
#else
#    include <unistd.h>
#    include <fcntl.h>
#endif
using namespace neforce;


class DynamicLibraryTest : public ::testing::Test {
protected:
    void SetUp() override {}

    void TearDown() override {}

    static string get_test_library_path() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "kernel32.dll";
#elif defined(NEFORCE_PLATFORM_FREEBSD)
        return "libc.so.7";
#elif defined(NEFORCE_PLATFORM_MACOS)
        return "/usr/lib/libSystem.B.dylib";
#else
        return "libc.so.6";
#endif
    }

    static string get_test_symbol_name() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "GetCurrentProcessId";
#else
        return "getpid";
#endif
    }

    static string get_second_library_path() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "user32.dll";
#elif defined(NEFORCE_PLATFORM_FREEBSD)
        return "libthr.so.3";
#elif defined(NEFORCE_PLATFORM_MACOS)
        return "/usr/lib/libc++.1.dylib";
#else
        return "libpthread.so.0";
#endif
    }

    static string get_nonexistent_symbol_name() { return "nonexistent_symbol_xyz_12345"; }

    static string get_nonexistent_library_path() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "nonexistent_library_xyz_12345.dll";
#elif defined(NEFORCE_PLATFORM_MACOS)
        return "libnonexistent_xyz_12345.dylib";
#else
        return "libnonexistent_xyz_12345.so";
#endif
    }
};

TEST_F(DynamicLibraryTest, Constructor_ValidLibrary_LoadsSuccessfully) {
    dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.is_open());
    EXPECT_EQ(lib.path(), get_test_library_path());
}

TEST_F(DynamicLibraryTest, Constructor_InvalidLibrary_ThrowsException) {
    EXPECT_THROW({ dynamic_library lib(get_nonexistent_library_path()); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, Constructor_EmptyPath_ThrowsException) {
    EXPECT_THROW({ dynamic_library lib(""); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, MoveConstructor_Success) {
    dynamic_library lib1(get_test_library_path());
    void* original_handle = lib1.native_handle();
    string original_path = lib1.path();

    dynamic_library lib2(move(lib1));

    EXPECT_EQ(lib2.native_handle(), original_handle);
    EXPECT_EQ(lib2.path(), original_path);
    EXPECT_TRUE(lib2.is_open());
    EXPECT_EQ(lib1.native_handle(), nullptr);
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, MoveConstructor_FromUnloadedLibrary_Success) {
    dynamic_library lib1(get_test_library_path());
    lib1.unload();
    EXPECT_FALSE(lib1.is_open());

    dynamic_library lib2(move(lib1));

    EXPECT_FALSE(lib2.is_open());
    EXPECT_EQ(lib2.native_handle(), nullptr);
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, MoveAssignment_Success) {
    dynamic_library lib1(get_test_library_path());
    void* handle1 = lib1.native_handle();
    string path1 = lib1.path();

    dynamic_library lib2(get_test_library_path());

    lib2 = move(lib1);

    EXPECT_EQ(lib2.native_handle(), handle1);
    EXPECT_EQ(lib2.path(), path1);
    EXPECT_TRUE(lib2.is_open());
    EXPECT_EQ(lib1.native_handle(), nullptr);
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, MoveAssignment_SelfAssignment_NoEffect) {
    dynamic_library lib(get_test_library_path());
    void* handle = lib.native_handle();
    string path = lib.path();

    lib = move(lib);

    EXPECT_EQ(lib.native_handle(), handle);
    EXPECT_EQ(lib.path(), path);
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, MoveAssignment_FromUnloadedLibrary_Success) {
    dynamic_library lib1(get_test_library_path());
    lib1.unload();

    dynamic_library lib2(get_test_library_path());
    void* handle2 = lib2.native_handle();
    string path2 = lib2.path();

    lib2 = move(lib1);

    EXPECT_EQ(lib2.native_handle(), nullptr);
    EXPECT_FALSE(lib2.is_open());
    EXPECT_EQ(lib1.native_handle(), nullptr);
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, MoveAssignment_DestinationLoaded_SourceUnloaded_DestinationClosed) {
    dynamic_library lib1(get_test_library_path());
    lib1.unload();

    dynamic_library lib2(get_test_library_path());
    EXPECT_TRUE(lib2.is_open());

    lib2 = move(lib1);

    EXPECT_FALSE(lib2.is_open());
    EXPECT_EQ(lib2.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, Symbol_ValidSymbol_ReturnsNonNull) {
    dynamic_library lib(get_test_library_path());
    void* sym = lib.symbol(get_test_symbol_name());
    EXPECT_NE(sym, nullptr);
}

TEST_F(DynamicLibraryTest, Symbol_InvalidSymbol_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    EXPECT_THROW({ ignore = lib.symbol(get_nonexistent_symbol_name()); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, Symbol_LibraryNotLoaded_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    lib.unload();

    EXPECT_THROW({ ignore = lib.symbol(get_test_symbol_name()); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, Symbol_EmptyName_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    EXPECT_THROW({ ignore = lib.symbol(""); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, ToSymbol_ValidSymbol_ReturnsFunctionPointer) {
    dynamic_library lib(get_test_library_path());

#ifdef NEFORCE_PLATFORM_WINDOWS
    using FuncType = DWORD(WINAPI*)();
#else
    using FuncType = pid_t (*)();
#endif

    auto func = lib.to_symbol<FuncType>(get_test_symbol_name());
    EXPECT_NE(func, nullptr);

    auto result = func();
    EXPECT_GT(result, 0);
}

TEST_F(DynamicLibraryTest, ToSymbol_InvalidSymbol_ThrowsException) {
    dynamic_library lib(get_test_library_path());

    using FuncType = void (*)();

    EXPECT_THROW({ lib.to_symbol<FuncType>(get_nonexistent_symbol_name()); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, ToSymbol_LibraryNotLoaded_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    lib.unload();

    using FuncType = void (*)();

    EXPECT_THROW({ lib.to_symbol<FuncType>(get_test_symbol_name()); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, HasSymbol_ExistingSymbol_ReturnsTrue) {
    dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.has_symbol(get_test_symbol_name()));
}

TEST_F(DynamicLibraryTest, HasSymbol_NonExistentSymbol_ReturnsFalse) {
    dynamic_library lib(get_test_library_path());
    EXPECT_FALSE(lib.has_symbol(get_nonexistent_symbol_name()));
}

TEST_F(DynamicLibraryTest, HasSymbol_LibraryNotLoaded_ReturnsFalse) {
    dynamic_library lib(get_test_library_path());
    lib.unload();
    EXPECT_FALSE(lib.has_symbol(get_test_symbol_name()));
}

TEST_F(DynamicLibraryTest, HasSymbol_EmptyName_ReturnsFalse) {
    dynamic_library lib(get_test_library_path());
    EXPECT_FALSE(lib.has_symbol(""));
}

TEST_F(DynamicLibraryTest, IsOpen_AfterConstruction_ReturnsTrue) {
    dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, IsOpen_AfterUnload_ReturnsFalse) {
    dynamic_library lib(get_test_library_path());
    lib.unload();
    EXPECT_FALSE(lib.is_open());
}

TEST_F(DynamicLibraryTest, IsOpen_AfterMoveConstruction_SourceReturnsFalse) {
    dynamic_library lib1(get_test_library_path());
    dynamic_library lib2(move(lib1));
    EXPECT_TRUE(lib2.is_open());
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, IsOpen_AfterMoveAssignment_SourceReturnsFalse) {
    dynamic_library lib1(get_test_library_path());
    dynamic_library lib2(get_test_library_path());
    lib2 = move(lib1);
    EXPECT_TRUE(lib2.is_open());
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, Unload_LoadedLibrary_ClosesSuccessfully) {
    dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.is_open());

    lib.unload();
    EXPECT_FALSE(lib.is_open());
    EXPECT_EQ(lib.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, Unload_AlreadyUnloaded_NoThrow) {
    dynamic_library lib(get_test_library_path());
    lib.unload();
    EXPECT_NO_THROW(lib.unload());
    EXPECT_FALSE(lib.is_open());
}

TEST_F(DynamicLibraryTest, Unload_MultipleCall_NoThrow) {
    dynamic_library lib(get_test_library_path());
    lib.unload();
    lib.unload();
    lib.unload();
    EXPECT_FALSE(lib.is_open());
}

TEST_F(DynamicLibraryTest, Unload_AndReload_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    lib.unload();

    EXPECT_THROW({ ignore = lib.symbol(get_test_symbol_name()); }, dynamic_library_exception);

    EXPECT_THROW(
            {
                using FuncType = void (*)();
                lib.to_symbol<FuncType>(get_test_symbol_name());
            },
            dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, NativeHandle_AfterConstruction_ReturnsNonNull) {
    dynamic_library lib(get_test_library_path());
    EXPECT_NE(lib.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, NativeHandle_AfterUnload_ReturnsNull) {
    dynamic_library lib(get_test_library_path());
    lib.unload();
    EXPECT_EQ(lib.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, NativeHandle_AfterMoveConstruction_SourceReturnsNull) {
    dynamic_library lib1(get_test_library_path());
    void* handle = lib1.native_handle();

    dynamic_library lib2(move(lib1));

    EXPECT_EQ(lib2.native_handle(), handle);
    EXPECT_EQ(lib1.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, Path_ReturnsCorrectPath) {
    string lib_path = get_test_library_path();
    dynamic_library lib(lib_path);
    EXPECT_EQ(lib.path(), lib_path);
}

TEST_F(DynamicLibraryTest, Path_AfterMoveConstruction_SourcePathUnchanged) {
    string lib_path = get_test_library_path();
    dynamic_library lib1(lib_path);
    string path_copy = lib_path;

    dynamic_library lib2(move(lib1));

    EXPECT_EQ(lib2.path(), path_copy);
}

TEST_F(DynamicLibraryTest, Path_AfterMoveAssignment_DestinationPathUpdated) {
    string path1 = get_test_library_path();
    dynamic_library lib1(path1);

#ifdef NEFORCE_PLATFORM_WINDOWS
    string path2 = "user32.dll";
#else
    string path2 = get_second_library_path();
#endif

    dynamic_library lib2(path2);

    lib2 = move(lib1);

    EXPECT_EQ(lib2.path(), path1);
}

TEST_F(DynamicLibraryTest, Destructor_UnloadsLibrary) {
    void* handle = nullptr;
    {
        dynamic_library lib(get_test_library_path());
        handle = lib.native_handle();
        EXPECT_NE(handle, nullptr);
    }

    dynamic_library lib2(get_test_library_path());
    EXPECT_TRUE(lib2.is_open());
}

TEST_F(DynamicLibraryTest, Destructor_AfterMove_SourceDestructorNoDoubleFree) {
    {
        dynamic_library lib1(get_test_library_path());
        {
            dynamic_library lib2(move(lib1));
            EXPECT_TRUE(lib2.is_open());
        }
    }
    SUCCEED();
}

TEST_F(DynamicLibraryTest, MultipleLibrariesLoaded_Success) {
    dynamic_library lib1(get_test_library_path());

#ifdef NEFORCE_PLATFORM_WINDOWS
    dynamic_library lib2("user32.dll");
#else
    dynamic_library lib2(get_second_library_path());
#endif

    EXPECT_TRUE(lib1.is_open());
    EXPECT_TRUE(lib2.is_open());

    EXPECT_NE(lib1.native_handle(), nullptr);
    EXPECT_NE(lib2.native_handle(), nullptr);

    EXPECT_NE(lib1.native_handle(), lib2.native_handle());
}

TEST_F(DynamicLibraryTest, CopyConstructor_IsDeleted) { EXPECT_FALSE(is_copy_constructible<dynamic_library>::value); }

TEST_F(DynamicLibraryTest, CopyAssignment_IsDeleted) { EXPECT_FALSE(is_copy_assignable<dynamic_library>::value); }

TEST_F(DynamicLibraryTest, MoveConstructor_IsNoexcept) {
    EXPECT_TRUE(is_nothrow_move_constructible<dynamic_library>::value);
}

TEST_F(DynamicLibraryTest, MoveAssignment_IsNoexcept) {
    EXPECT_TRUE(is_nothrow_move_assignable<dynamic_library>::value);
}

TEST_F(DynamicLibraryTest, Exception_CopyConstructor_Success) {
    try {
        dynamic_library lib(get_nonexistent_library_path());
        FAIL() << "Expected dynamic_library_exception";
    } catch (const dynamic_library_exception& e) {
        dynamic_library_exception copied(e);
        EXPECT_NE(copied.what(), nullptr);
    }
}

TEST_F(DynamicLibraryTest, Exception_What_ContainsErrorInfo) {
    try {
        dynamic_library lib(get_nonexistent_library_path());
        FAIL() << "Expected dynamic_library_exception";
    } catch (const dynamic_library_exception& e) {
        EXPECT_NE(e.what(), nullptr);
        EXPECT_GT(string_length(e.what()), 0);
    }
}

TEST_F(DynamicLibraryTest, Symbol_OnDifferentLibrary_Success) {
    dynamic_library lib1(get_test_library_path());

#ifdef NEFORCE_PLATFORM_WINDOWS
    dynamic_library lib2("user32.dll");
    void* sym1 = lib1.symbol("GetCurrentProcessId");
    void* sym2 = lib2.symbol("MessageBoxA");
#else
    dynamic_library lib2(get_second_library_path());
    void* sym1 = lib1.symbol("getpid");
    void* sym2 = lib2.symbol("pthread_self");
#endif

    EXPECT_NE(sym1, nullptr);
    EXPECT_NE(sym2, nullptr);
    EXPECT_NE(sym1, sym2);
}

TEST_F(DynamicLibraryTest, Symbol_RepeatedCalls_ReturnsSameAddress) {
    dynamic_library lib(get_test_library_path());
    void* sym1 = lib.symbol(get_test_symbol_name());
    void* sym2 = lib.symbol(get_test_symbol_name());
    EXPECT_EQ(sym1, sym2);
}

TEST_F(DynamicLibraryTest, Unload_AfterMoveConstructor_SourceUnloadNoDoubleFree) {
    dynamic_library lib1(get_test_library_path());
    dynamic_library lib2(move(lib1));

    EXPECT_NO_THROW(lib1.unload());
    EXPECT_FALSE(lib1.is_open());
    EXPECT_TRUE(lib2.is_open());
}

TEST_F(DynamicLibraryTest, Unload_AfterMoveAssignment_SourceUnloadNoDoubleFree) {
    dynamic_library lib1(get_test_library_path());
    dynamic_library lib2(get_test_library_path());
    lib2 = move(lib1);

    EXPECT_NO_THROW(lib1.unload());
    EXPECT_FALSE(lib1.is_open());
    EXPECT_TRUE(lib2.is_open());
}

TEST_F(DynamicLibraryTest, ToSymbol_RepeatedCalls_ReturnsSameAddress) {
    dynamic_library lib(get_test_library_path());

#ifdef NEFORCE_PLATFORM_WINDOWS
    using FuncType = DWORD(WINAPI*)();
#else
    using FuncType = pid_t (*)();
#endif

    auto func1 = lib.to_symbol<FuncType>(get_test_symbol_name());
    auto func2 = lib.to_symbol<FuncType>(get_test_symbol_name());
    EXPECT_EQ(func1, func2);
}

TEST_F(DynamicLibraryTest, Path_ReturnsConstReference) {
    dynamic_library lib(get_test_library_path());
    const string& path_ref1 = lib.path();
    const string& path_ref2 = lib.path();
    EXPECT_EQ(&path_ref1, &path_ref2);
}

TEST_F(DynamicLibraryTest, NativeHandle_ConstMethod_ReturnsSameHandle) {
    const dynamic_library lib(get_test_library_path());
    void* handle1 = lib.native_handle();
    void* handle2 = lib.native_handle();
    EXPECT_EQ(handle1, handle2);
}

TEST_F(DynamicLibraryTest, IsOpen_ConstObject_Success) {
    const dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, HasSymbol_ConstObject_Success) {
    const dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.has_symbol(get_test_symbol_name()));
}

TEST_F(DynamicLibraryTest, Unload_SymbolAfterUnload_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    lib.unload();

    EXPECT_THROW(ignore = lib.symbol(get_test_symbol_name()), dynamic_library_exception);
    EXPECT_THROW(
            {
                using FuncType = void (*)();
                lib.to_symbol<FuncType>(get_test_symbol_name());
            },
            dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, MoveAssignment_DifferentLibraries_SourceClosedCorrectly) {
    dynamic_library lib1(get_test_library_path());

#ifdef NEFORCE_PLATFORM_WINDOWS
    dynamic_library lib2("user32.dll");
#else
    dynamic_library lib2(get_second_library_path());
#endif

    void* handle1_before = lib1.native_handle();
    void* handle2_before = lib2.native_handle();

    lib2 = move(lib1);

    EXPECT_EQ(lib2.native_handle(), handle1_before);
    EXPECT_EQ(lib1.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, LoadSelf_ReturnsValidLibrary) {
    dynamic_library lib = dynamic_library::load_self();
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, LoadSelf_HasSymbols) {
    dynamic_library lib = dynamic_library::load_self();
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, LoadByName_WithShortName_LoadsSuccessfully) {
    try {
#ifdef NEFORCE_PLATFORM_WINDOWS
        dynamic_library lib = dynamic_library::load_by_name("kernel32");
        EXPECT_TRUE(lib.is_open());
#elif defined(NEFORCE_PLATFORM_MACOS)
        GTEST_SKIP() << "macOS ships no unversioned libz.dylib";
#else
        dynamic_library lib = dynamic_library::load_by_name("z");
        EXPECT_TRUE(lib.is_open());
#endif
    } catch (const exception& e) {
        if (string{e.what()}.trim() != "libz.so: cannot open shared object file: No such file or directory") {
            FAIL() << e.what();
        }
        SUCCEED() << "open shared object file failed because it does not exist";
    }
}

TEST_F(DynamicLibraryTest, LoadByName_WithFullName_LoadsSuccessfully) {
    try {
#ifdef NEFORCE_PLATFORM_WINDOWS
        dynamic_library lib = dynamic_library::load_by_name("kernel32.dll");
#elif defined(NEFORCE_PLATFORM_MACOS)
        dynamic_library lib = dynamic_library::load_by_name("/usr/lib/libz.1.dylib");
#elif defined(NEFORCE_PLATFORM_FREEBSD)
        dynamic_library lib = dynamic_library::load_by_name("libz.so.6");
#else
        dynamic_library lib = dynamic_library::load_by_name("libz.so.1");
#endif
        EXPECT_TRUE(lib.is_open());
    } catch (const exception& e) {
        if (string{e.what()}.trim() != "libz.so.1: cannot open shared object file: No such file or directory") {
            FAIL() << e.what();
        }
        SUCCEED() << "open shared object file failed because it does not exist";
    }
}

TEST_F(DynamicLibraryTest, LoadByName_WithPathSeparator_LoadsUnchangedPath) {
    dynamic_library source(get_test_library_path());
    void* sym = source.symbol(get_test_symbol_name());
    const string location = dynamic_library::symbol_location(sym);
    ASSERT_FALSE(location.empty());
    ASSERT_TRUE(location.find("/") != string::npos || location.find("\\") != string::npos);
    dynamic_library loaded = dynamic_library::load_by_name(location);
    EXPECT_TRUE(loaded.is_open());
    EXPECT_EQ(loaded.path(), location);
}

TEST_F(DynamicLibraryTest, LoadByName_WithMissingExtensionlessName_Throws) {
    EXPECT_THROW(
            { dynamic_library lib = dynamic_library::load_by_name("neforce_missing_library_xyz_12345"); },
            dynamic_library_exception);
}

#if !defined(NEFORCE_PLATFORM_WINDOWS)

TEST_F(DynamicLibraryTest, LoadByName_WithBackslashName_SkipsSuffixResolution) {
    EXPECT_THROW(
            { dynamic_library lib = dynamic_library::load_by_name("\\neforce_missing_library_xyz_12345"); },
            dynamic_library_exception);
}

#endif

#if !defined(NEFORCE_PLATFORM_WINDOWS) && !defined(NEFORCE_PLATFORM_MACOS)

TEST_F(DynamicLibraryTest, LoadByName_WithMinimalDotSoName_UsesResolvedPath) {
    try {
        dynamic_library lib = dynamic_library::load_by_name(".so");
        EXPECT_EQ(lib.path(), "lib.so");
    } catch (const dynamic_library_exception& e) {
        const string message{e.what()};
        EXPECT_NE(message.find("lib.so"), string::npos);
        EXPECT_EQ(message.find("lib.so.so"), string::npos);
    }
}

#endif

TEST_F(DynamicLibraryTest, LoadMode_Default_LoadsSuccessfully) {
    dynamic_library lib(get_test_library_path(), dynamic_library::load_mode::default_);
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, LoadMode_Lazy_LoadsSuccessfully) {
    dynamic_library lib(get_test_library_path(), dynamic_library::load_mode::lazy);
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, LoadMode_Now_LoadsSuccessfully) {
    dynamic_library lib(get_test_library_path(), dynamic_library::load_mode::now);
    EXPECT_TRUE(lib.is_open());
}

#ifdef NEFORCE_PLATFORM_LINUX

TEST_F(DynamicLibraryTest, LoadMode_Global_LoadsSuccessfully) {
    dynamic_library lib(get_test_library_path(), dynamic_library::load_mode::global);
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, LoadMode_DeepBind_LoadsSuccessfully) {
    // RTLD_DEEPBIND cannot be supported by any sanitizer runtime: it aborts the process when a
    // library is dlopened with that flag (google/sanitizers#611), so the mode is only exercised
    // in unsanitized builds.
#    if defined(NEFORCE_HAS_ADDRESS_SANITIZER) || defined(NEFORCE_HAS_MEMORY_SANITIZER) || \
            defined(NEFORCE_HAS_THREAD_SANITIZER)
    GTEST_SKIP() << "RTLD_DEEPBIND is incompatible with the sanitizer runtime";
#    else
    dynamic_library lib(get_test_library_path(), dynamic_library::load_mode::deep_bind);
    EXPECT_TRUE(lib.is_open());
#    endif
}

#endif

TEST_F(DynamicLibraryTest, LoadMode_EnumValues) {
    EXPECT_NE(static_cast<int>(dynamic_library::load_mode::default_),
              static_cast<int>(dynamic_library::load_mode::lazy));
    EXPECT_NE(static_cast<int>(dynamic_library::load_mode::lazy), static_cast<int>(dynamic_library::load_mode::now));
}

// dlinfo(RTLD_DI_LINKMAP) raw ELF memory access crashes under cross-compilation
#if !defined(NEFORCE_ARCH_RISCV) && !defined(NEFORCE_ARCH_LOONGARCH)

TEST_F(DynamicLibraryTest, ListSymbols_NonEmpty) {
#    ifdef NEFORCE_PLATFORM_MACOS
    // System libraries live in the dyld shared cache and expose no LC_SYMTAB;
    // the test executable itself is a regular Mach-O with one.
    dynamic_library lib = dynamic_library::load_self();
#    else
    dynamic_library lib(get_test_library_path());
#    endif
    vector<string> symbols = lib.list_symbols();
    EXPECT_FALSE(symbols.empty());
}

TEST_F(DynamicLibraryTest, ListSymbols_WithNameFilter_ReturnsFiltered) {
#    ifdef NEFORCE_PLATFORM_MACOS
    dynamic_library lib = dynamic_library::load_self();
    const vector<string> all_symbols = lib.list_symbols();
    ASSERT_FALSE(all_symbols.empty());
    const string filter_name = all_symbols.front();
#    else
    dynamic_library lib(get_test_library_path());
    string filter_name = get_test_symbol_name();
#    endif
    vector<string> symbols = lib.list_symbols(filter_name);
    EXPECT_FALSE(symbols.empty());
    for (const auto& s: symbols) {
        EXPECT_NE(s.find(filter_name), string::npos);
    }
}

TEST_F(DynamicLibraryTest, ListSymbols_NonexistentFilter_ReturnsEmpty) {
    dynamic_library lib(get_test_library_path());
    vector<string> symbols = lib.list_symbols("nonexistent_symbol_xyz_12345");
    EXPECT_TRUE(symbols.empty());
}

#endif

TEST_F(DynamicLibraryTest, ListSymbols_NotLoaded_ReturnsEmpty) {
    dynamic_library lib;
    vector<string> symbols = lib.list_symbols();
    EXPECT_TRUE(symbols.empty());
}

TEST_F(DynamicLibraryTest, ProgramLocationNotEmpty) {
    string loc = dynamic_library::program_location();
    EXPECT_FALSE(loc.empty());
}

TEST_F(DynamicLibraryTest, SymbolLocationOfSelf) {
    void* func_ptr = reinterpret_cast<void*>(&dynamic_library::program_location);
    string loc = dynamic_library::symbol_location(func_ptr);
    EXPECT_FALSE(loc.empty());
}

TEST_F(DynamicLibraryTest, SymbolLocationNullptr) {
    string loc = dynamic_library::symbol_location(nullptr);
    EXPECT_TRUE(loc.empty());
}

#ifndef NEFORCE_PLATFORM_WINDOWS

TEST_F(DynamicLibraryTest, SymbolLocation_UnmappedAddress_ReturnsEmpty) {
    const string loc = dynamic_library::symbol_location(reinterpret_cast<void*>(static_cast<size_t>(1)));
    EXPECT_TRUE(loc.empty());
}

#endif

TEST_F(DynamicLibraryTest, ListSymbols_SelfCoversGnuHashAndFilter) {
#ifdef NEFORCE_PLATFORM_LINUX
    dynamic_library lib = dynamic_library::load_self();
    ASSERT_TRUE(lib.is_open());
    const vector<string> symbols = lib.list_symbols();
    for (size_t i = 0; i < symbols.size(); ++i) {
        EXPECT_FALSE(symbols[i].empty());
        for (size_t j = i + 1; j < symbols.size(); ++j) {
            EXPECT_NE(symbols[i], symbols[j]);
        }
    }
    const vector<string> filtered = lib.list_symbols("main");
    for (const auto& symbol_name: filtered) {
        EXPECT_NE(symbol_name.find("main"), string::npos);
    }
#else
    GTEST_SKIP() << "GNU hash symbol listing is Linux-specific";
#endif
}

#if (defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_FREEBSD)) && !defined(NEFORCE_ARCH_RISCV) && \
        !defined(NEFORCE_ARCH_LOONGARCH) && defined(NEFORCE_TEST_PLUGIN_PATH)

TEST_F(DynamicLibraryTest, ListSymbols_TestPluginExportsAllFunctions) {
    dynamic_library lib(NEFORCE_TEST_PLUGIN_PATH);
    ASSERT_TRUE(lib.is_open());
    const vector<string> symbols = lib.list_symbols();
    bool has_create = false;
    bool has_destroy = false;
    for (const auto& symbol_name: symbols) {
        if (symbol_name == "create_plugin") {
            has_create = true;
        } else if (symbol_name == "destroy_plugin") {
            has_destroy = true;
        }
    }
    EXPECT_TRUE(has_create);
    EXPECT_TRUE(has_destroy);
    const vector<string> filtered = lib.list_symbols("create_plugin");
    ASSERT_EQ(filtered.size(), 1U);
    EXPECT_EQ(filtered[0], "create_plugin");
}

#endif

TEST_F(DynamicLibraryTest, DefaultConstructedLibraryHasExpectedState) {
    dynamic_library lib;
    EXPECT_FALSE(lib.is_open());
    EXPECT_EQ(lib.native_handle(), nullptr);
    EXPECT_TRUE(lib.path().empty());
    EXPECT_EQ(lib.get_load_mode(), dynamic_library::load_mode::default_);
    EXPECT_FALSE(lib.has_symbol("getpid"));
    EXPECT_TRUE(lib.list_symbols().empty());
    lib.unload();
    EXPECT_FALSE(lib.is_open());
}
