namespace nl_fixture {
    using u32 = unsigned int;
    using u64 = unsigned long;

    u32 helper(u32 x) noexcept { return x + 1U; }

    u32 pos_call(u64* scratch, u32 x) noexcept {
        u32 y = helper(x);
        helper(y);
        return y;
    }
} // namespace nl_fixture
