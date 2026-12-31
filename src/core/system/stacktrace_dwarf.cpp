#include "stacktrace_dwarf.hpp"
#include "NeForce/core/algorithm/sort.hpp"
#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/file/file.hpp"
#include "NeForce/core/file/path.hpp"
#include "NeForce/core/memory/byte_reader.hpp"
#include "NeForce/core/sync/mutex.hpp"
#include "NeForce/core/utility/packages.hpp"
#ifdef NEFORCE_PLATFORM_POSIX
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

namespace {
    constexpr uint32_t sht_symtab = 2;
    constexpr uint32_t sht_dynsym = 11;
    constexpr uint8_t stt_func = 2;
    constexpr uint8_t stt_gnu_ifunc = 10;

    class dwarf_reader {
    private:
        byte_reader cursor_;
        size_t base_{0};
        bool little_{true};
        bool ok_{true};

    public:
        dwarf_reader(const uint8_t* data, const size_t size, const size_t offset, const bool little) noexcept :
        cursor_(offset <= size ? data + offset : nullptr, offset <= size ? size - offset : 0),
        base_(offset),
        little_(little),
        ok_(offset <= size) {}

        NEFORCE_NODISCARD size_t position() const noexcept { return base_ + cursor_.position(); }

        NEFORCE_NODISCARD size_t size() const noexcept { return base_ + cursor_.size(); }

        NEFORCE_NODISCARD bool remaining(const size_t count) const noexcept { return cursor_.remaining() >= count; }

        NEFORCE_NODISCARD bool good() const noexcept { return ok_; }

        void set_invalid() noexcept { ok_ = false; }

        void set_valid() noexcept { ok_ = true; }

        bool seek(const size_t absolute) {
            if (absolute < base_ || absolute > base_ + cursor_.size()) {
                ok_ = false;
                return false;
            }
            cursor_.reset(cursor_.data(), cursor_.size());
            if (absolute > base_ && !cursor_.skip(absolute - base_)) {
                ok_ = false;
                return false;
            }
            ok_ = true;
            return true;
        }

        bool skip(const size_t count) noexcept {
            if (!cursor_.skip(count)) {
                ok_ = false;
                return false;
            }
            return true;
        }

        bool read_u8(uint8_t& value) noexcept {
            const auto byte = cursor_.read_u8();
            if (!byte) {
                ok_ = false;
                return false;
            }
            value = *byte;
            return true;
        }

        bool read_u16(uint16_t& value) noexcept {
            uint64_t number = 0;
            if (!read_uint(2, number)) {
                return false;
            }
            value = static_cast<uint16_t>(number);
            return true;
        }

        bool read_u32(uint32_t& value) noexcept {
            uint64_t number = 0;
            if (!read_uint(4, number)) {
                return false;
            }
            value = static_cast<uint32_t>(number);
            return true;
        }

        bool read_uint(const size_t width, uint64_t& value) noexcept {
            if (width == 1) {
                uint8_t byte = 0;
                if (!read_u8(byte)) {
                    return false;
                }
                value = byte;
                return true;
            }
            if (width == 2) {
                const auto number = little_ ? cursor_.read_le16() : cursor_.read_be16();
                if (!number) {
                    ok_ = false;
                    return false;
                }
                value = *number;
                return true;
            }
            if (width == 4) {
                const auto number = little_ ? cursor_.read_le32() : cursor_.read_be32();
                if (!number) {
                    ok_ = false;
                    return false;
                }
                value = *number;
                return true;
            }
            if (width == 8) {
                const auto number = little_ ? cursor_.read_le64() : cursor_.read_be64();
                if (!number) {
                    ok_ = false;
                    return false;
                }
                value = *number;
                return true;
            }
            const auto bytes = cursor_.read_bytes(width);
            if (!bytes) {
                ok_ = false;
                return false;
            }
            value = 0;
            if (little_) {
                for (size_t index = 0; index < width; ++index) {
                    value |= static_cast<uint64_t>(bytes->data()[index]) << (8U * index);
                }
            } else {
                for (size_t index = 0; index < width; ++index) {
                    value = (value << 8U) | static_cast<uint64_t>(bytes->data()[index]);
                }
            }
            return true;
        }

        bool read_uleb(uint64_t& value) noexcept {
            value = 0;
            unsigned shift = 0;
            while (const auto byte = cursor_.read_u8()) {
                if (shift < 64) {
                    value |= static_cast<uint64_t>(*byte & 0x7FU) << shift;
                }
                if ((*byte & 0x80U) == 0) {
                    return true;
                }
                shift += 7;
                if (shift >= 70) {
                    break;
                }
            }
            ok_ = false;
            return false;
        }

        bool read_sleb(int64_t& value) noexcept {
            uint64_t raw = 0;
            unsigned shift = 0;
            uint8_t byte = 0;
            while (const auto next = cursor_.read_u8()) {
                byte = *next;
                if (shift < 64) {
                    raw |= static_cast<uint64_t>(byte & 0x7FU) << shift;
                }
                shift += 7;
                if ((byte & 0x80U) == 0) {
                    if (shift < 64 && (byte & 0x40U) != 0) {
                        raw |= (~static_cast<uint64_t>(0)) << shift;
                    }
                    value = static_cast<int64_t>(raw);
                    return true;
                }
                if (shift >= 70) {
                    break;
                }
            }
            ok_ = false;
            return false;
        }

        bool read_string(string& value) {
            value.clear();
            while (const auto byte = cursor_.read_u8()) {
                if (*byte == 0) {
                    return true;
                }
                value.push_back(static_cast<char>(*byte));
            }
            ok_ = false;
            return false;
        }
    };

    uint64_t read_uint_at(const uint8_t* data, const size_t size, const size_t offset, const size_t width,
                          const bool little) {
        if (data == nullptr || offset > size || width > size - offset) {
            return 0;
        }
        uint64_t value = 0;
        if (little) {
            for (size_t index = 0; index < width; ++index) {
                value |= static_cast<uint64_t>(data[offset + index]) << (8U * index);
            }
        } else {
            for (size_t index = 0; index < width; ++index) {
                value = (value << 8U) | static_cast<uint64_t>(data[offset + index]);
            }
        }
        return value;
    }

    bool read_cstring_at(const uint8_t* data, const size_t size, const uint64_t offset, string& value) {
        value.clear();
        if (data == nullptr || offset >= size) {
            return false;
        }
        auto position = static_cast<size_t>(offset);
        while (position < size && data[position] != 0) {
            value.push_back(static_cast<char>(data[position++]));
        }
        return position < size;
    }

    struct elf_section {
        string name;
        uint64_t offset{0};
        uint64_t size{0};
        uint64_t address{0};
        uint64_t entry_size{0};
        uint32_t type{0};
        uint32_t link{0};
    };

    struct elf_symbol {
        uint64_t value{0};
        uint64_t size{0};
        string name;
    };

    struct dwarf_abbrev_attribute {
        uint64_t name{0};
        uint64_t form{0};
        int64_t implicit_const{0};
        bool has_implicit{false};
    };

    struct dwarf_abbrev {
        uint64_t code{0};
        uint64_t tag{0};
        bool children{false};
        vector<dwarf_abbrev_attribute> attributes;
    };

    struct dwarf_abbrev_table {
        vector<dwarf_abbrev> entries;
        flat_unordered_map<uint64_t, uint32_t> index;
    };

    struct dwarf_line_file {
        string path;
    };

    struct dwarf_line_row {
        uint64_t address{0};
        uint32_t file{0};
        uint32_t line{0};
        bool end_sequence{false};
        uint32_t order{0};
    };

    struct dwarf_line_table {
        vector<dwarf_line_file> files;
        vector<dwarf_line_row> rows;
        bool valid{false};
    };

    struct dwarf_unit {
        uint64_t offset{0};
        uint64_t end_offset{0};
        uint64_t die_offset{0};
        uint64_t abbrev_offset{0};
        uint16_t version{0};
        uint8_t address_size{8};
        uint8_t offset_size{4};
        uint8_t unit_type{1};
        bool valid{false};
        bool root_loaded{false};
        bool root_children{false};

        bool has_low_pc{false};
        bool has_high_pc{false};
        uint64_t low_pc{0};
        uint64_t high_pc{0};
        uint64_t high_pc_form{0};
        bool has_ranges{false};
        uint64_t ranges{0};
        uint64_t ranges_form{0};
        bool has_stmt_list{false};
        uint64_t stmt_list{0};
        string comp_dir;
        bool has_str_offsets_base{false};
        bool has_addr_base{false};
        bool has_rnglists_base{false};
        bool has_gnu_ranges_base{false};
        uint64_t str_offsets_base{8};
        uint64_t addr_base{8};
        uint64_t rnglists_base{0};
        uint64_t gnu_ranges_base{0};
    };

    struct module_file {
        vector<uint8_t> data;
        bool is_64{true};
        bool little{true};
        bool valid{false};
        uint16_t elf_type{0};
        uint64_t image_vmaddr{0};
        bool has_uuid{false};
        uint8_t uuid[16] = {};
        vector<elf_section> sections;
        flat_unordered_map<string, uint32_t> section_names;

        bool symbols_loaded{false};
        vector<elf_symbol> symbols;

        bool units_loaded{false};
        vector<dwarf_unit> units;
        flat_unordered_map<uint64_t, dwarf_abbrev_table> abbrev_tables;
        flat_unordered_map<uint64_t, dwarf_line_table> line_tables;
    };

    mutex& module_mutex() {
        static mutex mtx{};
        return mtx;
    }

    flat_unordered_map<string, module_file>& module_cache() {
        static flat_unordered_map<string, module_file> cache;
        return cache;
    }

    bool read_module_file(const string& module_path, vector<uint8_t>& output) {
        const file input(path{module_path}, false, file_access::read, file_shared::share_read_write);
        if (!input.is_opened()) {
            return false;
        }
        const auto length = input.size();
        if (length < 64 || length > (512ULL * 1024ULL * 1024ULL)) {
            return false;
        }
        output.resize(static_cast<size_t>(length));
        const auto read = input.read_binary(output.data(), output.size());
        if (read == 0) {
            return false;
        }
        output.resize(read);
        return output.size() >= 64;
    }

