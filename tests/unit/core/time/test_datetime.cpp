#include <NeForce/core/time/datetime.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(DateTest, DefaultConstructor) {
    dates d;
    EXPECT_EQ(d.year().count(), 1970);
    EXPECT_EQ(d.month().count(), 1);
    EXPECT_EQ(d.day().count(), 1);
    EXPECT_TRUE(d.is_valid());
}

TEST(DateTest, ValidConstructor) {
    dates d(2024, 6, 15);
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 15);
    EXPECT_TRUE(d.is_valid());
}

TEST(DateTest, InvalidConstructorYearLow) {
    dates d(1800, 1, 1);
    EXPECT_EQ(d.year().count(), 1970);
    EXPECT_EQ(d.month().count(), 1);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, InvalidConstructorYearHigh) {
    dates d(10000, 1, 1);
    EXPECT_EQ(d.year().count(), 1970);
    EXPECT_EQ(d.month().count(), 1);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, InvalidConstructorMonthLow) {
    dates d(2024, 0, 1);
    EXPECT_EQ(d.year().count(), 1970);
    EXPECT_EQ(d.month().count(), 1);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, InvalidConstructorMonthHigh) {
    dates d(2024, 13, 1);
    EXPECT_EQ(d.year().count(), 1970);
    EXPECT_EQ(d.month().count(), 1);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, InvalidConstructorDayLow) {
    dates d(2024, 6, 0);
    EXPECT_EQ(d.year().count(), 1970);
    EXPECT_EQ(d.month().count(), 1);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, InvalidConstructorDayHigh) {
    dates d(2024, 6, 31);
    EXPECT_EQ(d.year().count(), 1970);
    EXPECT_EQ(d.month().count(), 1);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, CopyConstructor) {
    dates d1(2024, 6, 15);
    dates d2(d1);
    EXPECT_EQ(d2.year().count(), 2024);
    EXPECT_EQ(d2.month().count(), 6);
    EXPECT_EQ(d2.day().count(), 15);
}

TEST(DateTest, CopyAssignment) {
    dates d1(2024, 6, 15);
    dates d2;
    d2 = d1;
    EXPECT_EQ(d2.year().count(), 2024);
    EXPECT_EQ(d2.month().count(), 6);
    EXPECT_EQ(d2.day().count(), 15);
}

TEST(DateTest, MoveConstructor) {
    dates d1(2024, 6, 15);
    dates d2(move(d1));
    EXPECT_EQ(d2.year().count(), 2024);
    EXPECT_EQ(d2.month().count(), 6);
    EXPECT_EQ(d2.day().count(), 15);
}

TEST(DateTest, MoveAssignment) {
    dates d1(2024, 6, 15);
    dates d2;
    d2 = move(d1);
    EXPECT_EQ(d2.year().count(), 2024);
    EXPECT_EQ(d2.month().count(), 6);
    EXPECT_EQ(d2.day().count(), 15);
}

TEST(DateTest, IsValidStatic) {
    EXPECT_TRUE(dates::is_valid(2024, 6, 15));
    EXPECT_FALSE(dates::is_valid(1800, 1, 1));
    EXPECT_FALSE(dates::is_valid(10000, 1, 1));
    EXPECT_FALSE(dates::is_valid(2024, 0, 1));
    EXPECT_FALSE(dates::is_valid(2024, 13, 1));
    EXPECT_FALSE(dates::is_valid(2024, 6, 0));
    EXPECT_FALSE(dates::is_valid(2024, 6, 31));
    EXPECT_FALSE(dates::is_valid(2023, 2, 29));
}

TEST(DateTest, IsValidMember) {
    dates d(2024, 6, 15);
    EXPECT_TRUE(d.is_valid());
    dates d2(1800, 1, 1);
    EXPECT_TRUE(d2.is_valid()); // auto set default
}

TEST(DateTest, Epoch) {
    dates d = dates::epoch();
    EXPECT_EQ(d.year().count(), 1970);
    EXPECT_EQ(d.month().count(), 1);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, IsLeapYear) {
    EXPECT_TRUE(dates::is_leap_year(2024));
    EXPECT_TRUE(dates::is_leap_year(2000));
    EXPECT_FALSE(dates::is_leap_year(1900));
    EXPECT_FALSE(dates::is_leap_year(2023));
    EXPECT_TRUE(dates::is_leap_year(2020));
    EXPECT_FALSE(dates::is_leap_year(2100));
}

TEST(DateTest, DaysOfWeek) {
    dates d1(2024, 1, 1);
    EXPECT_EQ(d1.days_of_week().count(), 1);

    dates d2(2024, 1, 7);
    EXPECT_EQ(d2.days_of_week().count(), 0);

    dates d3(2024, 6, 15);
    EXPECT_EQ(d3.days_of_week().count(), 6);

    dates d4(2023, 2, 28);
    EXPECT_EQ(d4.days_of_week().count(), 2);

    dates d5(2023, 3, 1);
    EXPECT_EQ(d5.days_of_week().count(), 3);

    dates d6(1970, 1, 1);
    EXPECT_EQ(d6.days_of_week().count(), 4);
}

TEST(DateTest, DaysOfMonth) {
    EXPECT_EQ(dates::days_of_month(2024, 1).count(), 31);
    EXPECT_EQ(dates::days_of_month(2024, 2).count(), 29);
    EXPECT_EQ(dates::days_of_month(2023, 2).count(), 28);
    EXPECT_EQ(dates::days_of_month(2024, 4).count(), 30);
    EXPECT_EQ(dates::days_of_month(2024, 6).count(), 30);
    EXPECT_EQ(dates::days_of_month(2024, 12).count(), 31);
    EXPECT_EQ(dates::days_of_month(2000, 2).count(), 29);
    EXPECT_EQ(dates::days_of_month(1900, 2).count(), 28);
}

TEST(DateTest, DaysOfYear) {
    dates d1(2024, 1, 1);
    EXPECT_EQ(d1.days_of_year().count(), 1);

    dates d2(2024, 12, 31);
    EXPECT_EQ(d2.days_of_year().count(), 366);

    dates d3(2023, 12, 31);
    EXPECT_EQ(d3.days_of_year().count(), 365);

    dates d4(2024, 2, 29);
    EXPECT_EQ(d4.days_of_year().count(), 60);

    dates d5(2023, 2, 28);
    EXPECT_EQ(d5.days_of_year().count(), 59);
}

TEST(DateTest, JulianDayConversion) {
    dates d1(1970, 1, 1);
    days jd1 = d1.to_julian_day();
    dates d1_back = dates::from_julian_day(jd1);
    EXPECT_EQ(d1_back.year().count(), 1970);
    EXPECT_EQ(d1_back.month().count(), 1);
    EXPECT_EQ(d1_back.day().count(), 1);

    dates d2(2024, 6, 15);
    days jd2 = d2.to_julian_day();
    dates d2_back = dates::from_julian_day(jd2);
    EXPECT_EQ(d2_back.year().count(), 2024);
    EXPECT_EQ(d2_back.month().count(), 6);
    EXPECT_EQ(d2_back.day().count(), 15);

    dates d3(1900, 1, 1);
    days jd3 = d3.to_julian_day();
    dates d3_back = dates::from_julian_day(jd3);
    EXPECT_EQ(d3_back.year().count(), 1900);
    EXPECT_EQ(d3_back.month().count(), 1);
    EXPECT_EQ(d3_back.day().count(), 1);

    dates d4(9999, 12, 31);
    days jd4 = d4.to_julian_day();
    dates d4_back = dates::from_julian_day(jd4);
    EXPECT_EQ(d4_back.year().count(), 9999);
    EXPECT_EQ(d4_back.month().count(), 12);
    EXPECT_EQ(d4_back.day().count(), 31);
}

TEST(DateTest, Clear) {
    dates d(2024, 6, 15);
    d.clear();
    EXPECT_EQ(d.year().count(), 1970);
    EXPECT_EQ(d.month().count(), 1);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, EqualTo) {
    dates d1(2024, 6, 15);
    dates d2(2024, 6, 15);
    dates d3(2024, 6, 16);
    EXPECT_TRUE(d1.equal_to(d2));
    EXPECT_FALSE(d1.equal_to(d3));
    EXPECT_TRUE(d1 == d2);
    EXPECT_FALSE(d1 == d3);
    EXPECT_TRUE(d1 != d3);
    EXPECT_FALSE(d1 != d2);
}

TEST(DateTest, LessThan) {
    dates d1(2024, 6, 15);
    dates d2(2024, 6, 16);
    dates d3(2024, 7, 1);
    dates d4(2025, 1, 1);
    EXPECT_TRUE(d1.less_than(d2));
    EXPECT_TRUE(d1.less_than(d3));
    EXPECT_TRUE(d1.less_than(d4));
    EXPECT_FALSE(d2.less_than(d1));
    EXPECT_TRUE(d1 < d2);
    EXPECT_TRUE(d1 <= d1);
    EXPECT_TRUE(d1 >= d1);
    EXPECT_TRUE(d2 > d1);
}

