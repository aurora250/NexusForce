namespace nl_fixture {
    using u32 = unsigned int;

    u32 array_init(u32 value) noexcept {
        u32 values[2];
        values[0] = value;
        return values[0];
    }
} // namespace nl_fixture
