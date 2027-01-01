namespace nl_fixture {
    using u32 = unsigned int;

    void pos_void(u32 value) noexcept {
        if (value == 0U) {
            return;
        }
        u32 local = value;
        local = local + 1U;
    }
} // namespace nl_fixture
