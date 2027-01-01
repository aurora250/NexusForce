namespace nl_fixture {
    using u32 = unsigned int;

    u32 conditional_signed(bool flag) noexcept { return flag ? 1 : 2; }
} // namespace nl_fixture
