#include <NeForce/network/util/mail_address.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(MailAddressTest, ParsePlainAddress) {
    auto mail = mail_address::parse("User.Name+tag@Example.COM");
    ASSERT_TRUE(mail);
    EXPECT_TRUE(mail->is_valid());
    EXPECT_EQ(mail->local_part(), "User.Name+tag");
    EXPECT_EQ(mail->domain(), "example.com");
    EXPECT_EQ(mail->to_string(), "User.Name+tag@example.com");
}

TEST(MailAddressTest, ParseAngleBracketsAndWhitespace) {
    auto mail = mail_address::parse("  <user@example.com>  ");
    ASSERT_TRUE(mail);
    EXPECT_EQ(mail->to_string(), "user@example.com");
}

TEST(MailAddressTest, ParseQuotedLocalPart) {
    auto mail = mail_address::parse("\"a b\\\"c\"@example.com");
    ASSERT_TRUE(mail);
    EXPECT_EQ(mail->local_part(), "\"a b\\\"c\"");
    EXPECT_EQ(mail->to_string(), "\"a b\\\"c\"@example.com");
}

TEST(MailAddressTest, RejectsMalformedAddresses) {
    EXPECT_FALSE(mail_address::parse(""));
    EXPECT_FALSE(mail_address::parse("user"));
    EXPECT_FALSE(mail_address::parse("@example.com"));
    EXPECT_FALSE(mail_address::parse("user@"));
    EXPECT_FALSE(mail_address::parse(".user@example.com"));
    EXPECT_FALSE(mail_address::parse("user..name@example.com"));
    EXPECT_FALSE(mail_address::parse("user@-example.com"));
    EXPECT_FALSE(mail_address::parse("user@example-.com"));
    EXPECT_FALSE(mail_address::parse("user@example..com"));
    EXPECT_FALSE(mail_address::parse("user@example.com\r\nBcc: evil@example.com"));
    EXPECT_FALSE(mail_address::parse("Name <user@example.com>"));
}

TEST(MailAddressTest, Equality) {
    auto first = mail_address::parse("user@EXAMPLE.com");
    auto second = mail_address::parse("user@example.com");
    auto third = mail_address::parse("other@example.com");
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    ASSERT_TRUE(third);
    EXPECT_EQ(*first, *second);
    EXPECT_NE(*first, *third);
}

TEST(MailAddressTest, FromStringThrowsOnInvalid) {
    EXPECT_THROW(ignore = mail_address::from_string("not-an-address"), value_exception);
}