    bool load_elf_module(const string& module_path, module_file& module) {
        if (!read_module_file(module_path, module.data)) {
            return false;
        }
        const uint8_t* const data = module.data.data();
        const size_t size = module.data.size();
        if (size < 18 || data[0] != 0x7F || data[1] != 'E' || data[2] != 'L' || data[3] != 'F') {
            return false;
        }
        const uint8_t elf_class = data[4];
        const uint8_t elf_data = data[5];
        if ((elf_class != 1 && elf_class != 2) || (elf_data != 1 && elf_data != 2)) {
            return false;
        }
        module.is_64 = elf_class == 2;
        module.little = elf_data == 1;
        module.elf_type = static_cast<uint16_t>(read_uint_at(data, size, 16, 2, module.little));

        const size_t shoff_offset = module.is_64 ? 40 : 32;
        const size_t shentsize_offset = module.is_64 ? 58 : 46;
        const size_t shnum_offset = module.is_64 ? 60 : 48;
        const size_t shstrndx_offset = module.is_64 ? 62 : 50;
        const size_t expected_shentsize = module.is_64 ? 64 : 40;
        const uint64_t shoff = read_uint_at(data, size, shoff_offset, module.is_64 ? 8 : 4, module.little);
        const uint64_t shentsize = read_uint_at(data, size, shentsize_offset, 2, module.little);
        const uint64_t shnum = read_uint_at(data, size, shnum_offset, 2, module.little);
        const uint64_t shstrndx = read_uint_at(data, size, shstrndx_offset, 2, module.little);
        if (shentsize < expected_shentsize || shnum == 0 || shnum > 65535) {
            return false;
        }
        if (shoff > size || shnum * shentsize > size - shoff) {
            return false;
        }

        module.sections.reserve(static_cast<size_t>(shnum));
        for (uint64_t index = 0; index < shnum; ++index) {
            const auto base = static_cast<size_t>(shoff + index * shentsize);
            elf_section section;
            ignore = read_uint_at(data, size, base + 0, 4, module.little);
            section.type = static_cast<uint32_t>(read_uint_at(data, size, base + 4, 4, module.little));
            if (module.is_64) {
                section.address = read_uint_at(data, size, base + 16, 8, module.little);
                section.offset = read_uint_at(data, size, base + 24, 8, module.little);
                section.size = read_uint_at(data, size, base + 32, 8, module.little);
                section.link = static_cast<uint32_t>(read_uint_at(data, size, base + 40, 4, module.little));
                section.entry_size = read_uint_at(data, size, base + 56, 8, module.little);
            } else {
                section.address = read_uint_at(data, size, base + 12, 4, module.little);
                section.offset = read_uint_at(data, size, base + 16, 4, module.little);
                section.size = read_uint_at(data, size, base + 20, 4, module.little);
                section.link = static_cast<uint32_t>(read_uint_at(data, size, base + 24, 4, module.little));
                section.entry_size = read_uint_at(data, size, base + 36, 4, module.little);
            }
            module.sections.push_back(move(section));
        }

        if (shstrndx >= module.sections.size()) {
            return false;
        }
        const elf_section& name_section = module.sections[static_cast<size_t>(shstrndx)];
        if (name_section.offset > size || name_section.size > size - name_section.offset) {
            return false;
        }
        const uint8_t* const names = data + name_section.offset;
        const auto names_size = static_cast<size_t>(name_section.size);
        module.section_names.clear();
        for (size_t index = 0; index < module.sections.size(); ++index) {
            elf_section& section = module.sections[index];
            string name;
            if (!read_cstring_at(names, names_size,
                                 read_uint_at(data, size,
                                              static_cast<size_t>(shoff) + index * static_cast<size_t>(shentsize), 4,
                                              module.little),
                                 name) ||
                name.empty()) {
                continue;
            }
            section.name = move(name);
            module.section_names[section.name] = static_cast<uint32_t>(index);
        }
        module.valid = true;
        return true;
    }

    const elf_section* find_section(const module_file& module, const char* name) {
        const auto found = module.section_names.find(string(name));
        if (found == module.section_names.end()) {
            return nullptr;
        }
        if (found->second >= module.sections.size()) {
            return nullptr;
        }
        return &module.sections[found->second];
    }

    bool section_view(const module_file& module, const char* name, const uint8_t*& data, size_t& size) {
        const elf_section* const section = find_section(module, name);
        if (section == nullptr) {
            return false;
        }
        if (section->offset > module.data.size() || section->size > module.data.size() - section->offset) {
            return false;
        }
        data = module.data.data() + section->offset;
        size = static_cast<size_t>(section->size);
        return true;
    }

