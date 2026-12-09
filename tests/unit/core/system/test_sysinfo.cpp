#include <NeForce/core/file/file.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/sysinfo.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    bool cpuinfo_has_loongarch_fields() {
        file cpuinfo(path("/proc/cpuinfo"), false, file_access::read, file_shared::share_read_write);
        if (!cpuinfo.is_opened()) {
            return false;
        }
        return cpuinfo.read().contains("CPU Family");
    }
} // namespace


class SysinfoTest : public ::testing::Test {
protected:
    void SetUp() override {}

    void TearDown() override {}
};

TEST_F(SysinfoTest, Instance_ReturnsSameInstance) {
    sysinfo& inst1 = sysinfo::instance();
    sysinfo& inst2 = sysinfo::instance();
    EXPECT_EQ(&inst1, &inst2);
}

TEST_F(SysinfoTest, Instance_IsInitialized) {
    sysinfo& inst = sysinfo::instance();
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoTest, Refresh_DoesNotThrow) {
    sysinfo& inst = sysinfo::instance();
    EXPECT_NO_THROW(inst.refresh());
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoTest, GetSystemInfo_ReturnsValidData) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_GT(info.processor_numbers, 0);
    EXPECT_GT(info.page_size, 0);
    EXPECT_GT(info.allocation_granularity, 0);
}

TEST_F(SysinfoTest, GetSystemInfo_PageSize_IsPowerOfTwo) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_GT(info.page_size, 0);
    EXPECT_EQ((info.page_size & (info.page_size - 1)), 0);
}

TEST_F(SysinfoTest, GetSystemInfo_AllocationGranularity_GreaterOrEqualPageSize) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_GE(info.allocation_granularity, info.page_size);
}

TEST_F(SysinfoTest, GetSystemInfo_MinAppAddress_LessThanMaxAppAddress) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_LT(info.min_app_address, info.max_app_address);
}

TEST_F(SysinfoTest, GetSystemInfo_ActiveProcessorMask_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_NE(info.active_processor_mask, 0);
}

TEST_F(SysinfoTest, MemoryStatus_TotalPhysical_NonZero) {
    const auto mem = sysinfo::memory_status();

    EXPECT_GT(mem.total_physical, 0);
}

TEST_F(SysinfoTest, MemoryStatus_AvailablePhysical_LessOrEqualTotal) {
    const auto mem = sysinfo::memory_status();

    EXPECT_LE(mem.available_physical, mem.total_physical);
}

TEST_F(SysinfoTest, MemoryStatus_TotalVirtual_NonZero) {
    const auto mem = sysinfo::memory_status();

    EXPECT_GT(mem.total_virtual, 0);
}

TEST_F(SysinfoTest, MemoryStatus_AvailableVirtual_LessOrEqualTotal) {
    const auto mem = sysinfo::memory_status();

    EXPECT_LE(mem.available_virtual, mem.total_virtual);
}

TEST_F(SysinfoTest, MemoryStatus_TotalPageFile_NonZero) {
    const auto mem = sysinfo::memory_status();

#ifdef NEFORCE_PLATFORM_MACOS
    if (mem.total_page_file == 0) {
        GTEST_SKIP() << "macOS does not expose a fixed page file size";
    }
#endif
    EXPECT_GT(mem.total_page_file, 0);
}

TEST_F(SysinfoTest, MemoryStatus_AvailablePageFile_LessOrEqualTotal) {
    const auto mem = sysinfo::memory_status();

    EXPECT_LE(mem.available_page_file, mem.total_page_file);
}

TEST_F(SysinfoTest, MemoryStatus_PhysicalMemoryUsage_BetweenZeroAndHundred) {
    const auto mem = sysinfo::memory_status();

    float64_t usage = mem.physical_memory_usage();
    EXPECT_GE(usage, 0.0);
    EXPECT_LE(usage, 100.0);
}

TEST_F(SysinfoTest, MemoryStatus_AvailableMemory_NonZero) {
    const auto mem = sysinfo::memory_status();

    size_t available = mem.available_memory();
#ifdef NEFORCE_PLATFORM_MACOS
    if (available == 0) {
        GTEST_SKIP() << "vm statistics are unavailable in this macOS environment";
    }
#endif
    EXPECT_GT(available, 0);
}

TEST_F(SysinfoTest, MemoryInfo_DefaultValues_AllZero) {
    sysinfo::memory_info mem{};
    EXPECT_EQ(mem.total_physical, 0);
    EXPECT_EQ(mem.available_physical, 0);
    EXPECT_EQ(mem.total_virtual, 0);
    EXPECT_EQ(mem.available_virtual, 0);
    EXPECT_EQ(mem.total_page_file, 0);
    EXPECT_EQ(mem.available_page_file, 0);
}

TEST_F(SysinfoTest, MemoryInfo_Default_PhysicalMemoryUsage_Zero) {
    sysinfo::memory_info mem{};
    EXPECT_DOUBLE_EQ(mem.physical_memory_usage(), 0.0);
}

TEST_F(SysinfoTest, GetCpuInfo_Cores_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

    EXPECT_GT(cpu.cores, 0);
}