TEST(DateTest, AddDaysSimple) {
    dates d(2024, 6, 15);
    d += 1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 16);

    d += 14;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 30);

    d += 1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 7);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, AddDaysCrossMonth) {
    dates d(2024, 1, 31);
    d += 1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 2);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, AddDaysCrossYear) {
    dates d(2024, 12, 31);
    d += 1;
    EXPECT_EQ(d.year().count(), 2025);
    EXPECT_EQ(d.month().count(), 1);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, AddDaysLeapYear) {
    dates d(2024, 2, 28);
    d += 1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 2);
    EXPECT_EQ(d.day().count(), 29);
    d += 1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 3);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, AddDaysNonLeapYear) {
    dates d(2023, 2, 28);
    d += 1;
    EXPECT_EQ(d.year().count(), 2023);
    EXPECT_EQ(d.month().count(), 3);
    EXPECT_EQ(d.day().count(), 1);
}

TEST(DateTest, AddDaysLarge) {
    dates d(1970, 1, 1);
    d += 20000;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 10);
    EXPECT_EQ(d.day().count(), 4);
}

TEST(DateTest, AddDaysZero) {
    dates d(2024, 6, 15);
    d += 0;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 15);
}

TEST(DateTest, AddDaysNegative) {
    dates d(2024, 6, 15);
    d += -1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 14);
}

TEST(DateTest, SubtractDaysSimple) {
    dates d(2024, 6, 15);
    d -= 1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 14);

    d -= 13;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 1);

    d -= 1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 5);
    EXPECT_EQ(d.day().count(), 31);
}

TEST(DateTest, SubtractDaysCrossMonth) {
    dates d(2024, 3, 1);
    d -= 1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 2);
    EXPECT_EQ(d.day().count(), 29);
}

TEST(DateTest, SubtractDaysCrossYear) {
    dates d(2025, 1, 1);
    d -= 1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 12);
    EXPECT_EQ(d.day().count(), 31);
}

TEST(DateTest, SubtractDaysNegative) {
    dates d(2024, 6, 15);
    d -= -1;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 16);
}

TEST(DateTest, OperatorPlusDays) {
    dates d(2024, 6, 15);
    dates d2 = d + 1;
    EXPECT_EQ(d2.year().count(), 2024);
    EXPECT_EQ(d2.month().count(), 6);
    EXPECT_EQ(d2.day().count(), 16);
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 15);
}

TEST(DateTest, OperatorMinusDays) {
    dates d(2024, 6, 15);
    dates d2 = d - 1;
    EXPECT_EQ(d2.year().count(), 2024);
    EXPECT_EQ(d2.month().count(), 6);
    EXPECT_EQ(d2.day().count(), 14);
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 15);
}

TEST(DateTest, PreIncrement) {
    dates d(2024, 6, 15);
    ++d;
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 16);
}

TEST(DateTest, PostIncrement) {
    dates d(2024, 6, 15);
    dates d2 = d++;
    EXPECT_EQ(d2.year().count(), 2024);
    EXPECT_EQ(d2.month().count(), 6);
    EXPECT_EQ(d2.day().count(), 15);
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 16);
}

TEST(DateTest, DateDifference) {
    dates d1(2024, 6, 15);
    dates d2(2024, 6, 14);
    EXPECT_EQ(d1 - d2, days{1});
    EXPECT_EQ(d2 - d1, days{-1});

    dates d3(2025, 1, 1);
    dates d4(2024, 1, 1);
    EXPECT_EQ(d3 - d4, days{366});

    dates d5(2024, 1, 1);
    dates d6(2023, 1, 1);
    EXPECT_EQ(d5 - d6, days{365});
}

TEST(DateTest, Hash) {
    dates d1(2024, 6, 15);
    dates d2(2024, 6, 15);
    dates d3(2024, 6, 16);
    EXPECT_EQ(d1.to_hash(), d2.to_hash());
    EXPECT_NE(d1.to_hash(), d3.to_hash());
}

TEST(DateTest, ToString) {
    dates d(2024, 6, 15);
    EXPECT_EQ(d.to_string(), "2024-06-15");

    dates d2(1970, 1, 1);
    EXPECT_EQ(d2.to_string(), "1970-01-01");

    dates d3(9999, 12, 31);
    EXPECT_EQ(d3.to_string(), "9999-12-31");
}

TEST(DateTest, ParseValid) {
    dates d = dates::parse("2024-06-15");
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 15);
}

TEST(DateTest, ParseInvalidFormat) {
    EXPECT_THROW(ignore = dates::parse("2024/06/15"), value_exception);
    EXPECT_THROW(ignore = dates::parse("2024-06"), value_exception);
    EXPECT_THROW(ignore = dates::parse("2024-06-150"), value_exception);
}

TEST(DateTest, Swap) {
    dates d1(2024, 6, 15);
    dates d2(2023, 1, 1);
    d1.swap(d2);
    EXPECT_EQ(d1.year().count(), 2023);
    EXPECT_EQ(d1.month().count(), 1);
    EXPECT_EQ(d1.day().count(), 1);
    EXPECT_EQ(d2.year().count(), 2024);
    EXPECT_EQ(d2.month().count(), 6);
    EXPECT_EQ(d2.day().count(), 15);
}

TEST(TimeTest, DefaultConstructor) {
    using neforce::times;

    times t;
    EXPECT_EQ(t.hour().count(), 0);
    EXPECT_EQ(t.minute().count(), 0);
    EXPECT_EQ(t.second().count(), 0);
    EXPECT_TRUE(t.is_valid());
}

TEST(TimeTest, ValidConstructor) {
    using neforce::times;

    times t(14, 30, 45);
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 45);
    EXPECT_TRUE(t.is_valid());
}

TEST(TimeTest, InvalidConstructorHour) {
    using neforce::times;

    times t(24, 0, 0);
    EXPECT_EQ(t.hour().count(), 0);
    EXPECT_EQ(t.minute().count(), 0);
    EXPECT_EQ(t.second().count(), 0);
}

TEST(TimeTest, InvalidConstructorHourNegative) {
    using neforce::times;

    times t(-1, 0, 0);
    EXPECT_EQ(t.hour().count(), 0);
    EXPECT_EQ(t.minute().count(), 0);
    EXPECT_EQ(t.second().count(), 0);
}

TEST(TimeTest, InvalidConstructorMinute) {
    using neforce::times;

    times t(0, 60, 0);
    EXPECT_EQ(t.hour().count(), 0);
    EXPECT_EQ(t.minute().count(), 0);
    EXPECT_EQ(t.second().count(), 0);
}

TEST(TimeTest, InvalidConstructorSecond) {
    using neforce::times;

    times t(0, 0, 60);
    EXPECT_EQ(t.hour().count(), 0);
    EXPECT_EQ(t.minute().count(), 0);
    EXPECT_EQ(t.second().count(), 0);
}

TEST(TimeTest, CopyConstructor) {
    using neforce::times;

    times t1(14, 30, 45);
    times t2(t1);
    EXPECT_EQ(t2.hour().count(), 14);
    EXPECT_EQ(t2.minute().count(), 30);
    EXPECT_EQ(t2.second().count(), 45);
}

TEST(TimeTest, CopyAssignment) {
    using neforce::times;

    times t1(14, 30, 45);
    times t2;
    t2 = t1;
    EXPECT_EQ(t2.hour().count(), 14);
    EXPECT_EQ(t2.minute().count(), 30);
    EXPECT_EQ(t2.second().count(), 45);
}

TEST(TimeTest, MoveConstructor) {
    using neforce::times;

    times t1(14, 30, 45);
    times t2(move(t1));
    EXPECT_EQ(t2.hour().count(), 14);
    EXPECT_EQ(t2.minute().count(), 30);
    EXPECT_EQ(t2.second().count(), 45);
}

TEST(TimeTest, MoveAssignment) {
    using neforce::times;

    times t1(14, 30, 45);
    times t2;
    t2 = move(t1);
    EXPECT_EQ(t2.hour().count(), 14);
    EXPECT_EQ(t2.minute().count(), 30);
    EXPECT_EQ(t2.second().count(), 45);
}

TEST(TimeTest, IsValidStatic) {
    using neforce::times;

    EXPECT_TRUE(times::is_valid(0, 0, 0));
    EXPECT_TRUE(times::is_valid(23, 59, 59));
    EXPECT_FALSE(times::is_valid(24, 0, 0));
    EXPECT_FALSE(times::is_valid(-1, 0, 0));
    EXPECT_FALSE(times::is_valid(0, 60, 0));
    EXPECT_FALSE(times::is_valid(0, -1, 0));
    EXPECT_FALSE(times::is_valid(0, 0, 60));
    EXPECT_FALSE(times::is_valid(0, 0, -1));
}