    bool string_from_section(const module_file& module, const char* section_name, const uint64_t offset,
                             string& value) {
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, section_name, data, size)) {
            return false;
        }
        return read_cstring_at(data, size, offset, value);
    }

    void load_elf_symbols(module_file& module) {
        if (module.symbols_loaded) {
            return;
        }
        module.symbols_loaded = true;
        const uint8_t* const data = module.data.data();
        const size_t size = module.data.size();
        for (const elf_section& section: module.sections) {
            if (section.type != sht_symtab && section.type != sht_dynsym) {
                continue;
            }
            if (section.link >= module.sections.size()) {
                continue;
            }
            const elf_section& strings = module.sections[section.link];
            if (strings.offset > size || strings.size > size - strings.offset) {
                continue;
            }
            const auto* const string_data = data + strings.offset;
            const auto string_size = static_cast<size_t>(strings.size);
            uint64_t entry_size = section.entry_size;
            if (entry_size == 0) {
                entry_size = module.is_64 ? 24 : 16;
            }
            const uint64_t minimum_entry = module.is_64 ? 24 : 16;
            if (entry_size < minimum_entry || section.offset > size || section.size > size - section.offset) {
                continue;
            }
            const uint64_t count = section.size / entry_size;
            if (count > 2000000) {
                continue;
            }
            const uint8_t* const entries = data + section.offset;
            for (uint64_t index = 0; index < count; ++index) {
                const auto base = static_cast<size_t>(index * entry_size);
                const auto name_offset =
                        read_uint_at(entries, static_cast<size_t>(section.size), base, 4, module.little);
                const auto info = entries[base + (module.is_64 ? 4 : 12)];
                const auto type = static_cast<uint8_t>(info & 0x0FU);
                if (type != stt_func && type != stt_gnu_ifunc) {
                    continue;
                }
                const uint64_t value = read_uint_at(entries, static_cast<size_t>(section.size),
                                                    base + (module.is_64 ? 8 : 4), module.is_64 ? 8 : 4, module.little);
                if (value == 0) {
                    continue;
                }
                const uint64_t symbol_size =
                        read_uint_at(entries, static_cast<size_t>(section.size), base + (module.is_64 ? 16 : 8),
                                     module.is_64 ? 8 : 4, module.little);
                string symbol_name;
                if (!read_cstring_at(string_data, string_size, name_offset, symbol_name) || symbol_name.empty()) {
                    continue;
                }
                elf_symbol symbol;
                symbol.value = value;
                symbol.size = symbol_size;
                symbol.name = move(symbol_name);
                module.symbols.push_back(move(symbol));
            }
        }
        sort(module.symbols.begin(), module.symbols.end(), [](const elf_symbol& left, const elf_symbol& right) {
            if (left.value != right.value) {
                return left.value < right.value;
            }
            return left.size > right.size;
        });
    }

    bool lookup_nearest_symbol(module_file& module, const uint64_t address, string& name) {
        load_elf_symbols(module);
        if (module.symbols.empty()) {
            return false;
        }
        size_t low = 0;
        size_t high = module.symbols.size();
        while (low < high) {
            const size_t middle = low + (high - low) / 2;
            if (module.symbols[middle].value <= address) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }
        size_t checked = 0;
        for (size_t index = low; index > 0 && checked < 64; --index, ++checked) {
            const elf_symbol& symbol = module.symbols[index - 1];
            if (symbol.value > address) {
                continue;
            }
            if (symbol.size != 0 && address >= symbol.value + symbol.size) {
                continue;
            }
            name = symbol.name;
            return true;
        }
        if (low > 0) {
            name = module.symbols[low - 1].name;
            return !name.empty();
        }
        return false;
    }

    constexpr uint64_t dw_tag_compile_unit = 0x11;
    constexpr uint64_t dw_tag_partial_unit = 0x3c;
    constexpr uint64_t dw_tag_subprogram = 0x2e;
    constexpr uint64_t dw_tag_inlined_subroutine = 0x1d;

    constexpr uint64_t dw_at_name = 0x03;
    constexpr uint64_t dw_at_stmt_list = 0x10;
    constexpr uint64_t dw_at_low_pc = 0x11;
    constexpr uint64_t dw_at_high_pc = 0x12;
    constexpr uint64_t dw_at_comp_dir = 0x1b;
    constexpr uint64_t dw_at_specification = 0x47;
    constexpr uint64_t dw_at_abstract_origin = 0x31;
    constexpr uint64_t dw_at_ranges = 0x55;
    constexpr uint64_t dw_at_linkage_name = 0x6e;
    constexpr uint64_t dw_at_str_offsets_base = 0x72;
    constexpr uint64_t dw_at_addr_base = 0x73;
    constexpr uint64_t dw_at_rnglists_base = 0x74;
    constexpr uint64_t dw_at_mips_linkage_name = 0x2007;
    constexpr uint64_t dw_at_gnu_ranges_base = 0x2132;
    constexpr uint64_t dw_at_gnu_addr_base = 0x2133;

    constexpr uint64_t dw_form_addr = 0x01;
    constexpr uint64_t dw_form_block2 = 0x03;
    constexpr uint64_t dw_form_block4 = 0x04;
    constexpr uint64_t dw_form_data2 = 0x05;
    constexpr uint64_t dw_form_data4 = 0x06;
    constexpr uint64_t dw_form_data8 = 0x07;
    constexpr uint64_t dw_form_string = 0x08;
    constexpr uint64_t dw_form_block = 0x09;
    constexpr uint64_t dw_form_block1 = 0x0a;
    constexpr uint64_t dw_form_data1 = 0x0b;
    constexpr uint64_t dw_form_flag = 0x0c;
    constexpr uint64_t dw_form_sdata = 0x0d;
    constexpr uint64_t dw_form_strp = 0x0e;
    constexpr uint64_t dw_form_udata = 0x0f;
    constexpr uint64_t dw_form_ref_addr = 0x10;
    constexpr uint64_t dw_form_ref1 = 0x11;
    constexpr uint64_t dw_form_ref2 = 0x12;
    constexpr uint64_t dw_form_ref4 = 0x13;
    constexpr uint64_t dw_form_ref8 = 0x14;
    constexpr uint64_t dw_form_ref_udata = 0x15;
    constexpr uint64_t dw_form_indirect = 0x16;
    constexpr uint64_t dw_form_sec_offset = 0x17;
    constexpr uint64_t dw_form_exprloc = 0x18;
    constexpr uint64_t dw_form_flag_present = 0x19;
    constexpr uint64_t dw_form_strx = 0x1a;
    constexpr uint64_t dw_form_addrx = 0x1b;
    constexpr uint64_t dw_form_ref_sup4 = 0x1c;
    constexpr uint64_t dw_form_strp_sup = 0x1d;
    constexpr uint64_t dw_form_data16 = 0x1e;
    constexpr uint64_t dw_form_line_strp = 0x1f;
    constexpr uint64_t dw_form_ref_sig8 = 0x20;
    constexpr uint64_t dw_form_implicit_const = 0x21;
    constexpr uint64_t dw_form_loclistx = 0x22;
    constexpr uint64_t dw_form_rnglistx = 0x23;
    constexpr uint64_t dw_form_ref_sup8 = 0x24;
    constexpr uint64_t dw_form_strx1 = 0x25;
    constexpr uint64_t dw_form_strx2 = 0x26;
    constexpr uint64_t dw_form_strx3 = 0x27;
    constexpr uint64_t dw_form_strx4 = 0x28;
    constexpr uint64_t dw_form_addrx1 = 0x29;
    constexpr uint64_t dw_form_addrx2 = 0x2a;
    constexpr uint64_t dw_form_addrx3 = 0x2b;
    constexpr uint64_t dw_form_addrx4 = 0x2c;
    constexpr uint64_t dw_form_gnu_addr_index = 0x1f01;
    constexpr uint64_t dw_form_gnu_str_index = 0x1f02;
    constexpr uint64_t dw_form_gnu_ref_alt = 0x1f20;
    constexpr uint64_t dw_form_gnu_strp_alt = 0x1f21;

    constexpr uint64_t dw_ut_compile = 0x01;
    constexpr uint64_t dw_ut_type = 0x02;
    constexpr uint64_t dw_ut_partial = 0x03;
    constexpr uint64_t dw_ut_skeleton = 0x04;
    constexpr uint64_t dw_ut_split_compile = 0x05;
    constexpr uint64_t dw_ut_split_type = 0x06;

    constexpr uint32_t dw_lnct_path = 0x1;
    constexpr uint32_t dw_lnct_directory_index = 0x2;

    constexpr uint8_t dw_lle_end_of_list = 0x00;
    constexpr uint8_t dw_lle_base_addressx = 0x01;
    constexpr uint8_t dw_lle_startx_endx = 0x02;
    constexpr uint8_t dw_lle_startx_length = 0x03;
    constexpr uint8_t dw_lle_offset_pair = 0x04;
    constexpr uint8_t dw_lle_base_address = 0x05;
    constexpr uint8_t dw_lle_start_end = 0x06;
    constexpr uint8_t dw_lle_start_length = 0x07;

    struct dwarf_form_value {
        uint64_t number{0};
        uint64_t reference{0};
        uint64_t form{0};
        string text;
        bool has_number{false};
        bool has_text{false};
        bool is_reference{false};
    };

    struct dwarf_die {
        uint64_t tag{0};
        bool children{false};
        bool has_name{false};
        bool has_linkage{false};
        bool has_comp_dir{false};
        bool has_low_pc{false};
        bool has_high_pc{false};
        bool has_ranges{false};
        bool has_stmt_list{false};
        bool has_abstract_origin{false};
        bool has_specification{false};
        bool has_str_offsets_base{false};
        bool has_addr_base{false};
        bool has_rnglists_base{false};
        bool has_gnu_ranges_base{false};
        string name;
        string linkage;
        string comp_dir;
        uint64_t low_pc{0};
        uint64_t high_pc{0};
        uint64_t high_pc_form{0};
        uint64_t ranges{0};
        uint64_t ranges_form{0};
        uint64_t stmt_list{0};
        uint64_t abstract_origin{0};
        uint64_t specification{0};
        uint64_t str_offsets_base{0};
        uint64_t addr_base{0};
        uint64_t rnglists_base{0};
        uint64_t gnu_ranges_base{0};
    };

    bool resolve_strx(const module_file& module, const dwarf_unit& unit, const uint64_t index, string& text) {
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, ".debug_str_offsets", data, size)) {
            return false;
        }
        const uint64_t base = unit.has_str_offsets_base ? unit.str_offsets_base : 8;
        if (index > (size / (unit.offset_size == 0 ? 1 : unit.offset_size)) + 1) {
            return false;
        }
        const uint64_t position = base + index * unit.offset_size;
        if (position > size || unit.offset_size > size - position) {
            return false;
        }
        const uint64_t string_offset =
                read_uint_at(data, size, static_cast<size_t>(position), unit.offset_size, module.little);
        return string_from_section(module, ".debug_str", string_offset, text);
    }

    bool resolve_addrx(const module_file& module, const dwarf_unit& unit, const uint64_t index, uint64_t& address) {
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, ".debug_addr", data, size)) {
            return false;
        }
        const uint64_t base = unit.has_addr_base ? unit.addr_base : 8;
        const uint64_t width = unit.address_size == 0 ? 8 : unit.address_size;
        if (index > (size / width) + 1) {
            return false;
        }
        const uint64_t position = base + index * width;
        if (position > size || width > size - position) {
            return false;
        }
        address = read_uint_at(data, size, static_cast<size_t>(position), width, module.little);
        return true;
    }

    bool read_form(module_file& module, dwarf_unit& unit, dwarf_reader& cursor, const uint64_t form,
                   const dwarf_abbrev_attribute& attribute, const bool want_text, dwarf_form_value& value,
                   const int depth = 0) {
        value = dwarf_form_value{};
        value.form = form;
        if (depth > 8) {
            return false;
        }
        switch (form) {
            case dw_form_addr: {
                uint64_t address = 0;
                if (!cursor.read_uint(unit.address_size, address)) {
                    return false;
                }
                value.number = address;
                value.has_number = true;
                return true;
            }
            case dw_form_data1: {
                uint8_t number = 0;
                if (!cursor.read_u8(number)) {
                    return false;
                }
                value.number = number;
                value.has_number = true;
                return true;
            }
            case dw_form_data2: {
                uint16_t number = 0;
                if (!cursor.read_u16(number)) {
                    return false;
                }
                value.number = number;
                value.has_number = true;
                return true;
            }
            case dw_form_data4: {
                uint32_t number = 0;
                if (!cursor.read_u32(number)) {
                    return false;
                }
                value.number = number;
                value.has_number = true;
                return true;
            }
            case dw_form_data8:
            case dw_form_ref8: {
                uint64_t number = 0;
                if (!cursor.read_uint(8, number)) {
                    return false;
                }
                value.number = number;
                value.has_number = true;
                if (form == dw_form_ref8) {
                    value.is_reference = true;
                    value.reference = unit.offset + number;
                }
                return true;
            }
            case dw_form_data16:
                return cursor.skip(16);
            case dw_form_string: {
                string text;
                if (!cursor.read_string(text)) {
                    return false;
                }
                if (want_text) {
                    value.text = move(text);
                    value.has_text = true;
                }
                return true;
            }
            case dw_form_strp:
            case dw_form_line_strp: {
                uint64_t offset = 0;
                if (!cursor.read_uint(unit.offset_size, offset)) {
                    return false;
                }
                if (want_text) {
                    const char* section = form == dw_form_strp ? ".debug_str" : ".debug_line_str";
                    if (!string_from_section(module, section, offset, value.text)) {
                        return false;
                    }
                    value.has_text = true;
                }
                return true;
            }
            case dw_form_strp_sup:
            case dw_form_gnu_strp_alt:
                return cursor.skip(unit.offset_size);
            case dw_form_ref_sup4:
                return cursor.skip(4);
            case dw_form_ref_sup8:
                return cursor.skip(8);
            case dw_form_ref_sig8:
                return cursor.skip(8);
            case dw_form_block1: {
                uint8_t length = 0;
                if (!cursor.read_u8(length)) {
                    return false;
                }
                return cursor.skip(length);
            }
            case dw_form_block2: {
                uint16_t length = 0;
                if (!cursor.read_u16(length)) {
                    return false;
                }
                return cursor.skip(length);
            }
            case dw_form_block4: {
                uint32_t length = 0;
                if (!cursor.read_u32(length)) {
                    return false;
                }
                return cursor.skip(length);
            }
            case dw_form_block:
            case dw_form_exprloc: {
                uint64_t length = 0;
                if (!cursor.read_uleb(length) || length > cursor.size()) {
                    return false;
                }
                return cursor.skip(static_cast<size_t>(length));
            }
            case dw_form_flag: {
                uint8_t number = 0;
                if (!cursor.read_u8(number)) {
                    return false;
                }
                value.number = number;
                value.has_number = true;
                return true;
            }
            case dw_form_flag_present:
                value.number = 1;
                value.has_number = true;
                return true;
            case dw_form_sdata: {
                int64_t number = 0;
                if (!cursor.read_sleb(number)) {
                    return false;
                }
                value.number = static_cast<uint64_t>(number);
                value.has_number = true;
                return true;
            }
            case dw_form_udata: {
                uint64_t number = 0;
                if (!cursor.read_uleb(number)) {
                    return false;
                }
                value.number = number;
                value.has_number = true;
                return true;
            }
            case dw_form_ref1: {
                uint8_t number = 0;
                if (!cursor.read_u8(number)) {
                    return false;
                }
                value.reference = unit.offset + number;
                value.is_reference = true;
                return true;
            }
            case dw_form_ref2: {
                uint16_t number = 0;
                if (!cursor.read_u16(number)) {
                    return false;
                }
                value.reference = unit.offset + number;
                value.is_reference = true;
                return true;
            }
            case dw_form_ref4: {
                uint32_t number = 0;
                if (!cursor.read_u32(number)) {
                    return false;
                }
                value.reference = unit.offset + number;
                value.is_reference = true;
                return true;
            }
            case dw_form_ref_udata: {
                uint64_t number = 0;
                if (!cursor.read_uleb(number)) {
                    return false;
                }
                value.reference = unit.offset + number;
                value.is_reference = true;
                return true;
            }
            case dw_form_ref_addr: {
                uint64_t number = 0;
                if (!cursor.read_uint(unit.offset_size, number)) {
                    return false;
                }
                value.reference = number;
                value.is_reference = true;
                return true;
            }
            case dw_form_sec_offset: {
                uint64_t number = 0;
                if (!cursor.read_uint(unit.offset_size, number)) {
                    return false;
                }
                value.number = number;
                value.has_number = true;
                return true;
            }
            case dw_form_indirect: {
                uint64_t actual_form = 0;
                if (!cursor.read_uleb(actual_form)) {
                    return false;
                }
                return read_form(module, unit, cursor, actual_form, attribute, want_text, value, depth + 1);
            }
            case dw_form_implicit_const:
                value.number = static_cast<uint64_t>(attribute.implicit_const);
                value.has_number = true;
                return true;
            case dw_form_strx:
            case dw_form_gnu_str_index:
            case dw_form_strx1:
            case dw_form_strx2:
            case dw_form_strx3:
            case dw_form_strx4: {
                uint64_t index = 0;
                if (form == dw_form_strx || form == dw_form_gnu_str_index) {
                    if (!cursor.read_uleb(index)) {
                        return false;
                    }
                } else {
                    const size_t width = form == dw_form_strx1   ? 1
                                         : form == dw_form_strx2 ? 2
                                         : form == dw_form_strx3 ? 3
                                                                 : 4;
                    if (!cursor.read_uint(width, index)) {
                        return false;
                    }
                }
                if (want_text && !resolve_strx(module, unit, index, value.text)) {
                    return false;
                }
                value.has_text = want_text;
                return true;
            }
            case dw_form_addrx:
            case dw_form_gnu_addr_index:
            case dw_form_addrx1:
            case dw_form_addrx2:
            case dw_form_addrx3:
            case dw_form_addrx4: {
                uint64_t index = 0;
                if (form == dw_form_addrx || form == dw_form_gnu_addr_index) {
                    if (!cursor.read_uleb(index)) {
                        return false;
                    }
                } else {
                    const size_t width = form == dw_form_addrx1   ? 1
                                         : form == dw_form_addrx2 ? 2
                                         : form == dw_form_addrx3 ? 3
                                                                  : 4;
                    if (!cursor.read_uint(width, index)) {
                        return false;
                    }
                }
                uint64_t address = 0;
                if (!resolve_addrx(module, unit, index, address)) {
                    return false;
                }
                value.number = address;
                value.has_number = true;
                return true;
            }
            case dw_form_loclistx:
            case dw_form_rnglistx: {
                uint64_t index = 0;
                if (!cursor.read_uleb(index)) {
                    return false;
                }
                value.number = index;
                value.has_number = true;
                return true;
            }
            case dw_form_gnu_ref_alt:
                return cursor.skip(unit.offset_size);
            default:
                return false;
        }
    }

    bool get_abbrev_table(module_file& module, const uint64_t offset, dwarf_abbrev_table& table) {
        const auto cached = module.abbrev_tables.find(offset);
        if (cached != module.abbrev_tables.end()) {
            table = cached->second;
            return !table.entries.empty();
        }
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, ".debug_abbrev", data, size) || offset >= size) {
            return false;
        }
        dwarf_reader cursor(data, size, static_cast<size_t>(offset), module.little);
        while (cursor.remaining(1)) {
            uint64_t code = 0;
            if (!cursor.read_uleb(code)) {
                break;
            }
            if (code == 0) {
                break;
            }
            dwarf_abbrev abbreviation;
            abbreviation.code = code;
            if (!cursor.read_uleb(abbreviation.tag)) {
                break;
            }
            uint8_t children = 0;
            if (!cursor.read_u8(children)) {
                break;
            }
            abbreviation.children = children != 0;
            bool valid = true;
            while (cursor.remaining(1)) {
                uint64_t attribute_name = 0;
                uint64_t attribute_form = 0;
                if (!cursor.read_uleb(attribute_name) || !cursor.read_uleb(attribute_form)) {
                    valid = false;
                    break;
                }
                if (attribute_name == 0 && attribute_form == 0) {
                    break;
                }
                dwarf_abbrev_attribute attribute;
                attribute.name = attribute_name;
                attribute.form = attribute_form;
                if (attribute_form == dw_form_implicit_const) {
                    int64_t implicit = 0;
                    if (!cursor.read_sleb(implicit)) {
                        valid = false;
                        break;
                    }
                    attribute.implicit_const = implicit;
                    attribute.has_implicit = true;
                }
                abbreviation.attributes.push_back(move(attribute));
            }
            if (!valid) {
                break;
            }
            table.index[abbreviation.code] = static_cast<uint32_t>(table.entries.size());
            table.entries.push_back(move(abbreviation));
        }
        if (table.entries.empty()) {
            return false;
        }
        module.abbrev_tables[offset] = table;
        return true;
    }

    bool load_dwarf_units(module_file& module) {
        if (module.units_loaded) {
            return !module.units.empty();
        }
        module.units_loaded = true;
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, ".debug_info", data, size)) {
            return false;
        }
        uint64_t offset = 0;
        while (offset + 4 <= size) {
            dwarf_reader cursor(data, size, static_cast<size_t>(offset), module.little);
            uint32_t length32 = 0;
            if (!cursor.read_u32(length32)) {
                break;
            }
            uint64_t length = length32;
            uint8_t offset_size = 4;
            size_t length_field_size = 4;
            if (length32 == 0xFFFFFFFFU) {
                if (!cursor.read_uint(8, length)) {
                    break;
                }
                offset_size = 8;
                length_field_size = 12;
            } else if (length32 >= 0xFFFFFFF0U) {
                break;
            }
            const uint64_t unit_end = offset + length_field_size + length;
            if (unit_end > size || unit_end <= offset) {
                break;
            }
            dwarf_unit unit;
            unit.offset = offset;
            unit.end_offset = unit_end;
            unit.offset_size = offset_size;
            uint16_t version = 0;
            if (!cursor.read_u16(version)) {
                break;
            }
            unit.version = version;
            if (version < 2 || version > 5) {
                offset = unit_end;
                continue;
            }
            bool parse_unit = true;
            if (version >= 5) {
                uint8_t unit_type = 0;
                uint8_t address_size = 0;
                if (!cursor.read_u8(unit_type) || !cursor.read_u8(address_size)) {
                    break;
                }
                unit.unit_type = unit_type;
                unit.address_size = address_size;
                if (!cursor.read_uint(offset_size, unit.abbrev_offset)) {
                    break;
                }
                if (unit_type == dw_ut_type || unit_type == dw_ut_split_type) {
                    if (!cursor.skip(8 + offset_size)) {
                        break;
                    }
                    parse_unit = false;
                } else if (unit_type == dw_ut_skeleton || unit_type == dw_ut_split_compile) {
                    if (!cursor.skip(8)) {
                        break;
                    }
                } else if (unit_type != dw_ut_compile && unit_type != dw_ut_partial) {
                    parse_unit = false;
                }
            } else {
                if (!cursor.read_uint(offset_size, unit.abbrev_offset)) {
                    break;
                }
                uint8_t address_size = 0;
                if (!cursor.read_u8(address_size)) {
                    break;
                }
                unit.address_size = address_size;
                unit.unit_type = dw_ut_compile;
            }
            if (parse_unit && unit.address_size != 0) {
                unit.die_offset = cursor.position();
                unit.valid = true;
                module.units.push_back(move(unit));
            }
            offset = unit_end;
        }
        return !module.units.empty();
    }

    bool parse_die_body(module_file& module, dwarf_unit& unit, const dwarf_abbrev_table& table, const uint64_t code,
                        dwarf_reader& cursor, dwarf_die& die) {
        const auto found = table.index.find(code);
        if (found == table.index.end() || found->second >= table.entries.size()) {
            return false;
        }
        const dwarf_abbrev& abbreviation = table.entries[found->second];
        die = dwarf_die{};
        die.tag = abbreviation.tag;
        die.children = abbreviation.children;
        for (const dwarf_abbrev_attribute& attribute: abbreviation.attributes) {
            const bool want_text = attribute.name == dw_at_name || attribute.name == dw_at_linkage_name ||
                                   attribute.name == dw_at_mips_linkage_name || attribute.name == dw_at_comp_dir;
            dwarf_form_value value;
            if (!read_form(module, unit, cursor, attribute.form, attribute, want_text, value)) {
                return false;
            }
            switch (attribute.name) {
                case dw_at_name:
                    if (value.has_text) {
                        die.name = move(value.text);
                        die.has_name = true;
                    }
                    break;
                case dw_at_linkage_name:
                case dw_at_mips_linkage_name:
                    if (value.has_text) {
                        die.linkage = move(value.text);
                        die.has_linkage = true;
                    }
                    break;
                case dw_at_comp_dir:
                    if (value.has_text) {
                        die.comp_dir = move(value.text);
                        die.has_comp_dir = true;
                    }
                    break;
                case dw_at_low_pc:
                    if (value.has_number) {
                        die.low_pc = value.number;
                        die.has_low_pc = true;
                    }
                    break;
                case dw_at_high_pc:
                    if (value.has_number) {
                        die.high_pc = value.number;
                        die.high_pc_form = attribute.form;
                        die.has_high_pc = true;
                    }
                    break;
                case dw_at_ranges:
                    if (value.has_number) {
                        die.ranges = value.number;
                        die.ranges_form = attribute.form;
                        die.has_ranges = true;
                    }
                    break;
                case dw_at_stmt_list:
                    if (value.has_number) {
                        die.stmt_list = value.number;
                        die.has_stmt_list = true;
                    }
                    break;
                case dw_at_abstract_origin:
                    if (value.is_reference) {
                        die.abstract_origin = value.reference;
                        die.has_abstract_origin = true;
                    }
                    break;
                case dw_at_specification:
                    if (value.is_reference) {
                        die.specification = value.reference;
                        die.has_specification = true;
                    }
                    break;
                case dw_at_str_offsets_base:
                    if (value.has_number) {
                        die.str_offsets_base = value.number;
                        die.has_str_offsets_base = true;
                    }
                    break;
                case dw_at_addr_base:
                case dw_at_gnu_addr_base:
                    if (value.has_number) {
                        die.addr_base = value.number;
                        die.has_addr_base = true;
                    }
                    break;
                case dw_at_rnglists_base:
                    if (value.has_number) {
                        die.rnglists_base = value.number;
                        die.has_rnglists_base = true;
                    }
                    break;
                case dw_at_gnu_ranges_base:
                    if (value.has_number) {
                        die.gnu_ranges_base = value.number;
                        die.has_gnu_ranges_base = true;
                    }
                    break;
                default:
                    break;
            }
        }
        return true;
    }

    bool parse_die(module_file& module, dwarf_unit& unit, const dwarf_abbrev_table& table, dwarf_reader& cursor,
                   dwarf_die& die) {
        uint64_t code = 0;
        if (!cursor.read_uleb(code) || code == 0) {
            return false;
        }
        return parse_die_body(module, unit, table, code, cursor, die);
    }

    bool ensure_unit_root(module_file& module, dwarf_unit& unit) {
        if (unit.root_loaded) {
            return unit.valid;
        }
        unit.root_loaded = true;
        dwarf_abbrev_table table;
        if (!get_abbrev_table(module, unit.abbrev_offset, table)) {
            return false;
        }
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, ".debug_info", data, size) || unit.die_offset >= size) {
            return false;
        }
        dwarf_reader cursor(data, size, static_cast<size_t>(unit.die_offset), module.little);
        dwarf_die root;
        if (!parse_die(module, unit, table, cursor, root)) {
            return false;
        }
        if (root.tag != dw_tag_compile_unit && root.tag != dw_tag_partial_unit) {
            return false;
        }
        unit.has_low_pc = root.has_low_pc;
        unit.low_pc = root.low_pc;
        unit.has_high_pc = root.has_high_pc;
        unit.high_pc = root.high_pc;
        unit.high_pc_form = root.high_pc_form;
        unit.has_ranges = root.has_ranges;
        unit.ranges = root.ranges;
        unit.ranges_form = root.ranges_form;
        unit.has_stmt_list = root.has_stmt_list;
        unit.stmt_list = root.stmt_list;
        if (root.has_comp_dir) {
            unit.comp_dir = move(root.comp_dir);
        }
        if (root.has_str_offsets_base) {
            unit.str_offsets_base = root.str_offsets_base;
            unit.has_str_offsets_base = true;
        }
        if (root.has_addr_base) {
            unit.addr_base = root.addr_base;
            unit.has_addr_base = true;
        }
        unit.root_children = root.children;
        if (root.has_rnglists_base) {
            unit.rnglists_base = root.rnglists_base;
            unit.has_rnglists_base = true;
        }
        if (root.has_gnu_ranges_base) {
            unit.gnu_ranges_base = root.gnu_ranges_base;
            unit.has_gnu_ranges_base = true;
        }
        return true;
    }

    struct dwarf_line_format {
        uint32_t content{0};
        uint64_t form{0};
    };

    bool path_is_absolute(const string& path) { return !path.empty() && path[0] == '/'; }

    string join_path(const string& directory, const string& file) {
        if (path_is_absolute(file) || directory.empty()) {
            return file;
        }
        string result = directory;
        if (result.back() != '/') {
            result.push_back('/');
        }
        result.append(file.data(), file.size());
        return result;
    }

    bool read_line_entry_form(const module_file& module, dwarf_reader& cursor, const uint64_t form,
                              const uint64_t offset_size, const bool want_text, const bool want_number, string& text,
                              uint64_t& number, bool& has_text, bool& has_number) {
        has_text = false;
        has_number = false;
        switch (form) {
            case dw_form_string: {
                string value;
                if (!cursor.read_string(value)) {
                    return false;
                }
                if (want_text) {
                    text = move(value);
                    has_text = true;
                }
                return true;
            }
            case dw_form_line_strp:
            case dw_form_strp: {
                uint64_t offset = 0;
                if (!cursor.read_uint(offset_size, offset)) {
                    return false;
                }
                if (want_text) {
                    const char* section = form == dw_form_strp ? ".debug_str" : ".debug_line_str";
                    if (!string_from_section(module, section, offset, text)) {
                        return false;
                    }
                    has_text = true;
                }
                return true;
            }
            case dw_form_data1: {
                uint8_t value = 0;
                if (!cursor.read_u8(value)) {
                    return false;
                }
                number = value;
                has_number = want_number;
                return true;
            }
            case dw_form_data2: {
                uint16_t value = 0;
                if (!cursor.read_u16(value)) {
                    return false;
                }
                number = value;
                has_number = want_number;
                return true;
            }
            case dw_form_data4: {
                uint32_t value = 0;
                if (!cursor.read_u32(value)) {
                    return false;
                }
                number = value;
                has_number = want_number;
                return true;
            }
            case dw_form_data8: {
                uint64_t value = 0;
                if (!cursor.read_uint(8, value)) {
                    return false;
                }
                number = value;
                has_number = want_number;
                return true;
            }
            case dw_form_udata: {
                uint64_t value = 0;
                if (!cursor.read_uleb(value)) {
                    return false;
                }
                number = value;
                has_number = want_number;
                return true;
            }
            case dw_form_sdata: {
                int64_t value = 0;
                if (!cursor.read_sleb(value)) {
                    return false;
                }
                number = static_cast<uint64_t>(value);
                has_number = want_number;
                return true;
            }
            case dw_form_block1: {
                uint8_t length = 0;
                if (!cursor.read_u8(length)) {
                    return false;
                }
                return cursor.skip(length);
            }
            case dw_form_block2: {
                uint16_t length = 0;
                if (!cursor.read_u16(length)) {
                    return false;
                }
                return cursor.skip(length);
            }
            case dw_form_block4: {
                uint32_t length = 0;
                if (!cursor.read_u32(length)) {
                    return false;
                }
                return cursor.skip(length);
            }
            case dw_form_block: {
                uint64_t length = 0;
                if (!cursor.read_uleb(length) || length > cursor.size()) {
                    return false;
                }
                return cursor.skip(static_cast<size_t>(length));
            }
            case dw_form_data16:
                return cursor.skip(16);
            case dw_form_flag: {
                uint8_t value = 0;
                if (!cursor.read_u8(value)) {
                    return false;
                }
                number = value;
                has_number = want_number;
                return true;
            }
            case dw_form_flag_present:
                number = 1;
                has_number = want_number;
                return true;
            case dw_form_strp_sup:
            case dw_form_gnu_strp_alt:
                return cursor.skip(offset_size);
            default:
                return false;
        }
    }

    bool parse_line_table(module_file& module, dwarf_unit& unit, const uint64_t table_offset, dwarf_line_table& table) {
        const auto cached = module.line_tables.find(table_offset);
        if (cached != module.line_tables.end()) {
            table = cached->second;
            return table.valid;
        }
        table = dwarf_line_table{};
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, ".debug_line", data, size) || table_offset >= size) {
            module.line_tables[table_offset] = table;
            return false;
        }
        dwarf_reader cursor(data, size, static_cast<size_t>(table_offset), module.little);
        uint32_t length32 = 0;
        if (!cursor.read_u32(length32)) {
            module.line_tables[table_offset] = table;
            return false;
        }
        uint64_t length = length32;
        uint64_t offset_size = 4;
        size_t length_field_size = 4;
        if (length32 == 0xFFFFFFFFU) {
            if (!cursor.read_uint(8, length)) {
                module.line_tables[table_offset] = table;
                return false;
            }
            offset_size = 8;
            length_field_size = 12;
        } else if (length32 >= 0xFFFFFFF0U) {
            module.line_tables[table_offset] = table;
            return false;
        }
        const uint64_t unit_end = table_offset + length_field_size + length;
        if (unit_end > size || unit_end <= table_offset) {
            module.line_tables[table_offset] = table;
            return false;
        }
        uint16_t version = 0;
        if (!cursor.read_u16(version) || version < 2 || version > 5) {
            module.line_tables[table_offset] = table;
            return false;
        }
        uint8_t address_size = unit.address_size == 0 ? 8 : unit.address_size;
        if (version >= 5) {
            uint8_t line_address_size = 0;
            uint8_t segment_selector_size = 0;
            if (!cursor.read_u8(line_address_size) || !cursor.read_u8(segment_selector_size)) {
                module.line_tables[table_offset] = table;
                return false;
            }
            if (line_address_size != 0) {
                address_size = line_address_size;
            }
            static_cast<void>(segment_selector_size);
        }
        uint64_t header_length = 0;
        if (!cursor.read_uint(offset_size, header_length)) {
            module.line_tables[table_offset] = table;
            return false;
        }
        if (cursor.position() > size || header_length > size - cursor.position()) {
            module.line_tables[table_offset] = table;
            return false;
        }
        const size_t program_start = cursor.position() + static_cast<size_t>(header_length);
        const size_t header_end = program_start;
        uint8_t minimum_instruction_length = 0;
        if (!cursor.read_u8(minimum_instruction_length)) {
            module.line_tables[table_offset] = table;
            return false;
        }
        uint8_t maximum_operations = 1;
        if (version >= 4) {
            if (!cursor.read_u8(maximum_operations) || maximum_operations == 0) {
                module.line_tables[table_offset] = table;
                return false;
            }
        }
        uint8_t default_is_stmt = 0;
        uint8_t line_base = 0;
        uint8_t line_range = 0;
        uint8_t opcode_base = 0;
        if (!cursor.read_u8(default_is_stmt) || !cursor.read_u8(line_base) || !cursor.read_u8(line_range) ||
            !cursor.read_u8(opcode_base) || line_range == 0 || opcode_base == 0 || opcode_base > 32) {
            module.line_tables[table_offset] = table;
            return false;
        }
        vector<uint8_t> standard_lengths;
        if (opcode_base > 1) {
            standard_lengths.resize(static_cast<size_t>(opcode_base - 1));
            for (size_t index = 0; index < standard_lengths.size(); ++index) {
                if (!cursor.read_u8(standard_lengths[index])) {
                    module.line_tables[table_offset] = table;
                    return false;
                }
            }
        }

        vector<string> directories;
        vector<dwarf_line_file> files;
        if (version >= 5) {
            uint8_t directory_format_count = 0;
            if (!cursor.read_u8(directory_format_count) || directory_format_count == 0) {
                module.line_tables[table_offset] = table;
                return false;
            }
            vector<dwarf_line_format> directory_formats;
            for (uint8_t index = 0; index < directory_format_count; ++index) {
                dwarf_line_format format;
                uint64_t content = 0;
                if (!cursor.read_uleb(content) || !cursor.read_uleb(format.form)) {
                    module.line_tables[table_offset] = table;
                    return false;
                }
                format.content = static_cast<uint32_t>(content);
                directory_formats.push_back(format);
            }
            uint64_t directory_count = 0;
            if (!cursor.read_uleb(directory_count) || directory_count > 65535) {
                module.line_tables[table_offset] = table;
                return false;
            }
            directories.reserve(static_cast<size_t>(directory_count));
            for (uint64_t index = 0; index < directory_count; ++index) {
                string path;
                bool has_path = false;
                for (const dwarf_line_format& format: directory_formats) {
                    string text;
                    uint64_t number = 0;
                    bool has_text = false;
                    bool has_number = false;
                    if (!read_line_entry_form(module, cursor, format.form, offset_size, format.content == dw_lnct_path,
                                              format.content == dw_lnct_directory_index, text, number, has_text,
                                              has_number)) {
                        module.line_tables[table_offset] = table;
                        return false;
                    }
                    if (format.content == dw_lnct_path && has_text) {
                        path = move(text);
                        has_path = true;
                    }
                }
                if (!has_path) {
                    module.line_tables[table_offset] = table;
                    return false;
                }
                directories.push_back(move(path));
            }
            uint8_t file_format_count = 0;
            if (!cursor.read_u8(file_format_count) || file_format_count == 0) {
                module.line_tables[table_offset] = table;
                return false;
            }
            vector<dwarf_line_format> file_formats;
            for (uint8_t index = 0; index < file_format_count; ++index) {
                dwarf_line_format format;
                uint64_t content = 0;
                if (!cursor.read_uleb(content) || !cursor.read_uleb(format.form)) {
                    module.line_tables[table_offset] = table;
                    return false;
                }
                format.content = static_cast<uint32_t>(content);
                file_formats.push_back(format);
            }
            uint64_t file_count = 0;
            if (!cursor.read_uleb(file_count) || file_count > 65535) {
                module.line_tables[table_offset] = table;
                return false;
            }
            files.reserve(static_cast<size_t>(file_count));
            for (uint64_t index = 0; index < file_count; ++index) {
                string path;
                uint64_t directory_index = 0;
                bool has_path = false;
                bool has_directory = false;
                for (const dwarf_line_format& format: file_formats) {
                    string text;
                    uint64_t number = 0;
                    bool has_text = false;
                    bool has_number = false;
                    if (!read_line_entry_form(module, cursor, format.form, offset_size, format.content == dw_lnct_path,
                                              format.content == dw_lnct_directory_index, text, number, has_text,
                                              has_number)) {
                        module.line_tables[table_offset] = table;
                        return false;
                    }
                    if (format.content == dw_lnct_path && has_text) {
                        path = move(text);
                        has_path = true;
                    } else if (format.content == dw_lnct_directory_index && has_number) {
                        directory_index = number;
                        has_directory = true;
                    }
                }
                if (!has_path) {
                    module.line_tables[table_offset] = table;
                    return false;
                }
                string resolved;
                if (path_is_absolute(path)) {
                    resolved = move(path);
                } else if (has_directory && directory_index < directories.size()) {
                    resolved = join_path(directories[static_cast<size_t>(directory_index)], path);
                } else if (!unit.comp_dir.empty()) {
                    resolved = join_path(unit.comp_dir, path);
                } else {
                    resolved = move(path);
                }
                dwarf_line_file file;
                file.path = move(resolved);
                files.push_back(move(file));
            }
        } else {
            directories.push_back(unit.comp_dir);
            while (cursor.remaining(1)) {
                string directory;
                if (!cursor.read_string(directory)) {
                    module.line_tables[table_offset] = table;
                    return false;
                }
                if (directory.empty()) {
                    break;
                }
                directories.push_back(move(directory));
                if (directories.size() > 65535) {
                    module.line_tables[table_offset] = table;
                    return false;
                }
            }
            dwarf_line_file placeholder;
            files.push_back(move(placeholder));
            while (cursor.remaining(1)) {
                string name;
                uint64_t directory_index = 0;
                uint64_t modification = 0;
                uint64_t file_length = 0;
                if (!cursor.read_string(name)) {
                    module.line_tables[table_offset] = table;
                    return false;
                }
                if (name.empty()) {
                    break;
                }
                if (!cursor.read_uleb(directory_index) || !cursor.read_uleb(modification) ||
                    !cursor.read_uleb(file_length) || directory_index >= directories.size()) {
                    module.line_tables[table_offset] = table;
                    return false;
                }
                string resolved;
                if (path_is_absolute(name)) {
                    resolved = move(name);
                } else {
                    resolved = join_path(directories[static_cast<size_t>(directory_index)], name);
                }
                dwarf_line_file file;
                file.path = move(resolved);
                files.push_back(move(file));
                if (files.size() > 65535) {
                    module.line_tables[table_offset] = table;
                    return false;
                }
            }
        }
        if (cursor.position() > header_end) {
            module.line_tables[table_offset] = table;
            return false;
        }
        cursor.seek(header_end);

        uint64_t address = 0;
        uint64_t op_index = 0;
        uint64_t file_index = 1;
        int64_t line = 1;
        uint64_t column = 0;
        bool is_stmt = default_is_stmt != 0;
        bool basic_block = false;
        bool prologue_end = false;
        bool epilogue_begin = false;
        uint64_t isa = 0;
        uint32_t discriminator = 0;
        uint32_t order = 0;

        const auto advance_address = [&address, &op_index, minimum_instruction_length,
                                      maximum_operations](const uint64_t operation_advance) {
            if (maximum_operations <= 1) {
                address += static_cast<uint64_t>(minimum_instruction_length) * operation_advance;
                return;
            }
            const uint64_t total = op_index + operation_advance;
            address += static_cast<uint64_t>(minimum_instruction_length) * (total / maximum_operations);
            op_index = total % maximum_operations;
        };
        const auto emit_row = [&]() {
            dwarf_line_row row;
            row.address = address;
            row.file = static_cast<uint32_t>(file_index);
            row.line = line > 0 ? static_cast<uint32_t>(line) : 0;
            row.end_sequence = false;
            row.order = order++;
            table.rows.push_back(move(row));
        };

        while (cursor.remaining(1) && cursor.position() < unit_end) {
            uint8_t opcode = 0;
            if (!cursor.read_u8(opcode)) {
                break;
            }
            if (opcode != 0 && opcode < opcode_base) {
                switch (opcode) {
                    case 1:
                        emit_row();
                        discriminator = 0;
                        basic_block = false;
                        prologue_end = false;
                        epilogue_begin = false;
                        break;
                    case 2: {
                        uint64_t operation = 0;
                        if (!cursor.read_uleb(operation)) {
                            cursor.set_invalid();
                            break;
                        }
                        advance_address(operation);
                        break;
                    }
                    case 3: {
                        int64_t operation = 0;
                        if (!cursor.read_sleb(operation)) {
                            cursor.set_invalid();
                            break;
                        }
                        line += operation;
                        break;
                    }
                    case 4: {
                        uint64_t value = 0;
                        if (!cursor.read_uleb(value)) {
                            cursor.set_invalid();
                            break;
                        }
                        file_index = value;
                        break;
                    }
                    case 5: {
                        uint64_t value = 0;
                        if (!cursor.read_uleb(value)) {
                            cursor.set_invalid();
                            break;
                        }
                        column = value;
                        break;
                    }
                    case 6:
                        is_stmt = !is_stmt;
                        break;
                    case 7:
                        basic_block = true;
                        break;
                    case 8: {
                        const uint64_t operation = (255U - opcode_base) / line_range;
                        advance_address(operation);
                        break;
                    }
                    case 9: {
                        uint16_t operation = 0;
                        if (!cursor.read_u16(operation)) {
                            cursor.set_invalid();
                            break;
                        }
                        address += operation;
                        op_index = 0;
                        break;
                    }
                    case 10:
                        prologue_end = true;
                        break;
                    case 11:
                        epilogue_begin = true;
                        break;
                    case 12: {
                        uint64_t value = 0;
                        if (!cursor.read_uleb(value)) {
                            cursor.set_invalid();
                            break;
                        }
                        isa = value;
                        break;
                    }
                    default: {
                        for (uint8_t operand = 0; operand < standard_lengths[static_cast<size_t>(opcode - 1)];
                             ++operand) {
                            uint64_t value = 0;
                            if (!cursor.read_uleb(value)) {
                                cursor.set_invalid();
                                break;
                            }
                        }
                        break;
                    }
                }
                if (!cursor.good()) {
                    break;
                }
                continue;
            }
            if (opcode == 0) {
                uint64_t extended_length = 0;
                if (!cursor.read_uleb(extended_length) || extended_length == 0 || extended_length > cursor.size()) {
                    break;
                }
                const size_t extended_end = cursor.position() + static_cast<size_t>(extended_length);
                if (extended_end > size) {
                    break;
                }
                uint8_t sub_opcode = 0;
                if (!cursor.read_u8(sub_opcode)) {
                    break;
                }
                if (sub_opcode == 1) {
                    dwarf_line_row row;
                    row.address = address;
                    row.file = static_cast<uint32_t>(file_index);
                    row.line = line > 0 ? static_cast<uint32_t>(line) : 0;
                    row.end_sequence = true;
                    row.order = order++;
                    table.rows.push_back(move(row));
                    address = 0;
                    op_index = 0;
                    file_index = 1;
                    line = 1;
                    column = 0;
                    is_stmt = default_is_stmt != 0;
                    basic_block = false;
                    prologue_end = false;
                    epilogue_begin = false;
                    isa = 0;
                    discriminator = 0;
                } else if (sub_opcode == 2) {
                    uint64_t value = 0;
                    if (!cursor.read_uint(address_size, value)) {
                        break;
                    }
                    address = value;
                    op_index = 0;
                } else if (sub_opcode == 3 && version < 5) {
                    string name;
                    uint64_t directory_index = 0;
                    uint64_t modification = 0;
                    uint64_t file_length = 0;
                    if (!cursor.read_string(name) || !cursor.read_uleb(directory_index) ||
                        !cursor.read_uleb(modification) || !cursor.read_uleb(file_length)) {
                        break;
                    }
                    if (directory_index < directories.size()) {
                        dwarf_line_file file;
                        file.path = path_is_absolute(name)
                                            ? name
                                            : join_path(directories[static_cast<size_t>(directory_index)], name);
                        files.push_back(move(file));
                    }
                } else if (sub_opcode == 4) {
                    uint64_t value = 0;
                    if (!cursor.read_uleb(value)) {
                        break;
                    }
                    discriminator = static_cast<uint32_t>(value);
                }
                if (extended_end < cursor.position()) {
                    break;
                }
                cursor.seek(extended_end);
                continue;
            }
            const auto adjusted = static_cast<uint8_t>(opcode - opcode_base);
            line += static_cast<int64_t>(adjusted % line_range) + static_cast<int8_t>(line_base);
            advance_address(adjusted / line_range);
            emit_row();
            basic_block = false;
            prologue_end = false;
            epilogue_begin = false;
            discriminator = 0;
        }

        table.files = move(files);
        table.valid = !table.rows.empty() || !table.files.empty();
        module.line_tables[table_offset] = table;
        return table.valid;
    }

    bool lookup_line(const dwarf_line_table& table, const uint64_t address, string& file, uint64_t& line) {
        if (!table.valid) {
            return false;
        }
        int64_t best = -1;
        for (size_t index = 0; index < table.rows.size(); ++index) {
            const dwarf_line_row& row = table.rows[index];
            if (row.address > address) {
                continue;
            }
            if (best < 0 || row.address > table.rows[static_cast<size_t>(best)].address ||
                (row.address == table.rows[static_cast<size_t>(best)].address &&
                 row.order > table.rows[static_cast<size_t>(best)].order)) {
                best = static_cast<int64_t>(index);
            }
        }
        if (best < 0) {
            return false;
        }
        const dwarf_line_row& row = table.rows[static_cast<size_t>(best)];
        if (row.end_sequence || row.line == 0 || row.file >= table.files.size()) {
            return false;
        }
        file = table.files[row.file].path;
        line = row.line;
        return !file.empty();
    }

    bool form_is_address(const uint64_t form) {
        switch (form) {
            case dw_form_addr:
            case dw_form_addrx:
            case dw_form_gnu_addr_index:
            case dw_form_addrx1:
            case dw_form_addrx2:
            case dw_form_addrx3:
            case dw_form_addrx4:
                return true;
            default:
                return false;
        }
    }

    bool rnglists_contains(module_file& module, dwarf_unit& unit, const uint64_t form, const uint64_t value,
                           const uint64_t target) {
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, ".debug_rnglists", data, size)) {
            return false;
        }
        uint64_t offset = value;
        if (form == dw_form_rnglistx) {
            const uint64_t base = unit.has_rnglists_base ? unit.rnglists_base : 0;
            if (base > size || unit.offset_size > size - base) {
                return false;
            }
            const uint64_t index = value;
            if (index > (size - base) / (unit.offset_size == 0 ? 1 : unit.offset_size) + 1) {
                return false;
            }
            const uint64_t entry_position = base + index * unit.offset_size;
            if (entry_position > size || unit.offset_size > size - entry_position) {
                return false;
            }
            const uint64_t list_offset =
                    read_uint_at(data, size, static_cast<size_t>(entry_position), unit.offset_size, module.little);
            offset = base + list_offset;
        }
        if (offset >= size) {
            return false;
        }
        dwarf_reader cursor(data, size, static_cast<size_t>(offset), module.little);
        uint64_t base = unit.has_low_pc ? unit.low_pc : 0;
        uint32_t entries = 0;
        while (cursor.remaining(1) && entries++ < 4096) {
            uint8_t code = 0;
            if (!cursor.read_u8(code)) {
                break;
            }
            uint64_t begin = 0;
            uint64_t end = 0;
            switch (code) {
                case dw_lle_end_of_list:
                    return false;
                case dw_lle_base_addressx: {
                    uint64_t index = 0;
                    if (!cursor.read_uleb(index) || !resolve_addrx(module, unit, index, base)) {
                        return false;
                    }
                    break;
                }
                case dw_lle_startx_endx: {
                    uint64_t first = 0;
                    uint64_t second = 0;
                    if (!cursor.read_uleb(first) || !cursor.read_uleb(second) ||
                        !resolve_addrx(module, unit, first, begin) || !resolve_addrx(module, unit, second, end)) {
                        return false;
                    }
                    if (target >= begin && target < end) {
                        return true;
                    }
                    break;
                }
                case dw_lle_startx_length: {
                    uint64_t index = 0;
                    uint64_t length = 0;
                    if (!cursor.read_uleb(index) || !cursor.read_uleb(length) ||
                        !resolve_addrx(module, unit, index, begin)) {
                        return false;
                    }
                    end = begin + length;
                    if (target >= begin && target < end) {
                        return true;
                    }
                    break;
                }
                case dw_lle_offset_pair: {
                    uint64_t first = 0;
                    uint64_t second = 0;
                    if (!cursor.read_uleb(first) || !cursor.read_uleb(second)) {
                        return false;
                    }
                    begin = base + first;
                    end = base + second;
                    if (target >= begin && target < end) {
                        return true;
                    }
                    break;
                }
                case dw_lle_base_address:
                    if (!cursor.read_uint(unit.address_size, base)) {
                        return false;
                    }
                    break;
                case dw_lle_start_end:
                    if (!cursor.read_uint(unit.address_size, begin) || !cursor.read_uint(unit.address_size, end)) {
                        return false;
                    }
                    if (target >= begin && target < end) {
                        return true;
                    }
                    break;
                case dw_lle_start_length: {
                    uint64_t length = 0;
                    if (!cursor.read_uint(unit.address_size, begin) || !cursor.read_uleb(length)) {
                        return false;
                    }
                    end = begin + length;
                    if (target >= begin && target < end) {
                        return true;
                    }
                    break;
                }
                default:
                    return false;
            }
            if (!cursor.good()) {
                return false;
            }
        }
        return false;
    }

    bool ranges_contains(module_file& module, dwarf_unit& unit, const uint64_t form, const uint64_t value,
                         const uint64_t target) {
        if (unit.version >= 5 && find_section(module, ".debug_rnglists") != nullptr) {
            return rnglists_contains(module, unit, form, value, target);
        }
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, ".debug_ranges", data, size) || value >= size) {
            return false;
        }
        dwarf_reader cursor(data, size, static_cast<size_t>(value), module.little);
        uint64_t base = unit.has_low_pc ? unit.low_pc : 0;
        const uint64_t maximum = unit.address_size >= 8 ? (~static_cast<uint64_t>(0))
                                                        : ((static_cast<uint64_t>(1) << (unit.address_size * 8U)) - 1U);
        uint32_t entries = 0;
        while (cursor.remaining(static_cast<size_t>(unit.address_size) * 2UL) && entries++ < 4096) {
            uint64_t begin = 0;
            uint64_t end = 0;
            if (!cursor.read_uint(unit.address_size, begin) || !cursor.read_uint(unit.address_size, end)) {
                return false;
            }
            if (begin == maximum) {
                if (end == maximum) {
                    return false;
                }
                base = end;
                continue;
            }
            if (target >= base + begin && target < base + end) {
                return true;
            }
        }
        return false;
    }

    bool die_contains(module_file& module, dwarf_unit& unit, const dwarf_die& die, const uint64_t target) {
        if (die.has_ranges) {
            return ranges_contains(module, unit, die.ranges_form, die.ranges, target);
        }
        if (!die.has_low_pc) {
            return false;
        }
        const uint64_t low = die.low_pc;
        if (!die.has_high_pc) {
            return false;
        }
        const uint64_t high = form_is_address(die.high_pc_form) ? die.high_pc : low + die.high_pc;
        return target >= low && target < high;
    }

    bool unit_contains(module_file& module, dwarf_unit& unit, const uint64_t target) {
        if (unit.has_ranges) {
            return ranges_contains(module, unit, unit.ranges_form, unit.ranges, target);
        }
        if (unit.has_low_pc && unit.has_high_pc) {
            const uint64_t high = form_is_address(unit.high_pc_form) ? unit.high_pc : unit.low_pc + unit.high_pc;
            return target >= unit.low_pc && target < high;
        }
        return true;
    }

    bool die_name(module_file& module, dwarf_unit& unit, const dwarf_abbrev_table& table, const uint64_t offset,
                  string& name, const int depth = 0) {
        if (depth > 8) {
            return false;
        }
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, ".debug_info", data, size) || offset >= size) {
            return false;
        }
        dwarf_reader cursor(data, size, static_cast<size_t>(offset), module.little);
        dwarf_die die;
        if (!parse_die(module, unit, table, cursor, die)) {
            return false;
        }
        if (die.has_linkage && !die.linkage.empty()) {
            name = die.linkage;
            return true;
        }
        if (die.has_name && !die.name.empty()) {
            name = die.name;
            return true;
        }
        if (die.has_specification && die_name(module, unit, table, die.specification, name, depth + 1)) {
            return true;
        }
        if (die.has_abstract_origin && die_name(module, unit, table, die.abstract_origin, name, depth + 1)) {
            return true;
        }
        return false;
    }

    struct symbol_scan {
        bool has_name{false};
        bool has_location{false};
        string name;
        string file;
        uint64_t line{0};
    };

    void scan_unit(module_file& module, dwarf_unit& unit, const uint64_t target, symbol_scan& scan) {
        if (!unit_contains(module, unit, target)) {
            return;
        }
        if (unit.has_stmt_list) {
            dwarf_line_table line_table;
            if (parse_line_table(module, unit, unit.stmt_list, line_table)) {
                string file;
                uint64_t line = 0;
                if (lookup_line(line_table, target, file, line)) {
                    scan.file = move(file);
                    scan.line = line;
                    scan.has_location = true;
                }
            }
        }
        dwarf_abbrev_table table;
        if (!get_abbrev_table(module, unit.abbrev_offset, table)) {
            return;
        }
        const uint8_t* data = nullptr;
        size_t size = 0;
        if (!section_view(module, ".debug_info", data, size) || unit.die_offset >= size) {
            return;
        }
        dwarf_reader cursor(data, size, static_cast<size_t>(unit.die_offset), module.little);
        dwarf_die root;
        if (!parse_die(module, unit, table, cursor, root)) {
            return;
        }
        int depth = root.children ? 1 : 0;
        int best_depth = -1;
        string best_name;
        while (depth > 0 && cursor.remaining(1)) {
            const size_t before = cursor.position();
            uint64_t code = 0;
            if (!cursor.read_uleb(code)) {
                break;
            }
            if (code == 0) {
                --depth;
                continue;
            }
            const auto found = table.index.find(code);
            if (found == table.index.end() || found->second >= table.entries.size()) {
                break;
            }
            dwarf_die die;
            if (!parse_die_body(module, unit, table, code, cursor, die)) {
                break;
            }
            if (die.tag == dw_tag_subprogram || die.tag == dw_tag_inlined_subroutine) {
                string name = die.has_linkage ? die.linkage : (die.has_name ? die.name : string{});
                if (name.empty() && die.has_abstract_origin) {
                    die_name(module, unit, table, die.abstract_origin, name);
                }
                const bool contains = die_contains(module, unit, die, target);
                if (contains && !name.empty() && depth > best_depth) {
                    best_depth = depth;
                    best_name = move(name);
                }
            }
            if (die.children) {
                ++depth;
            }
            if (cursor.position() <= before) {
                break;
            }
        }
        if (!best_name.empty()) {
            scan.name = move(best_name);
            scan.has_name = true;
        }
    }

