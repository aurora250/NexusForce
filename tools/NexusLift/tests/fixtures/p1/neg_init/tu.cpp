namespace nl_fixture {
    using u32 = unsigned int;

    u32 missing_init(u32 value) noexcept {
        u32 result;
        result = value;
        return result;
    }
} // namespace nl_fixture