TEST(TimeTest, IsValidMember) {
    using neforce::times;

    times t(14, 30, 45);
    EXPECT_TRUE(t.is_valid());
    times t2(24, 0, 0);
    EXPECT_TRUE(t2.is_valid()); // default
}

TEST(TimeTest, Clear) {
    using neforce::times;

    times t(14, 30, 45);
    t.clear();
    EXPECT_EQ(t.hour().count(), 0);
    EXPECT_EQ(t.minute().count(), 0);
    EXPECT_EQ(t.second().count(), 0);
}

TEST(TimeTest, ToSeconds) {
    using neforce::times;

    times t(0, 0, 0);
    EXPECT_EQ(t.to_seconds().count(), 0);

    times t2(0, 0, 1);
    EXPECT_EQ(t2.to_seconds().count(), 1);

    times t3(0, 1, 0);
    EXPECT_EQ(t3.to_seconds().count(), 60);

    times t4(1, 0, 0);
    EXPECT_EQ(t4.to_seconds().count(), 3600);

    times t5(23, 59, 59);
    EXPECT_EQ(t5.to_seconds().count(), 86399);

    times t6(14, 30, 45);
    EXPECT_EQ(t6.to_seconds().count(), 52245);
}

TEST(TimeTest, EqualTo) {
    using neforce::times;

    times t1(14, 30, 45);
    times t2(14, 30, 45);
    times t3(14, 30, 46);
    EXPECT_TRUE(t1.equal_to(t2));
    EXPECT_FALSE(t1.equal_to(t3));
    EXPECT_TRUE(t1 == t2);
    EXPECT_FALSE(t1 == t3);
    EXPECT_TRUE(t1 != t3);
    EXPECT_FALSE(t1 != t2);
}

TEST(TimeTest, LessThan) {
    using neforce::times;

    times t1(14, 30, 45);
    times t2(14, 30, 46);
    times t3(14, 31, 0);
    times t4(15, 0, 0);
    EXPECT_TRUE(t1.less_than(t2));
    EXPECT_TRUE(t1.less_than(t3));
    EXPECT_TRUE(t1.less_than(t4));
    EXPECT_FALSE(t2.less_than(t1));
    EXPECT_TRUE(t1 < t2);
    EXPECT_TRUE(t1 <= t1);
    EXPECT_TRUE(t1 >= t1);
    EXPECT_TRUE(t2 > t1);
}

TEST(TimeTest, AddSeconds) {
    using neforce::times;

    times t(14, 30, 45);
    t += 1;
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 46);

    t += 14;
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 31);
    EXPECT_EQ(t.second().count(), 0);

    t += 60;
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 32);
    EXPECT_EQ(t.second().count(), 0);

    t += 3600;
    EXPECT_EQ(t.hour().count(), 15);
    EXPECT_EQ(t.minute().count(), 32);
    EXPECT_EQ(t.second().count(), 0);
}

TEST(TimeTest, AddSecondsWrapAround) {
    using neforce::times;

    times t(23, 59, 59);
    t += 1;
    EXPECT_EQ(t.hour().count(), 0);
    EXPECT_EQ(t.minute().count(), 0);
    EXPECT_EQ(t.second().count(), 0);

    times t2(23, 59, 59);
    t2 += 2;
    EXPECT_EQ(t2.hour().count(), 0);
    EXPECT_EQ(t2.minute().count(), 0);
    EXPECT_EQ(t2.second().count(), 1);
}

TEST(TimeTest, AddSecondsNegative) {
    using neforce::times;

    times t(14, 30, 45);
    t += -1;
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 44);
}

TEST(TimeTest, SubtractSeconds) {
    using neforce::times;

    times t(14, 30, 45);
    t -= 1;
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 44);

    t -= 44;
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 0);

    t -= 1;
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 29);
    EXPECT_EQ(t.second().count(), 59);
}

TEST(TimeTest, SubtractSecondsWrapAround) {
    using neforce::times;

    times t(0, 0, 0);
    t -= 1;
    EXPECT_EQ(t.hour().count(), 23);
    EXPECT_EQ(t.minute().count(), 59);
    EXPECT_EQ(t.second().count(), 59);

    times t2(0, 0, 0);
    t2 -= 2;
    EXPECT_EQ(t2.hour().count(), 23);
    EXPECT_EQ(t2.minute().count(), 59);
    EXPECT_EQ(t2.second().count(), 58);
}

TEST(TimeTest, SubtractSecondsNegative) {
    using neforce::times;

    times t(14, 30, 45);
    t -= -1;
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 46);
}

TEST(TimeTest, SubtractSecondsLargeNegative) {
    using neforce::times;

    times t(0, 0, 0);
    t -= -86400;
    EXPECT_EQ(t.hour().count(), 0);
    EXPECT_EQ(t.minute().count(), 0);
    EXPECT_EQ(t.second().count(), 0);
}

TEST(TimeTest, OperatorPlusSeconds) {
    using neforce::times;

    times t(14, 30, 45);
    times t2 = t + 1;
    EXPECT_EQ(t2.hour().count(), 14);
    EXPECT_EQ(t2.minute().count(), 30);
    EXPECT_EQ(t2.second().count(), 46);
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 45);
}

TEST(TimeTest, OperatorMinusSeconds) {
    using neforce::times;

    times t(14, 30, 45);
    times t2 = t - 1;
    EXPECT_EQ(t2.hour().count(), 14);
    EXPECT_EQ(t2.minute().count(), 30);
    EXPECT_EQ(t2.second().count(), 44);
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 45);
}

TEST(TimeTest, PreIncrement) {
    using neforce::times;

    times t(14, 30, 45);
    ++t;
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 46);
}

TEST(TimeTest, PostIncrement) {
    using neforce::times;

    times t(14, 30, 45);
    times t2 = t++;
    EXPECT_EQ(t2.hour().count(), 14);
    EXPECT_EQ(t2.minute().count(), 30);
    EXPECT_EQ(t2.second().count(), 45);
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 46);
}

TEST(TimeTest, PreDecrement) {
    using neforce::times;

    times t(14, 30, 45);
    --t;
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 44);
}

TEST(TimeTest, PostDecrement) {
    using neforce::times;

    times t(14, 30, 45);
    times t2 = t--;
    EXPECT_EQ(t2.hour().count(), 14);
    EXPECT_EQ(t2.minute().count(), 30);
    EXPECT_EQ(t2.second().count(), 45);
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 44);
}

TEST(TimeTest, TimeDifference) {
    using neforce::times;

    times t1(14, 30, 45);
    times t2(14, 30, 44);
    EXPECT_EQ(t1 - t2, seconds{1});
    EXPECT_EQ(t2 - t1, seconds{-1});

    times t3(15, 0, 0);
    times t4(14, 0, 0);
    EXPECT_EQ(t3 - t4, seconds{3600});

    times t5(0, 0, 0);
    times t6(23, 59, 59);
    EXPECT_EQ(t5 - t6, seconds{-86399});
}

TEST(TimeTest, Hash) {
    using neforce::times;

    times t1(14, 30, 45);
    times t2(14, 30, 45);
    times t3(14, 30, 46);
    EXPECT_EQ(t1.to_hash(), t2.to_hash());
    EXPECT_NE(t1.to_hash(), t3.to_hash());
}

TEST(TimeTest, ToString) {
    using neforce::times;

    times t(14, 30, 45);
    EXPECT_EQ(t.to_string(), "14:30:45");

    times t2(0, 0, 0);
    EXPECT_EQ(t2.to_string(), "00:00:00");

    times t3(23, 59, 59);
    EXPECT_EQ(t3.to_string(), "23:59:59");
}

TEST(TimeTest, ParseValid) {
    using neforce::times;

    times t = times::parse("14:30:45");
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 45);
}

TEST(TimeTest, ParseInvalidFormat) {
    using neforce::times;

    EXPECT_THROW(ignore = times::parse("14/30/45"), value_exception);
    EXPECT_THROW(ignore = times::parse("14:30"), value_exception);
    EXPECT_THROW(ignore = times::parse("14:30:450"), value_exception);
}

TEST(TimeTest, Swap) {
    using neforce::times;

    times t1(14, 30, 45);
    times t2(10, 20, 30);
    t1.swap(t2);
    EXPECT_EQ(t1.hour().count(), 10);
    EXPECT_EQ(t1.minute().count(), 20);
    EXPECT_EQ(t1.second().count(), 30);
    EXPECT_EQ(t2.hour().count(), 14);
    EXPECT_EQ(t2.minute().count(), 30);
    EXPECT_EQ(t2.second().count(), 45);
}

TEST(DatetimeTest, DefaultConstructor) {
    datetime dt;
    EXPECT_EQ(dt.year().count(), 1970);
    EXPECT_EQ(dt.month().count(), 1);
    EXPECT_EQ(dt.day().count(), 1);
    EXPECT_EQ(dt.hour().count(), 0);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
    EXPECT_FALSE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), 0);
}

