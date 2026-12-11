#include <NeForce/core/memory/memory_pool.hpp>
#include <NeForce/core/algorithm/compare.hpp>
#include <NeForce/core/sync/futex.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <new>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/config/windef.hpp>
#    include <sysinfoapi.h>
#    include <memoryapi.h>
#else
#    include <sys/mman.h>
#    include <unistd.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
namespace {
    constexpr uint32_t g_region_flag_cached = 0x1U;                        // 大对象区域已进入复用缓存
    constexpr uint32_t g_region_flag_free = 0x2U;                          // 大对象区域已处于空闲状态
    constexpr size_t g_max_request = static_cast<size_t>(1) << 46;         // 单次请求的字节数上限
    constexpr size_t g_slot_shift = 16;                                    // 地址映射表槽位位移（64 KiB）
    constexpr size_t g_span_header_size = 64;                              // span 头部占用字节数，块区从此偏移开始
    constexpr uint32_t g_span_flag_linked = 0x1U;                          // span 已挂入尺寸类链
    constexpr size_t g_map_l1_bits = 16;                                   // 地址映射表一级索引位数
    constexpr uintptr_t g_address_limit = static_cast<uintptr_t>(1) << 48; // 受支持的地址空间上界（256 TiB）
    constexpr size_t g_region_cache_buckets = 8;                           // 大对象区域缓存桶位数

    // 各尺寸类的块大小（字节）
    constexpr uint32_t g_block_sizes[memory_pool::class_count] = {
            16,   32,   48,   64,   80,   96,   112,  128,  160,   192,   224,   256,
            320,  384,  448,  512,  640,  768,  896,  1024, 1280,  1536,  1792,  2048,
            2560, 3072, 3584, 4096, 5120, 6144, 7168, 8192, 10240, 12288, 14336, 16384};

    NEFORCE_INLINE17 constexpr uint8_t g_kind_none = 0;  // 槽位不属于任何内存池
    NEFORCE_INLINE17 constexpr uint8_t g_kind_small = 1; // 槽位不属于任何内存池
    NEFORCE_INLINE17 constexpr uint8_t g_kind_large = 2; // 槽位属于大对象区域

    NEFORCE_INLINE17 constexpr uint32_t g_span_magic = 0x4E465350U;   // span 头部魔数
    NEFORCE_INLINE17 constexpr uint32_t g_region_magic = 0x4E465247U; // 大对象区域头部魔数

    /// Both spans and large regions start at a slot aligned address, so a 64 KiB map slot
    /// always describes exactly one pool object and its entry is never ambiguous.
    constexpr size_t g_slot_size = static_cast<size_t>(1) << g_slot_shift;
    constexpr size_t g_map_l1_size = static_cast<size_t>(1) << g_map_l1_bits;
    constexpr size_t g_map_l2_size = static_cast<size_t>(1) << g_map_l1_bits;
    constexpr size_t g_map_l2_bytes = g_map_l2_size * sizeof(memory_pool::map_entry);

    /// One map entry packs everything a verdict needs, so a single load cannot mix two publications:
    /// bits 0..1 kind, bits 2..7 size class, bits 8..31 owner pool identifier, bits 32..63 base slot index.
    constexpr uint64_t g_entry_kind_mask = 0x3U;
    constexpr uint64_t g_entry_class_shift = 2;
    constexpr uint64_t g_entry_class_mask = 0x3FU;
    constexpr uint64_t g_entry_owner_shift = 8;
    constexpr uint64_t g_entry_owner_mask = 0xFFFFFFU;
    constexpr uint64_t g_entry_base_shift = 32;
    constexpr uint64_t g_entry_base_mask = 0xFFFFFFFFULL;

    /// Alignment slack a large region may carry on top of its payload and still be thread cacheable.
    constexpr size_t g_region_alignment_slack = 65536;

    /// Nodes visited at most when splitting an overflowing class cache.
    constexpr uint32_t g_trim_walk_limit = 64;

    /// Runs of one span inside a single flush batch; the remainder falls back to the in-lock grouping path.
    constexpr size_t g_max_return_runs = 16;

    /// Spans unlinked in one pass and destroyed after the class lock is released.
    constexpr size_t g_max_deferred_spans = 32;

    /// Pool instances the registry can track simultaneously.
    constexpr size_t g_registry_slots = 256;

    /// Spin rounds before a contended lock falls back to a kernel wait.
    constexpr int g_lock_spin_rounds = 128;

    /// Target payload bytes per span, used to derive span geometry for every size class.
    constexpr size_t g_span_target_payload = 65536 - g_span_header_size;

    void lock_spin(memory_pool::spinlock& lock) noexcept {
        uint32_t expected = 0;
        for (int round = 0; round < g_lock_spin_rounds; ++round) {
            if (lock.value.compare_exchange_weak(expected, 1, memory_order_acquire, memory_order_relaxed)) {
                return;
            }
            expected = 0;
            this_thread::relax();
        }
        while (lock.value.exchange(2, memory_order_acquire) != 0) {
            _NEFORCE futex_wait(&lock.value, static_cast<platform_wait_t>(2));
        }
    }

    void unlock_spin(memory_pool::spinlock& lock) noexcept {
        if (lock.value.exchange(0, memory_order_release) == 2) {
            _NEFORCE futex_notify(&lock.value, true);
        }
    }

    struct scoped_spinlock {
        explicit scoped_spinlock(memory_pool::spinlock& target) noexcept :
        lock_(&target) {
            lock_spin(target);
        }
        ~scoped_spinlock() { unlock_spin(*lock_); }
        scoped_spinlock(const scoped_spinlock&) = delete;
        scoped_spinlock& operator=(const scoped_spinlock&) = delete;
        memory_pool::spinlock* lock_;
    };

    // The pool is built on first use, which can happen inside a static initializer,
    // so its construction must not call into any other component:
    // a call that allocates (sysinfo::instance() does) would re-enter the pool while it is still being built and read half initialized state.
    size_t page_size() noexcept {
        static size_t cached = []() -> size_t {
#ifdef NEFORCE_PLATFORM_WINDOWS
            ::SYSTEM_INFO info;
            ::GetSystemInfo(&info);
            return static_cast<size_t>(info.dwPageSize);
#else
            const long value = ::sysconf(_SC_PAGESIZE);
            return value > 0 ? static_cast<size_t>(value) : static_cast<size_t>(4096);
#endif
        }();
        return cached;
    }

    size_t round_up(const size_t value, const size_t align) noexcept {
        NEFORCE_DEBUG_VERIFY(align != 0, "memory pool alignment must not be zero.");
        return (value + align - 1) / align * align;
    }

    size_t region_bucket_of(const size_t need, const size_t buckets) noexcept {
        /// Large region cache bucket: power of two size buckets starting at 32 KiB,
        /// which is fine enough to keep neighbouring payload sizes from evicting each other,
        /// while the largest sizes still share the top bucket.
        constexpr size_t region_bucket_base = 32U << 10;

        size_t bucket = 0;
        size_t limit = region_bucket_base;
        while (need > limit && bucket + 1 < buckets) {
            limit <<= 1;
            ++bucket;
        }
        return bucket;
    }

    size_t divide_round_up(const size_t value, const size_t align) noexcept {
        NEFORCE_DEBUG_VERIFY(align != 0, "memory pool alignment must not be zero.");
        return (value + align - 1) / align;
    }

    void* os_map(const size_t bytes) noexcept {
        if (bytes == 0) {
            return nullptr;
        }
#ifdef NEFORCE_PLATFORM_WINDOWS
        return ::VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
        void* ptr = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        return ptr == MAP_FAILED ? nullptr : ptr;
#endif
    }

