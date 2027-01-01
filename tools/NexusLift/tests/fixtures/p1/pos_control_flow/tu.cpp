namespace nl_fixture {
    using u32 = unsigned int;
    using u64 = unsigned long;

    u64 pos_control_flow(u64 limit) noexcept {
        u64 total = 0U;
        for (u64 i = 0U; i < limit; ++i) {
            if ((i & 1U) == 0U) {
                total = total + i;
            } else {
                continue;
            }
            if (i > 10U) {
                break;
            }
        }
        u64 counter = 3U;
        while (counter > 0U) {
            --counter;
            total = total + 1U;
        }
        u64 down = 3U;
        do {
            --down;
            total = total + 1U;
        } while (down > 1U);
        return total;
    }
} // namespace nl_fixture