TEST(DatetimeTest, FullConstructor) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_FALSE(dt.has_timezone());
}

TEST(DatetimeTest, FullConstructorWithOffset) {
    datetime dt(2024, 6, 15, 14, 30, 45, 28800);
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_TRUE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), 28800);
}

TEST(DatetimeTest, DateAndTimeConstructor) {
    using neforce::times;

    dates d(2024, 6, 15);
    times t(14, 30, 45);
    datetime dt(d, t);
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_FALSE(dt.has_timezone());
}

TEST(DatetimeTest, DateAndTimeConstructorWithOffset) {
    using neforce::times;

    dates d(2024, 6, 15);
    times t(14, 30, 45);
    datetime dt(d, t, 28800);
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_TRUE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), 28800);
}

TEST(DatetimeTest, DateOnlyConstructor) {
    dates d(2024, 6, 15);
    datetime dt(d);
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 0);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, TimeOnlyConstructor) {
    using neforce::times;

    times t(14, 30, 45);
    datetime dt(t);
    EXPECT_EQ(dt.year().count(), 1970);
    EXPECT_EQ(dt.month().count(), 1);
    EXPECT_EQ(dt.day().count(), 1);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, MoveDateOnlyConstructor) {
    dates d(2024, 6, 15);
    datetime dt(move(d));
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 0);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, MoveTimeOnlyConstructor) {
    using neforce::times;

    times t(14, 30, 45);
    datetime dt(move(t));
    EXPECT_EQ(dt.year().count(), 1970);
    EXPECT_EQ(dt.month().count(), 1);
    EXPECT_EQ(dt.day().count(), 1);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, MoveDateAndTimeConstructor) {
    using neforce::times;

    dates d(2024, 6, 15);
    times t(14, 30, 45);
    datetime dt(move(d), move(t));
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, MoveDateAndTimeConstructorWithOffset) {
    using neforce::times;

    dates d(2024, 6, 15);
    times t(14, 30, 45);
    datetime dt(move(d), move(t), 28800);
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_TRUE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), 28800);
}

TEST(DatetimeTest, CopyConstructor) {
    datetime dt1(2024, 6, 15, 14, 30, 45);
    datetime dt2(dt1);
    EXPECT_EQ(dt2.year().count(), 2024);
    EXPECT_EQ(dt2.month().count(), 6);
    EXPECT_EQ(dt2.day().count(), 15);
    EXPECT_EQ(dt2.hour().count(), 14);
    EXPECT_EQ(dt2.minute().count(), 30);
    EXPECT_EQ(dt2.second().count(), 45);
}

TEST(DatetimeTest, CopyAssignment) {
    datetime dt1(2024, 6, 15, 14, 30, 45);
    datetime dt2;
    dt2 = dt1;
    EXPECT_EQ(dt2.year().count(), 2024);
    EXPECT_EQ(dt2.month().count(), 6);
    EXPECT_EQ(dt2.day().count(), 15);
    EXPECT_EQ(dt2.hour().count(), 14);
    EXPECT_EQ(dt2.minute().count(), 30);
    EXPECT_EQ(dt2.second().count(), 45);
}

TEST(DatetimeTest, MoveConstructor) {
    datetime dt1(2024, 6, 15, 14, 30, 45);
    datetime dt2(move(dt1));
    EXPECT_EQ(dt2.year().count(), 2024);
    EXPECT_EQ(dt2.month().count(), 6);
    EXPECT_EQ(dt2.day().count(), 15);
    EXPECT_EQ(dt2.hour().count(), 14);
    EXPECT_EQ(dt2.minute().count(), 30);
    EXPECT_EQ(dt2.second().count(), 45);
}

TEST(DatetimeTest, MoveAssignment) {
    datetime dt1(2024, 6, 15, 14, 30, 45);
    datetime dt2;
    dt2 = move(dt1);
    EXPECT_EQ(dt2.year().count(), 2024);
    EXPECT_EQ(dt2.month().count(), 6);
    EXPECT_EQ(dt2.day().count(), 15);
    EXPECT_EQ(dt2.hour().count(), 14);
    EXPECT_EQ(dt2.minute().count(), 30);
    EXPECT_EQ(dt2.second().count(), 45);
}

TEST(DatetimeTest, IsValid) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    EXPECT_TRUE(dt.is_valid());

    datetime dt2(1800, 1, 1, 0, 0, 0);
    EXPECT_TRUE(dt2.is_valid()); // default

    datetime dt3(2024, 6, 15, 24, 0, 0);
    EXPECT_TRUE(dt3.is_valid()); // default
}

TEST(DatetimeTest, AssignFromDate) {
    datetime dt;
    dates d(2024, 6, 15);
    dt = d;
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 0);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, MoveAssignFromDate) {
    datetime dt;
    dates d(2024, 6, 15);
    dt = move(d);
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
}

TEST(DatetimeTest, AssignFromTime) {
    using neforce::times;

    datetime dt(2024, 6, 15, 0, 0, 0);
    times t(14, 30, 45);
    dt = t;
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, MoveAssignFromTime) {
    using neforce::times;

    datetime dt(2024, 6, 15, 0, 0, 0);
    times t(14, 30, 45);
    dt = move(t);
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, Accessors) {
    using neforce::times;

    datetime dt(2024, 6, 15, 14, 30, 45, 28800);
    const dates& d = dt.date();
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 15);

    const times& t = dt.time();
    EXPECT_EQ(t.hour().count(), 14);
    EXPECT_EQ(t.minute().count(), 30);
    EXPECT_EQ(t.second().count(), 45);

    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_TRUE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), 28800);
}

TEST(DatetimeTest, Epoch) {
    datetime dt = datetime::epoch();
    EXPECT_EQ(dt.year().count(), 1970);
    EXPECT_EQ(dt.month().count(), 1);
    EXPECT_EQ(dt.day().count(), 1);
    EXPECT_EQ(dt.hour().count(), 0);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, Now) {
    datetime dt = datetime::now();
    EXPECT_GE(dt.year().count(), 2024);
    EXPECT_TRUE(dt.is_valid());
}

TEST(DatetimeTest, Clear) {
    datetime dt(2024, 6, 15, 14, 30, 45, 28800);
    dt.clear();
    EXPECT_EQ(dt.year().count(), 1970);
    EXPECT_EQ(dt.month().count(), 1);
    EXPECT_EQ(dt.day().count(), 1);
    EXPECT_EQ(dt.hour().count(), 0);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
    EXPECT_FALSE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), 0);
}

TEST(DatetimeTest, EqualTo) {
    datetime dt1(2024, 6, 15, 14, 30, 45);
    datetime dt2(2024, 6, 15, 14, 30, 45);
    datetime dt3(2024, 6, 15, 14, 30, 46);
    EXPECT_TRUE(dt1.equal_to(dt2));
    EXPECT_FALSE(dt1.equal_to(dt3));
    EXPECT_TRUE(dt1 == dt2);
    EXPECT_FALSE(dt1 == dt3);
    EXPECT_TRUE(dt1 != dt3);
}

TEST(DatetimeTest, LessThan) {
    datetime dt1(2024, 6, 15, 14, 30, 45);
    datetime dt2(2024, 6, 15, 14, 30, 46);
    datetime dt3(2024, 6, 16, 0, 0, 0);
    datetime dt4(2025, 1, 1, 0, 0, 0);
    EXPECT_TRUE(dt1.less_than(dt2));
    EXPECT_TRUE(dt1.less_than(dt3));
    EXPECT_TRUE(dt1.less_than(dt4));
    EXPECT_FALSE(dt2.less_than(dt1));
    EXPECT_TRUE(dt1 < dt2);
    EXPECT_TRUE(dt1 <= dt1);
    EXPECT_TRUE(dt1 >= dt1);
    EXPECT_TRUE(dt2 > dt1);
}

TEST(DatetimeTest, AddSeconds) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    dt += 1;
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 46);

    dt += 14;
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 31);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, AddSecondsCrossDay) {
    datetime dt(2024, 6, 15, 23, 59, 59);
    dt += 1;
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 16);
    EXPECT_EQ(dt.hour().count(), 0);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, AddSecondsCrossMonth) {
    datetime dt(2024, 1, 31, 23, 59, 59);
    dt += 1;
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 2);
    EXPECT_EQ(dt.day().count(), 1);
    EXPECT_EQ(dt.hour().count(), 0);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, AddSecondsCrossYear) {
    datetime dt(2024, 12, 31, 23, 59, 59);
    dt += 1;
    EXPECT_EQ(dt.year().count(), 2025);
    EXPECT_EQ(dt.month().count(), 1);
    EXPECT_EQ(dt.day().count(), 1);
    EXPECT_EQ(dt.hour().count(), 0);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, AddSecondsNegative) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    dt += -1;
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 44);
}