    void os_unmap(void* ptr, const size_t bytes) noexcept {
        if (ptr == nullptr) {
            return;
        }
#ifdef NEFORCE_PLATFORM_WINDOWS
        static_cast<void>(bytes);
        ::VirtualFree(ptr, 0, MEM_RELEASE);
#else
        ::munmap(ptr, bytes);
#endif
    }

    void* os_map_aligned(const size_t bytes, const size_t align) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
        static_cast<void>(align);
        return os_map(bytes);
#else
        const size_t align_size = align < page_size() ? page_size() : align;
        const size_t total = bytes + align_size;
        auto* raw = static_cast<char*>(os_map(total));
        if (raw == nullptr) {
            return nullptr;
        }
        const auto base = reinterpret_cast<uintptr_t>(raw);
        const uintptr_t aligned = (base + align_size - 1) & ~(static_cast<uintptr_t>(align_size) - 1);
        const auto head = static_cast<size_t>(aligned - base);
        const size_t tail = total - head - bytes;
        if (head != 0) {
            os_unmap(raw, head);
        }
        if (tail != 0) {
            os_unmap(reinterpret_cast<void*>(aligned + bytes), tail);
        }
        return reinterpret_cast<void*>(aligned);
#endif
    }

    struct map_root {
        atomic<memory_pool::map_entry*> l1[g_map_l1_size];
    };

    atomic<map_root*>& map_root_slot() noexcept {
        static atomic<map_root*> slot;
        return slot;
    }

    memory_pool::spinlock& map_lock() noexcept {
        static memory_pool::spinlock lock;
        return lock;
    }

    uintptr_t slot_address(const uintptr_t addr) noexcept { return addr & ~(static_cast<uintptr_t>(g_slot_size) - 1); }

    uint64_t pack_entry(const uintptr_t base, const uint32_t owner_id, const uint16_t class_index,
                        const uint8_t kind) noexcept {
        NEFORCE_DEBUG_VERIFY((base & (g_slot_size - 1)) == 0, "memory pool object base must be slot aligned.");
        NEFORCE_DEBUG_VERIFY(base < g_address_limit,
                             "memory pool object base must be inside the supported address space.");
        NEFORCE_DEBUG_VERIFY((owner_id & ~static_cast<uint32_t>(g_entry_owner_mask)) == 0,
                             "memory pool identifier must fit the packed entry.");
        const auto base_slot = static_cast<uint64_t>((base >> g_slot_shift) & g_entry_base_mask);
        return (base_slot << g_entry_base_shift) |
               ((static_cast<uint64_t>(owner_id) & g_entry_owner_mask) << g_entry_owner_shift) |
               ((static_cast<uint64_t>(class_index) & g_entry_class_mask) << g_entry_class_shift) |
               (static_cast<uint64_t>(kind) & g_entry_kind_mask);
    }

    map_root* map_root_get(const bool create) noexcept {
        map_root* root = map_root_slot().load(memory_order_acquire);
        if (root != nullptr || !create) {
            return root;
        }
        scoped_spinlock guard(map_lock());
        root = map_root_slot().load(memory_order_relaxed);
        if (root == nullptr) {
            auto* fresh = static_cast<map_root*>(os_map(sizeof(map_root)));
            if (fresh == nullptr) {
                return nullptr;
            }
            map_root_slot().store(fresh, memory_order_release);
            root = fresh;
        }
        return root;
    }

    memory_pool::map_entry* map_page_get(map_root& root, const size_t index, const bool create) noexcept {
        memory_pool::map_entry* page = root.l1[index].load(memory_order_acquire);
        if (page != nullptr || !create) {
            return page;
        }
        scoped_spinlock guard(map_lock());
        page = root.l1[index].load(memory_order_relaxed);
        if (page == nullptr) {
            auto* fresh = static_cast<memory_pool::map_entry*>(os_map(g_map_l2_bytes));
            if (fresh == nullptr) {
                return nullptr;
            }
            root.l1[index].store(fresh, memory_order_release);
            page = fresh;
        }
        return page;
    }

    size_t map_l1_index(const uintptr_t addr) noexcept {
        return static_cast<size_t>((addr >> 32) & (g_map_l1_size - 1));
    }

    size_t map_l2_index(const uintptr_t addr) noexcept {
        return static_cast<size_t>((addr >> g_slot_shift) & (g_map_l2_size - 1));
    }

    struct map_view {
        void* base;
        uint32_t owner_id;
        uint16_t class_index;
        uint8_t kind;
    };

    bool map_read(const void* ptr, map_view& out) noexcept {
        const auto addr = reinterpret_cast<uintptr_t>(ptr);
        if (addr >= g_address_limit) {
            return false;
        }
        const map_root* root = map_root_slot().load(memory_order_acquire);
        if (root == nullptr) {
            return false;
        }
        const memory_pool::map_entry* page = root->l1[map_l1_index(addr)].load(memory_order_acquire);
        if (page == nullptr) {
            return false;
        }
        const uint64_t value = page[map_l2_index(addr)].value.load(memory_order_acquire);
        out.kind = static_cast<uint8_t>(value & g_entry_kind_mask);
        if (out.kind == g_kind_none) {
            return false;
        }
        const uint64_t base_slot = value >> g_entry_base_shift;
        if (base_slot == 0) {
            return false;
        }
        out.base = reinterpret_cast<void*>(static_cast<uintptr_t>(base_slot) << g_slot_shift);
        out.owner_id = static_cast<uint32_t>((value >> g_entry_owner_shift) & g_entry_owner_mask);
        out.class_index = static_cast<uint16_t>((value >> g_entry_class_shift) & g_entry_class_mask);
        return true;
    }

    bool map_cover(void* ptr, const size_t bytes, void* base, const uint32_t owner_id, const uint16_t class_index,
                   const uint8_t kind) noexcept {
        map_root* root = map_root_get(true);
        if (root == nullptr) {
            return false;
        }
        const auto first = reinterpret_cast<uintptr_t>(ptr);
        const uint64_t entry = pack_entry(reinterpret_cast<uintptr_t>(base), owner_id, class_index, kind);
        const size_t slots = divide_round_up(bytes, g_slot_size);
        for (size_t index = 0; index < slots; ++index) {
            const uintptr_t addr = first + index * g_slot_size;
            if (addr >= g_address_limit) {
                return false;
            }
            memory_pool::map_entry* page = map_page_get(*root, map_l1_index(addr), true);
            if (page == nullptr) {
                return false;
            }
            page[map_l2_index(addr)].value.store(entry, memory_order_release);
        }
        return true;
    }

    bool map_publish(const void* ptr, void* base, const uint32_t owner_id, const uint16_t class_index,
                     const uint8_t kind) noexcept {
        return map_cover(const_cast<void*>(ptr), 1, base, owner_id, class_index, kind);
    }

    void map_retire(const void* ptr) noexcept {
        const auto addr = reinterpret_cast<uintptr_t>(ptr);
        if (addr >= g_address_limit) {
            return;
        }
        const map_root* root = map_root_slot().load(memory_order_acquire);
        if (root == nullptr) {
            return;
        }
        memory_pool::map_entry* page = root->l1[map_l1_index(addr)].load(memory_order_acquire);
        if (page == nullptr) {
            return;
        }
        page[map_l2_index(addr)].value.store(0, memory_order_release);
    }

    void map_retire_range(void* ptr, const size_t bytes) noexcept {
        const auto first = reinterpret_cast<uintptr_t>(ptr);
        const auto slots = divide_round_up(bytes, g_slot_size);
        for (size_t index = 0; index < slots; ++index) {
            map_retire(reinterpret_cast<void*>(first + index * g_slot_size));
        }
    }

    atomic<uint32_t>* registry_ids() noexcept {
        static atomic<uint32_t> ids[g_registry_slots];
        return ids;
    }

    atomic<memory_pool*>* registry_pools() noexcept {
        static atomic<memory_pool*> pools[g_registry_slots];
        return pools;
    }

    memory_pool::spinlock& registry_lock() noexcept {
        static memory_pool::spinlock lock;
        return lock;
    }

    uint32_t& next_pool_id() noexcept {
        static uint32_t value = 1;
        return value;
    }

    memory_pool* registry_lookup(uint32_t id) noexcept;

    size_t registry_insert(memory_pool* pool, const uint32_t id) noexcept {
        scoped_spinlock guard(registry_lock());
        for (size_t index = 0; index < g_registry_slots; ++index) {
            if (registry_ids()[index].load(memory_order_relaxed) == 0) {
                registry_pools()[index].store(pool, memory_order_relaxed);
                registry_ids()[index].store(id, memory_order_release);
                return index;
            }
        }
        return g_registry_slots;
    }

    void registry_remove_at(const size_t slot, const uint32_t id) noexcept {
        if (slot >= g_registry_slots) {
            return;
        }
        scoped_spinlock guard(registry_lock());
        if (registry_ids()[slot].load(memory_order_relaxed) == id) {
            registry_pools()[slot].store(nullptr, memory_order_relaxed);
            registry_ids()[slot].store(0, memory_order_release);
        }
    }

    // Identifiers stay inside the packed map entry width, and an identifier that a live pool already holds is skipped:
    // two live pools never share one, which is what lets a published entry identify its owner exactly.
    // Recycling after the whole range is used is still safe, because an entry is retired together with the object it describes,
    // so no published entry outlives the pool that published it.
    uint32_t registry_next_id() noexcept {
        scoped_spinlock guard(registry_lock());
        for (;;) {
            const uint32_t id = next_pool_id();
            ++next_pool_id();
            if (next_pool_id() > static_cast<uint32_t>(g_entry_owner_mask)) {
                next_pool_id() = 1;
            }
            if (id != 0 && registry_lookup(id) == nullptr) {
                return id;
            }
        }
    }

    memory_pool* registry_lookup(const uint32_t id) noexcept {
        if (id == 0) {
            return nullptr;
        }
        for (size_t index = 0; index < g_registry_slots; ++index) {
            if (registry_ids()[index].load(memory_order_acquire) == id) {
                return registry_pools()[index].load(memory_order_relaxed);
            }
        }
        return nullptr;
    }

    void update_peak(atomic<size_t>& peak, const size_t value) noexcept {
        size_t current = peak.load(memory_order_relaxed);
        while (current < value) {
            if (peak.compare_exchange_weak(current, value, memory_order_relaxed, memory_order_relaxed)) {
                break;
            }
        }
    }

    void list_push_front(memory_pool::class_state& state, memory_pool::span_header* span) noexcept {
        span->prev = nullptr;
        span->next = state.partial;
        if (state.partial != nullptr) {
            state.partial->prev = span;
        } else {
            state.tail = span;
        }
        state.partial = span;
        span->flags |= g_span_flag_linked;
    }

    void list_push_back(memory_pool::class_state& state, memory_pool::span_header* span) noexcept {
        span->next = nullptr;
        span->prev = state.tail;
        if (state.tail != nullptr) {
            state.tail->next = span;
        } else {
            state.partial = span;
        }
        state.tail = span;
        span->flags |= g_span_flag_linked;
    }

    void list_unlink(memory_pool::class_state& state, memory_pool::span_header* span) noexcept {
        if ((span->flags & g_span_flag_linked) == 0) {
            return;
        }
        if (span->prev != nullptr) {
            span->prev->next = span->next;
        } else {
            state.partial = span->next;
        }
        if (span->next != nullptr) {
            span->next->prev = span->prev;
        } else {
            state.tail = span->prev;
        }
        span->next = nullptr;
        span->prev = nullptr;
        span->flags &= ~g_span_flag_linked;
    }

    alignas(memory_pool) byte_t g_system_pool_storage[sizeof(memory_pool)];

    uint8_t g_system_pool_built = 0;

    atomic<memory_pool*>& system_pool_slot() noexcept {
        static atomic<memory_pool*> slot;
        return slot;
    }

    memory_pool::spinlock& system_pool_lock() noexcept {
        static memory_pool::spinlock lock;
        return lock;
    }
} // namespace