TEST_F(SysinfoTest, GetCpuInfo_LogicalProcessors_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

    EXPECT_GT(cpu.logical_processors, 0);
}

TEST_F(SysinfoTest, GetCpuInfo_LogicalProcessors_GreaterOrEqualCores) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

    EXPECT_GE(cpu.logical_processors, cpu.cores);
}

TEST_F(SysinfoTest, GetCpuInfo_MaxMHz_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

    if (sysinfo::parse_brand_frequency(cpu.brand.view()) > 0) {
        EXPECT_GT(cpu.max_mhz, 0);
        return;
    }

    if (cpu.max_mhz == 0) {
        GTEST_SKIP() << "host exposes no maximum CPU frequency";
    }

    EXPECT_GE(cpu.max_mhz, 100);
    EXPECT_LE(cpu.max_mhz, 20000);
}

TEST_F(SysinfoTest, ParseBrandFrequency_ClockInBrand) {
    EXPECT_EQ(sysinfo::parse_brand_frequency("Intel(R) Xeon(R) Platinum 8370C CPU @ 2.80GHz"), 2800u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("Intel(R) Core(TM) i7-8700K CPU @ 3.70GHz"), 3700u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("Intel(R) Pentium(R) 4 CPU 2.40GHz"), 2400u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("AMD Athlon(tm) 64 Processor 800MHz"), 800u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("intel cpu @ 1.5ghz"), 1500u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("some cpu 900MHZ"), 900u);
}

TEST_F(SysinfoTest, ParseBrandFrequency_NoClockInBrand) {
    EXPECT_EQ(sysinfo::parse_brand_frequency("AMD EPYC 7763 64-Core Processor"), 0u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("13th Gen Intel(R) Core(TM) i9-13980HX"), 0u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("AMD Ryzen 9 7945HX with Radeon Graphics"), 0u);
    EXPECT_EQ(sysinfo::parse_brand_frequency(""), 0u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("GHz"), 0u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("MHz"), 0u);
}

TEST_F(SysinfoTest, GetCpuInfo_CurrentMHz_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

#ifdef NEFORCE_PLATFORM_BSD_LIKE
    if (cpu.current_mhz == 0) {
        GTEST_SKIP() << "platform firmware reports no CPU frequency";
    }
#endif
    EXPECT_GT(cpu.current_mhz, 0);
}

TEST_F(SysinfoTest, CpuInfo_Hyperthreading_ReturnsLogicalResult) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

    bool ht = cpu.hyperthreading();
    bool expected = (cpu.logical_processors > cpu.cores);
    EXPECT_EQ(ht, expected);
}

TEST_F(SysinfoTest, CpuInfo_DefaultValues_AllZero) {
    sysinfo::cpu_info cpu{};
    EXPECT_TRUE(cpu.vendor.empty());
    EXPECT_TRUE(cpu.brand.empty());
    EXPECT_EQ(cpu.max_mhz, 0);
    EXPECT_EQ(cpu.current_mhz, 0);
    EXPECT_EQ(cpu.cores, 0);
    EXPECT_EQ(cpu.logical_processors, 0);
    EXPECT_TRUE(cpu.features.empty());
    EXPECT_EQ(cpu.simd.features, 0U);
    EXPECT_FALSE(cpu.hyperthreading());
}

TEST_F(SysinfoTest, GetCpuInfo_SimdBaselineInstructionSet) {
    const auto& cpu = sysinfo::instance().get_cpu_info();
#if defined(NEFORCE_ARCH_X86_64)
    EXPECT_TRUE(cpu.simd.supports(sysinfo::simd_instruction::sse2));
#elif defined(NEFORCE_ARCH_AARCH64)
    EXPECT_TRUE(cpu.simd.supports(sysinfo::simd_instruction::neon));
#endif
}

TEST_F(SysinfoTest, Refresh_UpdatesSimd) {
    sysinfo& inst = sysinfo::instance();
    const auto features_before = inst.get_cpu_info().simd.features;
    inst.refresh();
    EXPECT_EQ(inst.get_cpu_info().simd.features, features_before);
}

TEST_F(SysinfoTest, GetOsVersionInfo_Major_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    EXPECT_GT(os.major, 0);
}

TEST_F(SysinfoTest, GetOsVersionInfo_ProductName_NonEmpty) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    EXPECT_FALSE(os.product_name.empty());
}

TEST_F(SysinfoTest, OsVersionInfo_Version_NonEmpty) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    string ver = os.version();
    EXPECT_FALSE(ver.empty());
}

TEST_F(SysinfoTest, OsVersionInfo_Version_ContainsDots) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    string ver = os.version();
    EXPECT_NE(ver.find('.'), string::npos);
}

TEST_F(SysinfoTest, OsVersionInfo_DefaultValues_AllZero) {
    sysinfo::os_version_info os{};
    EXPECT_EQ(os.major, 0);
    EXPECT_EQ(os.minor, 0);
    EXPECT_EQ(os.build, 0);
    EXPECT_EQ(os.platform_id, 0);
    EXPECT_TRUE(os.csd_version.empty());
    EXPECT_TRUE(os.product_name.empty());
}

