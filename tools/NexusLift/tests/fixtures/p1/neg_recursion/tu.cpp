namespace nl_fixture {
    using u32 = unsigned int;

    u32 recursion(u32 value) noexcept {
        u32 result = recursion(value);
        return result;
    }
} // namespace nl_fixture