memory_pool::memory_pool() noexcept { initialize(options()); }

memory_pool::memory_pool(const options& opts) noexcept { initialize(opts); }

memory_pool::~memory_pool() {
    alive_ = 0;
    registry_remove_at(registry_slot_, id_);
    release_all();
}

void memory_pool::initialize(const options& opts) noexcept {
    id_ = registry_next_id();
    alive_ = 1;
    options_ = opts;
    if (options_.thread_cache_batch == 0) {
        options_.thread_cache_batch = 1;
    }
    options_.thread_cache_max = max(options_.thread_cache_max, options_.thread_cache_batch);
    options_.max_cached_regions = min(options_.max_cached_regions, region_cache_slots - 1);

    const size_t page = page_size();
    for (size_t index = 0; index < class_count; ++index) {
        class_state& state = classes_[index];
        state.lock.value.store(0, memory_order_relaxed);
        state.partial = nullptr;
        state.tail = nullptr;
        state.span_count = 0;
        state.empty_count = 0;
        const size_t block = g_block_sizes[index];
        size_t count = g_span_target_payload / block;
        count = max<size_t>(count, 2);
        const size_t span = round_up(g_span_header_size + count * block, page);
        state.span_size = span;
        state.block_count = (span - g_span_header_size) / block;
        // Small classes refill in larger batches so that a refill, which takes the class lock,
        // is amortized over many operations; the batch is capped so no thread hoards a whole span.
        size_t batch = (options_.thread_cache_bytes + block - 1) / block;
        batch = batch < options_.thread_cache_batch ? options_.thread_cache_batch : batch;
        batch = batch > 256 ? 256 : batch;
        batch = min(batch, state.block_count);
        state.batch = static_cast<uint32_t>(batch);
        size_t cache_max = (options_.thread_cache_max_bytes + block - 1) / block;
        const size_t cache_floor = batch * 2;
        cache_max = cache_max < cache_floor ? cache_floor : cache_max;
        cache_max = cache_max < options_.thread_cache_max ? options_.thread_cache_max : cache_max;
        cache_max = min<size_t>(cache_max, 4096);
        state.cache_max = static_cast<uint32_t>(cache_max);
    }

    all_spans_ = nullptr;
    all_regions_ = nullptr;
    region_cache_count_ = 0;
    for (size_t index = 0; index < region_cache_slots; ++index) {
        region_cache_[index].region = nullptr;
        region_cache_[index].region_size = 0;
    }
    registry_lock_.value.store(0, memory_order_relaxed);
    region_lock_.value.store(0, memory_order_relaxed);
    os_mapped_bytes_.store(0, memory_order_relaxed);
    peak_mapped_bytes_.store(0, memory_order_relaxed);
    small_mapped_bytes_.store(0, memory_order_relaxed);
    large_mapped_bytes_.store(0, memory_order_relaxed);
    active_bytes_.store(0, memory_order_relaxed);
    empty_bytes_.store(0, memory_order_relaxed);
    peak_active_bytes_.store(0, memory_order_relaxed);
    os_map_calls_.store(0, memory_order_relaxed);
    os_unmap_calls_.store(0, memory_order_relaxed);
    foreign_releases_.store(0, memory_order_relaxed);
    double_free_releases_.store(0, memory_order_relaxed);
    registry_slot_ = registry_insert(this, id_);
}

