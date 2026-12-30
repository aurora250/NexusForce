#ifndef NEFORCE_CORE_TIME_DATETIME_HPP__
#define NEFORCE_CORE_TIME_DATETIME_HPP__

/**
 * @file datetime.hpp
 * @brief 日期时间处理库
 *
 * 此文件提供了完整的日期时间处理功能，包括：
 * - 日期类（年、月、日）
 * - 时间类（时、分、秒）
 * - 日期时间类（日期+时间+时区）
 * - 时间戳类
 * - 儒略日转换
 * - 多种格式的解析和格式化
 */

#include "NeForce/core/time/duration.hpp"
#include "NeForce/core/utility/packages.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup DateTime 日期时间
 * @brief 日期时间处理功能
 *
 * @section standards 遵循的国际标准
 * 本实现严格遵循以下日期时间相关标准规范：
 *
 * **公历与日期计算标准：**
 * - **ISO 8601-1:2019**：日期和时间 — 信息交换的表示法 — 第1部分：基本规则
 *   https://www.iso.org/standard/70907.html
 * - **ISO 8601-2:2019**：日期和时间 — 信息交换的表示法 — 第2部分：扩展
 *   https://www.iso.org/standard/70908.html
 *
 * **互联网时间格式标准：**
 * - **IETF RFC 3339**：互联网上的日期和时间格式（ISO 8601 配置文件）
 *   https://www.rfc-editor.org/rfc/rfc3339.html
 * - **IETF RFC 1123**：互联网主机要求 — 应用和支持（§5.2.14 日期时间格式）
 *   https://www.rfc-editor.org/rfc/rfc1123.html#section-5.2.14
 * - **IETF RFC 2616**：HTTP/1.1（§3.3.1 完整日期，已由 RFC 7231 更新）
 *   https://www.rfc-editor.org/rfc/rfc2616.html#section-3.3.1
 *
 * **时间戳与系统时钟标准：**
 * - **POSIX.1-2017 (IEEE Std 1003.1)**：Unix 时间戳定义
 *   https://pubs.opengroup.org/onlinepubs/9699919799/
 * - **ISO/IEC 9899:2018**：C 语言标准（time_t 类型定义）
 *   https://www.iso.org/standard/74528.html
 *
 * **儒略日计算标准：**
 * - **国际天文学联合会 (IAU) 标准**：儒略日计算公式（Fliegel & Van Flandern, 1968）
 *
 * @section format_specifications 格式规范
 * | 格式类型         | 示例                                  | 标准引用                     |
 * |------------------|---------------------------------------|------------------------------|
 * | ISO 8601 基本    | 2024-01-15T14:30:00                   | ISO 8601-1:2019 §5.4         |
 * | ISO 8601 UTC     | 2024-01-15T14:30:00Z                  | ISO 8601-1:2019 §5.4         |
 * | ISO 8601 带时区  | 2024-01-15T14:30:00+08:00             | ISO 8601-1:2019 §5.4         |
 * | RFC 3339         | 2024-01-15T14:30:00+08:00             | RFC 3339 §5.6                |
 * | RFC 1123 (GMT)   | Mon, 15 Jan 2024 14:30:00 GMT         | RFC 1123 §5.2.14             |
 * | 简单格式         | 2024-01-15 14:30:00                   | 非标准（用于内部表示）        |
 *
 * @section implementation_details 实现细节
 * | 特性              | 规范参数                                  |
 * |-------------------|-------------------------------------------|
 * | 纪元起始          | 1970-01-01 00:00:00 UTC (Unix 纪元)       |
 * | 年份范围          | 1900-9999                                 |
 * | 闰年规则          | 公历闰年（能被4整除但不能被100整除，或能被400整除） |
 * | 儒略日基准        | 公元前4713年1月1日中午12点                |
 * | 时区偏移范围      | ±12:00                                    |
 * | 时间戳精度        | 秒级                                      |
 *
 * @section date_calculation 日期计算参考
 * - **星期计算**：采用 Zeller 同余式变体
 * - **儒略日转换**：采用 Fliegel & Van Flandern 算法
 * - **闰年判断**：公历规则（1582年后）
 *
 * @note 所有日期验证符合公历规则，年份范围限制为 1900-9999。
 *       儒略日转换算法支持公元纪年，结果与 IAU 标准一致。
 *
 * @see https://www.iso.org/iso-8601-date-and-time-format.html
 * @see https://www.ietf.org/rfc/rfc3339.txt
 * @see https://pubs.opengroup.org/onlinepubs/9699919799/basedefs/V1_chap04.html#tag_04_16
 * @{
 */

/**
 * @class dates
 * @brief 日期类
 *
 * 表示公历日期，支持日期间隔计算、儒略日转换、日期验证等功能。
 * 年份范围：1900-9999
 */
class NEFORCE_API dates : public iobject<dates>, public icommon<dates> {
private:
    years year_{1970}; ///< 年份
    months month_{1};  ///< 月份
    days day_{1};      ///< 日期

public:
    /**
     * @brief 每月天数表（非闰年）
     */
    static constexpr days month_days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

public:
    /**
     * @brief 默认构造函数，创建1970-01-01
     */
    constexpr dates() noexcept = default;

    NEFORCE_CONSTEXPR20 ~dates() = default;

    /**
     * @brief 构造函数
     * @param year 年份
     * @param month 月份
     * @param day 日期
     *
     * 如果日期无效，将保持默认值1970-01-01。
     */
    constexpr explicit dates(years year, const months month, const days day) noexcept {
        if (is_valid(year, month, day)) {
            year_ = year;
            month_ = month;
            day_ = day;
        }
    }

    constexpr dates(const dates&) noexcept = default;
    constexpr dates& operator=(const dates&) noexcept = default;
    constexpr dates(dates&&) noexcept = default;
    constexpr dates& operator=(dates&&) noexcept = default;

    /**
     * @brief 获取年份
     * @return 年份
     */
    NEFORCE_NODISCARD constexpr years year() const noexcept { return year_; }

    /**
     * @brief 获取月份
     * @return 月份
     */
    NEFORCE_NODISCARD constexpr months month() const noexcept { return month_; }

    /**
     * @brief 获取日期
     * @return 日期
     */
    NEFORCE_NODISCARD constexpr days day() const noexcept { return day_; }

    /**
     * @brief 检查日期是否有效
     * @param year 年份
     * @param month 月份
     * @param day 日期
     * @return 是否有效
     */
    static constexpr bool is_valid(years year, months month, days day) noexcept {
        if (year.count() < 1900 || year.count() > 9999) {
            return false;
        }
        if (month.count() < 1 || month.count() > 12) {
            return false;
        }
        return day.count() > 0 && day <= days_of_month(year, month);
    }

    /**
     * @brief 检查日期是否有效
     * @return 是否有效
     */
    NEFORCE_NODISCARD constexpr bool is_valid() const noexcept { return is_valid(year(), month(), day()); }

    /**
     * @brief 获取纪元起始日期
     * @return 纪元起始日期 1970-01-01
     */
    static constexpr dates epoch() noexcept { return dates{}; }

    /**
     * @brief 检查是否为闰年
     * @param year 年份
     * @return 是否为闰年
     */
    static constexpr bool is_leap_year(const years year) noexcept {
        return (year % 4 == years::zero() && year % 100 != years::zero()) || (year % 400 == years::zero());
    }

    /**
     * @brief 获取星期几
     * @return 0=周日，1=周一，...，6=周六
     */
    NEFORCE_NODISCARD constexpr days days_of_week() const noexcept {
        int64_t y = year().count();
        int64_t m = month().count();
        const int64_t d = day().count();
        if (m < 3) {
            --y;
            m += 12;
        }
        return days((d + 2 * m + 3 * (m + 1) / 5 + y + y / 4 - y / 100 + y / 400 + 1) % 7);
    }

    /**
     * @brief 获取指定年月的天数
     * @param year 年份
     * @param month 月份
     * @return 天数
     */
    static constexpr days days_of_month(const years year, const months month) noexcept {
        days day = month_days[month.count() - 1];
        if (month.count() == 2 && is_leap_year(year)) {
            day += 1;
        }
        return day;
    }

    /**
     * @brief 获取一年中的第几天
     * @return 天数（1-366）
     */
    NEFORCE_NODISCARD constexpr days days_of_year() const noexcept {
        const years y = year();
        const months m = month();
        days days = 0;
        for (months i = 1; i < m; ++i) {
            days += days_of_month(y, i);
        }
        return days + day();
    }

    /**
     * @brief 转换为儒略日
     * @return 儒略日数
     */
    NEFORCE_NODISCARD constexpr days to_julian_day() const noexcept {
        const int64_t y = year().count();
        const int64_t m = month().count();
        const int64_t a = (14 - m) / 12;
        const int64_t year = y + 4800 - a;
        const int64_t month = m + 12 * a - 3;
        return day() + days((153 * month + 2) / 5 + 365 * year + year / 4 - year / 100 + year / 400 - 32045);
    }

    /**
     * @brief 从儒略日转换
     * @param julian_day 儒略日数
     * @return 对应的日期
     */
    static constexpr dates from_julian_day(const days julian_day) noexcept {
        const int64_t a = julian_day.count() + 32044;
        const int64_t b = (4 * a + 3) / 146097;
        const int64_t c = a - (146097 * b) / 4;
        const int64_t d = (4 * c + 3) / 1461;
        const int64_t e = c - (1461 * d) / 4;
        const int64_t m = (5 * e + 2) / 153;

        const days day(e - (153 * m + 2) / 5 + 1);
        const months month(m + 3 - 12 * (m / 10));
        const years year(100 * b + d - 4800 + (m / 10));
        return dates(year, month, day);
    }

    /**
     * @brief 重置为纪元起始日期
     */
    constexpr void clear() noexcept {
        year_ = years(1970);
        month_ = months(1);
        day_ = days(1);
    }

    /**
     * @brief 相等比较
     */
    NEFORCE_NODISCARD constexpr bool equal_to(const dates& rhs) const noexcept {
        return year_ == rhs.year_ && month_ == rhs.month_ && day_ == rhs.day_;
    }

    /**
     * @brief 小于比较
     */
    NEFORCE_NODISCARD constexpr bool less_than(const dates& rhs) const noexcept {
        if (year_ < rhs.year_) {
            return true;
        }
        if (year_ == rhs.year_ && month_ < rhs.month_) {
            return true;
        }
        if (year_ == rhs.year_ && month_ == rhs.month_ && day_ < rhs.day_) {
            return true;
        }
        return false;
    }

    /**
     * @brief 日期加天数
     * @param day 要加的天数
     * @return 自身引用
     */
    constexpr dates& operator+=(const days day) noexcept {
        if (day == days::zero()) {
            return *this;
        }
        if (day < days::zero()) {
            return *this -= -day;
        }

        if (day > days{365}) {
            const days jd = to_julian_day() + day;
            *this = from_julian_day(jd);
            return *this;
        }

        days remaining = day;
        while (remaining > days::zero()) {
            const days days_in_month = days_of_month(year(), month());
            const days available = days_in_month - day_ + days{1};

            if (remaining < available) {
                day_ += remaining;
                break;
            }

            remaining -= available;
            day_ = days(1);
            if (++month_ > months(12)) {
                month_ = months(1);
                ++year_;
            }
        }
        return *this;
    }

    /**
     * @brief 日期减天数
     * @param day 要减的天数
     * @return 自身引用
     */
    constexpr dates& operator-=(const days day) noexcept {
        if (day < days::zero()) {
            return *this += -day;
        }

        day_ -= day;
        while (day_ <= days::zero()) {
            if (--month_ == months::zero()) {
                month_ = months(12);
                --year_;
            }
            day_ += days_of_month(year(), month());
        }
        return *this;
    }

    /**
     * @brief 日期加天数
     * @param day 天数
     * @return 新日期
     */
    constexpr dates operator+(const days day) const noexcept {
        dates ret(*this);
        ret += day;
        return ret;
    }

    /**
     * @brief 日期减天数
     * @param day 天数
     * @return 新日期
     */
    constexpr dates operator-(const days day) const noexcept {
        dates ret(*this);
        ret -= day;
        return ret;
    }

    /**
     * @brief 前置递增（加1天）
     */
    constexpr dates& operator++() {
        *this += 1;
        return *this;
    }

    /**
     * @brief 后置递增（加1天）
     */
    constexpr dates operator++(int) {
        const dates ret(*this);
        *this += 1;
        return ret;
    }

    /**
     * @brief 日期差
     * @param other 另一个日期
     * @return 相差天数
     */
    constexpr days operator-(const dates& other) const noexcept { return to_julian_day() - other.to_julian_day(); }

    /**
     * @brief 计算哈希值
     * @return 哈希值
     */
    NEFORCE_NODISCARD constexpr size_t to_hash() const noexcept {
        return hash_combine_all(day().count(), month().count(), year().count());
    }

    /**
     * @brief 转换为字符串
     * @return 格式为 YYYY-MM-DD 的字符串
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 string to_string() const {
        return format("{:04d}-{:02d}-{:02d}", year().count(), month().count(), day().count());
    }

    /**
     * @brief 从字符串解析
     * @param view 格式为 YYYY-MM-DD 的字符串
     * @return 解析得到的日期
     * @throws value_exception 格式错误时抛出
     */
    NEFORCE_NODISCARD constexpr static dates parse(const string_view view) {
        if (view.size() != 10 || view[4] != '-' || view[7] != '-') {
            NEFORCE_THROW_EXCEPTION(value_exception("Wrong string formation."));
        }
        const years year{integer64::parse(view.substr(0, 4)).value()};
        const months month{integer64::parse(view.substr(5, 2)).value()};
        const days day{integer64::parse(view.substr(8, 2)).value()};
        return dates(year, month, day);
    }

    /**
     * @brief 交换两个日期
     * @param other 另一个日期
     */
    constexpr void swap(dates& other) noexcept {
        _NEFORCE swap(year_, other.year_);
        _NEFORCE swap(month_, other.month_);
        _NEFORCE swap(day_, other.day_);
    }
};


/**
 * @class times
 * @brief 时间类
 *
 * 表示一天中的时间，支持时间间隔计算。
 */
class NEFORCE_API times : public iobject<times>, public icommon<times> {
private:
    hours hour_{hours::zero()};       ///< 小时
    minutes minute_{minutes::zero()}; ///< 分钟
    seconds second_{seconds::zero()}; ///< 秒

public:
    /**
     * @brief 默认构造函数，创建00:00:00
     */
    constexpr times() noexcept = default;

    NEFORCE_CONSTEXPR20 ~times() = default;

    /**
     * @brief 构造函数
     * @param hour 小时
     * @param minute 分钟
     * @param second 秒
     */
    constexpr explicit times(const hours hour, const minutes minute, const seconds second) noexcept {
        if (is_valid(hour, minute, second)) {
            hour_ = hour;
            minute_ = minute;
            second_ = second;
        }
    }

    constexpr times(const times&) noexcept = default;
    constexpr times& operator=(const times&) noexcept = default;
    constexpr times(times&&) noexcept = default;
    constexpr times& operator=(times&&) noexcept = default;

    /**
     * @brief 获取小时
     * @return 小时
     */
    NEFORCE_NODISCARD constexpr hours hour() const noexcept { return hour_; }

    /**
     * @brief 获取分钟
     * @return 分钟
     */
    NEFORCE_NODISCARD constexpr minutes minute() const noexcept { return minute_; }

    /**
     * @brief 获取秒
     * @return 秒
     */
    NEFORCE_NODISCARD constexpr seconds second() const noexcept { return second_; }

    /**
     * @brief 检查时间是否有效
     * @param hour 小时
     * @param minute 分钟
     * @param second 秒
     * @return 是否有效
     */
    static constexpr bool is_valid(hours hour, minutes minute, seconds second) noexcept {
        return hour.count() >= 0 && hour.count() < 24 && minute.count() >= 0 && minute.count() < 60 &&
               second.count() >= 0 && second.count() < 60;
    }

    /**
     * @brief 检查时间是否有效
     * @return 是否有效
     */
    NEFORCE_NODISCARD constexpr bool is_valid() const noexcept { return is_valid(hour(), minute(), second()); }

    /**
     * @brief 重置为00:00:00
     */
    constexpr void clear() noexcept {
        hour_ = hours::zero();
        minute_ = minutes::zero();
        second_ = seconds::zero();
    }

    /**
     * @brief 转换为总秒数
     * @return 从00:00:00开始的秒数
     */
    NEFORCE_NODISCARD constexpr seconds to_seconds() const noexcept { return hour() + minute() + second(); }

    /**
     * @brief 相等比较
     */
    NEFORCE_NODISCARD constexpr bool equal_to(const times& other) const noexcept {
        return hour_ == other.hour_ && minute_ == other.minute_ && second_ == other.second_;
    }

    /**
     * @brief 小于比较
     */
    NEFORCE_NODISCARD constexpr bool less_than(const times& other) const noexcept {
        if (hour_ < other.hour_) {
            return true;
        }
        if (hour_ == other.hour_) {
            if (minute_ < other.minute_) {
                return true;
            }
            if (minute_ == other.minute_ && second_ < other.second_) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief 时间加秒数
     * @param second 要加的秒数
     * @return 自身引用
     */
    constexpr times& operator+=(const seconds second) {
        if (second < seconds::zero()) {
            return *this -= -second;
        }

        second_ += second;
        const auto extra_min = time_cast<minutes>(second_);
        second_ %= seconds(60);

        minute_ += extra_min;
        const auto extra_hour = time_cast<hours>(minute_);
        minute_ %= minutes(60);

        hour_ += extra_hour;
        hour_ %= hours(24);

        return *this;
    }

    /**
     * @brief 时间减秒数
     * @param second 要减的秒数
     * @return 自身引用
     */
    constexpr times& operator-=(const seconds second) noexcept {
        if (second < seconds::zero()) {
            return *this += -second;
        }

        seconds total = to_seconds() - second;
        total %= seconds(86400);
        if (total < seconds::zero()) {
            total += seconds(86400);
        }

        hour_ = hours((total / 3600).count());
        minute_ = minutes(((total % 3600) / 60).count());
        second_ = seconds((total % 60).count());
        return *this;
    }

    /**
     * @brief 时间加秒数
     * @param second 秒数
     * @return 新时间
     */
    constexpr times operator+(const seconds second) const noexcept {
        times ret(*this);
        ret += second;
        return ret;
    }

    /**
     * @brief 时间减秒数
     * @param second 秒数
     * @return 新时间
     */
    constexpr times operator-(const seconds second) const noexcept {
        times ret(*this);
        ret -= second;
        return ret;
    }

    /**
     * @brief 前置递增（加1秒）
     */
    constexpr times& operator++() { return *this += 1; }

    /**
     * @brief 后置递增（加1秒）
     */
    constexpr times operator++(int) {
        const times ret(*this);
        *this += 1;
        return ret;
    }

    /**
     * @brief 前置递减（减1秒）
     */
    constexpr times& operator--() { return *this -= 1; }

    /**
     * @brief 后置递减（减1秒）
     */
    constexpr times operator--(int) {
        const times ret(*this);
        *this -= 1;
        return ret;
    }

    /**
     * @brief 时间差
     * @param other 另一个时间
     * @return 相差的秒数
     */
    constexpr seconds operator-(const times& other) const noexcept {
        seconds diff = hour() - other.hour();
        diff += minute() - other.minute();
        diff += second() - other.second();
        return diff;
    }

    /**
     * @brief 计算哈希值
     * @return 哈希值
     */
    NEFORCE_NODISCARD constexpr size_t to_hash() const noexcept {
        return hash_combine_all(hour().count(), minute().count(), second().count());
    }

    /**
     * @brief 转换为字符串
     * @return 格式为 HH:MM:SS 的字符串
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 string to_string() const {
        return format("{:02d}:{:02d}:{:02d}", hour().count(), minute().count(), second().count());
    }

    /**
     * @brief 从字符串解析
     * @param view 格式为 HH:MM:SS 的字符串
     * @return 解析得到的时间
     * @throws value_exception 格式错误时抛出
     */
    NEFORCE_NODISCARD static constexpr times parse(const string_view view) {
        if (view.size() != 8 || view[2] != ':' || view[5] != ':') {
            NEFORCE_THROW_EXCEPTION(value_exception("Wrong string formation."));
        }
        const hours hour{integer64::parse(view.substr(0, 2)).value()};
        const minutes minute{integer64::parse(view.substr(3, 2)).value()};
        const seconds second{integer64::parse(view.substr(6, 2)).value()};
        return times(hour, minute, second);
    }

    /**
     * @brief 交换两个时间
     * @param other 另一个时间
     */
    constexpr void swap(times& other) noexcept {
        _NEFORCE swap(hour_, other.hour_);
        _NEFORCE swap(minute_, other.minute_);
        _NEFORCE swap(second_, other.second_);
    }
};


/**
 * @class datetime
 * @brief 日期时间类
 *
 * 组合日期和时间，支持时区处理。
 * 提供多种格式的解析和格式化：
 * - ISO格式（YYYY-MM-DDTHH:MM:SS）
 * - ISO带时区（YYYY-MM-DDTHH:MM:SS±HH:MM 或 Z）
 * - GMT格式（RFC 1123）
 * - 简单格式（YYYY-MM-DD HH:MM:SS）
 */
class NEFORCE_API datetime : public iobject<datetime>, public icommon<datetime> {
private:
    dates date_;                              ///< 日期部分
    times time_;                              ///< 时间部分
    seconds offset_second_ = seconds::zero(); ///< 时区偏移
    bool has_timezone_ = false;               ///< 是否有时区信息

private:
    /**
     * @brief 将月份名称转换为月份
     * @param view 月份名称
     * @return 月份数字，失败返回 0
     */
    static constexpr months prase_months(const string_view view) {
        constexpr string_view months_string[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                                 "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        for (int i = 0; i < 12; ++i) {
            if (view == months_string[i]) {
                return i + 1;
            }
        }
        return 0;
    }

public:
    constexpr datetime() noexcept = default;

    NEFORCE_CONSTEXPR20 ~datetime() = default;

    constexpr datetime(const datetime&) noexcept = default;
    constexpr datetime& operator=(const datetime&) noexcept = default;
    constexpr datetime(datetime&&) noexcept = default;
    constexpr datetime& operator=(datetime&&) noexcept = default;

    /**
     * @brief 从日期和时间构造
     * @param year 年份
     * @param month 月份
     * @param day 日期
     * @param hour 小时
     * @param minute 分钟
     * @param second 秒
     */
    constexpr explicit datetime(const years year, const months month, const days day, const hours hour,
                                const minutes minute, const seconds second) noexcept :
    date_(year, month, day),
    time_(hour, minute, second) {}

    /**
     * @brief 从日期、时间和时区构造
     * @param year 年份
     * @param month 月份
     * @param day 日期
     * @param hour 小时
     * @param minute 分钟
     * @param second 秒
     * @param offset 时区偏移
     */
    constexpr explicit datetime(const years year, const months month, const days day, const hours hour,
                                const minutes minute, const seconds second, const seconds offset) noexcept :
    date_(year, month, day),
    time_(hour, minute, second),
    offset_second_(offset),
    has_timezone_(true) {}

    /**
     * @brief 从日期和时间对象构造
     * @param date 日期对象
     * @param time 时间对象
     */
    constexpr explicit datetime(const dates& date, const times& time) noexcept :
    date_(date),
    time_(time) {}

    /**
     * @brief 从日期、时间对象和时区构造
     * @param date 日期对象
     * @param time 时间对象
     * @param offset 时区偏移
     */
    constexpr explicit datetime(const dates& date, const times& time, const seconds offset) noexcept :
    date_(date),
    time_(time),
    offset_second_(offset),
    has_timezone_(true) {}

    /**
     * @brief 从日期构造，时间部分为 00:00:00
     * @param date 日期对象
     */
    constexpr explicit datetime(const dates& date) noexcept :
    date_(date) {}

    /**
     * @brief 从时间构造，日期部分为 1970-01-01
     * @param time 时间对象
     */
    constexpr explicit datetime(const times& time) noexcept :
    time_(time) {}

    /**
     * @brief 检查时间是否有效
     * @return 是否有效
     */
    NEFORCE_NODISCARD constexpr bool is_valid() const noexcept { return date_.is_valid() && time_.is_valid(); }

    /**
     * @brief 从日期赋值
     * @param date 日期对象
     * @return 自身引用
     */
    constexpr datetime& operator=(const dates& date) noexcept {
        date_ = date;
        return *this;
    }

    /**
     * @brief 从时间赋值
     * @param time 时间对象
     * @return 自身引用
     */
    constexpr datetime& operator=(const times& time) noexcept {
        time_ = time;
        return *this;
    }

    /**
     * @brief 获取日期部分
     * @return 日期对象
     */
    NEFORCE_NODISCARD constexpr const dates& date() const noexcept { return date_; }

    /**
     * @brief 获取时间部分
     * @return 时间对象
     */
    NEFORCE_NODISCARD constexpr const times& time() const noexcept { return time_; }

    /**
     * @brief 获取小时
     * @return 小时
     */
    NEFORCE_NODISCARD constexpr hours hour() const noexcept { return time_.hour(); }

    /**
     * @brief 获取分钟
     * @return 分钟
     */
    NEFORCE_NODISCARD constexpr minutes minute() const noexcept { return time_.minute(); }

    /**
     * @brief 获取秒
     * @return 秒
     */
    NEFORCE_NODISCARD constexpr seconds second() const noexcept { return time_.second(); }

    /**
     * @brief 获取年份
     * @return 年份
     */
    NEFORCE_NODISCARD constexpr years year() const noexcept { return date_.year(); }

    /**
     * @brief 获取月份
     * @return 月份
     */
    NEFORCE_NODISCARD constexpr months month() const noexcept { return date_.month(); }

    /**
     * @brief 获取日期
     * @return 日期
     */
    NEFORCE_NODISCARD constexpr days day() const noexcept { return date_.day(); }

    /**
     * @brief 检查是否有时区信息
     * @return 是否有时区
     */
    NEFORCE_NODISCARD constexpr bool has_timezone() const noexcept { return has_timezone_; }

    /**
     * @brief 获取时区偏移
     * @return 时区偏移
     */
    NEFORCE_NODISCARD constexpr seconds offset_second() const noexcept { return offset_second_; }

    /**
     * @brief 获取纪元起始时间，1970-01-01 00:00:00 UTC
     * @return 纪元起始时间
     */
    NEFORCE_NODISCARD static constexpr datetime epoch() noexcept { return datetime{}; }

    /**
     * @brief 获取当前本地时间
     * @return 当前本地时间
     */
    NEFORCE_NODISCARD static datetime now() noexcept;

    /**
     * @brief 重置为纪元起始时间
     */
    constexpr void clear() noexcept {
        date_.clear();
        time_.clear();
        offset_second_ = seconds::zero();
        has_timezone_ = false;
    }

    /**
     * @brief 相等比较
     */
    NEFORCE_NODISCARD constexpr bool equal_to(const datetime& other) const noexcept {
        return date_ == other.date_ && time_ == other.time_ && has_timezone_ == other.has_timezone_ &&
               offset_second_ == other.offset_second_;
    }

    /**
     * @brief 小于比较
     */
    NEFORCE_NODISCARD constexpr bool less_than(const datetime& other) const noexcept {
        if (date_ < other.date_) {
            return true;
        } else if (date_ == other.date_) {
            if (time_ < other.time_) {
                return true;
            } else if (time_ == other.time_) {
                if (has_timezone_ && other.has_timezone_ && offset_second_ < other.offset_second_) {
                    return true;
                }
            }
        }
        return false;
    }

    /**
     * @brief 加持续时间
     * @param delta 要加的持续时间
     * @return 自身引用
     */
    constexpr datetime& operator+=(const seconds delta) noexcept {
        if (delta < seconds::zero()) {
            return *this -= -delta;
        }

        const seconds current_total(time_.to_seconds());
        seconds new_total = current_total + delta;
        const days to_add = floor<days>(new_total);
        new_total -= time_cast<seconds>(to_add);

        date_ += to_add;
        time_ = times(new_total.count() / 3600, (new_total.count() % 3600) / 60, new_total.count() % 60);
        return *this;
    }

    /**
     * @brief 减持续时间
     * @param delta 要减的持续时间
     * @return 自身引用
     */
    constexpr datetime& operator-=(const seconds delta) noexcept {
        if (delta < seconds::zero()) {
            return *this += -delta;
        }

        const seconds current_total(time_.to_seconds());
        seconds new_total = current_total - delta;
        const days days_to_subtract = floor<days>(new_total);
        new_total -= time_cast<seconds>(days_to_subtract);

        date_ -= -days_to_subtract;
        time_ = times(new_total.count() / 3600, (new_total.count() % 3600) / 60, new_total.count() % 60);
        return *this;
    }

    /**
     * @brief 加持续时间
     * @param delta 要加的持续时间
     * @return 新时间
     */
    constexpr datetime operator+(const _NEFORCE seconds delta) const noexcept {
        datetime ret(*this);
        ret += delta;
        return ret;
    }

    /**
     * @brief 减持续时间
     * @param delta 要减的持续时间
     * @return 新时间
     */
    constexpr datetime operator-(const _NEFORCE seconds delta) const noexcept {
        datetime ret(*this);
        ret -= delta;
        return ret;
    }

    /**
     * @brief 前置递增（加1秒）
     */
    constexpr datetime& operator++() { return *this += 1; }

    /**
     * @brief 后置递增（加1秒）
     */
    constexpr datetime operator++(int) {
        const datetime ret(*this);
        *this += 1;
        return ret;
    }

    /**
     * @brief 前置递减（减1秒）
     */
    constexpr datetime& operator--() { return *this -= 1; }

    /**
     * @brief 后置递减（减1秒）
     */
    constexpr datetime operator--(int) {
        const datetime ret(*this);
        *this -= 1;
        return ret;
    }

    /**
     * @brief 时间差
     * @param other 另一个时间
     * @return 相差的秒数，1970 年之前的时间为负
     */
    constexpr seconds operator-(const datetime& other) const noexcept {
        const datetime lhs_utc = this->to_UTC();
        const datetime rhs_utc = other.to_UTC();
        const days diff = lhs_utc.date_ - rhs_utc.date_;
        return time_cast<seconds>(diff) + (lhs_utc.time_ - rhs_utc.time_);
    }

    /**
     * @brief 转换为时区偏移字符串
     * @return 格式为 ±HH:MM 或 "Z"
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 string to_offset_string() const {
        if (!has_timezone_) {
            return {};
        }
        if (offset_second_ == seconds::zero()) {
            return "Z";
        }
        seconds total = offset_second_;
        const char sign = total >= seconds::zero() ? '+' : '-';
        total = total >= seconds::zero() ? total : -total;
        return sign + format("{:02d}:{:02d}", (total / 3600).count(), ((total % 3600) / 60).count());
    }

    /**
     * @brief 从UTC时间转换为本地时间
     * @param utc UTC时间
     * @param offset 本地时区偏移
     * @return 本地时间
     */
    static constexpr datetime from_UTC(const datetime& utc, const seconds offset = 0) noexcept {
        datetime utc_time = utc;
        if (utc.has_timezone_ && utc.offset_second_ != seconds::zero()) {
            utc_time = utc.to_UTC();
        }
        datetime local = utc_time + offset;
        local.offset_second_ = offset;
        local.has_timezone_ = true;
        return local;
    }

    /**
     * @brief 转换为UTC时间
     * @return UTC时间
     */
    NEFORCE_NODISCARD constexpr datetime to_UTC() const noexcept {
        if (!has_timezone_) {
            return *this;
        }
        datetime utc = *this;
        utc -= offset_second_;
        utc.offset_second_ = seconds::zero();
        utc.has_timezone_ = true;
        return utc;
    }

    /**
     * @brief 转换为 RFC 3339
     * @return 格式为 YYYY-MM-DDTHH:MM:SSZ 或 YYYY-MM-DDTHH:MM:SS±HH:MM
     * @note RFC 3339 要求必须包含时区信息
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 string to_RFC3339() const {
        if (has_timezone_) {
            return date_.to_string() + "T" + time_.to_string() + to_offset_string();
        } else {
            return date_.to_string() + "T" + time_.to_string() + "Z";
        }
    }

    /**
     * @brief 解析 RFC 3339
     * @param view RFC 3339 格式字符串
     * @return 解析得到的日期时间
     * @throws value_exception 格式错误或缺少时区信息时抛出
     */
    NEFORCE_NODISCARD static constexpr datetime parse_RFC3339(const string_view view) {
        if (view.size() < 20 || view[10] != 'T') {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid RFC3339 datetime format."));
        }

        const auto d = dates::parse(view.substr(0, 10));
        const auto t = times::parse(view.substr(11, 8));

        size_t pos = 19;
        if (pos < view.size() && view[pos] == '.') {
            ++pos;
            const size_t first_digit = pos;
            while (pos < view.size() && view[pos] >= '0' && view[pos] <= '9') {
                ++pos;
            }
            if (pos == first_digit) {
                NEFORCE_THROW_EXCEPTION(value_exception("Invalid RFC3339 fractional seconds."));
            }
        }

        if (pos >= view.size()) {
            NEFORCE_THROW_EXCEPTION(value_exception("RFC3339 requires timezone offset (Z or ±HH:MM)."));
        }

        if (view[pos] == 'Z') {
            if (pos + 1 != view.size()) {
                NEFORCE_THROW_EXCEPTION(value_exception("Invalid RFC3339 format: trailing characters after 'Z'."));
            }
            return datetime(d, t, 0);
        } else if (view[pos] == '+' || view[pos] == '-') {
            if (view.size() != pos + 6) {
                NEFORCE_THROW_EXCEPTION(value_exception("Invalid RFC3339 timezone offset format."));
            }
            if (view[pos + 3] != ':') {
                NEFORCE_THROW_EXCEPTION(value_exception("Invalid RFC3339 timezone offset format, expected ':'."));
            }

            const char sign = view[pos];
            const int64_t hours = integer64::parse(view.substr(pos + 1, 2)).value();
            const int64_t minutes = integer64::parse(view.substr(pos + 4, 2)).value();

            if (hours < 0 || hours > 23 || minutes < 0 || minutes > 59) {
                NEFORCE_THROW_EXCEPTION(value_exception("Invalid RFC3339 timezone offset values."));
            }

            seconds total_offset = hours * 3600 + minutes * 60;
            if (sign == '-') {
                total_offset = -total_offset;
            }
            return datetime(d, t, total_offset);
        }

        NEFORCE_THROW_EXCEPTION(value_exception("Invalid RFC3339 datetime format."));
    }

    /**
     * @brief 尝试解析 RFC 3339
     * @param view RFC 3339 格式字符串
     * @return 是否解析成功
     */
    NEFORCE_CONSTEXPR20 bool try_parse_RFC3339(const string_view view) noexcept {
        try {
            datetime tmp = datetime::parse_RFC3339(view);
            swap(tmp);
        } catch (const exception& e) {
            return false;
        }
        return true;
    }

    /**
     * @brief 转换为 RFC 1123
     * @return 格式为 "Wed, 21 Dec 2022 10:00:00 GMT"
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 string to_RFC1123() const {
        constexpr string_view months_string[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                                 "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

        constexpr string_view weekdays_string[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

        const datetime utc = to_UTC();
        const auto utc_date = utc.date();
        const auto utc_time = utc.time();

        int64_t wday = utc_date.days_of_week().count();
        if (wday < 0 || wday >= 7) {
            wday = 0;
        }

        int64_t mon_idx = utc_date.month().count() - 1;
        if (mon_idx < 0 || mon_idx >= 12) {
            mon_idx = 0;
        }

        return format("{}, {:02d} {} {} {} GMT", weekdays_string[wday], utc_date.day().count(), months_string[mon_idx],
                      utc_date.year().count(), utc_time.to_string());
    }

    /**
     * @brief 解析 RFC 1123
     * @param view RFC 1123 格式字符串
     * @return 解析得到的日期时间
     * @throws value_exception 格式错误时抛出
     */
    NEFORCE_NODISCARD static constexpr datetime parse_RFC1123(string_view view) {
        if (view.size() < 29) {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid date length."));
        }
        if (view.substr(3, 2) != ", ") {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid date format"));
        }

        view.remove_prefix(5);
        const int64_t day = integer64::parse(view.head(2)).value();
        view.remove_prefix(3);
        const int64_t mon = prase_months(view.head(3)).count();
        if (mon == 0) {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid month in date"));
        }
        view.remove_prefix(4);
        const int64_t year = integer64::parse(view.head(4)).value();
        view.remove_prefix(5);
        const int64_t hour = integer64::parse(view.head(2)).value();
        view.remove_prefix(3);
        const int64_t minute = integer64::parse(view.head(2)).value();
        view.remove_prefix(3);
        const int64_t second = integer64::parse(view.head(2)).value();
        view.remove_prefix(3);

        if (view != "GMT") {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid timezone in date"));
        }
        return datetime(year, mon, day, hour, minute, second);
    }

    /**
     * @brief 尝试解析 RFC 1123
     * @param view RFC 1123 格式字符串
     * @return 是否解析成功
     */
    NEFORCE_CONSTEXPR20 bool try_parse_RFC1123(const string_view view) noexcept {
        try {
            datetime tmp = datetime::parse_RFC1123(view);
            swap(tmp);
        } catch (const exception& e) {
            return false;
        }
        return true;
    }

    /**
     * @brief 转换为 ISO 8601
     * @return 格式为 YYYY-MM-DDTHH:MM:SS
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 string to_ISO8601() const {
        return date_.to_string() + "T" + time_.to_string();
    }

    /**
     * @brief 解析 ISO 8601
     * @param view ISO 8601 格式字符串
     * @return 解析得到的日期时间
     * @throws value_exception 格式错误时抛出
     */
    NEFORCE_NODISCARD static constexpr datetime parse_ISO8601(const string_view view) {
        if (view.size() < 19 || view[10] != 'T') {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid ISO 8601 datetime format."));
        }
        const dates d = dates::parse(view.substr(0, 10));
        size_t time_len = 8;
        if (view.size() >= 19) {
            time_len = 8;
        }
        const times t = times::parse(view.substr(11, time_len));
        return datetime(d, t);
    }

    /**
     * @brief 尝试解析 ISO 8601
     * @param view ISO 8601 格式字符串
     * @return 是否解析成功
     */
    NEFORCE_CONSTEXPR20 bool try_parse_ISO8601(const string_view view) noexcept {
        try {
            datetime tmp = datetime::parse_ISO8601(view);
            swap(tmp);
        } catch (const exception& e) {
            return false;
        }
        return true;
    }

    /**
     * @brief 转换为简单格式
     * @return 格式为 YYYY-MM-DD HH:MM:SS
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 string to_string() const {
        return date_.to_string() + " " + time_.to_string();
    }

    /**
     * @brief 解析简单格式
     * @param view 格式为 YYYY-MM-DD HH:MM:SS 的字符串
     * @return 解析得到的日期时间
     * @throws value_exception 格式错误时抛出
     */
    NEFORCE_NODISCARD static constexpr datetime parse(const string_view view) {
        if (view.size() != 19 || view[10] != ' ') {
            NEFORCE_THROW_EXCEPTION(value_exception("Wrong string formation."));
        }
        const dates d = dates::parse(view.substr(0, 10));
        const times t = times::parse(view.substr(11, 8));
        return datetime(d, t);
    }

    /**
     * @brief 计算哈希值
     * @return 哈希值
     */
    NEFORCE_NODISCARD constexpr size_t to_hash() const noexcept {
        return hash_combine_all(date_, time_, has_timezone_, offset_second_.count());
    }

    /**
     * @brief 交换两个日期时间
     * @param other 另一个日期时间
     */
    constexpr void swap(datetime& other) noexcept {
        _NEFORCE swap(date_, other.date_);
        _NEFORCE swap(time_, other.time_);
        _NEFORCE swap(offset_second_, other.offset_second_);
        _NEFORCE swap(has_timezone_, other.has_timezone_);
    }
};


/**
 * @class timestamp
 * @brief 时间戳类
 *
 * 表示从1970-01-01 00:00:00 UTC开始的秒数。
 * 包装了int64_t，提供与datetime的相互转换。
 */
class NEFORCE_API timestamp : public iobject<timestamp>, public icommon<timestamp> {
private:
    seconds second_;

public:
    using value_type = int64_t; ///< 值类型

    constexpr timestamp() noexcept = default;

    NEFORCE_CONSTEXPR20 ~timestamp() = default;

    constexpr timestamp(const timestamp& other) noexcept :
    second_(other.second_) {}

    constexpr timestamp& operator=(const timestamp& other) noexcept {
        second_ = other.second_;
        return *this;
    }

    /**
     * @brief 从秒数构造
     * @param value 秒数
     */
    constexpr explicit timestamp(const seconds value) noexcept :
    second_(value) {}

    /**
     * @brief 从日期时间构造
     * @param dt 日期时间
     */
    constexpr explicit timestamp(const datetime& dt) noexcept {
        const datetime utc = dt.to_UTC();
        second_ = utc - datetime::epoch().to_UTC();
    }

    /**
     * @brief 获取当前时间戳
     * @return 当前时间戳
     */
    NEFORCE_NODISCARD static timestamp now() noexcept;

    /**
     * @brief 转换为日期时间
     * @return 对应的日期时间
     */
    NEFORCE_NODISCARD constexpr datetime to_datetime() const noexcept { return datetime::epoch() + second_; }

    /**
     * @brief 转换为字符串
     * @return 数字字符串
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 string to_string() const { return integer64(second_.count()).to_string(); }

    /**
     * @brief 转换为 64 位有符号整数
     * @return 64 位有符号整数值
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 int64_t to_int64() const { return second_.count(); }

    /**
     * @brief 转换为 64 位无符号整数
     * @return 64 位无符号整数值
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 uint64_t to_uint64() const { return static_cast<uint64_t>(second_.count()); }

    /**
     * @brief 返回时间戳
     * @return 时间戳
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 seconds second() const { return second_; }

    /**
     * @brief 从字符串解析
     * @param view 数字字符串
     * @return 解析得到的时间戳
     */
    NEFORCE_NODISCARD static constexpr timestamp parse(const string_view view) {
        return timestamp{integer64::parse(view).value()};
    }

    /**
     * @brief 重置为 0
     */
    constexpr void clear() noexcept { second_ = seconds::zero(); }


    /**
     * @brief 计算哈希值
     * @return 数值的哈希值
     */
    NEFORCE_NODISCARD constexpr size_t to_hash() const noexcept { return hash<int64_t>()(second_.count()); }

    /**
     * @brief 交换内容
     * @param other 要交换的另一个对象
     */
    constexpr void swap(timestamp& other) noexcept { _NEFORCE swap(second_, other.second_); }

    /**
     * @brief 相等比较操作符
     * @param other 右侧对象
     * @return 两个对象的数值是否相等
     */
    NEFORCE_NODISCARD constexpr bool equal_to(const timestamp& other) const noexcept {
        return second_ == other.second_;
    }

    /**
     * @brief 小于比较操作符
     * @param other 右侧对象
     * @return 当前对象的数值是否小于右侧对象的数值
     */
    NEFORCE_NODISCARD constexpr bool less_than(const timestamp& other) const noexcept {
        return second_ < other.second_;
    }
};

/** @} */ // DateTime

/**
 * @addtogroup Format 字符串格式化
 * @{
 */

/**
 * @brief datetime 格式化器特化
 *
 * 当 opts.loc 非空时，使用 locale 感知的日期时间格式化；
 * 否则退化为 ISO 8601 格式。
 */
template <>
struct formatter<datetime> {
    string operator()(const datetime& value, const format_options& options) const {
#ifdef NEFORCE_SUPPORT_LOCALE
        if (options.loc != nullptr) {
            return options.loc->format_datetime(value, locale::date_style::medium, locale::time_style::medium);
        }
#endif
        return value.to_ISO8601();
    }
};

/** @} */ // Format

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_TIME_DATETIME_HPP__