TEST_F(SysinfoTest, OsVersionInfo_Default_Version_ReturnsZeroVersion) {
    sysinfo::os_version_info os{};
    EXPECT_EQ(os.version(), "0.0.0");
}

TEST_F(SysinfoTest, GetArchitecture_ReturnsKnownArchitecture) {
    sysinfo& inst = sysinfo::instance();
    auto arch = inst.get_architecture();

    EXPECT_NE(arch, sysinfo::architecture::unknown);
}

TEST_F(SysinfoTest, GetArchitecture_MatchesPlatform) {
    sysinfo& inst = sysinfo::instance();
    auto arch = inst.get_architecture();

#ifdef NEFORCE_ARCH_X86
    EXPECT_TRUE(arch == sysinfo::architecture::x64 || arch == sysinfo::architecture::x86);
#endif
}

TEST_F(SysinfoTest, CpuUsage_ReturnsBetweenZeroAndHundred) {
    float64_t usage = sysinfo::cpu_usage();

    usage = sysinfo::cpu_usage();
    EXPECT_GE(usage, 0.0);
    EXPECT_LE(usage, 100.0);
}

TEST_F(SysinfoTest, ProcessCount_ReturnsPositive) {
    uint32_t count = sysinfo::process_count();
#ifdef NEFORCE_PLATFORM_MACOS
    if (count == 0) {
        GTEST_SKIP() << "process enumeration is unavailable in this macOS environment";
    }
#endif
    EXPECT_GT(count, 0);
}

TEST_F(SysinfoTest, ProcessCount_ConsistentWithCurrentProcess) {
    uint32_t count = sysinfo::process_count();
#ifdef NEFORCE_PLATFORM_MACOS
    if (count == 0) {
        GTEST_SKIP() << "process enumeration is unavailable in this macOS environment";
    }
#endif
    EXPECT_GE(count, 1);
}

TEST_F(SysinfoTest, Refresh_UpdatesInfo_DoesNotThrow) {
    sysinfo& inst = sysinfo::instance();
    const auto cores_before = inst.get_cpu_info().cores;

    inst.refresh();

    EXPECT_EQ(inst.get_cpu_info().cores, cores_before);
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoTest, SystemInfo_DefaultValues_AllZero) {
    sysinfo::system_info info{};
    EXPECT_EQ(info.processor_numbers, 0);
    EXPECT_EQ(info.page_size, 0);
    EXPECT_EQ(info.allocation_granularity, 0);
    EXPECT_EQ(info.min_app_address, 0);
    EXPECT_EQ(info.max_app_address, 0);
    EXPECT_EQ(info.active_processor_mask, 0);
    EXPECT_EQ(info.processor_level, 0);
    EXPECT_EQ(info.processor_revision, 0);
}

TEST_F(SysinfoTest, Architecture_EnumValues_Distinct) {
    EXPECT_NE(static_cast<int>(sysinfo::architecture::unknown), static_cast<int>(sysinfo::architecture::x86));
    EXPECT_NE(static_cast<int>(sysinfo::architecture::x86), static_cast<int>(sysinfo::architecture::x64));
    EXPECT_NE(static_cast<int>(sysinfo::architecture::x64), static_cast<int>(sysinfo::architecture::arm));
    EXPECT_NE(static_cast<int>(sysinfo::architecture::arm), static_cast<int>(sysinfo::architecture::arm64));
}

TEST_F(SysinfoTest, IsInitialized_ReturnsTrue) {
    sysinfo& inst = sysinfo::instance();
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoTest, IsInitialized_AfterRefresh_ReturnsTrue) {
    sysinfo& inst = sysinfo::instance();
    inst.refresh();
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoTest, GetSystemInfo_ProcessorLevel_NonNegative) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_GE(info.processor_level, 0);
}

TEST_F(SysinfoTest, GetSystemInfo_ProcessorRevision_NonNegative) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_GE(info.processor_revision, 0);
}

TEST_F(SysinfoTest, CopyConstructor_IsDeleted) { EXPECT_FALSE(is_copy_constructible<sysinfo>::value); }

TEST_F(SysinfoTest, CopyAssignment_IsDeleted) { EXPECT_FALSE(is_copy_assignable<sysinfo>::value); }

TEST_F(SysinfoTest, MoveConstructor_IsDeleted) { EXPECT_FALSE(is_move_constructible<sysinfo>::value); }

TEST_F(SysinfoTest, MoveAssignment_IsDeleted) { EXPECT_FALSE(is_move_assignable<sysinfo>::value); }

TEST_F(SysinfoTest, MemoryInfo_Default_AvailableMemory_Zero) {
    sysinfo::memory_info mem{};
    EXPECT_EQ(mem.available_memory(), 0);
}

TEST_F(SysinfoTest, GetCpuInfo_Features_NonEmpty) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

#if defined(NEFORCE_PLATFORM_MACOS)
    if (cpu.features.empty()) {
        GTEST_SKIP() << "CPU feature reporting is unavailable";
    }