size_t memory_pool::block_size(const size_t class_index) noexcept {
    return class_index < class_count ? g_block_sizes[class_index] : 0;
}


uint32_t memory_pool::id() const noexcept { return id_; }

const memory_pool::options& memory_pool::config() const noexcept { return options_; }

size_t memory_pool::foreign_release_count() const noexcept { return foreign_releases_.load(memory_order_relaxed); }

size_t memory_pool::double_free_count() const noexcept { return double_free_releases_.load(memory_order_relaxed); }

memory_pool::thread_cache& memory_pool::current_cache() noexcept {
    struct holder {
        thread_cache cache{};
        holder() noexcept { cache.owner_id = 0; }
        ~holder() { memory_pool::release_thread_cache(cache); }
    };
    // The default global dynamic TLS model calls __tls_get_addr on every cache access,
    // which is a measurable part of a single allocation.
    // The initial exec model resolves the offset once at load time instead.
    // Define NEFORCE_MEMORY_POOL_TLS_GLOBAL_DYNAMIC to go back to the default model,
    // which is what a build that must survive an arbitrary dlopen() of this library needs.
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_COMPILER_GNUC) && \
        !defined(NEFORCE_MEMORY_POOL_TLS_GLOBAL_DYNAMIC)
    thread_local holder instance __attribute__((tls_model("initial-exec")));
#else
    thread_local holder instance;
#endif
    return instance.cache;
}

memory_pool* memory_pool::pool_for_id(const uint32_t id) noexcept { return registry_lookup(id); }

void memory_pool::release_thread_cache(thread_cache& cache) noexcept {
    cache.last_claim = 0;
    memory_pool* owner = pool_for_id(cache.owner_id);
    if (owner != nullptr) {
        for (size_t index = 0; index < class_count; ++index) {
            if (cache.entries[index].count != 0) {
                owner->return_blocks(index, cache.entries[index].list, cache.entries[index].count);
            }
            cache.entries[index].list = nullptr;
            cache.entries[index].count = 0;
        }
        // Region slots are indexed by size bucket, so every slot has to be visited
        // instead of only the first region_count of them.
        for (size_t index = 0; index < thread_region_slots; ++index) {
            if (cache.regions[index].region != nullptr) {
                cache.regions[index].region->flags &= ~g_region_flag_cached;
                owner->return_region(cache.regions[index].region);
                cache.regions[index].region = nullptr;
                cache.regions[index].region_size = 0;
            }
        }
    } else {
        for (size_t index = 0; index < class_count; ++index) {
            cache.entries[index].list = nullptr;
            cache.entries[index].count = 0;
        }
    }
    cache.region_count = 0;
    cache.region_bytes = 0;
    cache.owner_id = 0;
}

bool memory_pool::bind_cache(thread_cache& cache) noexcept {
    if (cache.owner_id == id_) {
        return true;
    }
    release_thread_cache(cache);
    for (size_t index = 0; index < class_count; ++index) {
        cache.entries[index].cache_max = classes_[index].cache_max;
    }
    cache.owner_id = id_;
    return true;
}

void memory_pool::cache_trim(thread_cache& cache, const size_t class_index) noexcept {
    class_cache& entry = cache.entries[class_index];
    const uint32_t total = entry.count;
    void* head = entry.list;
    void* tail = head;
    uint32_t walked = 1;
    while (walked < total / 2 && walked < g_trim_walk_limit && tail != nullptr) {
        tail = *static_cast<void**>(tail);
        ++walked;
    }
    void* returned = nullptr;
    if (tail != nullptr) {
        returned = *static_cast<void**>(tail);
        *static_cast<void**>(tail) = nullptr;
    }
    entry.list = nullptr;
    entry.count = 0;
    if (returned != nullptr) {
        const size_t handled = return_blocks(class_index, returned, total);
        entry.list = head;
        entry.count = total > handled ? static_cast<uint32_t>(total - handled) : 0;
    } else {
        entry.list = head;
        entry.count = total;
    }
}

bool memory_pool::thread_region_fits(const size_t need) const noexcept {
    // The payload cap is compared against the mapped size of the region,
    // so the header and the alignment padding a payload sized request carries do not push it out of the thread cache.
    return need <= options_.thread_region_bytes + g_region_alignment_slack;
}

void* memory_pool::allocate_small(thread_cache& cache, const size_t class_index) noexcept {
    if (cache.owner_id != id_) {
        bind_cache(cache);
    }
    if (cache.entries[class_index].count != 0) {
        void* block = cache.entries[class_index].list;
        cache.entries[class_index].list = *static_cast<void**>(block);
        --cache.entries[class_index].count;
        cache.last_claim = reinterpret_cast<uintptr_t>(block);
        if (options_.double_free_detection) {
            mark_block_live(block);
        }
        return block;
    }
    void* block = refill(cache, class_index);
    if (block != nullptr) {
        cache.last_claim = reinterpret_cast<uintptr_t>(block);
    }
    return block;
}


memory_pool::span_header* memory_pool::create_span(const size_t class_index) noexcept {
    const class_state& state = classes_[class_index];
    const size_t block = g_block_sizes[class_index];
    void* base = os_map_aligned(state.span_size, g_slot_size);
    if (base == nullptr) {
        return nullptr;
    }
    auto* span = static_cast<span_header*>(base);
    span->magic = g_span_magic;
    span->owner_id = id_;
    span->class_index = static_cast<uint32_t>(class_index);
    span->span_size = static_cast<uint32_t>(state.span_size);
    span->block_count = static_cast<uint32_t>(state.block_count);
    span->flags = 0;
    span->next = nullptr;
    span->prev = nullptr;
    span->global_next = nullptr;

    char* area = static_cast<char*>(base) + g_span_header_size;
    void* head = nullptr;
    for (size_t index = state.block_count; index > 0; --index) {
        void* block_ptr = area + (index - 1) * block;
        *static_cast<void**>(block_ptr) = head;
        if (options_.double_free_detection) {
            mark_block_free(block_ptr);
        }
        head = block_ptr;
    }
    span->free_head = head;
    span->free_count.store(static_cast<uint32_t>(state.block_count), memory_order_relaxed);
    span->used_count.store(0, memory_order_relaxed);

    if (!map_cover(base, state.span_size, base, id_, static_cast<uint16_t>(class_index), g_kind_small)) {
        os_unmap(base, state.span_size);
        return nullptr;
    }

    os_map_calls_.fetch_add(1, memory_order_relaxed);
    os_mapped_bytes_.fetch_add(state.span_size, memory_order_relaxed);
    small_mapped_bytes_.fetch_add(state.span_size, memory_order_relaxed);
    update_peak(peak_mapped_bytes_, os_mapped_bytes_.load(memory_order_relaxed));
    {
        scoped_spinlock guard(registry_lock_);
        span->global_next = all_spans_;
        all_spans_ = span;
    }
    return span;
}

void memory_pool::destroy_span(span_header* span) noexcept {
    if (span == nullptr) {
        return;
    }
    const size_t span_size = span->span_size;
    {
        scoped_spinlock guard(registry_lock_);
        span_header** link = &all_spans_;
        while (*link != nullptr && *link != span) {
            link = &(*link)->global_next;
        }
        if (*link == span) {
            *link = span->global_next;
        }
    }
    map_retire_range(span, span_size);
    span->magic = 0;
    os_unmap(span, span_size);
    os_unmap_calls_.fetch_add(1, memory_order_relaxed);
    os_mapped_bytes_.fetch_sub(span_size, memory_order_relaxed);
    small_mapped_bytes_.fetch_sub(span_size, memory_order_relaxed);
}

