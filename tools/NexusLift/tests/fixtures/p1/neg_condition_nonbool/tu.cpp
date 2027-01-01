namespace nl_fixture {
    using u32 = unsigned int;

    u32 condition_nonbool(u32 value) noexcept {
        if (value) {
            return 1U;
        }
        return 0U;
    }
} // namespace nl_fixture