#endif
#ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(cpu.features.empty());
#endif
}

TEST_F(SysinfoTest, MachineProfile_ObtainableFieldsPopulated) {
    sysinfo& inst = sysinfo::instance();
#ifdef NEFORCE_PLATFORM_MACOS
    if (sysinfo::mount_points().empty()) {
        GTEST_SKIP() << "mount table is unavailable in this macOS environment";
    }
#endif
    const auto& system = inst.get_system_info();
    EXPECT_GT(system.processor_numbers, 0U);
    EXPECT_GT(system.page_size, 0U);
    EXPECT_GT(system.allocation_granularity, 0U);
    EXPECT_GT(system.min_app_address, 0U);
    EXPECT_GT(system.max_app_address, 0U);
    EXPECT_NE(system.active_processor_mask, 0U);

    const auto& cpu = inst.get_cpu_info();
    EXPECT_FALSE(cpu.brand.empty());
    EXPECT_GT(cpu.cores, 0U);
    EXPECT_GT(cpu.logical_processors, 0U);
    EXPECT_LE(cpu.cores, cpu.logical_processors);
#if defined(NEFORCE_PLATFORM_LINUX) && (defined(NEFORCE_ARCH_X86) || defined(NEFORCE_ARCH_ARM64))
    EXPECT_FALSE(cpu.features.empty());
    EXPECT_NE(cpu.simd.features, 0U);
#endif
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_X86)
    EXPECT_FALSE(cpu.x86.family.empty());
    EXPECT_FALSE(cpu.x86.model.empty());
    EXPECT_FALSE(cpu.x86.stepping.empty());
    EXPECT_FALSE(cpu.x86.revision.empty());
    EXPECT_GT(cpu.x86.model_id, 0U);
#elif defined(NEFORCE_PLATFORM_LINUX) && (defined(NEFORCE_ARCH_ARM64) || defined(NEFORCE_ARCH_ARM))
    EXPECT_FALSE(cpu.arm.architecture.empty());
    EXPECT_FALSE(cpu.arm.part.empty());
    EXPECT_FALSE(cpu.arm.revision.empty());
#elif defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_RISCV)
    EXPECT_FALSE(cpu.riscv.isa.empty());
    EXPECT_FALSE(cpu.riscv.uarch.empty());
#elif defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_LOONGARCH)
    if (cpuinfo_has_loongarch_fields()) {
        EXPECT_FALSE(cpu.loongarch.family.empty());
        EXPECT_FALSE(cpu.loongarch.revision.empty());
        EXPECT_FALSE(cpu.loongarch.isa.empty());
    }
#endif

    const auto& os = inst.get_os_version_info();
    EXPECT_GT(os.major, 0U);
    EXPECT_FALSE(os.product_name.empty());
    EXPECT_FALSE(os.version().empty());
    EXPECT_NE(inst.get_architecture(), sysinfo::architecture::unknown);
    EXPECT_FALSE(inst.get_hostname().empty());

    const auto memory = sysinfo::memory_status();
    EXPECT_GT(memory.total_physical, 0U);
    const auto disk = sysinfo::disk_status("/");
    EXPECT_GT(disk.total_bytes, 0U);
    EXPECT_FALSE(disk.filesystem.empty());
    EXPECT_FALSE(sysinfo::network_interfaces().empty());
    EXPECT_FALSE(sysinfo::mount_points().empty());
}

TEST_F(SysinfoTest, CpuInfo_X86Fields_PopulatedOnX86Linux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_X86)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_FALSE(cpu.x86.family.empty());
    EXPECT_FALSE(cpu.x86.model.empty());
    EXPECT_FALSE(cpu.x86.stepping.empty());
    EXPECT_FALSE(cpu.x86.revision.empty());
    EXPECT_GT(cpu.x86.model_id, 0U);
#endif
}

TEST_F(SysinfoTest, CpuInfo_ArmFields_PopulatedOnArm64Linux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_ARM)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_FALSE(cpu.arm.architecture.empty());
    EXPECT_FALSE(cpu.arm.part.empty());
    EXPECT_FALSE(cpu.arm.variant.empty());
    EXPECT_FALSE(cpu.arm.revision.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_RiscvFields_PopulatedOnRiscvLinux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_RISCV)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_FALSE(cpu.riscv.isa.empty());
    EXPECT_FALSE(cpu.riscv.uarch.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_LoongarchFields_PopulatedOnLoongarchLinux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_LOONGARCH)
    if (!cpuinfo_has_loongarch_fields()) {
        GTEST_SKIP() << "host /proc/cpuinfo does not expose LoongArch fields (qemu-user or container)";
    }
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_FALSE(cpu.loongarch.family.empty());
    EXPECT_FALSE(cpu.loongarch.revision.empty());
    EXPECT_FALSE(cpu.loongarch.isa.empty());
    EXPECT_GT(cpu.loongarch.tlb_entries, 0U);
#endif
}