void* memory_pool::refill(thread_cache& cache, const size_t class_index) noexcept {
    class_state& state = classes_[class_index];
    void* batch = nullptr;
    uint32_t taken = 0;
    for (int attempt = 0; attempt < 4 && taken == 0; ++attempt) {
        bool need_span = false;
        {
            scoped_spinlock guard(state.lock);
            span_header* span = state.partial;
            if (span != nullptr && span->free_count.load(memory_order_relaxed) == 0) {
                list_unlink(state, span);
                span = nullptr;
            }
            if (span == nullptr) {
                need_span = true;
            } else {
                if (state.empty_count != 0 && span->used_count.load(memory_order_relaxed) == 0) {
                    --state.empty_count;
                    empty_bytes_.fetch_sub(span->span_size, memory_order_relaxed);
                    list_unlink(state, span);
                    list_push_front(state, span);
                }
                uint32_t want = options_.thread_cache_enabled ? state.batch : 1U;
                const uint32_t available = span->free_count.load(memory_order_relaxed);
                want = min(want, available);
                void* head = span->free_head;
                void* tail = head;
                for (uint32_t index = 1; index < want; ++index) {
                    tail = *static_cast<void**>(tail);
                }
                span->free_head = *static_cast<void**>(tail);
                *static_cast<void**>(tail) = nullptr;
                const uint32_t remaining = available - want;
                span->free_count.store(remaining, memory_order_relaxed);
                span->used_count.fetch_add(want, memory_order_relaxed);
                if (remaining == 0) {
                    list_unlink(state, span);
                }
                batch = head;
                taken = want;
            }
        }
        if (need_span) {
            span_header* fresh = create_span(class_index);
            if (fresh == nullptr) {
                return nullptr;
            }
            scoped_spinlock guard(state.lock);
            ++state.span_count;
            list_push_front(state, fresh);
            // The span is linked while still fully free, and the batch is taken under the next lock acquisition,
            // so it has to be accounted as an empty span in between: empty_count and the span list stay consistent
            // for every other thread, including one that runs verify() or a release in that window.
            ++state.empty_count;
            empty_bytes_.fetch_add(fresh->span_size, memory_order_relaxed);
        }
    }

    if (taken == 0) {
        return nullptr;
    }

    const size_t bytes = static_cast<size_t>(taken) * static_cast<size_t>(g_block_sizes[class_index]);
    const size_t active = active_bytes_.fetch_add(bytes, memory_order_relaxed) + bytes;
    update_peak(peak_active_bytes_, active);

    cache.entries[class_index].list = taken > 1 ? *static_cast<void**>(batch) : nullptr;
    cache.entries[class_index].count = taken - 1;
    if (options_.double_free_detection) {
        mark_block_live(batch);
    }
    return batch;
}

size_t memory_pool::return_blocks(const size_t class_index, void* head, const size_t count) noexcept {
    if (head == nullptr || count == 0) {
        return 0;
    }
    class_state& state = classes_[class_index];
    const size_t floor_spans = options_.purge_on_empty ? 0 : options_.max_empty_spans;
    const size_t budget = options_.purge_on_empty ? 0 : options_.max_empty_span_bytes;
    size_t handled = 0;
    size_t accepted = 0;
    void* node = head;

    // Grouping runs of one span and mapping the spans to unmap happen with no class lock held.
    // Every block handed to a thread cache keeps its span accounted as used,
    // so a span referenced by a batch in flight cannot be torn down by another thread.
    struct block_run {
        span_header* span;
        void* run_head;
        void* run_tail;
        size_t run_length;
    };

    while (node != nullptr && handled < count) {
        block_run runs[g_max_return_runs];
        size_t run_count = 0;
        size_t chunk_handled = 0;
        void* cursor = node;
        uintptr_t cached_slot = ~static_cast<uintptr_t>(0);
        span_header* cached_span = nullptr;
        while (cursor != nullptr && handled + chunk_handled < count && run_count < g_max_return_runs) {
            const uintptr_t slot = slot_address(reinterpret_cast<uintptr_t>(cursor));
            if (slot != cached_slot) {
                // Blocks of one flush batch usually come from a handful of spans,
                // so the address map is consulted once per slot instead of once per block.
                map_view view;
                cached_slot = slot;
                cached_span = nullptr;
                if (map_read(cursor, view) && view.kind == g_kind_small && view.owner_id == id_ &&
                    view.class_index == class_index) {
                    cached_span = static_cast<span_header*>(view.base);
                }
            }
            if (cached_span == nullptr) {
                cursor = *static_cast<void**>(cursor);
                ++chunk_handled;
                continue;
            }
            // Blocks of one span arrive consecutively,
            // so the whole run is spliced onto the span free list and accounted with a single update.
            void* run_head = cursor;
            void* run_tail = cursor;
            size_t run_length = 1;
            void* next = *static_cast<void**>(cursor);
            while (next != nullptr && handled + chunk_handled + run_length < count &&
                   slot_address(reinterpret_cast<uintptr_t>(next)) == slot) {
                run_tail = next;
                ++run_length;
                next = *static_cast<void**>(next);
            }
            runs[run_count].span = cached_span;
            runs[run_count].run_head = run_head;
            runs[run_count].run_tail = run_tail;
            runs[run_count].run_length = run_length;
            ++run_count;
            cursor = next;
            chunk_handled += run_length;
        }

        span_header* doomed[g_max_deferred_spans];
        size_t doomed_count = 0;
        {
            scoped_spinlock guard(state.lock);
            for (size_t index = 0; index < run_count; ++index) {
                auto* span = runs[index].span;
                const size_t run_length = runs[index].run_length;
                const uint32_t free_before = span->free_count.load(memory_order_relaxed);
                const uint32_t used_before = span->used_count.load(memory_order_relaxed);
                NEFORCE_DEBUG_VERIFY(free_before + run_length <= span->block_count,
                                     "memory pool detected a duplicated block.");
                if (free_before + run_length > span->block_count) {
                    continue;
                }
                if (free_before == 0) {
                    list_push_front(state, span);
                }
                *static_cast<void**>(runs[index].run_tail) = span->free_head;
                span->free_head = runs[index].run_head;
                span->free_count.store(free_before + static_cast<uint32_t>(run_length), memory_order_relaxed);
                const uint32_t used_after =
                        used_before > run_length ? used_before - static_cast<uint32_t>(run_length) : 0;
                span->used_count.store(used_after, memory_order_relaxed);
                if (used_after == 0) {
                    if ((span->flags & g_span_flag_linked) != 0) {
                        list_unlink(state, span);
                    }
                    list_push_back(state, span);
                    ++state.empty_count;
                    empty_bytes_.fetch_add(span->span_size, memory_order_relaxed);
                }
                accepted += run_length;
            }

            // Bursty workloads hand out many spans, then release them all.
            // Keeping only a single empty span per size class forces those spans to be mapped again for the next burst,
            // which costs a page fault per block. Spans are therefore retained while the pool wide empty span byte
            // budget allows it, so a peak working set stays reusable while purge() still returns everything.
            while (state.empty_count > floor_spans && state.tail != nullptr &&
                   state.tail->used_count.load(memory_order_relaxed) == 0 &&
                   (budget == 0 || empty_bytes_.load(memory_order_relaxed) > budget)) {
                span_header* span = state.tail;
                list_unlink(state, span);
                --state.empty_count;
                --state.span_count;
                empty_bytes_.fetch_sub(span->span_size, memory_order_relaxed);
                if (doomed_count < g_max_deferred_spans) {
                    doomed[doomed_count] = span;
                    ++doomed_count;
                } else {
                    destroy_span(span);
                }
            }
        }

        // Unmapping waits until the class lock is released, so a TLB shootdown cannot stall other threads.
        for (size_t index = 0; index < doomed_count; ++index) {
            destroy_span(doomed[index]);
        }
        handled += chunk_handled;
        node = cursor;
    }

    if (accepted != 0) {
        active_bytes_.fetch_sub(accepted * g_block_sizes[class_index], memory_order_relaxed);
    }
    return handled;
}

