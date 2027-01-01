namespace nl_fixture {
    using u32 = unsigned int;
    using u64 = unsigned long;

    struct pair {
        u32 left = 0U;
        u32 right = 1U;
    };

    u32 pos_arrays_struct(u32 seed) noexcept {
        u32 values[4] = {};
        values[0] = seed;
        values[1] = static_cast<u32>(values[0] + 1U);
        pair p;
        p.left = values[1];
        p.right = p.left + 1U;
        pair q = p;
        p = q;
        pair r = p;
        u32 result = r.left + r.right + q.left;
        return result;
    }
} // namespace nl_fixture