#    if defined(NEFORCE_PLATFORM_MACOS)

    constexpr uint32_t mach_lc_segment = 0x1;
    constexpr uint32_t mach_lc_symtab = 0x2;
    constexpr uint32_t mach_lc_segment_64 = 0x19;
    constexpr uint32_t mach_lc_uuid = 0x1b;

    string mach_section_name(const uint8_t* data, const size_t offset) {
        string name;
        for (size_t index = 0; index < 16; ++index) {
            const uint8_t byte = data[offset + index];
            if (byte == 0) {
                break;
            }
            name.push_back(static_cast<char>(byte));
        }
        return name;
    }

    string normalize_macho_debug_section(const string& name) {
        if (name.size() < 8 || name.compare(0, 8, "__debug_") != 0) {
            return {};
        }
        string normalized(".");
        normalized.append(name.data() + 2, name.size() - 2);
        if (normalized == ".debug_str_offs") {
            normalized = ".debug_str_offsets";
        }
        return normalized;
    }

    bool load_macho_module(const string& module_path, module_file& module) {
        if (!read_module_file(module_path, module.data)) {
            return false;
        }
        const uint8_t* data = module.data.data();
        size_t size = module.data.size();
        uint32_t magic = static_cast<uint32_t>(read_uint_at(data, size, 0, 4, true));
        const uint32_t fat_magic = static_cast<uint32_t>(read_uint_at(data, size, 0, 4, false));
        if (fat_magic == 0xCAFEBABEU) {
            const uint32_t architecture_count = static_cast<uint32_t>(read_uint_at(data, size, 4, 4, false));
            if (architecture_count == 0 || architecture_count > 32 || 8 + architecture_count * 20 > size) {
                return false;
            }
            uint32_t host_cpu = 0;
#        if defined(__x86_64__)
            host_cpu = 0x01000007U;
#        elif defined(__aarch64__) || defined(__arm64__)
            host_cpu = 0x0100000CU;
#        endif
            uint64_t slice_offset = 0;
            uint64_t slice_size = 0;
            bool found_slice = false;
            for (uint32_t index = 0; index < architecture_count; ++index) {
                const size_t base = 8 + index * 20;
                const uint32_t cpu = static_cast<uint32_t>(read_uint_at(data, size, base, 4, false));
                const uint64_t offset = read_uint_at(data, size, base + 8, 4, false);
                const uint64_t part_size = read_uint_at(data, size, base + 12, 4, false);
                if (index == 0) {
                    slice_offset = offset;
                    slice_size = part_size;
                }
                if (host_cpu != 0 && cpu == host_cpu) {
                    slice_offset = offset;
                    slice_size = part_size;
                    found_slice = true;
                    break;
                }
            }
            static_cast<void>(found_slice);
            if (slice_size == 0 || slice_offset > size || slice_size > size - slice_offset) {
                return false;
            }
            vector<uint8_t> slice;
            slice.resize(static_cast<size_t>(slice_size));
            for (size_t index = 0; index < slice.size(); ++index) {
                slice[index] = data[static_cast<size_t>(slice_offset) + index];
            }
            module.data = move(slice);
            data = module.data.data();
            size = module.data.size();
            magic = static_cast<uint32_t>(read_uint_at(data, size, 0, 4, true));
        }
        bool is_64 = false;
        if (magic == 0xFEEDFACFU) {
            is_64 = true;
        } else if (magic == 0xFEEDFACEU) {
            is_64 = false;
        } else {
            return false;
        }
        module.is_64 = is_64;
        module.little = true;
        const size_t header_size = is_64 ? 32 : 28;
        if (header_size > size) {
            return false;
        }
        const uint32_t command_count = static_cast<uint32_t>(read_uint_at(data, size, 16, 4, true));
        const uint32_t command_bytes = static_cast<uint32_t>(read_uint_at(data, size, 20, 4, true));
        if (header_size + command_bytes > size || command_count > 65535) {
            return false;
        }
        uint32_t symbol_offset = 0;
        uint32_t symbol_count = 0;
        uint32_t string_offset = 0;
        uint32_t string_size = 0;
        bool has_symbols = false;
        size_t position = header_size;
        for (uint32_t command_index = 0; command_index < command_count; ++command_index) {
            if (position + 8 > header_size + command_bytes) {
                return false;
            }
            const uint32_t command = static_cast<uint32_t>(read_uint_at(data, size, position, 4, true));
            const uint32_t command_size = static_cast<uint32_t>(read_uint_at(data, size, position + 4, 4, true));
            if (command_size < 8 || command_size > header_size + command_bytes - position) {
                return false;
            }
            if (command == mach_lc_uuid) {
                if (command_size >= 24) {
                    for (size_t uuid_index = 0; uuid_index < 16; ++uuid_index) {
                        module.uuid[uuid_index] = data[position + 8 + uuid_index];
                    }
                    module.has_uuid = true;
                }
            } else if (command == mach_lc_segment_64) {
                if (command_size < 72) {
                    return false;
                }
                const uint64_t vmaddr = read_uint_at(data, size, position + 24, 8, true);
                const uint64_t fileoff = read_uint_at(data, size, position + 40, 8, true);
                const uint64_t filesize = read_uint_at(data, size, position + 48, 8, true);
                const uint32_t section_count = static_cast<uint32_t>(read_uint_at(data, size, position + 64, 4, true));
                const string segment_name = mach_section_name(data, position + 8);
                static_cast<void>(fileoff);
                static_cast<void>(filesize);
                if (segment_name == "__TEXT" && module.image_vmaddr == 0) {
                    module.image_vmaddr = vmaddr;
                }
                if (section_count > 65535 || 72 + static_cast<uint64_t>(section_count) * 80 > command_size) {
                    return false;
                }
                for (uint32_t index = 0; index < section_count; ++index) {
                    const size_t section_base = position + 72 + static_cast<size_t>(index) * 80;
                    const string section_name = mach_section_name(data, section_base);
                    const string normalized = normalize_macho_debug_section(section_name);
                    if (normalized.empty()) {
                        continue;
                    }
                    elf_section section;
                    section.name = normalized;
                    section.address = read_uint_at(data, size, section_base + 32, 8, true);
                    section.size = read_uint_at(data, size, section_base + 40, 8, true);
                    section.offset = read_uint_at(data, size, section_base + 48, 4, true);
                    section.entry_size = 0;
                    section.type = 0;
                    section.link = 0;
                    if (section.offset > size || section.size > size - section.offset) {
                        continue;
                    }
                    module.sections.push_back(move(section));
                    const uint32_t section_index = static_cast<uint32_t>(module.sections.size() - 1);
                    module.section_names[module.sections.back().name] = section_index;
                }
            } else if (command == mach_lc_segment) {
                if (command_size < 56) {
                    return false;
                }
                const uint32_t vmaddr = static_cast<uint32_t>(read_uint_at(data, size, position + 24, 4, true));
                const uint32_t section_count = static_cast<uint32_t>(read_uint_at(data, size, position + 48, 4, true));
                const string segment_name = mach_section_name(data, position + 8);
                if (segment_name == "__TEXT" && module.image_vmaddr == 0) {
                    module.image_vmaddr = vmaddr;
                }
                if (section_count > 65535 || 56 + static_cast<uint64_t>(section_count) * 68 > command_size) {
                    return false;
                }
                for (uint32_t index = 0; index < section_count; ++index) {
                    const size_t section_base = position + 56 + static_cast<size_t>(index) * 68;
                    const string section_name = mach_section_name(data, section_base);
                    const string normalized = normalize_macho_debug_section(section_name);
                    if (normalized.empty()) {
                        continue;
                    }
                    elf_section section;
                    section.name = normalized;
                    section.address = read_uint_at(data, size, section_base + 32, 4, true);
                    section.size = read_uint_at(data, size, section_base + 36, 4, true);
                    section.offset = read_uint_at(data, size, section_base + 40, 4, true);
                    section.entry_size = 0;
                    section.type = 0;
                    section.link = 0;
                    if (section.offset > size || section.size > size - section.offset) {
                        continue;
                    }
                    module.sections.push_back(move(section));
                    const uint32_t section_index = static_cast<uint32_t>(module.sections.size() - 1);
                    module.section_names[module.sections.back().name] = section_index;
                }
            } else if (command == mach_lc_symtab) {
                if (command_size < 24) {
                    return false;
                }
                symbol_offset = static_cast<uint32_t>(read_uint_at(data, size, position + 8, 4, true));
                symbol_count = static_cast<uint32_t>(read_uint_at(data, size, position + 12, 4, true));
                string_offset = static_cast<uint32_t>(read_uint_at(data, size, position + 16, 4, true));
                string_size = static_cast<uint32_t>(read_uint_at(data, size, position + 20, 4, true));
                has_symbols = true;
            }
            position += command_size;
        }
        if (has_symbols && symbol_count != 0) {
            const size_t entry_size = is_64 ? 16 : 12;
            if (symbol_offset > size || static_cast<uint64_t>(symbol_count) * entry_size > size - symbol_offset) {
                return false;
            }
            if (string_offset > size || string_size > size - string_offset) {
                return false;
            }
            const uint8_t* strings = data + string_offset;
            const size_t strings_size = string_size;
            if (symbol_count > 2000000) {
                return false;
            }
            for (uint32_t index = 0; index < symbol_count; ++index) {
                const size_t base = symbol_offset + static_cast<size_t>(index) * entry_size;
                const uint8_t type = data[base + 4];
                if ((type & 0xE0U) != 0 || (type & 0x0EU) != 0x0EU) {
                    continue;
                }
                const uint64_t value = read_uint_at(data, size, base + (is_64 ? 8 : 8), is_64 ? 8 : 4, true);
                if (value == 0) {
                    continue;
                }
                string name;
                const uint64_t name_offset = read_uint_at(data, size, base, 4, true);
                if (!read_cstring_at(strings, strings_size, name_offset, name) || name.empty()) {
                    continue;
                }
                elf_symbol symbol;
                symbol.value = value;
                symbol.size = 0;
                symbol.name = move(name);
                module.symbols.push_back(move(symbol));
            }
            neforce::sort(module.symbols.begin(), module.symbols.end(),
                          [](const elf_symbol& left, const elf_symbol& right) { return left.value < right.value; });
        }
        module.symbols_loaded = true;
        module.valid = true;
        return true;
    }

    flat_unordered_map<string, module_file>& debug_module_cache() {
        static flat_unordered_map<string, module_file> cache;
        return cache;
    }

    module_file* cached_debug_module(const string& path) {
        auto& cache = debug_module_cache();
        auto found = cache.find(path);
        if (found == cache.end()) {
            module_file loaded;
            if (!load_macho_module(path, loaded) || !loaded.valid) {
                cache[path] = move(loaded);
                return nullptr;
            }
            cache[path] = move(loaded);
            found = cache.find(path);
        }
        if (found == cache.end() || !found->second.valid) {
            return nullptr;
        }
        return &found->second;
    }

    bool same_uuid(const module_file& left, const module_file& right) {
        if (!left.has_uuid || !right.has_uuid) {
            return true;
        }
        for (size_t index = 0; index < 16; ++index) {
            if (left.uuid[index] != right.uuid[index]) {
                return false;
            }
        }
        return true;
    }

    module_file* companion_debug_module(const string& module_path, const module_file& module) {
        const path module_file_path{module_path};
        const auto file_name_view = module_file_path.filename();
        const string file_name(file_name_view.data(), file_name_view.size());
        if (file_name.empty()) {
            return nullptr;
        }
        vector<path> candidates;
        const path bundle = module_file_path.parent_path() / path{file_name + ".dSYM"};
        candidates.push_back(bundle / path{"Contents"} / path{"Resources"} / path{"DWARF"} / path{file_name});
        path directory = module_file_path.parent_path();
        while (!directory.empty()) {
            const auto name_view = directory.filename();
            const string name(name_view.data(), name_view.size());
            const bool is_app = name.size() >= 4 && name.rfind(".app") == name.size() - 4;
            const bool is_framework = name.size() >= 10 && name.rfind(".framework") == name.size() - 10;
            if (is_app || is_framework) {
                const path framework_bundle = directory.parent_path() / path{name + ".dSYM"};
                candidates.push_back(framework_bundle / path{"Contents"} / path{"Resources"} / path{"DWARF"} /
                                     path{file_name});
                break;
            }
            const path parent = directory.parent_path();
            if (parent.str() == directory.str()) {
                break;
            }
            directory = parent;
        }
        for (const path& candidate: candidates) {
            if (!candidate.exists()) {
                continue;
            }
            module_file* const debug = cached_debug_module(candidate.str());
            if (debug != nullptr && find_section(*debug, ".debug_info") != nullptr && same_uuid(module, *debug)) {
                return debug;
            }
        }
        return nullptr;
    }