void memory_pool::deallocate(void* ptr, const size_t bytes) noexcept {
    static_cast<void>(bytes);
    if (ptr == nullptr) {
        return;
    }
    thread_cache& cache = current_cache();
    if (options_.thread_cache_enabled && cache.last_claim == reinterpret_cast<uintptr_t>(ptr) &&
        cache.owner_id == id_) {
        if (options_.double_free_detection && block_is_free(ptr)) {
            double_free_releases_.fetch_add(1, memory_order_relaxed);
            return;
        }
        cache.last_claim = 0;
        const auto* span = reinterpret_cast<const span_header*>(slot_address(reinterpret_cast<uintptr_t>(ptr)));
        NEFORCE_DEBUG_VERIFY(span->magic == g_span_magic && span->owner_id == id_ && span->class_index < class_count,
                             "memory pool detected an invalid claimed block.");
        const auto class_index = static_cast<size_t>(span->class_index);
        if (cache.entries[class_index].count >= cache.entries[class_index].cache_max) {
            cache_trim(cache, class_index);
        }
        *static_cast<void**>(ptr) = cache.entries[class_index].list;
        cache.entries[class_index].list = ptr;
        ++cache.entries[class_index].count;
        if (options_.double_free_detection) {
            mark_block_free(ptr);
        }
        return;
    }
    map_view view;
    if (!map_read(ptr, view)) {
        foreign_releases_.fetch_add(1, memory_order_relaxed);
        NEFORCE_DEBUG_VERIFY(false, "memory pool received a pointer it does not own.");
        return;
    }

    if (view.kind == g_kind_large) {
        memory_pool* owner = view.owner_id == id_ ? this : pool_for_id(view.owner_id);
        if (owner != nullptr) {
            owner->deallocate_large(static_cast<region_header*>(view.base));
        }
        return;
    }

    if (view.class_index >= class_count) {
        NEFORCE_DEBUG_VERIFY(false, "memory pool received a pointer with an invalid size class.");
        return;
    }

    if (view.owner_id != id_) {
        memory_pool* owner = pool_for_id(view.owner_id);
        if (owner != nullptr) {
            owner->deallocate(ptr, bytes);
        }
        return;
    }

    const size_t class_index = view.class_index;
    if (options_.double_free_detection && block_is_free(ptr)) {
        double_free_releases_.fetch_add(1, memory_order_relaxed);
        return;
    }
    if (!options_.thread_cache_enabled) {
        if (options_.double_free_detection) {
            mark_block_free(ptr);
        }
        return_blocks(class_index, ptr, 1);
        return;
    }

    if (cache.owner_id != id_) {
        bind_cache(cache);
    }
    if (cache.entries[class_index].count >= cache.entries[class_index].cache_max) {
        cache_trim(cache, class_index);
    }
    *static_cast<void**>(ptr) = cache.entries[class_index].list;
    cache.entries[class_index].list = ptr;
    ++cache.entries[class_index].count;
    if (options_.double_free_detection) {
        mark_block_free(ptr);
    }
}

void* memory_pool::allocate_large(const size_t bytes, const size_t align) noexcept {
    const size_t alignment = align < min_align ? min_align : align;
    if (bytes > g_max_request || alignment > g_max_request) {
        return nullptr;
    }
    const size_t need = round_up(sizeof(region_header) + alignment + bytes, page_size());
    region_header* region = nullptr;

    // A per thread region cache keeps the repeated allocate / release pattern of medium and large buffers
    // off the pool wide lock entirely. Buckets are indexed by size, so a hit costs one comparison,
    // and the entries are handed back when the thread exits.
    if (options_.region_cache_enabled && thread_region_fits(need)) {
        thread_cache& cache = current_cache();
        if (cache.owner_id == id_) {
            const size_t bucket = region_bucket_of(need, thread_region_slots);
            region_cache_entry& slot = cache.regions[bucket];
            if (slot.region != nullptr && slot.region_size >= need) {
                region = slot.region;
                cache.region_bytes -= slot.region_size;
                if (cache.region_count != 0) {
                    --cache.region_count;
                }
                slot.region = nullptr;
                slot.region_size = 0;
                region->flags &= ~(g_region_flag_cached | g_region_flag_free);
                region->next = nullptr;
            }
        }
    }

    if (region == nullptr && options_.region_cache_enabled) {
        scoped_spinlock guard(region_lock_);
        region = take_region_locked(need);
    }

    if (region == nullptr) {
        void* base = os_map_aligned(need, g_slot_size);
        if (base == nullptr) {
            return nullptr;
        }
        region = static_cast<region_header*>(base);
        region->magic = g_region_magic;
        region->owner_id = id_;
        region->region_size = need;
        region->flags = 0;
        region->base = base;
        region->next = nullptr;
        region->global_next = nullptr;
        region->global_prev = nullptr;
        os_map_calls_.fetch_add(1, memory_order_relaxed);
        const size_t mapped = os_mapped_bytes_.fetch_add(need, memory_order_relaxed) + need;
        large_mapped_bytes_.fetch_add(need, memory_order_relaxed);
        update_peak(peak_mapped_bytes_, mapped);
        scoped_spinlock guard(region_lock_);
        region->global_next = all_regions_;
        if (all_regions_ != nullptr) {
            all_regions_->global_prev = region;
        }
        all_regions_ = region;
    }

    const auto base_addr = reinterpret_cast<uintptr_t>(region->base);
    const auto payload = round_up(base_addr + sizeof(region_header), alignment);
    region->payload_offset = static_cast<uint32_t>(payload - base_addr);
    if (!map_publish(reinterpret_cast<void*>(payload), region->base, id_, 0, g_kind_large)) {
        deallocate_large(region);
        return nullptr;
    }
    return reinterpret_cast<void*>(payload);
}

memory_pool::region_header* memory_pool::take_region_locked(const size_t need) noexcept {
    const size_t direct = region_bucket_of(need, g_region_cache_buckets);
    size_t slot = region_cache_slots;
    if (direct < region_cache_slots && region_cache_[direct].region != nullptr &&
        region_cache_[direct].region_size >= need) {
        slot = direct;
    } else {
        for (size_t index = 0; index < region_cache_slots; ++index) {
            if (index == direct) {
                continue;
            }
            if (region_cache_[index].region != nullptr && region_cache_[index].region_size >= need) {
                slot = index;
                break;
            }
        }
    }
    if (slot >= region_cache_slots) {
        return nullptr;
    }
    region_header* region = region_cache_[slot].region;
    region_cache_[slot].region = nullptr;
    region_cache_[slot].region_size = 0;
    if (region_cache_count_ != 0) {
        --region_cache_count_;
    }
    region->flags &= ~(g_region_flag_cached | g_region_flag_free);
    region->next = nullptr;
    return region;
}