TEST_F(SysinfoTest, CpuInfo_RiscvFields_DefaultOnOtherArchitectures) {
#if defined(NEFORCE_PLATFORM_LINUX) && !defined(NEFORCE_ARCH_RISCV)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_TRUE(cpu.riscv.isa.empty());
    EXPECT_TRUE(cpu.riscv.mvendorid.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_LoongarchFields_DefaultOnOtherArchitectures) {
#if defined(NEFORCE_PLATFORM_LINUX) && !defined(NEFORCE_ARCH_LOONGARCH)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_TRUE(cpu.loongarch.family.empty());
    EXPECT_EQ(cpu.loongarch.tlb_entries, 0U);
#endif
}

TEST_F(SysinfoTest, CpuInfo_X86Fields_DefaultOnArm64Linux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_ARM64)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_TRUE(cpu.x86.family.empty());
    EXPECT_TRUE(cpu.x86.model.empty());
    EXPECT_TRUE(cpu.x86.code_name.empty());
    EXPECT_EQ(cpu.x86.model_id, 0U);
#endif
}

TEST_F(SysinfoTest, CpuInfo_ArmFields_DefaultOnX86Linux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_X86)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_TRUE(cpu.arm.architecture.empty());
    EXPECT_TRUE(cpu.arm.part.empty());
    EXPECT_TRUE(cpu.arm.core_name.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_Features_NonEmptyOnArm64) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_ARM64)
    sysinfo& inst = sysinfo::instance();
    EXPECT_FALSE(inst.get_cpu_info().features.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_Vendor_NonEmptyOnX86Linux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_X86)
    sysinfo& inst = sysinfo::instance();
    EXPECT_FALSE(inst.get_cpu_info().vendor.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_CoreTypeCounts_ConsistentWithLogicalProcessors) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();
    if (cpu.pcore_count != 0 || cpu.ecore_count != 0) {
        EXPECT_LE(static_cast<uint64_t>(cpu.pcore_count) + cpu.ecore_count, cpu.logical_processors);
    }
}

TEST_F(SysinfoTest, HardwareInfo_LlcRingMatchesL3) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();
    const auto& hardware = inst.get_hardware_info();
    if (cpu.l3_kib != 0) {
        EXPECT_FALSE(hardware.memory.llc_ring.empty());
    }
}

TEST_F(SysinfoTest, HardwareInfo_DmiFields_AreConsistent) {
    sysinfo& inst = sysinfo::instance();
    const auto& hardware = inst.get_hardware_info();
    if (!hardware.bios.brand.empty()) {
        EXPECT_FALSE(hardware.bios.version.empty());
        EXPECT_FALSE(hardware.bios.date.empty());
    }
    if (!hardware.board.model.empty()) {
        EXPECT_FALSE(hardware.board.vendor.empty());
    }
}

TEST_F(SysinfoTest, HardwareInfo_MemoryModules_AreConsistentWhenReadable) {
    sysinfo& inst = sysinfo::instance();
    const auto& memory = inst.get_hardware_info().memory;
    if (memory.module_count != 0) {
        EXPECT_FALSE(memory.channel.empty());
        if (!memory.type.empty()) {
            EXPECT_GT(memory.rated_mts, 0U);
            EXPECT_GT(memory.configured_mts, 0U);
        }
    }
}

TEST_F(SysinfoTest, GetOsVersionInfo_Build_NonNegative) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    EXPECT_GE(os.build, 0);
}

TEST_F(SysinfoTest, GetOsVersionInfo_Minor_NonNegative) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    EXPECT_GE(os.minor, 0);
}

TEST_F(SysinfoTest, GetSystemInfo_ConsistentAcrossCalls) {
    sysinfo& inst = sysinfo::instance();
    const auto& info1 = inst.get_system_info();
    const auto& info2 = inst.get_system_info();

    EXPECT_EQ(info1.processor_numbers, info2.processor_numbers);
    EXPECT_EQ(info1.page_size, info2.page_size);
    EXPECT_EQ(info1.allocation_granularity, info2.allocation_granularity);
}

TEST_F(SysinfoTest, MemoryStatus_ConsistentAcrossCalls) {
    const auto mem1 = sysinfo::memory_status();
    const auto mem2 = sysinfo::memory_status();

    EXPECT_EQ(mem1.total_physical, mem2.total_physical);
}

TEST_F(SysinfoTest, GetCpuInfo_ConsistentAcrossCalls) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu1 = inst.get_cpu_info();
    const auto& cpu2 = inst.get_cpu_info();

    EXPECT_EQ(cpu1.vendor, cpu2.vendor);
    EXPECT_EQ(cpu1.brand, cpu2.brand);
    EXPECT_EQ(cpu1.cores, cpu2.cores);
}

TEST_F(SysinfoTest, GetOsVersionInfo_ConsistentAcrossCalls) {
    sysinfo& inst = sysinfo::instance();
    const auto& os1 = inst.get_os_version_info();
    const auto& os2 = inst.get_os_version_info();

    EXPECT_EQ(os1.major, os2.major);
    EXPECT_EQ(os1.minor, os2.minor);
    EXPECT_EQ(os1.build, os2.build);
    EXPECT_EQ(os1.product_name, os2.product_name);
}

