namespace nl_fixture {
    using u32 = unsigned int;

    struct pair {
        u32 left;
        u32 right;
    };

    u32 struct_default(u32 value) noexcept {
        pair p;
        p.left = value;
        p.right = value;
        return p.left;
    }
} // namespace nl_fixture