bool memory_pool::keep_region_locked(region_header* region, region_header*& evicted) noexcept {
    evicted = nullptr;
    const size_t direct = region_bucket_of(region->region_size, g_region_cache_buckets);
    size_t slot = region_cache_slots;
    if (direct < region_cache_slots && region_cache_[direct].region == nullptr) {
        slot = direct;
    } else {
        for (size_t index = 0; index < region_cache_slots; ++index) {
            if (region_cache_[index].region == nullptr) {
                slot = index;
                break;
            }
        }
    }
    const size_t limit =
            options_.max_cached_regions < region_cache_slots ? options_.max_cached_regions : region_cache_slots;
    if (slot >= region_cache_slots || region_cache_count_ >= limit) {
        // The cache is full: a substantially smaller region is evicted so that an expensive mapping
        // (large buffers re-fault every page when dropped) is kept instead of a cheap one.
        size_t victim = region_cache_slots;
        for (size_t index = 0; index < region_cache_slots; ++index) {
            if (region_cache_[index].region == nullptr) {
                continue;
            }
            if (region_cache_[index].region_size * 2 > static_cast<size_t>(region->region_size)) {
                continue;
            }
            if (victim >= region_cache_slots || region_cache_[index].region_size < region_cache_[victim].region_size) {
                victim = index;
            }
        }
        if (victim >= region_cache_slots) {
            return false;
        }
        evicted = region_cache_[victim].region;
        evicted->flags &= ~(g_region_flag_cached | g_region_flag_free);
        if (region_cache_count_ != 0) {
            --region_cache_count_;
        }
        region_cache_[victim].region = nullptr;
        region_cache_[victim].region_size = 0;
        slot = victim;
    }
    region->flags |= g_region_flag_cached | g_region_flag_free;
    region->next = nullptr;
    region_cache_[slot].region = region;
    region_cache_[slot].region_size = static_cast<size_t>(region->region_size);
    ++region_cache_count_;
    return true;
}

void memory_pool::release_region(region_header* region) noexcept {
    if (region == nullptr) {
        return;
    }
    if (region->magic != g_region_magic) {
    }
    const auto size = static_cast<size_t>(region->region_size);
    void* base = region->base;
    {
        scoped_spinlock guard(region_lock_);
        if (region->global_prev != nullptr) {
            region->global_prev->global_next = region->global_next;
        } else if (all_regions_ == region) {
            all_regions_ = region->global_next;
        }
        if (region->global_next != nullptr) {
            region->global_next->global_prev = region->global_prev;
        }
        region->global_next = nullptr;
        region->global_prev = nullptr;
        region->magic = 0;
    }
    os_unmap(base, size);
    os_unmap_calls_.fetch_add(1, memory_order_relaxed);
    os_mapped_bytes_.fetch_sub(size, memory_order_relaxed);
    large_mapped_bytes_.fetch_sub(size, memory_order_relaxed);
}

void memory_pool::deallocate_large(region_header* region) noexcept {
    if (region == nullptr || region->magic != g_region_magic || region->owner_id != id_) {
        NEFORCE_DEBUG_VERIFY(false, "memory pool received an invalid region.");
        return;
    }
    if (options_.double_free_detection && (region->flags & g_region_flag_free) != 0) {
        double_free_releases_.fetch_add(1, memory_order_relaxed);
        return;
    }
    map_retire(reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(region->base) + region->payload_offset));
    region->flags |= g_region_flag_free;
    const auto region_size = static_cast<size_t>(region->region_size);
    if (options_.region_cache_enabled && thread_region_fits(region_size)) {
        thread_cache& cache = current_cache();
        const size_t bucket = region_bucket_of(region_size, thread_region_slots);
        if (cache.owner_id == id_ && cache.region_bytes + region_size <= options_.thread_region_budget_bytes) {
            region_cache_entry& slot = cache.regions[bucket];
            region_header* replaced = slot.region;
            if (replaced != nullptr) {
                cache.region_bytes -= slot.region_size;
                --cache.region_count;
                slot.region = nullptr;
                slot.region_size = 0;
                replaced->flags &= ~(g_region_flag_cached | g_region_flag_free);
            }
            region->flags |= g_region_flag_cached | g_region_flag_free;
            region->next = nullptr;
            slot.region = region;
            slot.region_size = region_size;
            cache.region_bytes += region_size;
            ++cache.region_count;
            if (replaced != nullptr) {
                return_region(replaced);
            }
            return;
        }
    }
    return_region(region);
}

void memory_pool::return_region(region_header* region) noexcept {
    bool cached = false;
    region_header* evicted = nullptr;
    if (options_.region_cache_enabled) {
        scoped_spinlock guard(region_lock_);
        cached = keep_region_locked(region, evicted);
    }
    if (evicted != nullptr) {
        release_region(evicted);
    }
    if (!cached) {
        release_region(region);
    }
}

size_t memory_pool::usable_size(const void* ptr) const noexcept {
    if (ptr == nullptr) {
        return 0;
    }
    map_view view;
    if (!map_read(ptr, view) || view.owner_id != id_) {
        return 0;
    }
    if (view.kind == g_kind_large) {
        const auto* region = static_cast<region_header*>(view.base);
        return static_cast<size_t>(region->region_size) - region->payload_offset;
    }
    if (view.class_index >= class_count) {
        return 0;
    }
    return g_block_sizes[view.class_index];
}

bool memory_pool::owns(const void* ptr) const noexcept {
    if (ptr == nullptr) {
        return false;
    }
    map_view view;
    return map_read(ptr, view) && view.owner_id == id_;
}

void* memory_pool::reallocate(void* ptr, const size_t bytes, const size_t align) {
    if (ptr == nullptr) {
        return allocate(bytes, align);
    }
    const size_t alignment = align < min_align ? min_align : align;
    const size_t capacity = usable_size(ptr);
    if (capacity >= bytes && (reinterpret_cast<uintptr_t>(ptr) & (alignment - 1)) == 0) {
        return ptr;
    }
    void* fresh = allocate(bytes, align);
    const size_t copy = capacity < bytes ? capacity : bytes;
    if (copy != 0) {
        memory_copy(fresh, ptr, copy);
    }
    deallocate(ptr);
    return fresh;
}

void memory_pool::flush_thread_cache() noexcept { release_thread_cache(current_cache()); }

void memory_pool::purge() noexcept {
    span_header* doomed[g_max_deferred_spans];
    for (size_t index = 0; index < class_count; ++index) {
        class_state& state = classes_[index];
        size_t doomed_count = 0;
        {
            scoped_spinlock guard(state.lock);
            while (state.tail != nullptr && state.tail->used_count.load(memory_order_relaxed) == 0) {
                span_header* span = state.tail;
                list_unlink(state, span);
                if (state.empty_count != 0) {
                    --state.empty_count;
                }
                empty_bytes_.fetch_sub(span->span_size, memory_order_relaxed);
                if (state.span_count != 0) {
                    --state.span_count;
                }
                if (doomed_count < g_max_deferred_spans) {
                    doomed[doomed_count] = span;
                    ++doomed_count;
                } else {
                    destroy_span(span);
                }
            }
        }
        for (size_t index_doomed = 0; index_doomed < doomed_count; ++index_doomed) {
            destroy_span(doomed[index_doomed]);
        }
    }

    region_header* cached[region_cache_slots];
    size_t cached_count = 0;
    {
        scoped_spinlock guard(region_lock_);
        for (size_t index = 0; index < region_cache_slots; ++index) {
            if (region_cache_[index].region != nullptr) {
                cached[cached_count] = region_cache_[index].region;
                ++cached_count;
                region_cache_[index].region = nullptr;
                region_cache_[index].region_size = 0;
            }
        }
        region_cache_count_ = 0;
    }
    for (size_t index = 0; index < cached_count; ++index) {
        cached[index]->flags &= ~g_region_flag_cached;
        release_region(cached[index]);
    }
}

void memory_pool::release_all() noexcept {
    for (size_t index = 0; index < class_count; ++index) {
        classes_[index].partial = nullptr;
        classes_[index].tail = nullptr;
        classes_[index].span_count = 0;
        classes_[index].empty_count = 0;
    }
    span_header* span = all_spans_;
    all_spans_ = nullptr;
    while (span != nullptr) {
        span_header* next = span->global_next;
        const size_t span_size = span->span_size;
        map_retire_range(span, span_size);
        span->magic = 0;
        os_unmap(span, span_size);
        span = next;
    }
    region_header* region = all_regions_;
    all_regions_ = nullptr;
    while (region != nullptr) {
        region_header* next = region->global_next;
        const auto region_size = static_cast<size_t>(region->region_size);
        map_retire(reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(region->base) + region->payload_offset));
        region->magic = 0;
        os_unmap(region->base, region_size);
        region = next;
    }
    for (size_t index = 0; index < region_cache_slots; ++index) {
        region_cache_[index].region = nullptr;
        region_cache_[index].region_size = 0;
    }
    region_cache_count_ = 0;
}

memory_pool::statistics memory_pool::stats() noexcept {
    statistics result;
    for (size_t index = 0; index < class_count; ++index) {
        result.classes[index].block_size = g_block_sizes[index];
        result.classes[index].span_size = classes_[index].span_size;
    }

    {
        scoped_spinlock guard(registry_lock_);
        for (const span_header* span = all_spans_; span != nullptr; span = span->global_next) {
            const size_t class_index = span->class_index;
            if (class_index >= class_count) {
                continue;
            }
            const size_t used = span->used_count.load(memory_order_relaxed);
            const size_t bytes = used * g_block_sizes[class_index];
            result.classes[class_index].active_blocks += used;
            result.classes[class_index].active_bytes += bytes;
            result.classes[class_index].span_count += 1;
            result.active_blocks += used;
            result.active_bytes += bytes;
            if (used == 0) {
                result.classes[class_index].empty_spans += 1;
                result.cached_empty_bytes += span->span_size;
            }
            result.small_mapped_bytes += span->span_size;
        }
    }

    {
        scoped_spinlock guard(region_lock_);
        for (const region_header* region = all_regions_; region != nullptr; region = region->global_next) {
            const auto size = static_cast<size_t>(region->region_size);
            result.large_mapped_bytes += size;
            if ((region->flags & g_region_flag_cached) != 0) {
                result.cached_region_bytes += size;
            }
        }
    }

    result.mapped_bytes = os_mapped_bytes_.load(memory_order_relaxed);
    result.peak_mapped_bytes = peak_mapped_bytes_.load(memory_order_relaxed);
    result.peak_active_bytes = peak_active_bytes_.load(memory_order_relaxed);
    result.os_map_calls = os_map_calls_.load(memory_order_relaxed);
    result.os_unmap_calls = os_unmap_calls_.load(memory_order_relaxed);
    result.foreign_releases = foreign_releases_.load(memory_order_relaxed);
    result.double_free_releases = double_free_releases_.load(memory_order_relaxed);
    return result;
}

bool memory_pool::verify() noexcept {
    bool healthy = true;
    size_t counted[class_count];
    for (size_t index = 0; index < class_count; ++index) {
        counted[index] = 0;
    }

    {
        scoped_spinlock guard(registry_lock_);
        for (const span_header* span = all_spans_; span != nullptr; span = span->global_next) {
            const size_t class_index = span->class_index;
            if (class_index >= class_count) {
                healthy = false;
                continue;
            }
            ++counted[class_index];
            if (span->magic != g_span_magic || span->owner_id != id_) {
                healthy = false;
                continue;
            }
            const class_state& state = classes_[class_index];
            if (span->span_size != state.span_size || span->block_count != state.block_count) {
                healthy = false;
                continue;
            }
            const size_t free_count = span->free_count.load(memory_order_relaxed);
            const size_t used_count = span->used_count.load(memory_order_relaxed);
            if (free_count + used_count != span->block_count) {
                healthy = false;
                continue;
            }
            const size_t block = g_block_sizes[class_index];
            const auto* base = reinterpret_cast<const char*>(span);
            size_t walked = 0;
            const void* node = span->free_head;
            while (node != nullptr && walked <= free_count) {
                const auto offset = static_cast<size_t>(static_cast<const char*>(node) - base);
                if (offset < g_span_header_size || offset >= span->span_size ||
                    ((offset - g_span_header_size) % block) != 0) {
                    healthy = false;
                    break;
                }
                node = *static_cast<const void* const*>(node);
                ++walked;
            }
            if (walked != free_count || node != nullptr) {
                healthy = false;
            }
            map_view view;
            if (!map_read(base, view) || view.base != span || view.kind != g_kind_small || view.owner_id != id_ ||
                view.class_index != class_index) {
                healthy = false;
            }
        }
    }

    for (size_t index = 0; index < class_count; ++index) {
        class_state& state = classes_[index];
        scoped_spinlock guard(state.lock);
        if (state.span_count != counted[index]) {
            healthy = false;
        }
        if (state.partial == nullptr && state.tail != nullptr) {
            healthy = false;
        }
        if (state.tail != nullptr && state.tail->next != nullptr) {
            healthy = false;
        }
        size_t empty = 0;
        bool seen_empty = false;
        for (const span_header* span = state.partial; span != nullptr; span = span->next) {
            if (span->class_index != index || (span->flags & g_span_flag_linked) == 0) {
                healthy = false;
            }
            const size_t used = span->used_count.load(memory_order_relaxed);
            if (span->free_count.load(memory_order_relaxed) == 0) {
                healthy = false;
            }
            if (used == 0) {
                ++empty;
                seen_empty = true;
            } else if (seen_empty) {
                healthy = false;
            }
        }
        if (empty != state.empty_count) {
            healthy = false;
        }
        if (state.span_count < empty) {
            healthy = false;
        }
    }

    {
        scoped_spinlock guard(region_lock_);
        for (const region_header* region = all_regions_; region != nullptr; region = region->global_next) {
            if (region->magic != g_region_magic || region->owner_id != id_) {
                healthy = false;
                continue;
            }
            if (region->payload_offset >= region->region_size) {
                healthy = false;
                continue;
            }
            const auto* payload =
                    reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(region->base) + region->payload_offset);
            map_view view;
            const bool published = map_read(payload, view);
            const bool cached = (region->flags & g_region_flag_cached) != 0;
            if (cached) {
                if (published) {
                    healthy = false;
                }
            } else if (!published || view.base != region || view.kind != g_kind_large || view.owner_id != id_) {
                healthy = false;
            }
        }
    }
    return healthy;
}

memory_pool& system_memory_pool() noexcept {
    memory_pool* pool = system_pool_slot().load(memory_order_acquire);
    if (pool != nullptr) {
        return *pool;
    }
    lock_spin(system_pool_lock());
    pool = system_pool_slot().load(memory_order_relaxed);
    if (pool == nullptr) {
        NEFORCE_DEBUG_VERIFY(g_system_pool_built == 0, "system memory pool state was reset after construction.");
        pool = new (static_cast<void*>(g_system_pool_storage)) memory_pool();
        g_system_pool_built = 1;
        system_pool_slot().store(pool, memory_order_release);
    }
    unlock_spin(system_pool_lock());
    return *pool;
}

#ifndef NEFORCE_STANDARD_17
constexpr size_t memory_pool::class_count;
constexpr size_t memory_pool::small_max;
constexpr size_t memory_pool::min_align;
constexpr size_t memory_pool::region_cache_slots;
constexpr uint8_t memory_pool::small_class_by_16[65];
constexpr uint8_t memory_pool::small_class_by_128[120];
#endif

NEFORCE_END_NAMESPACE__
