namespace nl_fixture {
    using u32 = unsigned int;

    u32 pointer_local(u32 value) noexcept {
        u32 local = value;
        u32* pointer = &local;
        return *pointer;
    }
} // namespace nl_fixture