#    endif

    bool load_binary_module(const string& module_path, module_file& module) {
#    if defined(NEFORCE_PLATFORM_MACOS)
        if (load_macho_module(module_path, module)) {
            return true;
        }
        return load_elf_module(module_path, module);
#    else
        return load_elf_module(module_path, module);
#    endif
    }
} // namespace


bool resolve_stacktrace_symbol(const string& module_path, const uint64_t runtime_address, const uint64_t image_base,
                               stacktrace_symbol& symbol, const bool resolve_source) {
    symbol = stacktrace_symbol{};
    lock<mutex> guard(module_mutex());
    auto& cache = module_cache();
    auto found = cache.find(module_path);
    if (found == cache.end()) {
        module_file loaded;
        if (!load_binary_module(module_path, loaded) || !loaded.valid) {
            cache[module_path] = move(loaded);
            return false;
        }
        cache[module_path] = move(loaded);
        found = cache.find(module_path);
    }
    if (found == cache.end() || !found->second.valid) {
        return false;
    }
    module_file& module = found->second;
    uint64_t lookup_address = runtime_address;
#    if defined(NEFORCE_PLATFORM_MACOS)
    if (image_base != 0 && runtime_address >= image_base) {
        lookup_address = runtime_address - image_base + module.image_vmaddr;
    }
#    else
    if (module.elf_type == 3 && image_base != 0 && runtime_address >= image_base) {
        lookup_address = runtime_address - image_base;
    }
#    endif

    if (!resolve_source) {
        string name;
        if (!lookup_nearest_symbol(module, lookup_address, name)) {
            return false;
        }
        symbol.name = move(name);
        symbol.has_name = true;
        return true;
    }

    module_file* debug_module = &module;
#    if defined(NEFORCE_PLATFORM_MACOS)
    if (find_section(module, ".debug_info") == nullptr) {
        module_file* const candidate = companion_debug_module(module_path, module);
        if (candidate != nullptr) {
            debug_module = candidate;
        }
    }
#    endif

    bool has_name = false;
    bool has_location = false;
    if (load_dwarf_units(*debug_module)) {
        for (dwarf_unit& unit: debug_module->units) {
            if (!unit.valid || !ensure_unit_root(*debug_module, unit)) {
                continue;
            }
            symbol_scan scan;
            scan_unit(*debug_module, unit, lookup_address, scan);
            if (scan.has_name && !has_name) {
                symbol.name = move(scan.name);
                has_name = true;
            }
            if (scan.has_location && !has_location) {
                symbol.file = move(scan.file);
                symbol.line = scan.line;
                has_location = true;
            }
            if (has_name && has_location) {
                break;
            }
        }
    }
    if (!has_name) {
        string name;
        if (lookup_nearest_symbol(module, lookup_address, name)) {
            symbol.name = move(name);
            has_name = true;
        }
    }
    symbol.has_name = has_name;
    symbol.has_location = has_location;
    return has_name || has_location;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#else
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

bool resolve_stacktrace_symbol(const string& module_path, const uint64_t runtime_address, const uint64_t image_base,
                               stacktrace_symbol& symbol, const bool resolve_source) {
    static_cast<void>(module_path);
    static_cast<void>(runtime_address);
    static_cast<void>(image_base);
    static_cast<void>(resolve_source);
    symbol = stacktrace_symbol{};
    return false;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif
