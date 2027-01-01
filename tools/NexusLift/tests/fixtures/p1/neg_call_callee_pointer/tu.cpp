namespace nl_fixture {
    using u32 = unsigned int;

    void helper(u32* value) noexcept { value[0] = 1U; }

    u32 call_pointer(u32 value) noexcept {
        u32 local = value;
        helper(&local);
        return local;
    }
} // namespace nl_fixture