TEST(DatetimeTest, SubtractSeconds) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    dt -= 1;
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 44);

    dt -= 44;
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, SubtractSecondsCrossDay) {
    datetime dt(2024, 6, 15, 0, 0, 0);
    dt -= 1;
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 14);
    EXPECT_EQ(dt.hour().count(), 23);
    EXPECT_EQ(dt.minute().count(), 59);
    EXPECT_EQ(dt.second().count(), 59);
}

TEST(DatetimeTest, SubtractSecondsCrossMonth) {
    datetime dt(2024, 3, 1, 0, 0, 0);
    dt -= 1;
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 2);
    EXPECT_EQ(dt.day().count(), 29);
    EXPECT_EQ(dt.hour().count(), 23);
    EXPECT_EQ(dt.minute().count(), 59);
    EXPECT_EQ(dt.second().count(), 59);
}

TEST(DatetimeTest, SubtractSecondsNegative) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    dt -= -1;
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 46);
}

TEST(DatetimeTest, OperatorPlusSeconds) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    datetime dt2 = dt + 1;
    EXPECT_EQ(dt2.hour().count(), 14);
    EXPECT_EQ(dt2.minute().count(), 30);
    EXPECT_EQ(dt2.second().count(), 46);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, OperatorMinusSeconds) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    datetime dt2 = dt - 1;
    EXPECT_EQ(dt2.hour().count(), 14);
    EXPECT_EQ(dt2.minute().count(), 30);
    EXPECT_EQ(dt2.second().count(), 44);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, PreIncrement) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    ++dt;
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 46);
}

TEST(DatetimeTest, PostIncrement) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    datetime dt2 = dt++;
    EXPECT_EQ(dt2.hour().count(), 14);
    EXPECT_EQ(dt2.minute().count(), 30);
    EXPECT_EQ(dt2.second().count(), 45);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 46);
}

TEST(DatetimeTest, PreDecrement) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    --dt;
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 44);
}

TEST(DatetimeTest, PostDecrement) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    datetime dt2 = dt--;
    EXPECT_EQ(dt2.hour().count(), 14);
    EXPECT_EQ(dt2.minute().count(), 30);
    EXPECT_EQ(dt2.second().count(), 45);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 44);
}

TEST(DatetimeTest, DatetimeDifference) {
    datetime dt1(2024, 6, 15, 14, 30, 45);
    datetime dt2(2024, 6, 15, 14, 30, 44);
    EXPECT_EQ(dt1 - dt2, seconds{1});
    EXPECT_EQ(dt2 - dt1, seconds{-1});

    datetime dt3(2024, 6, 16, 0, 0, 0);
    datetime dt4(2024, 6, 15, 0, 0, 0);
    EXPECT_EQ(dt3 - dt4, seconds{86400});
}

TEST(DatetimeTest, DatetimeDifferenceWithTimezone) {
    datetime dt1(2024, 6, 15, 14, 30, 45, 28800);
    datetime dt2(2024, 6, 15, 14, 30, 44, 28800);
    EXPECT_EQ(dt1 - dt2, seconds{1});

    datetime dt3(2024, 6, 15, 14, 30, 45, 28800);
    datetime dt4(2024, 6, 15, 14, 30, 45, 0);
    EXPECT_EQ(dt3 - dt4, seconds{-28800});
}

TEST(DatetimeTest, DatetimeDifferenceBeforeEpoch) {
    const datetime early(1900, 1, 1, 0, 0, 0);
    const datetime epoch = datetime::epoch();
    EXPECT_EQ(early - epoch, seconds{-2208988800LL});
    EXPECT_EQ(epoch - early, seconds{2208988800LL});
    EXPECT_EQ(datetime(2024, 1, 1, 0, 0, 0) - early, seconds{3913056000LL});
}

TEST(DatetimeTest, OffsetStringZero) {
    datetime dt1(2024, 6, 15, 14, 30, 45, 0);
    EXPECT_EQ(dt1.to_offset_string(), "Z");
}

TEST(DatetimeTest, OffsetStringPositive) {
    datetime dt1(2024, 6, 15, 14, 30, 45, 28800);
    EXPECT_EQ(dt1.to_offset_string(), "+08:00");

    datetime dt2(2024, 6, 15, 14, 30, 45, 19800);
    EXPECT_EQ(dt2.to_offset_string(), "+05:30");
}

TEST(DatetimeTest, OffsetStringNegative) {
    datetime dt1(2024, 6, 15, 14, 30, 45, -18000);
    EXPECT_EQ(dt1.to_offset_string(), "-05:00");

    datetime dt2(2024, 6, 15, 14, 30, 45, -28800);
    EXPECT_EQ(dt2.to_offset_string(), "-08:00");
}

TEST(DatetimeTest, OffsetStringNoTimezone) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    EXPECT_EQ(dt.to_offset_string(), "");
}

TEST(DatetimeTest, FromUTC) {
    datetime utc(2024, 6, 15, 6, 30, 0, 0);
    datetime local = datetime::from_UTC(utc, 28800);
    EXPECT_EQ(local.year().count(), 2024);
    EXPECT_EQ(local.month().count(), 6);
    EXPECT_EQ(local.day().count(), 15);
    EXPECT_EQ(local.hour().count(), 14);
    EXPECT_EQ(local.minute().count(), 30);
    EXPECT_EQ(local.second().count(), 0);
    EXPECT_TRUE(local.has_timezone());
    EXPECT_EQ(local.offset_second().count(), 28800);
}

TEST(DatetimeTest, FromUTCWithNegativeOffset) {
    datetime utc(2024, 6, 15, 12, 0, 0, 0);
    datetime local = datetime::from_UTC(utc, -18000);
    EXPECT_EQ(local.year().count(), 2024);
    EXPECT_EQ(local.month().count(), 6);
    EXPECT_EQ(local.day().count(), 15);
    EXPECT_EQ(local.hour().count(), 7);
    EXPECT_EQ(local.minute().count(), 0);
    EXPECT_EQ(local.second().count(), 0);
    EXPECT_EQ(local.offset_second().count(), -18000);
}

TEST(DatetimeTest, ToUTC) {
    datetime local(2024, 6, 15, 14, 30, 0, 28800);
    datetime utc = local.to_UTC();
    EXPECT_EQ(utc.year().count(), 2024);
    EXPECT_EQ(utc.month().count(), 6);
    EXPECT_EQ(utc.day().count(), 15);
    EXPECT_EQ(utc.hour().count(), 6);
    EXPECT_EQ(utc.minute().count(), 30);
    EXPECT_EQ(utc.second().count(), 0);
    EXPECT_TRUE(utc.has_timezone());
    EXPECT_EQ(utc.offset_second().count(), 0);
}

TEST(DatetimeTest, ToUTCNoTimezone) {
    datetime dt(2024, 6, 15, 14, 30, 0);
    datetime utc = dt.to_UTC();
    EXPECT_EQ(utc.year().count(), 2024);
    EXPECT_EQ(utc.month().count(), 6);
    EXPECT_EQ(utc.day().count(), 15);
    EXPECT_EQ(utc.hour().count(), 14);
    EXPECT_EQ(utc.minute().count(), 30);
    EXPECT_EQ(utc.second().count(), 0);
    EXPECT_FALSE(utc.has_timezone());
}

TEST(DatetimeTest, ToRFC3339WithUTC) {
    datetime dt(2024, 6, 15, 14, 30, 45, 0);
    EXPECT_EQ(dt.to_RFC3339(), "2024-06-15T14:30:45Z");
}

TEST(DatetimeTest, ToRFC3339WithPositiveOffset) {
    datetime dt(2024, 6, 15, 14, 30, 45, 28800);
    EXPECT_EQ(dt.to_RFC3339(), "2024-06-15T14:30:45+08:00");
}

TEST(DatetimeTest, ToRFC3339WithNegativeOffset) {
    datetime dt(2024, 6, 15, 14, 30, 45, -18000);
    EXPECT_EQ(dt.to_RFC3339(), "2024-06-15T14:30:45-05:00");
}

TEST(DatetimeTest, ParseRFC3339WithFractionalSeconds) {
    datetime dt = datetime::parse_RFC3339("2024-06-15T14:30:45.123Z");
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_TRUE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), 0);
}

TEST(DatetimeTest, ParseRFC3339WithFractionalSecondsAndOffset) {
    datetime dt = datetime::parse_RFC3339("2024-06-15T14:30:45.123456789-05:00");
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_EQ(dt.offset_second().count(), -18000);
}

TEST(DatetimeTest, ParseRFC3339FractionalSecondsRequireDigits) {
    EXPECT_THROW(ignore = datetime::parse_RFC3339("2024-06-15T14:30:45.Z"), value_exception);
}

TEST(DatetimeTest, TryParseRFC3339WithFractionalSeconds) {
    datetime dt;
    EXPECT_TRUE(dt.try_parse_RFC3339("2024-06-15T14:30:45.500Z"));
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, ParseRFC3339WithoutTimezone) {
    datetime dt = datetime::parse_RFC3339("2024-06-15T14:30:45Z");
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_TRUE(dt.has_timezone());
}

