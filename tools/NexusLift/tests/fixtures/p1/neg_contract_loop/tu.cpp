namespace nl_fixture {
    using u64 = unsigned long;

    u64 loop_contract(u64 limit) noexcept {
        u64 total = 0U;
        for (u64 i = 0U; i < limit; ++i) {
            total = total + i;
        }
        return total;
    }
} // namespace nl_fixture
