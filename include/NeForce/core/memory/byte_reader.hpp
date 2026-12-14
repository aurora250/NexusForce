#ifndef NEFORCE_CORE_MEMORY_BYTE_READER_HPP__
#define NEFORCE_CORE_MEMORY_BYTE_READER_HPP__

/**
 * @file byte_reader.hpp
 * @brief 带边界检查的字节读取器
 *
 * 封装只读字节视图及读取位置，提供安全的逐字节、多字节整数、字节块与位级读取操作。
 */

#include "NeForce/core/memory/endian.hpp"
#include "NeForce/core/memory/memory_view.hpp"
#include "NeForce/core/string/string_view.hpp"
#include "NeForce/core/utility/optional.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup ByteReader 字节读取器
 * @brief 带边界检查的字节级协议解析工具
 * @{
 */

/**
 * @class byte_reader
 * @brief 带边界检查的字节读取器
 */
class byte_reader {
private:
    const_byte_view view_;   ///< 底层字节视图
    size_t pos_ = 0;         ///< 当前读取位置
    uint64_t bit_buf_ = 0;   ///< 位读取缓冲区
    size_t bits_in_buf_ = 0; ///< 位缓冲区中缓存的位数

public:
    /**
     * @brief 构造空读取器
     */
    byte_reader() noexcept = default;

    /**
     * @brief 从原始指针和长度构造
     * @param data 缓冲区指针，长度为零时可为空指针
     * @param size 缓冲区大小
     */
    byte_reader(const byte_t* data, size_t size) noexcept :
    view_(data, size) {}

    /**
     * @brief 从字节视图构造
     * @param view 字节视图
     */
    explicit byte_reader(const_byte_view view) noexcept :
    view_(view) {}

    /**
     * @brief 底层缓冲区指针
     */
    NEFORCE_NODISCARD const byte_t* data() const noexcept { return view_.data(); }

    /**
     * @brief 底层缓冲区总大小
     */
    NEFORCE_NODISCARD size_t size() const noexcept { return view_.size(); }

    /**
     * @brief 底层缓冲区是否为空
     */
    NEFORCE_NODISCARD bool empty() const noexcept { return view_.empty(); }

    /**
     * @brief 当前读取位置
     */
    NEFORCE_NODISCARD size_t position() const noexcept { return pos_; }

    /**
     * @brief 剩余可读字节数
     */
    NEFORCE_NODISCARD size_t remaining() const noexcept { return view_.size() - pos_; }

    /**
     * @brief 是否已读完所有数据
     */
    NEFORCE_NODISCARD bool exhausted() const noexcept { return pos_ >= view_.size(); }

    /**
     * @brief 完整字节视图
     */
    NEFORCE_NODISCARD const_byte_view view() const noexcept { return view_; }

    /**
     * @brief 尚未读取的字节视图
     */
    NEFORCE_NODISCARD const_byte_view remaining_view() const noexcept {
        return const_byte_view(view_.data() + pos_, remaining());
    }

    /**
     * @brief 查看当前字节而不消费
     * @return 当前字节，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<byte_t> peek_byte() const noexcept {
        if (pos_ >= view_.size()) {
            return none;
        }
        return view_[pos_];
    }

    /**
     * @brief 读取一个字节
     * @return 成功返回该字节，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<byte_t> read_u8() noexcept {
        if (pos_ >= view_.size()) {
            return none;
        }
        return view_[pos_++];
    }

    /**
     * @brief 读取大端序 16 位无符号整数
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint16_t> read_be16() noexcept {
        if (remaining() < 2) {
            return none;
        }
        const uint16_t value = endian::read_be16(view_.data() + pos_);
        pos_ += 2;
        return value;
    }

    /**
     * @brief 读取大端序 24 位无符号整数
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint32_t> read_be24() noexcept {
        if (remaining() < 3) {
            return none;
        }
        const uint32_t value = endian::read_be24(view_.data() + pos_);
        pos_ += 3;
        return value;
    }

    /**
     * @brief 读取大端序 32 位无符号整数
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint32_t> read_be32() noexcept {
        if (remaining() < 4) {
            return none;
        }
        const uint32_t value = endian::read_be32(view_.data() + pos_);
        pos_ += 4;
        return value;
    }

    /**
     * @brief 读取大端序 48 位无符号整数
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint64_t> read_be48() noexcept {
        if (remaining() < 6) {
            return none;
        }
        const uint64_t value = static_cast<uint64_t>(endian::read_be16(view_.data() + pos_)) << 32 |
                               endian::read_be32(view_.data() + pos_ + 2);
        pos_ += 6;
        return value;
    }

    /**
     * @brief 读取大端序 64 位无符号整数
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint64_t> read_be64() noexcept {
        if (remaining() < 8) {
            return none;
        }
        const uint64_t value = endian::read_be64(view_.data() + pos_);
        pos_ += 8;
        return value;
    }

    /**
     * @brief 读取小端序 16 位无符号整数
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint16_t> read_le16() noexcept {
        if (remaining() < 2) {
            return none;
        }
        const uint16_t value = endian::read_le16(view_.data() + pos_);
        pos_ += 2;
        return value;
    }

    /**
     * @brief 读取小端序 24 位无符号整数
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint32_t> read_le24() noexcept {
        if (remaining() < 3) {
            return none;
        }
        const uint32_t value = endian::read_le24(view_.data() + pos_);
        pos_ += 3;
        return value;
    }

    /**
     * @brief 读取小端序 32 位无符号整数
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint32_t> read_le32() noexcept {
        if (remaining() < 4) {
            return none;
        }
        const uint32_t value = endian::read_le32(view_.data() + pos_);
        pos_ += 4;
        return value;
    }

    /**
     * @brief 读取小端序 64 位无符号整数
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint64_t> read_le64() noexcept {
        if (remaining() < 8) {
            return none;
        }
        const uint64_t value = endian::read_le64(view_.data() + pos_);
        pos_ += 8;
        return value;
    }

    /**
     * @brief 读取指定长度的字节块
     * @param count 要读取的字节数
     * @return 成功返回字节视图，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<const_byte_view> read_bytes(size_t count) noexcept {
        if (remaining() < count) {
            return none;
        }
        const_byte_view view(view_.data() + pos_, count);
        pos_ += count;
        return view;
    }

    /**
     * @brief 读取指定长度的字符串
     * @param count 要读取的字节数
     * @return 成功返回字符串视图，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<string_view> read_string(size_t count) noexcept {
        const auto bytes = read_bytes(count);
        if (!bytes) {
            return none;
        }
        return string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    }

    /**
     * @brief 读取剩余全部字节
     * @return 剩余字节视图
     */
    const_byte_view read_remaining() noexcept {
        const const_byte_view view(view_.data() + pos_, remaining());
        pos_ = view_.size();
        return view;
    }

    /**
     * @brief 跳过指定数量的字节
     * @param count 要跳过的字节数
     * @return 跳过成功返回 true，数据不足返回 false
     */
    bool skip(size_t count) noexcept {
        if (remaining() < count) {
            return false;
        }
        pos_ += count;
        return true;
    }

    /**
     * @brief 定位到指定绝对位置
     * @param position 新的读取位置
     * @return 位置有效返回 true，越界返回 false
     * @note 定位会丢弃位读取缓冲区中缓存的位
     */
    bool seek(size_t position) noexcept {
        if (position > view_.size()) {
            return false;
        }
        pos_ = position;
        bit_buf_ = 0;
        bits_in_buf_ = 0;
        return true;
    }

    /**
     * @brief 重置读取器到新的缓冲区
     * @param data 新的缓冲区指针
     * @param size 新的缓冲区大小
     */
    void reset(const byte_t* data, size_t size) noexcept {
        view_ = const_byte_view(data, size);
        pos_ = 0;
        bit_buf_ = 0;
        bits_in_buf_ = 0;
    }

    /**
     * @brief 重置读取器到新的字节视图
     * @param view 新的字节视图
     */
    void reset(const_byte_view view) noexcept {
        view_ = view;
        pos_ = 0;
        bit_buf_ = 0;
        bits_in_buf_ = 0;
    }

    /**
     * @brief 读取指定位数
     * @param count 要读取的位数，最多 64
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint64_t> read_bits(uint8_t count) noexcept {
        if (count > 64) {
            return none;
        }
        if (count > bits_in_buf_ && remaining() < (count - bits_in_buf_ + 7) / 8) {
            return none;
        }
        uint64_t result = 0;
        while (count != 0) {
            if (bits_in_buf_ == 0) {
                refill_bits();
            }
            const auto take = static_cast<uint8_t>(count < bits_in_buf_ ? count : bits_in_buf_);
            const uint64_t next = *peek_bits(take);
            if (take < 64U) {
                result = (result << static_cast<unsigned>(take)) | next;
            } else {
                result = next;
            }
            bits_in_buf_ -= take;
            count -= take;
        }
        return result;
    }

    /**
     * @brief 预读指定位数而不消费
     * @param count 要预读的位数，最多 64
     * @return 成功返回该值，数据不足返回 none
     */
    NEFORCE_NODISCARD optional<uint64_t> peek_bits(uint8_t count) const noexcept {
        if (count == 0) {
            return uint64_t{0};
        }
        if (count > 64 || bits_in_buf_ < count) {
            return none;
        }
        const unsigned shift = 64U - static_cast<unsigned>(count);
        const uint64_t mask = numeric_traits<uint64_t>::max() >> shift;
        return (bit_buf_ >> (bits_in_buf_ - count)) & mask;
    }

    /**
     * @brief 跳过指定位数
     * @param count 要跳过的位数
     */
    void skip_bits(uint8_t count) noexcept {
        if (count <= bits_in_buf_) {
            bits_in_buf_ -= count;
        } else {
            bits_in_buf_ = 0;
        }
    }

    /**
     * @brief 位缓冲区中剩余的可读位数
     * @return 剩余的可读位数
     */
    NEFORCE_NODISCARD size_t bits_remaining() const noexcept { return bits_in_buf_; }

    /**
     * @brief 从字节缓冲区中补充一个字节到位缓冲区
     * @return 成功返回 true，字节耗尽或缓冲区无法容纳一个完整字节时返回 false
     */
    bool refill_bits() noexcept {
        if (exhausted() || bits_in_buf_ > 56) {
            return false;
        }
        bit_buf_ = (bit_buf_ << 8) | view_[pos_++];
        bits_in_buf_ += 8;
        return true;
    }
};

/** @} */ // ByteReader

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_MEMORY_BYTE_READER_HPP__