TEST(DatetimeTest, ParseRFC3339WithoutTimezoneShouldThrow) {
    EXPECT_THROW(ignore = datetime::parse_RFC3339("2024-06-15T14:30:45"), value_exception);
}

TEST(DatetimeTest, ParseRFC3339WithUTC) {
    datetime dt = datetime::parse_RFC3339("2024-06-15T14:30:45Z");
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_TRUE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), 0);
}

TEST(DatetimeTest, ParseRFC3339WithPositiveOffset) {
    datetime dt = datetime::parse_RFC3339("2024-06-15T14:30:45+08:00");
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_TRUE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), 28800);
}

TEST(DatetimeTest, ParseRFC3339WithNegativeOffset) {
    datetime dt = datetime::parse_RFC3339("2024-06-15T14:30:45-05:00");
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_TRUE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), -18000);
}

TEST(DatetimeTest, ParseRFC3339WithPositiveOffsetNoColon) {
    EXPECT_THROW(ignore = datetime::parse_RFC3339("2024-06-15T14:30:45+0800"), value_exception);
}

TEST(DatetimeTest, ParseRFC3339WithUTCAndTrailingCharacters) {
    EXPECT_THROW(ignore = datetime::parse_RFC3339("2024-06-15T14:30:45Zextra"), value_exception);
}

TEST(DatetimeTest, ParseRFC3339WithInvalidOffsetValues) {
    EXPECT_THROW(ignore = datetime::parse_RFC3339("2024-06-15T14:30:45+24:00"), value_exception);
    EXPECT_THROW(ignore = datetime::parse_RFC3339("2024-06-15T14:30:45+00:60"), value_exception);
}

TEST(DatetimeTest, ParseRFC3339WithMissingOffsetColon) {
    EXPECT_THROW(ignore = datetime::parse_RFC3339("2024-06-15T14:30:45+08-00"), value_exception);
}

TEST(DatetimeTest, ParseRFC3339Invalid) {
    EXPECT_THROW(ignore = datetime::parse_RFC3339("2024-06-15 14:30:45"), value_exception);
    EXPECT_THROW(ignore = datetime::parse_RFC3339("invalid"), value_exception);
}

TEST(DatetimeTest, TryParseRFC3339WithoutTimezoneShouldFail) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    EXPECT_FALSE(dt.try_parse_RFC3339("2024-06-15T14:30:45"));
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
}

TEST(DatetimeTest, TryParseRFC3339Valid) {
    datetime dt;
    EXPECT_TRUE(dt.try_parse_RFC3339("2024-06-15T14:30:45Z"));
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
    EXPECT_TRUE(dt.has_timezone());
    EXPECT_EQ(dt.offset_second().count(), 0);
}

TEST(DatetimeTest, TryParseRFC3339Invalid) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    EXPECT_FALSE(dt.try_parse_RFC3339("invalid"));
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
}

TEST(DatetimeTest, ToRFC3339WithoutTimezoneDefaultsToUTC) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    EXPECT_EQ(dt.to_RFC3339(), "2024-06-15T14:30:45Z");
}

TEST(DatetimeTest, ToRFC1123) {
    datetime dt(2022, 12, 21, 10, 0, 0);
    string result = dt.to_RFC1123();
    EXPECT_NE(result.find("21 Dec 2022"), string::npos);
    EXPECT_NE(result.find("10:00:00 GMT"), string::npos);
}

TEST(DatetimeTest, ToRFC1123ConvertsTimezoneToGMT) {
    const datetime behind(2022, 12, 21, 10, 0, 0, -28800);
    EXPECT_EQ(behind.to_RFC1123(), "Wed, 21 Dec 2022 18:00:00 GMT");

    const datetime ahead(2022, 12, 21, 10, 0, 0, 28800);
    EXPECT_EQ(ahead.to_RFC1123(), "Wed, 21 Dec 2022 02:00:00 GMT");
}

TEST(DatetimeTest, ParseRFC1123) {
    datetime dt = datetime::parse_RFC1123("Wed, 21 Dec 2022 10:00:00 GMT");
    EXPECT_EQ(dt.year().count(), 2022);
    EXPECT_EQ(dt.month().count(), 12);
    EXPECT_EQ(dt.day().count(), 21);
    EXPECT_EQ(dt.hour().count(), 10);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, ParseRFC1123AllMonths) {
    const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    for (int i = 0; i < 12; ++i) {
        string str = string("Mon, 15 ") + months[i] + " 2024 12:00:00 GMT";
        datetime dt = datetime::parse_RFC1123(str.view());
        EXPECT_EQ(dt.month().count(), i + 1);
        EXPECT_EQ(dt.day().count(), 15);
        EXPECT_EQ(dt.year().count(), 2024);
    }
}

TEST(DatetimeTest, ParseRFC1123Invalid) {
    EXPECT_THROW(ignore = datetime::parse_RFC1123("invalid date string"), value_exception);
    EXPECT_THROW(ignore = datetime::parse_RFC1123("Wed, 21 Dec 2022 10:00:00 PST"), value_exception);
}

TEST(DatetimeTest, TryParseRFC1123Valid) {
    datetime dt;
    EXPECT_TRUE(dt.try_parse_RFC1123("Wed, 21 Dec 2022 10:00:00 GMT"));
    EXPECT_EQ(dt.year().count(), 2022);
    EXPECT_EQ(dt.month().count(), 12);
    EXPECT_EQ(dt.day().count(), 21);
    EXPECT_EQ(dt.hour().count(), 10);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(DatetimeTest, TryParseRFC1123Invalid) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    EXPECT_FALSE(dt.try_parse_RFC1123("invalid"));
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
}

TEST(DatetimeTest, ToISO8601) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    EXPECT_EQ(dt.to_ISO8601(), "2024-06-15T14:30:45");
}

TEST(DatetimeTest, ParseISO8601) {
    datetime dt = datetime::parse_ISO8601("2024-06-15T14:30:45");
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, ParseISO8601Invalid) {
    EXPECT_THROW(ignore = datetime::parse_ISO8601("2024-06-15 14:30:45"), value_exception);
    EXPECT_THROW(ignore = datetime::parse_ISO8601("invalid"), value_exception);
}

TEST(DatetimeTest, TryParseISO8601Valid) {
    datetime dt;
    EXPECT_TRUE(dt.try_parse_ISO8601("2024-06-15T14:30:45"));
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, TryParseISO8601Invalid) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    EXPECT_FALSE(dt.try_parse_ISO8601("invalid"));
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
}

TEST(DatetimeTest, ToString) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    EXPECT_EQ(dt.to_string(), "2024-06-15 14:30:45");
}

TEST(DatetimeTest, Parse) {
    datetime dt = datetime::parse("2024-06-15 14:30:45");
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 6);
    EXPECT_EQ(dt.day().count(), 15);
    EXPECT_EQ(dt.hour().count(), 14);
    EXPECT_EQ(dt.minute().count(), 30);
    EXPECT_EQ(dt.second().count(), 45);
}

TEST(DatetimeTest, ParseInvalid) {
    EXPECT_THROW(ignore = datetime::parse("2024-06-15T14:30:45"), value_exception);
    EXPECT_THROW(ignore = datetime::parse("invalid"), value_exception);
    EXPECT_THROW(ignore = datetime::parse("2024-06-15 14:30:450"), value_exception);
}

TEST(DatetimeTest, Hash) {
    datetime dt1(2024, 6, 15, 14, 30, 45);
    datetime dt2(2024, 6, 15, 14, 30, 45);
    datetime dt3(2024, 6, 15, 14, 30, 46);
    EXPECT_EQ(dt1.to_hash(), dt2.to_hash());
    EXPECT_NE(dt1.to_hash(), dt3.to_hash());
}

TEST(DatetimeTest, HashWithTimezone) {
    datetime dt1(2024, 6, 15, 14, 30, 45, 28800);
    datetime dt2(2024, 6, 15, 14, 30, 45, 28800);
    datetime dt3(2024, 6, 15, 14, 30, 45, 0);
    EXPECT_EQ(dt1.to_hash(), dt2.to_hash());
    EXPECT_NE(dt1.to_hash(), dt3.to_hash());
}

