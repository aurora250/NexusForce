#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SystemExceptionTest, CarriesErrorCodeAndInfo) {
    const error_code ec = make_error_code(errc::permission_denied);
    const system_exception ex("access denied", ec);
    EXPECT_STREQ(ex.what(), "access denied");
    EXPECT_EQ(ex.code(), ec);
    EXPECT_STREQ(ex.type(), "system_exception");
}

TEST(SystemExceptionTest, DefaultCodeComesFromLastErrorCategory) {
    const system_exception ex("message");
    EXPECT_STREQ(ex.what(), "message");
    EXPECT_EQ(&ex.code().category(), &system_category());
}

TEST(SystemExceptionTest, ConstructFromCodeOnly) {
    const system_exception ex(make_error_code(errc::timed_out));
    EXPECT_EQ(ex.code(), make_error_code(errc::timed_out));
    EXPECT_STREQ(ex.type(), "system_exception");
}

TEST(SystemExceptionTest, DerivedTypesReportOwnType) {
    EXPECT_STREQ(device_exception("d").type(), "device_exception");
    EXPECT_STREQ(file_exception("f").type(), "file_exception");
}

TEST(SystemExceptionTest, DerivedExceptionsCarryCode) {
    const error_code ec = make_error_code(errc::io_error);
    const device_exception de("dev", ec);
    EXPECT_EQ(de.code(), ec);
    const file_exception fe("file", ec);
    EXPECT_EQ(fe.code(), ec);
}

TEST(SystemExceptionTest, CopyFromExceptionPreservesInfo) {
    const file_exception fe("original");
    const system_exception se(fe);
    EXPECT_STREQ(se.what(), "original");
}

TEST(SystemExceptionTest, ThrowAndCatchPreservesCode) {
    try {
        NEFORCE_THROW_EXCEPTION(system_exception("boom", make_error_code(errc::connection_reset)));
    } catch (const system_exception& e) {
        EXPECT_EQ(e.code(), make_error_code(errc::connection_reset));
        EXPECT_STREQ(e.what(), "boom");
        return;
    }
    FAIL() << "system_exception was not thrown";
}

TEST(SystemExceptionTest, ClonePreservesConcreteTypeAndCode) {
    const error_code ec = make_error_code(errc::io_error);
    const system_exception base("base", ec);
    unique_ptr<exception> base_clone(base.clone());
    ASSERT_NE(base_clone, nullptr);
    EXPECT_STREQ(base_clone->type(), "system_exception");
    EXPECT_STREQ(base_clone->what(), "base");
    const device_exception device("device", ec);
    unique_ptr<exception> device_clone(device.clone());
    ASSERT_NE(device_clone, nullptr);
    EXPECT_STREQ(device_clone->type(), "device_exception");
    const file_exception file("file", ec);
    unique_ptr<exception> file_clone(file.clone());
    ASSERT_NE(file_clone, nullptr);
    EXPECT_STREQ(file_clone->type(), "file_exception");
}

TEST(SystemExceptionTest, ConstructFromBaseException) {
    const value_exception source("base info");
    const system_exception copied(static_cast<const exception&>(source));
    EXPECT_STREQ(copied.what(), "base info");
    EXPECT_STREQ(copied.type(), "system_exception");
}
