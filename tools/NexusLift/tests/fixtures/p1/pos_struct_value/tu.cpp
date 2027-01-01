namespace nl_fixture {
    using u32 = unsigned int;

    struct pair {
        u32 left = 0U;
        u32 right = 1U;
    };

    pair make_pair(u32 seed) noexcept {
        pair p;
        p.left = seed;
        p.right = seed + 1U;
        return p;
    }

    u32 sum_pair(pair p) noexcept { return p.left + p.right; }
} // namespace nl_fixture