TEST(DatetimeTest, Swap) {
    datetime dt1(2024, 6, 15, 14, 30, 45, 28800);
    datetime dt2(2023, 1, 1, 0, 0, 0);
    dt1.swap(dt2);
    EXPECT_EQ(dt1.year().count(), 2023);
    EXPECT_EQ(dt1.month().count(), 1);
    EXPECT_EQ(dt1.day().count(), 1);
    EXPECT_EQ(dt1.hour().count(), 0);
    EXPECT_EQ(dt1.minute().count(), 0);
    EXPECT_EQ(dt1.second().count(), 0);
    EXPECT_FALSE(dt1.has_timezone());
    EXPECT_EQ(dt2.year().count(), 2024);
    EXPECT_EQ(dt2.month().count(), 6);
    EXPECT_EQ(dt2.day().count(), 15);
    EXPECT_EQ(dt2.hour().count(), 14);
    EXPECT_EQ(dt2.minute().count(), 30);
    EXPECT_EQ(dt2.second().count(), 45);
    EXPECT_TRUE(dt2.has_timezone());
    EXPECT_EQ(dt2.offset_second().count(), 28800);
}

TEST(TimestampTest, DefaultConstructor) {
    timestamp ts;
    EXPECT_EQ(ts.to_int64(), 0);
}

TEST(TimestampTest, ValueConstructor) {
    timestamp ts(1234567890);
    EXPECT_EQ(ts.to_int64(), 1234567890);
}

TEST(TimestampTest, DatetimeConstructor) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    timestamp ts(dt);
    datetime dt_back = ts.to_datetime();
    EXPECT_EQ(dt_back.year().count(), 2024);
    EXPECT_EQ(dt_back.month().count(), 6);
    EXPECT_EQ(dt_back.day().count(), 15);
    EXPECT_EQ(dt_back.hour().count(), 14);
    EXPECT_EQ(dt_back.minute().count(), 30);
    EXPECT_EQ(dt_back.second().count(), 45);
}

TEST(TimestampTest, DatetimeConstructorWithTimezone) {
    datetime dt(2024, 6, 15, 14, 30, 45, 28800);
    timestamp ts(dt);
    datetime dt_back = ts.to_datetime();
    EXPECT_EQ(dt_back.year().count(), 2024);
    EXPECT_EQ(dt_back.month().count(), 6);
    EXPECT_EQ(dt_back.day().count(), 15);
    EXPECT_EQ(dt_back.hour().count(), 6);
    EXPECT_EQ(dt_back.minute().count(), 30);
    EXPECT_EQ(dt_back.second().count(), 45);
    EXPECT_FALSE(dt_back.has_timezone());
}

TEST(TimestampTest, DatetimeConstructorBeforeEpoch) {
    const datetime early(1900, 1, 1, 0, 0, 0);
    const timestamp ts(early);
    EXPECT_EQ(ts.to_int64(), -2208988800LL);
    const datetime dt_back = ts.to_datetime();
    EXPECT_EQ(dt_back.year().count(), 1900);
    EXPECT_EQ(dt_back.month().count(), 1);
    EXPECT_EQ(dt_back.day().count(), 1);
    EXPECT_EQ(dt_back.hour().count(), 0);
    EXPECT_EQ(dt_back.minute().count(), 0);
    EXPECT_EQ(dt_back.second().count(), 0);
}

TEST(TimestampTest, CopyConstructor) {
    timestamp ts1(1234567890);
    timestamp ts2(ts1);
    EXPECT_EQ(ts2.to_int64(), 1234567890);
}

TEST(TimestampTest, CopyAssignment) {
    timestamp ts1(1234567890);
    timestamp ts2;
    ts2 = ts1;
    EXPECT_EQ(ts2.to_int64(), 1234567890);
}

TEST(TimestampTest, MoveConstructor) {
    timestamp ts1(1234567890);
    timestamp ts2(move(ts1));
    EXPECT_EQ(ts2.to_int64(), 1234567890);
}

TEST(TimestampTest, MoveAssignment) {
    timestamp ts1(1234567890);
    timestamp ts2;
    ts2 = move(ts1);
    EXPECT_EQ(ts2.to_int64(), 1234567890);
}

TEST(TimestampTest, Now) {
    timestamp ts = timestamp::now();
    EXPECT_GT(ts.to_int64(), 0);
}

TEST(TimestampTest, ToDatetimeEpoch) {
    timestamp ts(0);
    datetime dt = ts.to_datetime();
    EXPECT_EQ(dt.year().count(), 1970);
    EXPECT_EQ(dt.month().count(), 1);
    EXPECT_EQ(dt.day().count(), 1);
    EXPECT_EQ(dt.hour().count(), 0);
    EXPECT_EQ(dt.minute().count(), 0);
    EXPECT_EQ(dt.second().count(), 0);
}

TEST(TimestampTest, ToDatetimeRoundTrip) {
    datetime dt(2024, 6, 15, 14, 30, 45);
    timestamp ts(dt);
    datetime dt_back = ts.to_datetime();
    EXPECT_EQ(dt_back.year(), dt.year());
    EXPECT_EQ(dt_back.month(), dt.month());
    EXPECT_EQ(dt_back.day(), dt.day());
    EXPECT_EQ(dt_back.hour(), dt.hour());
    EXPECT_EQ(dt_back.minute(), dt.minute());
    EXPECT_EQ(dt_back.second(), dt.second());
}

TEST(TimestampTest, ToString) {
    timestamp ts(1234567890);
    EXPECT_EQ(ts.to_string(), "1234567890");

    timestamp ts2(-1234567890);
    EXPECT_EQ(ts2.to_string(), "-1234567890");

    timestamp ts3(0);
    EXPECT_EQ(ts3.to_string(), "0");
}

TEST(TimestampTest, Parse) {
    timestamp ts = timestamp::parse("1234567890");
    EXPECT_EQ(ts.to_int64(), 1234567890);
}

TEST(TimestampTest, ParseNegative) {
    timestamp ts = timestamp::parse("-1234567890");
    EXPECT_EQ(ts.to_int64(), -1234567890);
}

TEST(TimestampTest, Clear) {
    timestamp ts(1234567890);
    ts.clear();
    EXPECT_EQ(ts.to_int64(), 0);
}

TEST(TimestampTest, OperatorEqual) {
    timestamp ts1(1234567890);
    timestamp ts2(1234567890);
    timestamp ts3(987654321);
    EXPECT_TRUE(ts1 == ts2);
    EXPECT_FALSE(ts1 == ts3);
    EXPECT_TRUE(ts1 != ts3);
}

TEST(TimestampTest, OperatorLessThan) {
    timestamp ts1(100);
    timestamp ts2(200);
    EXPECT_TRUE(ts1 < ts2);
    EXPECT_TRUE(ts1 <= ts1);
    EXPECT_TRUE(ts1 >= ts1);
    EXPECT_TRUE(ts2 > ts1);
}

TEST(DatetimeTest, LessThanUsesTimezoneOnlyWhenDateAndTimeMatch) {
    const datetime early(2024, 1, 1, 12, 0, 0, 3600);
    const datetime late(2024, 1, 1, 12, 0, 0, 7200);
    const datetime same(2024, 1, 1, 12, 0, 0, 3600);
    const datetime naive(2024, 1, 1, 12, 0, 0);
    EXPECT_TRUE(early < late);
    EXPECT_FALSE(late < early);
    EXPECT_FALSE(early < same);
    EXPECT_TRUE(early <= same);
    EXPECT_TRUE(early >= same);
    EXPECT_TRUE(early == same);
    EXPECT_FALSE(early != same);
    EXPECT_FALSE(early < naive);
    EXPECT_FALSE(naive < early);
}

TEST(DatetimeTest, FromUtcNormalizesNonZeroInputOffset) {
    const datetime with_offset(2024, 3, 1, 12, 0, 0, 3600);
    const datetime local = datetime::from_UTC(with_offset, 7200);
    EXPECT_EQ(local.year().count(), 2024);
    EXPECT_EQ(local.month().count(), 3);
    EXPECT_EQ(local.day().count(), 1);
    EXPECT_EQ(local.hour().count(), 13);
    EXPECT_EQ(local.minute().count(), 0);
    EXPECT_EQ(local.second().count(), 0);
    EXPECT_TRUE(local.has_timezone());
    EXPECT_EQ(local.offset_second().count(), 7200);
    const datetime utc = local.to_UTC();
    EXPECT_EQ(utc.hour().count(), 11);
    EXPECT_EQ(utc.offset_second().count(), 0);
    EXPECT_TRUE(utc.has_timezone());

    const datetime naive(2024, 3, 1, 12, 0, 0);
    const datetime local_naive = datetime::from_UTC(naive, 5400);
    EXPECT_EQ(local_naive.hour().count(), 13);
    EXPECT_EQ(local_naive.minute().count(), 30);
    EXPECT_EQ(local_naive.offset_second().count(), 5400);
}

TEST(DatetimeTest, ParseRfc3339RejectsMissingZoneAfterFractionAndUnknownZone) {
    EXPECT_THROW(ignore = datetime::parse_RFC3339("2024-06-15T14:30:45.123"), value_exception);
    EXPECT_THROW(ignore = datetime::parse_RFC3339("2024-06-15T14:30:45X"), value_exception);
}

