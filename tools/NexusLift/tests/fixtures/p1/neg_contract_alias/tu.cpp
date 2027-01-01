namespace nl_fixture {
    using u32 = unsigned int;
    using u64 = unsigned long;

    void copy(u32* destination, const u32* source, u64 count) noexcept { destination[0] = source[0]; }
} // namespace nl_fixture
