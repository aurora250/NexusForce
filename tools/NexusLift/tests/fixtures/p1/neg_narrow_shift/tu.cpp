namespace nl_fixture {
    using u32 = unsigned int;
    using u8 = unsigned char;

    u32 narrow_shift(u32 value, u8 count) noexcept { return value >> count; }
} // namespace nl_fixture