TEST_F(SysinfoTest, GetArchitecture_ConsistentAcrossCalls) {
    sysinfo& inst = sysinfo::instance();
    auto arch1 = inst.get_architecture();
    auto arch2 = inst.get_architecture();

    EXPECT_EQ(arch1, arch2);
}

TEST_F(SysinfoTest, MemoryInfo_PhysicalMemoryUsage_ZeroTotal_ReturnsZero) {
    sysinfo::memory_info mem{};
    mem.total_physical = 0;
    mem.available_physical = 100;
    EXPECT_DOUBLE_EQ(mem.physical_memory_usage(), 0.0);
}

TEST_F(SysinfoTest, MemoryInfo_PhysicalMemoryUsage_AllAvailable_ReturnsZero) {
    sysinfo::memory_info mem{};
    mem.total_physical = 1024;
    mem.available_physical = 1024;
    EXPECT_DOUBLE_EQ(mem.physical_memory_usage(), 0.0);
}

TEST_F(SysinfoTest, MemoryInfo_PhysicalMemoryUsage_NoneAvailable_ReturnsHundred) {
    sysinfo::memory_info mem{};
    mem.total_physical = 1024;
    mem.available_physical = 0;
    EXPECT_DOUBLE_EQ(mem.physical_memory_usage(), 100.0);
}

TEST_F(SysinfoTest, Refresh_MultipleTimes_NoThrow) {
    sysinfo& inst = sysinfo::instance();
    for (int i = 0; i < 3; ++i) {
        EXPECT_NO_THROW(inst.refresh());
        EXPECT_TRUE(inst.is_initialized());
    }
}

TEST_F(SysinfoTest, ProcessCount_AfterRefresh_StillReturnsPositive) {
    sysinfo& inst = sysinfo::instance();
    inst.refresh();
    uint32_t count = sysinfo::process_count();
#ifdef NEFORCE_PLATFORM_MACOS
    if (count == 0) {
        GTEST_SKIP() << "process enumeration is unavailable in this macOS environment";
    }
#endif
    EXPECT_GT(count, 0);
}

TEST_F(SysinfoTest, CpuUsage_AfterRefresh_StillReturnsValid) {
    sysinfo& inst = sysinfo::instance();
    inst.refresh();
    float64_t usage = sysinfo::cpu_usage();
    EXPECT_GE(usage, 0.0);
    EXPECT_LE(usage, 100.0);
}

TEST_F(SysinfoTest, GetNumaInfo_DoesNotCrash) {
    sysinfo& inst = sysinfo::instance();
    const auto& nodes = inst.get_numa_info();
    SUCCEED();
}

TEST_F(SysinfoTest, NumaInfo_NodeIdsUnique) {
    sysinfo& inst = sysinfo::instance();
    const auto& nodes = inst.get_numa_info();
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            EXPECT_NE(nodes[i].node_id, nodes[j].node_id);
        }
    }
}

TEST_F(SysinfoTest, NumaInfo_CoreCountMatchesCoreList) {
    sysinfo& inst = sysinfo::instance();
    const auto& nodes = inst.get_numa_info();
    for (const auto& node: nodes) {
        EXPECT_EQ(node.core_count, static_cast<uint32_t>(node.core_list.size()));
    }
}

TEST_F(SysinfoTest, NumaInfo_CoreMaskConsistentWithCoreList) {
    sysinfo& inst = sysinfo::instance();
    const auto& nodes = inst.get_numa_info();
    for (const auto& node: nodes) {
        for (uint32_t core: node.core_list) {
            if (core < 64) {
                EXPECT_NE(node.core_mask & (uint64_t(1) << core), 0);
            }
        }
        for (uint32_t bit = 0; bit < 64; ++bit) {
            if ((node.core_mask >> bit) & 1) {
                bool found = false;
                for (uint32_t core: node.core_list) {
                    if (core == bit) {
                        found = true;
                        break;
                    }
                }
                EXPECT_TRUE(found) << "core_mask bit " << bit << " not in core_list";
            }
        }
    }
}

TEST_F(SysinfoTest, NumaInfo_CoresWithinValidRange) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu_info = inst.get_cpu_info();
    const uint32_t max_cores = cpu_info.logical_processors;
    const auto& nodes = inst.get_numa_info();
    for (const auto& node: nodes) {
        for (uint32_t core: node.core_list) {
            EXPECT_LT(core, max_cores);
        }
    }
}

TEST_F(SysinfoTest, NumaInfo_TotalCoresLessOrEqualLogicalProcessors) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu_info = inst.get_cpu_info();
    const uint32_t total_logical = cpu_info.logical_processors;
    const auto& nodes = inst.get_numa_info();
    uint32_t total_cores = 0;
    for (const auto& node: nodes) {
        total_cores += node.core_count;
    }
    EXPECT_LE(total_cores, total_logical);
}

TEST_F(SysinfoTest, NumaInfo_CrossNodeCoresUnique) {
    sysinfo& inst = sysinfo::instance();
    const auto& nodes = inst.get_numa_info();
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            for (uint32_t core_i: nodes[i].core_list) {
                for (uint32_t core_j: nodes[j].core_list) {
                    EXPECT_NE(core_i, core_j) << "Core " << core_i << " appears in both node " << nodes[i].node_id
                                              << " and node " << nodes[j].node_id;
                }
            }
        }
    }
}