TEST(DatetimeTest, ParseRfc1123RejectsBadLayoutAndUnknownMonth) {
    EXPECT_THROW(ignore = datetime::parse_RFC1123("Mon 15 Jan 2024 12:00:00 GMT"), value_exception);
    EXPECT_THROW(ignore = datetime::parse_RFC1123("Mon, 15 Xxx 2024 12:00:00 GMT"), value_exception);
    EXPECT_THROW(ignore = datetime::parse_RFC1123("Mon, 15 Jan 2024 12:00:00"), value_exception);
}

TEST(DatetimeTest, ArithmeticCrossesMidnightAndComparesWithOffsets) {
    datetime dt(2024, 1, 2, 0, 0, 0);
    dt -= 1;
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 1);
    EXPECT_EQ(dt.day().count(), 1);
    EXPECT_EQ(dt.hour().count(), 23);
    EXPECT_EQ(dt.minute().count(), 59);
    EXPECT_EQ(dt.second().count(), 59);
    dt += 1;
    EXPECT_EQ(dt.day().count(), 2);
    EXPECT_EQ(dt.hour().count(), 0);
    dt -= -3600;
    EXPECT_EQ(dt.hour().count(), 1);
    dt += 2 * 86400;
    EXPECT_EQ(dt.day().count(), 4);
    EXPECT_EQ(dt.hour().count(), 1);
    dt -= 90001;
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.month().count(), 1);
    EXPECT_EQ(dt.day().count(), 2);
    EXPECT_EQ(dt.hour().count(), 23);
    EXPECT_EQ(dt.minute().count(), 59);
    EXPECT_EQ(dt.second().count(), 59);
    const datetime lhs(2024, 1, 1, 12, 0, 0, 3600);
    const datetime rhs(2024, 1, 1, 10, 0, 0, 0);
    EXPECT_EQ(lhs - rhs, seconds{3600});
    EXPECT_EQ(rhs - lhs, seconds{-3600});
}

TEST(DatetimeTest, MoveConstructorsAndAssignmentsPreserveRvalueDateAndTime) {
    dates d(2024, 6, 15);
    neforce::times t(10, 20, 30);
    datetime dt(move(d), move(t));
    EXPECT_EQ(d.year().count(), 2024);
    EXPECT_EQ(d.month().count(), 6);
    EXPECT_EQ(d.day().count(), 15);
    EXPECT_EQ(t.hour().count(), 10);
    EXPECT_EQ(t.minute().count(), 20);
    EXPECT_EQ(t.second().count(), 30);
    EXPECT_EQ(dt.year().count(), 2024);
    EXPECT_EQ(dt.hour().count(), 10);

    dates d2(2023, 2, 3);
    datetime target;
    target = move(d2);
    EXPECT_EQ(target.year().count(), 2023);
    EXPECT_EQ(d2.year().count(), 2023);
    neforce::times t2(4, 5, 6);
    target = move(t2);
    EXPECT_EQ(target.hour().count(), 4);
    EXPECT_EQ(t2.hour().count(), 4);

    dates d3(2020, 7, 8);
    neforce::times t3(9, 10, 11);
    datetime combo(move(d3), move(t3), 7200);
    EXPECT_EQ(combo.offset_second().count(), 7200);
    EXPECT_TRUE(combo.has_timezone());
    EXPECT_EQ(d3.year().count(), 2020);
    EXPECT_EQ(t3.hour().count(), 9);
}

TEST(DatetimeTest, FormattingHandlesOffsetsAndNaiveValues) {
    const datetime positive(2024, 6, 15, 14, 30, 45, 19800);
    EXPECT_EQ(positive.to_RFC3339(), "2024-06-15T14:30:45+05:30");
    EXPECT_EQ(positive.to_offset_string(), "+05:30");
    const datetime negative(2024, 6, 15, 14, 30, 45, -1800);
    EXPECT_EQ(negative.to_RFC3339(), "2024-06-15T14:30:45-00:30");
    EXPECT_EQ(negative.to_offset_string(), "-00:30");
    const datetime utc_zero(2024, 6, 15, 14, 30, 45, 0);
    EXPECT_EQ(utc_zero.to_offset_string(), "Z");
    const datetime naive(2024, 6, 15, 14, 30, 45);
    EXPECT_TRUE(naive.to_offset_string().empty());
    EXPECT_EQ(naive.to_RFC3339(), "2024-06-15T14:30:45Z");
    EXPECT_EQ(positive.to_string(), "2024-06-15 14:30:45");
}

TEST(DateTest, LeapYearsAndBoundaries) {
    EXPECT_FALSE(dates::is_leap_year(1900));
    EXPECT_TRUE(dates::is_leap_year(2000));
    EXPECT_TRUE(dates::is_leap_year(2024));
    EXPECT_FALSE(dates::is_leap_year(2023));
    EXPECT_TRUE(dates::is_valid(2024, 2, 29));
    EXPECT_FALSE(dates::is_valid(2023, 2, 29));
    EXPECT_FALSE(dates::is_valid(1899, 1, 1));
    EXPECT_FALSE(dates::is_valid(10000, 1, 1));
    EXPECT_FALSE(dates::is_valid(2024, 0, 1));
    EXPECT_FALSE(dates::is_valid(2024, 13, 1));
    EXPECT_FALSE(dates::is_valid(2024, 1, 0));
    EXPECT_FALSE(dates::is_valid(2024, 4, 31));
    const dates fallback(1899, 1, 1);
    EXPECT_EQ(fallback.year().count(), 1970);
    EXPECT_EQ(fallback.month().count(), 1);
    EXPECT_EQ(fallback.day().count(), 1);
    const dates epoch = dates::epoch();
    EXPECT_EQ(epoch.year().count(), 1970);
    EXPECT_EQ(epoch.month().count(), 1);
    EXPECT_EQ(epoch.day().count(), 1);
    EXPECT_EQ(epoch.days_of_year().count(), 1);
    const dates leap(2024, 3, 1);
    EXPECT_EQ(leap.days_of_year().count(), 61);
    EXPECT_EQ(dates(2022, 12, 21).days_of_week().count(), 3);
    EXPECT_EQ(dates(1970, 1, 1).days_of_week().count(), 4);
    const dates roundtrip = dates::from_julian_day(leap.to_julian_day());
    EXPECT_EQ(roundtrip, leap);
    EXPECT_EQ(roundtrip.to_hash(), leap.to_hash());
    EXPECT_EQ(dates(2024, 1, 1) + 400, dates(2025, 2, 4));
    EXPECT_EQ(dates(2024, 3, 1) - 1, dates(2024, 2, 29));
    dates cursor(2023, 12, 31);
    ++cursor;
    EXPECT_EQ(cursor, dates(2024, 1, 1));
    cursor++;
    EXPECT_EQ(cursor, dates(2024, 1, 2));
    dates copy(2024, 1, 2);
    EXPECT_EQ(copy - dates(2024, 1, 1), days{1});
    EXPECT_THROW(ignore = dates::parse("2024-1-02"), value_exception);
    EXPECT_EQ(dates::parse("2024-01-02"), copy);
}

TEST(TimeTest, WrapAroundAndParsing) {
    neforce::times t(23, 59, 59);
    t += 2;
    EXPECT_EQ(t.hour().count(), 0);
    EXPECT_EQ(t.minute().count(), 0);
    EXPECT_EQ(t.second().count(), 1);
    t -= 2;
    EXPECT_EQ(t.hour().count(), 23);
    EXPECT_EQ(t.minute().count(), 59);
    EXPECT_EQ(t.second().count(), 59);
    t += -3600;
    EXPECT_EQ(t.hour().count(), 22);
    neforce::times earlier(1, 2, 3);
    EXPECT_TRUE(earlier < neforce::times(1, 2, 4));
    EXPECT_FALSE(neforce::times(2, 0, 0) < earlier);
    EXPECT_EQ(neforce::times(1, 2, 3).to_hash(), earlier.to_hash());
    EXPECT_EQ(earlier.to_seconds().count(), 3723);
    EXPECT_EQ(earlier - neforce::times(0, 0, 3), seconds{3720});
    neforce::times copy = earlier;
    copy.swap(t);
    EXPECT_EQ(t.hour().count(), 1);
    EXPECT_EQ(copy.hour().count(), 22);
    const neforce::times invalid_time(24, 0, 0);
    EXPECT_EQ(invalid_time.hour().count(), 0);
    EXPECT_THROW(ignore = neforce::times::parse("1:02:03"), value_exception);
    EXPECT_EQ(neforce::times::parse("01:02:03"), earlier);
}

TEST(TimestampTest, MoveOperationsPreserveSourceTimestamp) {
    timestamp first(1234567890);
    timestamp moved(move(first));
    EXPECT_EQ(moved.to_int64(), 1234567890);
    EXPECT_EQ(first.to_int64(), 1234567890);
    timestamp assigned(42);
    assigned = move(moved);
    EXPECT_EQ(assigned.to_int64(), 1234567890);
    EXPECT_EQ(moved.to_int64(), 1234567890);
}
