namespace nl_fixture {
    using u8 = unsigned char;
    using u16 = unsigned short;
    using u32 = unsigned int;
    using u64 = unsigned long;

    bool pos_scalars(u32 a, u32 b, bool flag) noexcept {
        u32 sum = a + b;
        u32 product = static_cast<u32>(sum * 3U);
        u32 diff = sum - b;
        u32 quotient = product / 2U;
        u32 remainder = product % 3U;
        u32 bits = (sum << 1U) | (sum >> 1U);
        u32 masked = bits & 0x00ffU;
        u32 xored = masked ^ 0x0f0fU;
        bool comparison = (a <= b) || (sum != 0U);
        u32 chosen = comparison ? product : diff;
        u8 narrow = static_cast<u8>(chosen & 0xffU);
        u16 wide = static_cast<u16>(chosen >> 8U);
        u64 total = static_cast<u64>(narrow) + static_cast<u64>(wide);
        u64 mixed = static_cast<u64>(chosen) + static_cast<u64>(a);
        bool same = flag && (a == b);
        if (!same) {
            quotient += 1U;
        } else {
            quotient = quotient + 1U;
        }
        sum += remainder;
        const u32 fixed = 3U;
        sum += fixed;
        return ((chosen != 0U) && (mixed > 0U) && (quotient != 0U)) || flag || (total != 0U);
    }
} // namespace nl_fixture