TEST_F(SysinfoTest, NumaInfo_AfterRefresh_Consistent) {
    sysinfo& inst = sysinfo::instance();
    inst.refresh();
    const auto& nodes = inst.get_numa_info();
    for (const auto& node: nodes) {
        EXPECT_EQ(node.core_count, static_cast<uint32_t>(node.core_list.size()));
        for (uint32_t core: node.core_list) {
            if (core < 64) {
                EXPECT_NE(node.core_mask & (uint64_t(1) << core), 0);
            }
        }
    }
}

TEST_F(SysinfoTest, GetDiskInfo_CurrentDirectory_ReturnsValidData) {
    const auto info = sysinfo::disk_status();
#ifdef NEFORCE_PLATFORM_MACOS
    if (info.filesystem.empty()) {
        GTEST_SKIP() << "filesystem name is unavailable in this macOS environment";
    }
#endif
    EXPECT_FALSE(info.path.empty());
    EXPECT_GT(info.total_bytes, 0U);
    EXPECT_LE(info.free_bytes, info.total_bytes);
    EXPECT_LE(info.available_bytes, info.free_bytes);
    EXPECT_EQ(info.used_bytes, info.total_bytes - info.free_bytes);
    EXPECT_FALSE(info.filesystem.empty());
}

TEST_F(SysinfoTest, GetDiskInfo_ExplicitPath_ReturnsRequestedPath) {
    const string path = environment::current_directory();
    const auto info = sysinfo::disk_status(path);
    EXPECT_EQ(info.path, path);
    EXPECT_GT(info.total_bytes, 0U);
}

TEST_F(SysinfoTest, GetDiskInfo_NonexistentPath_ReturnsZero) {
    const auto info = sysinfo::disk_status("/nonexistent_neforce_disk_path_12345");
    EXPECT_EQ(info.total_bytes, 0U);
    EXPECT_EQ(info.used_bytes, 0U);
    EXPECT_TRUE(info.filesystem.empty());
}

TEST_F(SysinfoTest, DiskInfo_UsagePercent_WithinRange) {
    const auto info = sysinfo::disk_status();
    EXPECT_GE(info.usage_percent(), 0.0);
    EXPECT_LE(info.usage_percent(), 100.0);
}

TEST_F(SysinfoTest, NetworkInterfaces_EntriesAreConsistent) {
    const auto interfaces = sysinfo::network_interfaces();
    ASSERT_FALSE(interfaces.empty());
    for (const auto& iface: interfaces) {
        EXPECT_FALSE(iface.name.empty());
        if (!iface.mac.empty()) {
            EXPECT_NE(iface.mac.find(':'), string::npos);
        }
        if (!iface.address.empty() && iface.address.find(':') == string::npos) {
            EXPECT_LE(iface.prefix_length, 32);
        }
        if (!iface.address.empty() && iface.address.find(':') != string::npos) {
            EXPECT_LE(iface.prefix_length, 128);
        }
    }
}

TEST_F(SysinfoTest, NetworkInterfaces_NamesUnique) {
    const auto interfaces = sysinfo::network_interfaces();
    for (size_t i = 0; i < interfaces.size(); ++i) {
        for (size_t j = i + 1; j < interfaces.size(); ++j) {
            EXPECT_NE(interfaces[i].name, interfaces[j].name);
        }
    }
}

TEST_F(SysinfoTest, NetworkInterfaces_HasLoopback) {
    bool found = false;
    for (const auto& iface: sysinfo::network_interfaces()) {
        if (iface.is_loopback) {
            found = true;
            EXPECT_TRUE(iface.address.empty() || iface.address == "127.0.0.1" || iface.address == "::1" ||
                        iface.address.starts_with("127.") || iface.address.starts_with("fe80:") ||
                        iface.address.starts_with("::"));
            break;
        }
    }
#ifdef NEFORCE_PLATFORM_MACOS
    if (!found) {
        GTEST_SKIP() << "loopback interfaces are unavailable in this macOS environment";
    }
#endif
    EXPECT_TRUE(found);
}

TEST_F(SysinfoTest, MountPoints_EntriesAreConsistent) {
    const auto mounts = sysinfo::mount_points();
#ifdef NEFORCE_PLATFORM_MACOS
    if (mounts.empty()) {
        GTEST_SKIP() << "mount table is unavailable in this macOS environment";
    }
#endif
    ASSERT_FALSE(mounts.empty());
    for (const auto& mount: mounts) {
        EXPECT_FALSE(mount.target.empty());
        EXPECT_FALSE(mount.filesystem.empty());
        EXPECT_LE(mount.available_bytes, mount.free_bytes);
        EXPECT_LE(mount.free_bytes, mount.total_bytes);
    }
}

TEST_F(SysinfoTest, Hostname_NonEmpty) { EXPECT_FALSE(sysinfo::instance().get_hostname().empty()); }

