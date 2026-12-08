#ifndef NEFORCE_CORE_MEMORY_BYTE_WRITER_HPP__
#define NEFORCE_CORE_MEMORY_BYTE_WRITER_HPP__

/**
 * @file byte_writer.hpp
 * @brief 带边界检查的字节写入器
 *
 * 封装字节向量及写出状态，提供安全的逐字节、多字节整数、字节块与位级追加写入操作。
 */

#include "NeForce/core/container/vector.hpp"
#include "NeForce/core/memory/endian.hpp"
#include "NeForce/core/string/string_view.hpp"
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup ByteWriter 字节写入器
 * @brief 字节级协议序列化工具
 * @{
 */

/**
 * @class byte_writer
 * @brief 带边界检查的字节写入器
 *
 * 支持两种工作模式：
 * - 拥有模式：默认构造时内部持有 byte_vector，通过 buffer() 取回结果
 * - 引用模式：以外部 byte_vector 构造，写入直接追加到该缓冲区
 */
class byte_writer {
private:
    byte_vector owned_;             ///< 拥有模式下的内部缓冲区
    byte_vector* target_ = nullptr; ///< 引用模式下的外部缓冲区
    uint64_t bit_buf_ = 0;          ///< 位写入缓冲区
    size_t bits_in_buf_ = 0;        ///< 位缓冲区中尚未写出的位数

    byte_vector& storage() noexcept { return target_ != nullptr ? *target_ : owned_; }
    NEFORCE_NODISCARD const byte_vector& storage() const noexcept { return target_ != nullptr ? *target_ : owned_; }

public:
    /**
     * @brief 构造空写入器
     */
    byte_writer() noexcept = default;

    /**
     * @brief 构造拥有模式的写入器并预留容量
     * @param capacity 预留的字节容量
     */
    explicit byte_writer(size_t capacity) { owned_.reserve(capacity); }

    /**
     * @brief 构造引用模式的写入器
     * @param target 外部缓冲区
     */
    explicit byte_writer(byte_vector& target) noexcept :
    target_(&target) {}

    /**
     * @brief 底层可写缓冲区
     */
    NEFORCE_NODISCARD byte_vector& buffer() noexcept { return storage(); }

    /**
     * @brief 底层只读缓冲区
     */
    NEFORCE_NODISCARD const byte_vector& buffer() const noexcept { return storage(); }

    /**
     * @brief 已写出的字节数
     */
    NEFORCE_NODISCARD size_t size() const noexcept { return storage().size(); }

    /**
     * @brief 是否尚未写出任何字节
     */
    NEFORCE_NODISCARD bool empty() const noexcept { return storage().empty(); }

    /**
     * @brief 底层缓冲区可写指针
     */
    NEFORCE_NODISCARD byte_t* data() noexcept { return storage().data(); }

    /**
     * @brief 底层缓冲区只读指针
     */
    NEFORCE_NODISCARD const byte_t* data() const noexcept { return storage().data(); }

    /**
     * @brief 已写出内容的可写字节视图
     */
    NEFORCE_NODISCARD byte_view view() noexcept { return byte_view(storage().data(), storage().size()); }

    /**
     * @brief 已写出内容的只读字节视图
     */
    NEFORCE_NODISCARD const_byte_view view() const noexcept {
        return const_byte_view(storage().data(), storage().size());
    }

    /**
     * @brief 预留底层缓冲区容量
     * @param capacity 预留的字节容量
     */
    void reserve(size_t capacity) { storage().reserve(capacity); }

    /**
     * @brief 清空底层缓冲区与位写入状态
     */
    void clear() noexcept {
        storage().clear();
        bit_buf_ = 0;
        bits_in_buf_ = 0;
    }

    /**
     * @brief 追加一个字节
     * @param value 要写入的值
     * @return 自身引用
     */
    byte_writer& write_u8(uint8_t value) {
        flush_bits();
        storage().push_back(static_cast<byte_t>(value));
        return *this;
    }

    /**
     * @brief 追加大端序 16 位无符号整数
     * @param value 要写入的值
     * @return 自身引用
     */
    byte_writer& write_be16(uint16_t value) {
        flush_bits();
        byte_vector& buffer = storage();
        const size_t offset = buffer.size();
        buffer.resize(offset + 2);
        endian::write_be16(buffer.data() + offset, value);
        return *this;
    }

    /**
     * @brief 追加大端序 24 位无符号整数
     * @param value 要写入的值，仅使用低 24 位
     * @return 自身引用
     */
    byte_writer& write_be24(uint32_t value) {
        flush_bits();
        byte_vector& buffer = storage();
        const size_t offset = buffer.size();
        buffer.resize(offset + 3);
        buffer[offset] = static_cast<byte_t>((value >> 16) & 0xFF);
        buffer[offset + 1] = static_cast<byte_t>((value >> 8) & 0xFF);
        buffer[offset + 2] = static_cast<byte_t>(value & 0xFF);
        return *this;
    }

    /**
     * @brief 追加大端序 32 位无符号整数
     * @param value 要写入的值
     * @return 自身引用
     */
    byte_writer& write_be32(uint32_t value) {
        flush_bits();
        byte_vector& buffer = storage();
        const size_t offset = buffer.size();
        buffer.resize(offset + 4);
        endian::write_be32(buffer.data() + offset, value);
        return *this;
    }

    /**
     * @brief 追加大端序 48 位无符号整数
     * @param value 要写入的值，仅使用低 48 位
     * @return 自身引用
     */
    byte_writer& write_be48(uint64_t value) {
        flush_bits();
        byte_vector& buffer = storage();
        const size_t offset = buffer.size();
        buffer.resize(offset + 6);
        endian::write_be16(buffer.data() + offset, static_cast<uint16_t>((value >> 32) & 0xFFFF));
        endian::write_be32(buffer.data() + offset + 2, static_cast<uint32_t>(value & 0xFFFFFFFF));
        return *this;
    }

    /**
     * @brief 追加大端序 64 位无符号整数
     * @param value 要写入的值
     * @return 自身引用
     */
    byte_writer& write_be64(uint64_t value) {
        flush_bits();
        byte_vector& buffer = storage();
        const size_t offset = buffer.size();
        buffer.resize(offset + 8);
        endian::write_be64(buffer.data() + offset, value);
        return *this;
    }

    /**
     * @brief 追加小端序 16 位无符号整数
     * @param value 要写入的值
     * @return 自身引用
     */
    byte_writer& write_le16(uint16_t value) {
        flush_bits();
        byte_vector& buffer = storage();
        const size_t offset = buffer.size();
        buffer.resize(offset + 2);
        endian::write_le16(buffer.data() + offset, value);
        return *this;
    }

    /**
     * @brief 追加小端序 24 位无符号整数
     * @param value 要写入的值，仅使用低 24 位
     * @return 自身引用
     */
    byte_writer& write_le24(uint32_t value) {
        flush_bits();
        byte_vector& buffer = storage();
        const size_t offset = buffer.size();
        buffer.resize(offset + 3);
        endian::write_le24(buffer.data() + offset, value);
        return *this;
    }

    /**
     * @brief 追加小端序 32 位无符号整数
     * @param value 要写入的值
     * @return 自身引用
     */
    byte_writer& write_le32(uint32_t value) {
        flush_bits();
        byte_vector& buffer = storage();
        const size_t offset = buffer.size();
        buffer.resize(offset + 4);
        endian::write_le32(buffer.data() + offset, value);
        return *this;
    }

    /**
     * @brief 追加小端序 64 位无符号整数
     * @param value 要写入的值
     * @return 自身引用
     */
    byte_writer& write_le64(uint64_t value) {
        flush_bits();
        byte_vector& buffer = storage();
        const size_t offset = buffer.size();
        buffer.resize(offset + 8);
        endian::write_le64(buffer.data() + offset, value);
        return *this;
    }

    /**
     * @brief 追加字节块
     * @param data 字节指针
     * @param count 字节数
     * @return 自身引用
     */
    byte_writer& write_bytes(const byte_t* data, size_t count) {
        if (count == 0) {
            return *this;
        }
        flush_bits();
        byte_vector& buffer = storage();
        buffer.insert(buffer.end(), data, data + count);
        return *this;
    }

    /**
     * @brief 追加字节视图
     * @param view 字节视图
     * @return 自身引用
     */
    byte_writer& write_bytes(const_byte_view view) { return write_bytes(view.data(), view.size()); }

    /**
     * @brief 追加字节向量
     * @param data 字节向量
     * @return 自身引用
     */
    byte_writer& write_bytes(const byte_vector& data) { return write_bytes(data.data(), data.size()); }

    /**
     * @brief 追加字符串内容
     * @param text 字符串视图
     * @return 自身引用
     */
    byte_writer& write_string(string_view text) {
        return write_bytes(reinterpret_cast<const byte_t*>(text.data()), text.size());
    }

    /**
     * @brief 在指定绝对位置写入大端序 16 位无符号整数
     * @param offset 目标偏移
     * @param value 要写入的值
     * @return 偏移有效且写入成功返回 true
     */
    bool patch_be16(size_t offset, uint16_t value) noexcept {
        byte_vector& buffer = storage();
        if (offset > buffer.size() || buffer.size() - offset < 2) {
            return false;
        }
        endian::write_be16(buffer.data() + offset, value);
        return true;
    }

    /**
     * @brief 在指定绝对位置写入大端序 32 位无符号整数
     * @param offset 目标偏移
     * @param value 要写入的值
     * @return 偏移有效且写入成功返回 true
     */
    bool patch_be32(size_t offset, uint32_t value) noexcept {
        byte_vector& buffer = storage();
        if (offset > buffer.size() || buffer.size() - offset < 4) {
            return false;
        }
        endian::write_be32(buffer.data() + offset, value);
        return true;
    }

    /**
     * @brief 在指定绝对位置写入大端序 64 位无符号整数
     * @param offset 目标偏移
     * @param value 要写入的值
     * @return 偏移有效且写入成功返回 true
     */
    bool patch_be64(size_t offset, uint64_t value) noexcept {
        byte_vector& buffer = storage();
        if (offset > buffer.size() || buffer.size() - offset < 8) {
            return false;
        }
        endian::write_be64(buffer.data() + offset, value);
        return true;
    }

    /**
     * @brief 追加指定位数
     * @param value 要写入的值，仅使用低 count 位
     * @param count 要写入的位数，最多 64
     * @return 自身引用
     */
    byte_writer& write_bits(uint64_t value, uint8_t count) {
        if (count > 64) {
            count = 64;
        }
        size_t remaining_bits = count;
        while (remaining_bits > 0) {
            const size_t take = (8 - bits_in_buf_) < remaining_bits ? (8 - bits_in_buf_) : remaining_bits;
            remaining_bits -= take;
            const uint64_t chunk = (value >> remaining_bits) & ((1ULL << take) - 1ULL);
            bit_buf_ = (bit_buf_ << take) | chunk;
            bits_in_buf_ += take;
            if (bits_in_buf_ == 8) {
                storage().push_back(static_cast<byte_t>(bit_buf_));
                bit_buf_ = 0;
                bits_in_buf_ = 0;
            }
        }
        return *this;
    }

    /**
     * @brief 以零填充对齐并写出尚未写满的位流
     */
    void flush_bits() noexcept {
        if (bits_in_buf_ == 0) {
            return;
        }
        const auto padding = static_cast<uint8_t>(8 - bits_in_buf_);
        storage().push_back(static_cast<byte_t>((bit_buf_ << padding) & 0xFF));
        bit_buf_ = 0;
        bits_in_buf_ = 0;
    }

    /**
     * @brief 位缓冲区中尚未写出的位数
     */
    NEFORCE_NODISCARD size_t bits_pending() const noexcept { return bits_in_buf_; }
};

/** @} */ // ByteWriter

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_MEMORY_BYTE_WRITER_HPP__
