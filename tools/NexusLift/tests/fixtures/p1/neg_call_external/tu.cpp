namespace nl_fixture {
    using u32 = unsigned int;

    u32 external_decl(u32 value) noexcept;

    u32 call_external(u32 value) noexcept {
        u32 result = external_decl(value);
        return result;
    }
} // namespace nl_fixture
