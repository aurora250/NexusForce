namespace nl_fixture {
    using u32 = unsigned int;

    u32 conditional_mixed(bool flag, u32 value) noexcept { return flag ? value : true; }
} // namespace nl_fixture
