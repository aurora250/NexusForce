namespace nl_fixture {
    using u32 = unsigned int;

#define NLF_ADD_ONE(x) ((x) + 1U)

    u32 macro_use(u32 value) noexcept { return NLF_ADD_ONE(value); }
} // namespace nl_fixture