TEST_F(SysinfoTest, CpuUsage_TwoSamplesWithinRange) {
    const auto first = sysinfo::cpu_usage();
    EXPECT_GE(first, 0.0);
    this_thread::sleep_for(milliseconds(20));
    const auto second = sysinfo::cpu_usage();
    EXPECT_GE(second, 0.0);
    EXPECT_LE(second, 100.0);
}

TEST_F(SysinfoTest, NetworkInterfaces_HaveLinkStats) {
    const auto interfaces = sysinfo::network_interfaces();
    ASSERT_FALSE(interfaces.empty());
    bool has_mtu = false;
    for (const auto& iface: interfaces) {
        EXPECT_FALSE(iface.operstate.empty());
        if (iface.mtu > 0) {
            has_mtu = true;
        }
    }
#ifdef NEFORCE_PLATFORM_MACOS
    if (!has_mtu) {
        GTEST_SKIP() << "interface MTU statistics are unavailable in this macOS environment";
    }
#endif
    EXPECT_TRUE(has_mtu);
}

TEST_F(SysinfoTest, CpuUsagePerCore_ReturnsSamples) {
    const auto first = sysinfo::cpu_usage_per_core();
    EXPECT_LE(first.size(), static_cast<size_t>(sysinfo::instance().get_cpu_info().logical_processors));
    this_thread::sleep_for(milliseconds(20));
    const auto second = sysinfo::cpu_usage_per_core();
    EXPECT_FALSE(second.empty());
    for (const auto value: second) {
        EXPECT_GE(value, 0.0);
    }
}

TEST_F(SysinfoTest, CpuBreakdown_SumsToHundred) {
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    this_thread::sleep_for(milliseconds(20));
    const auto value = sysinfo::cpu_usage_breakdown();
    const double total = value.user + value.nice + value.system + value.idle + value.iowait + value.irq +
                         value.softirq + value.steal + value.guest + value.guest_nice;
#ifdef NEFORCE_PLATFORM_MACOS
    if (total == 0.0) {
        GTEST_SKIP() << "CPU tick counters are unavailable in this macOS environment";
    }
#endif
    EXPECT_GE(total, 95.0);
    EXPECT_LE(total, 105.0);
    EXPECT_GE(value.idle, 0.0);
    EXPECT_LE(value.idle, 100.0 + 1e-9);
}

TEST_F(SysinfoTest, PressureStatus_ReturnsSupportedResources) {
    const auto values = sysinfo::pressure_status();
#ifdef NEFORCE_PLATFORM_LINUX
    if (values.empty()) {
        GTEST_SKIP() << "PSI is not enabled in this kernel";
    }
    for (const auto& value: values) {
        EXPECT_FALSE(value.resource.empty());
        EXPECT_TRUE(value.available);
        EXPECT_GE(value.some_avg10, 0.0);
        EXPECT_GE(value.some_avg60, 0.0);
        EXPECT_GE(value.some_avg300, 0.0);
        EXPECT_GE(value.full_avg10, 0.0);
        EXPECT_GE(value.full_avg60, 0.0);
        EXPECT_GE(value.full_avg300, 0.0);
    }
#else
    EXPECT_TRUE(values.empty());
#endif
}

TEST_F(SysinfoTest, DiskIoRates_ReturnsDevices) {
    static_cast<void>(sysinfo::disk_io_rates());
    this_thread::sleep_for(milliseconds(20));
    const auto values = sysinfo::disk_io_rates();
#ifdef NEFORCE_PLATFORM_MACOS
    if (values.empty()) {
        GTEST_SKIP() << "disk I/O statistics are unavailable in this macOS environment";
    }
#endif
    EXPECT_FALSE(values.empty());
    for (const auto& value: values) {
        EXPECT_FALSE(value.name.empty());
        EXPECT_GE(value.read_bytes_per_second, 0.0);
        EXPECT_GE(value.write_bytes_per_second, 0.0);
        EXPECT_GE(value.busy_percent, 0.0);
        EXPECT_LE(value.busy_percent, 100.0);
    }
}

TEST_F(SysinfoTest, BatteryStatus_IsConsistent) {
    const auto info = sysinfo::battery_status();
    EXPECT_FALSE(info.status.empty());
    if (info.present) {
        EXPECT_GE(info.charge_percent, 0.0);
        EXPECT_LE(info.charge_percent, 100.0);
        if (info.full_capacity_mwh >= 0.0 && info.full_capacity_mwh > 0.0) {
            EXPECT_GE(info.capacity_mwh, 0.0);
            EXPECT_LE(info.capacity_mwh, info.full_capacity_mwh + 1.0);
        }
    } else {
        EXPECT_EQ(info.charge_percent, -1.0);
        EXPECT_EQ(info.status, "unknown");
    }
}

TEST_F(SysinfoTest, NetworkInterfacesReturnsList) {
    auto ifaces = sysinfo::network_interfaces();
    SUCCEED();
}

TEST_F(SysinfoTest, UptimeSecondsPositive) {
    uint64_t uptime = sysinfo::uptime_seconds();
    EXPECT_GT(uptime, 0u);
}
