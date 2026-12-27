#include "../../../../src/core/system/stacktrace_dwarf.hpp"
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/stacktrace.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    stacktrace capture_stack_from_helper() {
        stacktrace result = stacktrace::current(0, 8);
        volatile bool keep_frame = false; // block optimize
        static_cast<void>(keep_frame);
        return result;
    }

    void put_u16(byte_vector& data, const size_t offset, const uint64_t value, const bool little) {
        if (little) {
            data[offset] = static_cast<byte_t>(value & 0xFF);
            data[offset + 1] = static_cast<byte_t>((value >> 8) & 0xFF);
        } else {
            data[offset] = static_cast<byte_t>((value >> 8) & 0xFF);
            data[offset + 1] = static_cast<byte_t>(value & 0xFF);
        }
    }

    void put_u32(byte_vector& data, const size_t offset, const uint64_t value, const bool little) {
        for (size_t index = 0; index < 4; ++index) {
            const size_t shift = (little ? index : 3 - index) * 8;
            data[offset + index] = static_cast<byte_t>((value >> shift) & 0xFF);
        }
    }

    void put_u64(byte_vector& data, const size_t offset, const uint64_t value, const bool little) {
        for (size_t index = 0; index < 8; ++index) {
            const size_t shift = (little ? index : 7 - index) * 8;
            data[offset + index] = static_cast<byte_t>((value >> shift) & 0xFF);
        }
    }

    byte_vector elf64_module(const bool little, const uint16_t elf_type, const bool with_symbols,
                             const byte_vector& debug_info) {
        const string names("\0.shstrtab\0.strtab\0.symtab\0.debug_info\0", 39);
        const string strtab("\0func\0other\0data\0", 17);
        byte_vector symbols(144, 0);
        if (with_symbols) {
            const uint64_t base = elf_type == 3 ? 0x1000 : 0x401000;
            put_u32(symbols, 24, 1, little);
            symbols[24 + 4] = 0x12;
            put_u16(symbols, 24 + 6, 1, little);
            put_u64(symbols, 24 + 8, base, little);
            put_u64(symbols, 24 + 16, 0x40, little);
            put_u32(symbols, 48, 6, little);
            symbols[48 + 4] = 0x12;
            put_u16(symbols, 48 + 6, 1, little);
            put_u64(symbols, 48 + 8, base + 0x100, little);
            put_u32(symbols, 72, 12, little);
            symbols[72 + 4] = 0x01;
            put_u16(symbols, 72 + 6, 1, little);
            put_u64(symbols, 72 + 8, base + 0x200, little);
            symbols[96 + 4] = 0x12;
            put_u16(symbols, 96 + 6, 1, little);
            put_u64(symbols, 96 + 8, base + 0x300, little);
            put_u32(symbols, 120, 1, little);
            symbols[120 + 4] = 0x12;
            put_u16(symbols, 120 + 6, 1, little);
            put_u64(symbols, 120 + 8, 0, little);
        }
        const size_t names_offset = 64;
        const size_t strtab_offset = names_offset + names.size();
        const size_t symbols_offset = strtab_offset + strtab.size();
        const size_t debug_offset = symbols_offset + symbols.size();
        const size_t shoff = debug_offset + debug_info.size();
        byte_vector data(shoff + 5 * 64, 0);
        data[0] = 0x7F;
        data[1] = 'E';
        data[2] = 'L';
        data[3] = 'F';
        data[4] = 2;
        data[5] = little ? 1 : 2;
        data[6] = 1;
        put_u16(data, 16, elf_type, little);
        put_u16(data, 18, 0x3E, little);
        put_u32(data, 20, 1, little);
        put_u64(data, 40, shoff, little);
        put_u16(data, 52, 64, little);
        put_u16(data, 58, 64, little);
        put_u16(data, 60, 5, little);
        put_u16(data, 62, 1, little);
        for (size_t index = 0; index < names.size(); ++index) {
            data[names_offset + index] = static_cast<byte_t>(names[index]);
        }
        for (size_t index = 0; index < strtab.size(); ++index) {
            data[strtab_offset + index] = static_cast<byte_t>(strtab[index]);
        }
        for (size_t index = 0; index < symbols.size(); ++index) {
            data[symbols_offset + index] = symbols[index];
        }
        for (size_t index = 0; index < debug_info.size(); ++index) {
            data[debug_offset + index] = debug_info[index];
        }
        const auto put_shdr = [&](const size_t index, const uint32_t name, const uint32_t type, const uint64_t offset,
                                  const uint64_t size, const uint32_t link, const uint64_t entsize) {
            const size_t base = shoff + index * 64;
            put_u32(data, base + 0, name, little);
            put_u32(data, base + 4, type, little);
            put_u64(data, base + 24, offset, little);
            put_u64(data, base + 32, size, little);
            put_u32(data, base + 40, link, little);
            put_u64(data, base + 56, entsize, little);
        };
        put_shdr(1, 1, 3, names_offset, names.size(), 0, 0);
        put_shdr(2, 11, 3, strtab_offset, strtab.size(), 0, 0);
        put_shdr(3, 19, 2, symbols_offset, symbols.size(), 2, 24);
        put_shdr(4, 27, 1, debug_offset, debug_info.size(), 0, 0);
        return data;
    }

    byte_vector elf32_module() {
        const string names("\0.shstrtab\0.strtab\0.symtab\0.debug_info\0", 39);
        const string strtab("\0func\0", 7);
        byte_vector symbols(32, 0);
        put_u32(symbols, 16, 1, true);
        put_u32(symbols, 16 + 4, 0x401000, true);
        put_u32(symbols, 16 + 8, 0x20, true);
        symbols[16 + 12] = 0x12;
        const size_t names_offset = 52;
        const size_t strtab_offset = names_offset + names.size();
        const size_t symbols_offset = strtab_offset + strtab.size();
        const size_t shoff = symbols_offset + symbols.size();
        byte_vector data(shoff + 5 * 40, 0);
        data[0] = 0x7F;
        data[1] = 'E';
        data[2] = 'L';
        data[3] = 'F';
        data[4] = 1;
        data[5] = 1;
        data[6] = 1;
        put_u16(data, 16, 2, true);
        put_u16(data, 18, 3, true);
        put_u32(data, 20, 1, true);
        put_u32(data, 32, shoff, true);
        put_u16(data, 40, 52, true);
        put_u16(data, 46, 40, true);
        put_u16(data, 48, 5, true);
        put_u16(data, 50, 1, true);
        for (size_t index = 0; index < names.size(); ++index) {
            data[names_offset + index] = static_cast<byte_t>(names[index]);
        }
        for (size_t index = 0; index < strtab.size(); ++index) {
            data[strtab_offset + index] = static_cast<byte_t>(strtab[index]);
        }
        for (size_t index = 0; index < symbols.size(); ++index) {
            data[symbols_offset + index] = symbols[index];
        }
        const auto put_shdr = [&](const size_t index, const uint32_t name, const uint32_t type, const uint64_t offset,
                                  const uint64_t size, const uint32_t link, const uint32_t entsize) {
            const size_t base = shoff + index * 40;
            put_u32(data, base + 0, name, true);
            put_u32(data, base + 4, type, true);
            put_u32(data, base + 16, offset, true);
            put_u32(data, base + 20, size, true);
            put_u32(data, base + 24, link, true);
            put_u32(data, base + 36, entsize, true);
        };
        put_shdr(1, 1, 3, names_offset, names.size(), 0, 0);
        put_shdr(2, 11, 3, strtab_offset, strtab.size(), 0, 0);
        put_shdr(3, 19, 2, symbols_offset, symbols.size(), 2, 0);
        put_shdr(4, 27, 1, 0, 0, 0, 0);
        return data;
    }

    string temporary_module_name(const char* suffix) { return string("test_stacktrace_dwarf_") + suffix; }

    path write_module(const string& name, const byte_vector& bytes) {
        const path target = path::current_path() / path(name);
        filesystem::remove(target);
        const string content(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        if (!filesystem::create_and_write(target, content)) {
            return path{};
        }
        return target;
    }
} // namespace

namespace {
    constexpr uint64_t test_tag_compile_unit = 0x11;
    constexpr uint64_t test_tag_partial_unit = 0x3c;
    constexpr uint64_t test_tag_subprogram = 0x2e;
    constexpr uint64_t test_tag_inlined_subroutine = 0x1d;

    constexpr uint64_t test_at_name = 0x03;
    constexpr uint64_t test_at_stmt_list = 0x10;
    constexpr uint64_t test_at_low_pc = 0x11;
    constexpr uint64_t test_at_high_pc = 0x12;
    constexpr uint64_t test_at_comp_dir = 0x1b;
    constexpr uint64_t test_at_producer = 0x25;
    constexpr uint64_t test_at_abstract_origin = 0x31;
    constexpr uint64_t test_at_specification = 0x47;
    constexpr uint64_t test_at_ranges = 0x55;
    constexpr uint64_t test_at_linkage_name = 0x6e;
    constexpr uint64_t test_at_str_offsets_base = 0x72;
    constexpr uint64_t test_at_addr_base = 0x73;
    constexpr uint64_t test_at_rnglists_base = 0x74;
    constexpr uint64_t test_at_mips_linkage_name = 0x2007;
    constexpr uint64_t test_at_gnu_ranges_base = 0x2132;
    constexpr uint64_t test_at_gnu_addr_base = 0x2133;

    constexpr uint64_t test_form_addr = 0x01;
    constexpr uint64_t test_form_block2 = 0x03;
    constexpr uint64_t test_form_block4 = 0x04;
    constexpr uint64_t test_form_data2 = 0x05;
    constexpr uint64_t test_form_data4 = 0x06;
    constexpr uint64_t test_form_data8 = 0x07;
    constexpr uint64_t test_form_string = 0x08;
    constexpr uint64_t test_form_block = 0x09;
    constexpr uint64_t test_form_block1 = 0x0a;
    constexpr uint64_t test_form_data1 = 0x0b;
    constexpr uint64_t test_form_flag = 0x0c;
    constexpr uint64_t test_form_sdata = 0x0d;
    constexpr uint64_t test_form_strp = 0x0e;
    constexpr uint64_t test_form_udata = 0x0f;
    constexpr uint64_t test_form_ref_addr = 0x10;
    constexpr uint64_t test_form_ref1 = 0x11;
    constexpr uint64_t test_form_ref2 = 0x12;
    constexpr uint64_t test_form_ref4 = 0x13;
    constexpr uint64_t test_form_ref8 = 0x14;
    constexpr uint64_t test_form_ref_udata = 0x15;
    constexpr uint64_t test_form_indirect = 0x16;
    constexpr uint64_t test_form_sec_offset = 0x17;
    constexpr uint64_t test_form_exprloc = 0x18;
    constexpr uint64_t test_form_flag_present = 0x19;
    constexpr uint64_t test_form_strx = 0x1a;
    constexpr uint64_t test_form_addrx = 0x1b;
    constexpr uint64_t test_form_ref_sup4 = 0x1c;
    constexpr uint64_t test_form_strp_sup = 0x1d;
    constexpr uint64_t test_form_data16 = 0x1e;
    constexpr uint64_t test_form_line_strp = 0x1f;
    constexpr uint64_t test_form_ref_sig8 = 0x20;
    constexpr uint64_t test_form_implicit_const = 0x21;
    constexpr uint64_t test_form_loclistx = 0x22;
    constexpr uint64_t test_form_rnglistx = 0x23;
    constexpr uint64_t test_form_ref_sup8 = 0x24;
    constexpr uint64_t test_form_strx1 = 0x25;
    constexpr uint64_t test_form_strx2 = 0x26;
    constexpr uint64_t test_form_strx3 = 0x27;
    constexpr uint64_t test_form_strx4 = 0x28;
    constexpr uint64_t test_form_addrx1 = 0x29;
    constexpr uint64_t test_form_addrx2 = 0x2a;
    constexpr uint64_t test_form_addrx3 = 0x2b;
    constexpr uint64_t test_form_addrx4 = 0x2c;
    constexpr uint64_t test_form_gnu_addr_index = 0x1f01;
    constexpr uint64_t test_form_gnu_str_index = 0x1f02;
    constexpr uint64_t test_form_gnu_ref_alt = 0x1f20;
    constexpr uint64_t test_form_gnu_strp_alt = 0x1f21;

    constexpr uint8_t test_lle_end_of_list = 0x00;
    constexpr uint8_t test_lle_base_addressx = 0x01;
    constexpr uint8_t test_lle_startx_endx = 0x02;
    constexpr uint8_t test_lle_startx_length = 0x03;
    constexpr uint8_t test_lle_offset_pair = 0x04;
    constexpr uint8_t test_lle_base_address = 0x05;
    constexpr uint8_t test_lle_start_end = 0x06;
    constexpr uint8_t test_lle_start_length = 0x07;

    void append_uint_bytes(byte_vector& data, const uint64_t value, const size_t width, const bool little) {
        const size_t base = data.size();
        data.resize(base + width);
        for (size_t index = 0; index < width; ++index) {
            const size_t shift = (little ? index : width - 1 - index) * 8U;
            data[base + index] = static_cast<byte_t>((value >> shift) & 0xFFU);
        }
    }

    void append_uleb_bytes(byte_vector& data, uint64_t value) {
        do {
            uint8_t current = static_cast<uint8_t>(value & 0x7FU);
            value >>= 7U;
            if (value != 0) {
                current = static_cast<uint8_t>(current | 0x80U);
            }
            data.push_back(current);
        } while (value != 0);
    }

    void append_sleb_bytes(byte_vector& data, int64_t value) {
        bool more = true;
        while (more) {
            uint8_t current = static_cast<uint8_t>(value & 0x7F);
            value >>= 7;
            const bool sign = (current & 0x40U) != 0;
            if ((value == 0 && !sign) || (value == -1 && sign)) {
                more = false;
            } else {
                current = static_cast<uint8_t>(current | 0x80U);
            }
            data.push_back(current);
        }
    }

    void append_cstring_bytes(byte_vector& data, const string& text) {
        for (size_t index = 0; index < text.size(); ++index) {
            data.push_back(static_cast<byte_t>(text[index]));
        }
        data.push_back(0);
    }

    struct test_string_pool {
        byte_vector data;

        test_string_pool() { data.push_back(0); }

        uint64_t append(const string& text) {
            const uint64_t offset = data.size();
            for (size_t index = 0; index < text.size(); ++index) {
                data.push_back(static_cast<byte_t>(text[index]));
            }
            data.push_back(0);
            return offset;
        }
    };

    struct test_symbol {
        string name;
        uint64_t value{0};
        uint64_t size{0};
        uint8_t info{0x12};
        bool raw_name{false};
        uint32_t name_offset{0};
    };

    test_symbol make_test_symbol(const string& name, const uint64_t value, const uint64_t size,
                                 const uint8_t info = 0x12) {
        test_symbol symbol;
        symbol.name = name;
        symbol.value = value;
        symbol.size = size;
        symbol.info = info;
        return symbol;
    }

    struct test_section {
        string name;
        uint32_t type{1};
        string link_name;
        uint64_t address{0};
        uint64_t entry_size{0};
        byte_vector bytes;
    };

    struct test_module {
        byte_vector data;
        uint64_t shoff{0};
        uint64_t shentsize{0};
        uint64_t shnum{0};
        vector<string> names;
        vector<uint64_t> offsets;
        vector<uint64_t> sizes;

        uint64_t index_of(const char* name) const {
            for (size_t index = 0; index < names.size(); ++index) {
                if (names[index] == name) {
                    return static_cast<uint64_t>(index);
                }
            }
            return static_cast<uint64_t>(-1);
        }

        uint64_t header_offset(const uint64_t index) const { return shoff + index * shentsize; }
    };

    bool test_section_exists(const vector<test_section>& sections, const char* name) {
        for (const test_section& section: sections) {
            if (section.name == name) {
                return true;
            }
        }
        return false;
    }

    uint64_t test_section_index_by_name(const vector<test_section>& sections, const char* name) {
        for (size_t index = 0; index < sections.size(); ++index) {
            if (sections[index].name == name) {
                return static_cast<uint64_t>(index);
            }
        }
        return static_cast<uint64_t>(-1);
    }

    test_module build_test_elf(const bool little, const bool is_64, const uint16_t elf_type,
                               const vector<test_section>& input_sections, const vector<test_symbol>& symbols,
                               const string& symbol_section_name = ".symtab", const uint32_t symbol_section_type = 2) {
        vector<test_section> sections;
        sections.push_back(test_section{});
        test_section name_table_section;
        name_table_section.name = ".shstrtab";
        name_table_section.type = 3;
        sections.push_back(move(name_table_section));
        for (const test_section& section: input_sections) {
            sections.push_back(section);
        }

        string string_table;
        string_table.push_back('\0');
        vector<uint32_t> symbol_name_offsets(symbols.size(), 0);
        const bool has_input_string_table = test_section_exists(input_sections, ".strtab");
        if (!symbols.empty()) {
            if (!has_input_string_table) {
                test_section string_table_section;
                string_table_section.name = ".strtab";
                string_table_section.type = 3;
                sections.push_back(move(string_table_section));
            }
            vector<string> table_names;
            vector<uint32_t> table_offsets;
            for (size_t index = 0; index < symbols.size(); ++index) {
                if (symbols[index].raw_name) {
                    symbol_name_offsets[index] = symbols[index].name_offset;
                    continue;
                }
                if (symbols[index].name.empty()) {
                    symbol_name_offsets[index] = 0;
                    continue;
                }
                uint32_t offset = 0;
                bool found = false;
                for (size_t previous = 0; previous < table_names.size(); ++previous) {
                    if (table_names[previous] == symbols[index].name) {
                        offset = table_offsets[previous];
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    offset = static_cast<uint32_t>(string_table.size());
                    table_names.push_back(symbols[index].name);
                    table_offsets.push_back(offset);
                    for (size_t character = 0; character < symbols[index].name.size(); ++character) {
                        string_table.push_back(symbols[index].name[character]);
                    }
                    string_table.push_back('\0');
                }
                symbol_name_offsets[index] = offset;
            }
        }

        if (!symbols.empty()) {
            test_section symbol_table_section;
            symbol_table_section.name = symbol_section_name;
            symbol_table_section.type = symbol_section_type;
            symbol_table_section.link_name = ".strtab";
            const uint64_t entry_size = is_64 ? 24 : 16;
            symbol_table_section.entry_size = entry_size;
            symbol_table_section.bytes.resize((symbols.size() + 1) * static_cast<size_t>(entry_size), 0);
            for (size_t index = 0; index < symbols.size(); ++index) {
                const size_t base = (index + 1) * static_cast<size_t>(entry_size);
                put_u32(symbol_table_section.bytes, base, symbol_name_offsets[index], little);
                if (is_64) {
                    symbol_table_section.bytes[base + 4] = symbols[index].info;
                    put_u16(symbol_table_section.bytes, base + 6, 1, little);
                    put_u64(symbol_table_section.bytes, base + 8, symbols[index].value, little);
                    put_u64(symbol_table_section.bytes, base + 16, symbols[index].size, little);
                } else {
                    put_u32(symbol_table_section.bytes, base + 4, symbols[index].value, little);
                    put_u32(symbol_table_section.bytes, base + 8, symbols[index].size, little);
                    symbol_table_section.bytes[base + 12] = symbols[index].info;
                    put_u16(symbol_table_section.bytes, base + 14, 1, little);
                }
            }
            sections.push_back(move(symbol_table_section));
        }

        if (!symbols.empty() && !has_input_string_table) {
            for (size_t index = 0; index < sections.size(); ++index) {
                if (sections[index].name == ".strtab") {
                    sections[index].bytes.clear();
                    for (size_t character = 0; character < string_table.size(); ++character) {
                        sections[index].bytes.push_back(static_cast<byte_t>(string_table[character]));
                    }
                    sections[index].entry_size = 0;
                    break;
                }
            }
        }

        vector<uint32_t> section_name_offsets(sections.size(), 0);
        byte_vector name_bytes;
        name_bytes.push_back(0);
        for (size_t index = 1; index < sections.size(); ++index) {
            section_name_offsets[index] = static_cast<uint32_t>(name_bytes.size());
            for (size_t character = 0; character < sections[index].name.size(); ++character) {
                name_bytes.push_back(static_cast<byte_t>(sections[index].name[character]));
            }
            name_bytes.push_back(0);
        }
        sections[1].bytes = name_bytes;
        sections[1].entry_size = 0;

        vector<uint32_t> links(sections.size(), 0);
        for (size_t index = 0; index < sections.size(); ++index) {
            if (sections[index].link_name.empty()) {
                continue;
            }
            const uint64_t target = test_section_index_by_name(sections, sections[index].link_name.data());
            if (target != static_cast<uint64_t>(-1)) {
                links[index] = static_cast<uint32_t>(target);
            }
        }

        const size_t header_size = is_64 ? 64 : 52;
        const size_t section_header_size = is_64 ? 64 : 40;
        vector<uint64_t> offsets(sections.size(), 0);
        vector<uint64_t> sizes(sections.size(), 0);
        uint64_t current = header_size;
        for (size_t index = 1; index < sections.size(); ++index) {
            offsets[index] = current;
            sizes[index] = sections[index].bytes.size();
            current += sizes[index];
        }
        const uint64_t section_table_offset = current;
        const uint64_t total_size = section_table_offset + sections.size() * section_header_size;

        byte_vector data(static_cast<size_t>(total_size), 0);
        data[0] = 0x7F;
        data[1] = 'E';
        data[2] = 'L';
        data[3] = 'F';
        data[4] = is_64 ? 2 : 1;
        data[5] = little ? 1 : 2;
        data[6] = 1;
        put_u16(data, 16, elf_type, little);
        put_u16(data, 18, is_64 ? 0x3E : 3, little);
        put_u32(data, 20, 1, little);
        if (is_64) {
            put_u64(data, 40, section_table_offset, little);
            put_u16(data, 52, 64, little);
            put_u16(data, 58, 64, little);
            put_u16(data, 60, sections.size(), little);
            put_u16(data, 62, 1, little);
        } else {
            put_u32(data, 32, section_table_offset, little);
            put_u16(data, 40, 52, little);
            put_u16(data, 46, 40, little);
            put_u16(data, 48, sections.size(), little);
            put_u16(data, 50, 1, little);
        }
        for (size_t index = 1; index < sections.size(); ++index) {
            const size_t base = static_cast<size_t>(offsets[index]);
            for (size_t byte_index = 0; byte_index < sections[index].bytes.size(); ++byte_index) {
                data[base + byte_index] = sections[index].bytes[byte_index];
            }
        }
        for (size_t index = 0; index < sections.size(); ++index) {
            const size_t base = static_cast<size_t>(section_table_offset + index * section_header_size);
            put_u32(data, base, section_name_offsets[index], little);
            put_u32(data, base + 4, index == 0 ? 0 : sections[index].type, little);
            if (is_64) {
                put_u64(data, base + 16, index == 0 ? 0 : sections[index].address, little);
                put_u64(data, base + 24, offsets[index], little);
                put_u64(data, base + 32, sizes[index], little);
                put_u32(data, base + 40, links[index], little);
                put_u64(data, base + 56, index == 0 ? 0 : sections[index].entry_size, little);
            } else {
                put_u32(data, base + 12, index == 0 ? 0 : static_cast<uint32_t>(sections[index].address), little);
                put_u32(data, base + 16, static_cast<uint32_t>(offsets[index]), little);
                put_u32(data, base + 20, static_cast<uint32_t>(sizes[index]), little);
                put_u32(data, base + 24, links[index], little);
                put_u32(data, base + 36, static_cast<uint32_t>(index == 0 ? 0 : sections[index].entry_size), little);
            }
        }

        test_module module;
        module.data = move(data);
        module.shoff = section_table_offset;
        module.shentsize = section_header_size;
        module.shnum = sections.size();
        for (size_t index = 0; index < sections.size(); ++index) {
            module.names.push_back(sections[index].name);
            module.offsets.push_back(offsets[index]);
            module.sizes.push_back(sizes[index]);
        }
        return module;
    }

    struct test_dwarf_abbrev_attribute {
        uint64_t name{0};
        uint64_t form{0};
        int64_t implicit_const{0};
    };

    struct test_dwarf_abbrev_entry {
        uint64_t code{0};
        uint64_t tag{0};
        bool children{false};
        vector<test_dwarf_abbrev_attribute> attributes;
    };

    class test_dwarf_unit {
    private:
        struct node_frame {
            size_t code_offset{0};
            uint64_t tag{0};
            bool children{false};
            vector<test_dwarf_abbrev_attribute> attributes;
        };
        struct ref_patch {
            size_t offset{0};
            size_t width{0};
            uint64_t label{0};
            bool absolute{false};
            bool uleb{false};
        };

        bool little_{true};
        bool dwarf64_{false};
        uint16_t version_{4};
        uint8_t address_size_{8};
        uint8_t offset_size_{4};
        uint64_t abbrev_offset_{0};
        uint8_t unit_type_{1};
        uint64_t type_signature_{0};
        uint64_t type_offset_{0};
        uint64_t dwo_id_{0};
        uint64_t unit_base_{0};
        byte_vector die_;
        vector<node_frame> stack_;
        vector<test_dwarf_abbrev_entry> abbrevs_;
        vector<ref_patch> patches_;
        vector<uint64_t> label_tokens_;
        vector<uint64_t> label_positions_;

        size_t header_size() const {
            size_t size = (dwarf64_ ? 12 : 4) + 2;
            if (version_ >= 5) {
                size += 2 + offset_size_;
                if (unit_type_ == 2 || unit_type_ == 6) {
                    size += 8 + offset_size_;
                } else if (unit_type_ == 4 || unit_type_ == 5) {
                    size += 8;
                }
            } else {
                size += offset_size_ + 1;
            }
            return size;
        }

        void write_unsigned(const uint64_t value, const size_t width) {
            append_uint_bytes(die_, value, width, little_);
        }

        void write_number(const uint64_t form, const uint64_t value) {
            switch (form) {
                case test_form_addr:
                    write_unsigned(value, address_size_);
                    break;
                case test_form_data2:
                    write_unsigned(value, 2);
                    break;
                case test_form_data4:
                    write_unsigned(value, 4);
                    break;
                case test_form_data8:
                    write_unsigned(value, 8);
                    break;
                case test_form_data1:
                case test_form_flag:
                    write_unsigned(value, 1);
                    break;
                case test_form_strp:
                case test_form_sec_offset:
                case test_form_strp_sup:
                case test_form_line_strp:
                case test_form_gnu_ref_alt:
                case test_form_gnu_strp_alt:
                    write_unsigned(value, offset_size_);
                    break;
                case test_form_ref_sup4:
                    write_unsigned(value, 4);
                    break;
                case test_form_ref_sig8:
                case test_form_ref_sup8:
                    write_unsigned(value, 8);
                    break;
                case test_form_udata:
                case test_form_strx:
                case test_form_addrx:
                case test_form_loclistx:
                case test_form_rnglistx:
                case test_form_gnu_addr_index:
                case test_form_gnu_str_index:
                    append_uleb_bytes(die_, value);
                    break;
                case test_form_strx1:
                case test_form_addrx1:
                    write_unsigned(value, 1);
                    break;
                case test_form_strx2:
                case test_form_addrx2:
                    write_unsigned(value, 2);
                    break;
                case test_form_strx3:
                case test_form_addrx3:
                    write_unsigned(value, 3);
                    break;
                case test_form_strx4:
                case test_form_addrx4:
                    write_unsigned(value, 4);
                    break;
                case test_form_flag_present:
                    break;
                case test_form_data16:
                    for (size_t index = 0; index < 16; ++index) {
                        die_.push_back(0);
                    }
                    break;
                default:
                    break;
            }
        }

        bool find_label(const uint64_t label, uint64_t& position) const {
            if (label == 0) {
                return false;
            }
            for (size_t index = 0; index < label_tokens_.size(); ++index) {
                if (label_tokens_[index] == label) {
                    position = label_positions_[index];
                    return true;
                }
            }
            return false;
        }

        static bool same_attributes(const vector<test_dwarf_abbrev_attribute>& left,
                                    const vector<test_dwarf_abbrev_attribute>& right) {
            if (left.size() != right.size()) {
                return false;
            }
            for (size_t index = 0; index < left.size(); ++index) {
                if (left[index].name != right[index].name || left[index].form != right[index].form ||
                    left[index].implicit_const != right[index].implicit_const) {
                    return false;
                }
            }
            return true;
        }

        static bool same_abbrev(const test_dwarf_abbrev_entry& entry, const node_frame& frame) {
            return entry.tag == frame.tag && entry.children == frame.children &&
                   same_attributes(entry.attributes, frame.attributes);
        }

        void record_attribute(const uint64_t name, const uint64_t form, const int64_t implicit_const) {
            test_dwarf_abbrev_attribute attribute;
            attribute.name = name;
            attribute.form = form;
            attribute.implicit_const = implicit_const;
            stack_.back().attributes.push_back(attribute);
        }

    public:
        test_dwarf_unit(const bool little, const uint16_t version, const uint8_t address_size = 8,
                        const bool dwarf64 = false) :
        little_(little),
        dwarf64_(dwarf64),
        version_(version),
        address_size_(address_size),
        offset_size_(dwarf64 ? 8 : 4) {}

        void set_abbrev_offset(const uint64_t value) { abbrev_offset_ = value; }

        void set_unit_type(const uint8_t value) { unit_type_ = value; }

        void set_type_signature(const uint64_t signature, const uint64_t offset) {
            type_signature_ = signature;
            type_offset_ = offset;
        }

        void set_dwo_id(const uint64_t value) { dwo_id_ = value; }

        void set_unit_base(const uint64_t value) { unit_base_ = value; }

        void begin_node(const uint64_t tag, const bool children, const uint64_t label = 0) {
            node_frame frame;
            frame.code_offset = die_.size();
            frame.tag = tag;
            frame.children = children;
            stack_.push_back(move(frame));
            die_.push_back(0);
            if (label != 0) {
                label_tokens_.push_back(label);
                label_positions_.push_back(die_.size() - 1);
            }
        }

        void end_node() {
            node_frame frame = move(stack_.back());
            stack_.pop_back();
            uint64_t code = 0;
            for (const test_dwarf_abbrev_entry& entry: abbrevs_) {
                if (same_abbrev(entry, frame)) {
                    code = entry.code;
                    break;
                }
            }
            if (code == 0) {
                code = abbrevs_.size() + 1;
                test_dwarf_abbrev_entry entry;
                entry.code = code;
                entry.tag = frame.tag;
                entry.children = frame.children;
                entry.attributes = move(frame.attributes);
                abbrevs_.push_back(move(entry));
            }
            die_[frame.code_offset] = static_cast<byte_t>(code & 0xFFU);
            if (frame.children) {
                die_.push_back(0);
            }
        }

        void append_raw(const byte_vector& bytes) {
            for (size_t index = 0; index < bytes.size(); ++index) {
                die_.push_back(bytes[index]);
            }
        }

        void attribute_number(const uint64_t name, const uint64_t form, const uint64_t value) {
            record_attribute(name, form, 0);
            write_number(form, value);
        }

        void attribute_signed(const uint64_t name, const uint64_t form, const int64_t value) {
            record_attribute(name, form, 0);
            if (form == test_form_sdata) {
                append_sleb_bytes(die_, value);
            }
        }

        void attribute_string(const uint64_t name, const string& text) {
            record_attribute(name, test_form_string, 0);
            for (size_t index = 0; index < text.size(); ++index) {
                die_.push_back(static_cast<byte_t>(text[index]));
            }
            die_.push_back(0);
        }

        void attribute_bytes(const uint64_t name, const uint64_t form, const byte_vector& bytes) {
            record_attribute(name, form, 0);
            if (form == test_form_block1) {
                die_.push_back(static_cast<byte_t>(bytes.size() & 0xFFU));
            } else if (form == test_form_block2) {
                write_unsigned(bytes.size(), 2);
            } else if (form == test_form_block4) {
                write_unsigned(bytes.size(), 4);
            } else if (form == test_form_block || form == test_form_exprloc) {
                append_uleb_bytes(die_, bytes.size());
            }
            for (size_t index = 0; index < bytes.size(); ++index) {
                die_.push_back(bytes[index]);
            }
        }

        void attribute_implicit(const uint64_t name, const int64_t value) {
            record_attribute(name, test_form_implicit_const, value);
        }

        void attribute_raw(const uint64_t name, const uint64_t form, const byte_vector& bytes) {
            record_attribute(name, form, 0);
            append_raw(bytes);
        }

        void attribute_indirect_number(const uint64_t name, const uint64_t actual_form, const uint64_t value) {
            record_attribute(name, test_form_indirect, 0);
            append_uleb_bytes(die_, actual_form);
            write_number(actual_form, value);
        }

        void attribute_ref(const uint64_t name, const uint64_t form, const uint64_t label) {
            record_attribute(name, form, 0);
            uint64_t target = 0;
            const bool known = find_label(label, target);
            const bool absolute = form == test_form_ref_addr;
            const uint64_t value = header_size() + target + (absolute ? unit_base_ : 0);
            if (form == test_form_ref_udata) {
                if (known) {
                    append_uleb_bytes(die_, value);
                } else {
                    ref_patch patch;
                    patch.offset = die_.size();
                    patch.width = 1;
                    patch.label = label;
                    patch.uleb = true;
                    patches_.push_back(patch);
                    die_.push_back(0);
                }
                return;
            }
            size_t width = 0;
            if (form == test_form_ref_addr) {
                width = offset_size_;
            } else if (form == test_form_ref1) {
                width = 1;
            } else if (form == test_form_ref2) {
                width = 2;
            } else if (form == test_form_ref4) {
                width = 4;
            } else if (form == test_form_ref8) {
                width = 8;
            }
            if (width == 0) {
                return;
            }
            if (known) {
                write_unsigned(value, width);
            } else {
                ref_patch patch;
                patch.offset = die_.size();
                patch.width = width;
                patch.label = label;
                patch.absolute = absolute;
                patches_.push_back(patch);
                write_unsigned(0, width);
            }
        }

        byte_vector finish() {
            const size_t header = header_size();
            byte_vector output;
            if (dwarf64_) {
                append_uint_bytes(output, 0xFFFFFFFFULL, 4, little_);
                append_uint_bytes(output, 0, 8, little_);
            } else {
                append_uint_bytes(output, 0, 4, little_);
            }
            append_uint_bytes(output, version_, 2, little_);
            if (version_ >= 5) {
                output.push_back(unit_type_);
                output.push_back(address_size_);
                append_uint_bytes(output, abbrev_offset_, offset_size_, little_);
                if (unit_type_ == 2 || unit_type_ == 6) {
                    append_uint_bytes(output, type_signature_, 8, little_);
                    append_uint_bytes(output, type_offset_, offset_size_, little_);
                } else if (unit_type_ == 4 || unit_type_ == 5) {
                    append_uint_bytes(output, dwo_id_, 8, little_);
                }
            } else {
                append_uint_bytes(output, abbrev_offset_, offset_size_, little_);
                output.push_back(address_size_);
            }
            const size_t die_base = output.size();
            for (size_t index = 0; index < die_.size(); ++index) {
                output.push_back(die_[index]);
            }
            for (const ref_patch& patch: patches_) {
                uint64_t target = 0;
                if (!find_label(patch.label, target)) {
                    continue;
                }
                uint64_t value = header + target;
                if (patch.absolute) {
                    value += unit_base_;
                }
                if (patch.uleb) {
                    output[die_base + patch.offset] = static_cast<byte_t>(value & 0x7FU);
                } else {
                    for (size_t index = 0; index < patch.width; ++index) {
                        const size_t shift = (little_ ? index : patch.width - 1 - index) * 8U;
                        output[die_base + patch.offset + index] = static_cast<byte_t>((value >> shift) & 0xFFU);
                    }
                }
            }
            const uint64_t length = output.size() - (dwarf64_ ? 12U : 4U);
            if (dwarf64_) {
                for (size_t index = 0; index < 8; ++index) {
                    const size_t shift = (little_ ? index : 7 - index) * 8U;
                    output[4 + index] = static_cast<byte_t>((length >> shift) & 0xFFU);
                }
            } else {
                for (size_t index = 0; index < 4; ++index) {
                    const size_t shift = (little_ ? index : 3 - index) * 8U;
                    output[index] = static_cast<byte_t>((length >> shift) & 0xFFU);
                }
            }
            return output;
        }

        byte_vector abbrev_bytes() const {
            byte_vector output;
            for (const test_dwarf_abbrev_entry& entry: abbrevs_) {
                append_uleb_bytes(output, entry.code);
                append_uleb_bytes(output, entry.tag);
                output.push_back(entry.children ? 1 : 0);
                for (const test_dwarf_abbrev_attribute& attribute: entry.attributes) {
                    append_uleb_bytes(output, attribute.name);
                    append_uleb_bytes(output, attribute.form);
                    if (attribute.form == test_form_implicit_const) {
                        append_sleb_bytes(output, attribute.implicit_const);
                    }
                }
                output.push_back(0);
                output.push_back(0);
            }
            output.push_back(0);
            return output;
        }
    };

    struct test_line_table_spec {
        bool little{true};
        bool dwarf64{false};
        uint16_t version{4};
        uint8_t address_size{8};
        uint8_t line_address_size{8};
        uint8_t segment_selector_size{0};
        uint8_t minimum_instruction_length{1};
        uint8_t maximum_operations{1};
        uint8_t default_is_stmt{1};
        uint8_t line_base{static_cast<uint8_t>(-5)};
        uint8_t line_range{14};
        uint8_t opcode_base{13};
        bool default_standard_lengths{true};
        byte_vector standard_lengths;
        byte_vector tables;
        byte_vector program;
        bool override_header_length{false};
        uint64_t header_length{0};
    };

    byte_vector build_line_table(const test_line_table_spec& spec) {
        byte_vector body;
        append_uint_bytes(body, spec.version, 2, spec.little);
        if (spec.version >= 5) {
            body.push_back(spec.line_address_size);
            body.push_back(spec.segment_selector_size);
        }
        const size_t offset_size = spec.dwarf64 ? 8 : 4;
        const size_t header_length_offset = body.size();
        append_uint_bytes(body, 0, offset_size, spec.little);
        const size_t header_body_start = body.size();
        body.push_back(spec.minimum_instruction_length);
        if (spec.version >= 4) {
            body.push_back(spec.maximum_operations);
        }
        body.push_back(spec.default_is_stmt);
        body.push_back(spec.line_base);
        body.push_back(spec.line_range);
        body.push_back(spec.opcode_base);
        if (spec.default_standard_lengths) {
            static const uint8_t base_lengths[12] = {0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1};
            for (uint32_t index = 0; index + 1 < spec.opcode_base; ++index) {
                body.push_back(index < 12 ? base_lengths[index] : 0);
            }
        } else {
            for (size_t index = 0; index < spec.standard_lengths.size(); ++index) {
                body.push_back(spec.standard_lengths[index]);
            }
        }
        for (size_t index = 0; index < spec.tables.size(); ++index) {
            body.push_back(spec.tables[index]);
        }
        const uint64_t header_length = spec.override_header_length
                                               ? spec.header_length
                                               : static_cast<uint64_t>(body.size() - header_body_start);
        for (size_t index = 0; index < offset_size; ++index) {
            const size_t shift = (spec.little ? index : offset_size - 1 - index) * 8U;
            body[header_length_offset + index] = static_cast<byte_t>((header_length >> shift) & 0xFFU);
        }
        for (size_t index = 0; index < spec.program.size(); ++index) {
            body.push_back(spec.program[index]);
        }
        byte_vector output;
        if (spec.dwarf64) {
            append_uint_bytes(output, 0xFFFFFFFFULL, 4, spec.little);
            append_uint_bytes(output, 0, 8, spec.little);
        } else {
            append_uint_bytes(output, 0, 4, spec.little);
        }
        for (size_t index = 0; index < body.size(); ++index) {
            output.push_back(body[index]);
        }
        const uint64_t length = output.size() - (spec.dwarf64 ? 12U : 4U);
        const size_t length_offset = spec.dwarf64 ? 4 : 0;
        const size_t length_width = spec.dwarf64 ? 8 : 4;
        for (size_t index = 0; index < length_width; ++index) {
            const size_t shift = (spec.little ? index : length_width - 1 - index) * 8U;
            output[length_offset + index] = static_cast<byte_t>((length >> shift) & 0xFFU);
        }
        return output;
    }

    void append_line_v5_format(byte_vector& tables, const uint64_t content, const uint64_t form) {
        append_uleb_bytes(tables, content);
        append_uleb_bytes(tables, form);
    }

    struct test_debug_sections {
        byte_vector info;
        byte_vector abbrev;
        byte_vector line;
        byte_vector line_str;
        byte_vector str;
        byte_vector str_offsets;
        byte_vector addr;
        byte_vector ranges;
        byte_vector rnglists;
    };

    vector<test_section> debug_section_list(const test_debug_sections& debug) {
        vector<test_section> sections;
        const auto add = [&sections](const char* name, const byte_vector& bytes) {
            if (bytes.empty()) {
                return;
            }
            test_section section;
            section.name = name;
            section.type = 1;
            section.bytes = bytes;
            sections.push_back(move(section));
        };
        add(".debug_info", debug.info);
        add(".debug_abbrev", debug.abbrev);
        add(".debug_line", debug.line);
        add(".debug_line_str", debug.line_str);
        add(".debug_str", debug.str);
        add(".debug_str_offsets", debug.str_offsets);
        add(".debug_addr", debug.addr);
        add(".debug_ranges", debug.ranges);
        add(".debug_rnglists", debug.rnglists);
        return sections;
    }

    test_module build_debug_module(const test_debug_sections& debug, const vector<test_symbol>& symbols,
                                   const bool little, const bool is_64, const uint16_t elf_type) {
        return build_test_elf(little, is_64, elf_type, debug_section_list(debug), symbols);
    }

    string unique_test_module_name(const char* tag) {
        static int counter = 0;
        return string("test_stacktrace_dwarf_") + tag + "_" + to_string(static_cast<int64_t>(++counter));
    }

    struct test_module_file {
        path file_;

        test_module_file(const char* tag, const byte_vector& bytes) :
        file_(write_module(unique_test_module_name(tag), bytes)) {}

        ~test_module_file() {
            if (!file_.empty()) {
                filesystem::remove(file_);
            }
        }

        bool ok() const { return !file_.empty(); }

        string path_string() const { return file_.to_string(); }
    };

    bool symbol_consistent(const inner::stacktrace_symbol& symbol) {
        if (symbol.has_name != !symbol.name.empty()) {
            return false;
        }
        if (symbol.has_location != (!symbol.file.empty() && symbol.line != 0)) {
            return false;
        }
        return true;
    }

    byte_vector line_program_set_address(const uint64_t address, const uint8_t address_size, const bool little) {
        byte_vector program;
        program.push_back(0);
        append_uleb_bytes(program, static_cast<uint64_t>(address_size) + 1U);
        program.push_back(2);
        append_uint_bytes(program, address, address_size, little);
        return program;
    }

    void append_bytes_to(byte_vector& target, const byte_vector& source) {
        for (size_t index = 0; index < source.size(); ++index) {
            target.push_back(source[index]);
        }
    }

    byte_vector build_v2_line_tables(const string& file_name) {
        byte_vector tables;
        tables.push_back(0);
        append_cstring_bytes(tables, file_name);
        append_uleb_bytes(tables, 0);
        append_uleb_bytes(tables, 0);
        append_uleb_bytes(tables, 0);
        tables.push_back(0);
        return tables;
    }

    byte_vector build_v5_line_tables(const string& directory, const string& file_name, const bool include_dummy_file) {
        byte_vector tables;
        tables.push_back(1);
        append_line_v5_format(tables, 1, test_form_string);
        append_uleb_bytes(tables, 1);
        append_cstring_bytes(tables, directory);
        tables.push_back(2);
        append_line_v5_format(tables, 1, test_form_string);
        append_line_v5_format(tables, 2, test_form_data1);
        append_uleb_bytes(tables, include_dummy_file ? 2 : 1);
        if (include_dummy_file) {
            append_cstring_bytes(tables, "dummy.c");
            tables.push_back(0);
        }
        append_cstring_bytes(tables, file_name);
        tables.push_back(0);
        return tables;
    }

    byte_vector build_test_line_program(const uint64_t start, const uint8_t address_size, const bool little) {
        byte_vector program = line_program_set_address(start, address_size, little);
        program.push_back(3);
        append_sleb_bytes(program, 9);
        program.push_back(1);
        program.push_back(2);
        append_uleb_bytes(program, 0x10);
        program.push_back(3);
        append_sleb_bytes(program, 2);
        program.push_back(1);
        program.push_back(2);
        append_uleb_bytes(program, 0x10);
        program.push_back(0);
        append_uleb_bytes(program, 1);
        program.push_back(1);
        return program;
    }

    void build_forms_fixture(test_debug_sections& sections) {
        test_string_pool string_pool;
        const uint64_t strx0 = string_pool.append("strx0");
        const uint64_t strx1 = string_pool.append("strx1");
        const uint64_t strx2 = string_pool.append("strx2");
        const uint64_t strx3 = string_pool.append("strx3");
        const uint64_t strx4 = string_pool.append("strx4");
        const uint64_t strx5 = string_pool.append("strx5");
        const uint64_t strp_name = string_pool.append("strp_name");
        test_string_pool line_pool;
        const uint64_t line_name = line_pool.append("line_name");
        sections.str = string_pool.data;
        sections.line_str = line_pool.data;

        sections.str_offsets.resize(8, 0);
        append_uint_bytes(sections.str_offsets, strx0, 4, true);
        append_uint_bytes(sections.str_offsets, strx1, 4, true);
        append_uint_bytes(sections.str_offsets, strx2, 4, true);
        append_uint_bytes(sections.str_offsets, strx3, 4, true);
        append_uint_bytes(sections.str_offsets, strx4, 4, true);
        append_uint_bytes(sections.str_offsets, strx5, 4, true);
        sections.addr.resize(8, 0);
        append_uint_bytes(sections.addr, 0x2000, 8, true);
        append_uint_bytes(sections.addr, 0x2100, 8, true);
        append_uint_bytes(sections.addr, 0x2200, 8, true);
        append_uint_bytes(sections.addr, 0x2300, 8, true);
        append_uint_bytes(sections.addr, 0x2400, 8, true);
        append_uint_bytes(sections.addr, 0x2500, 8, true);

        test_line_table_spec line;
        line.version = 4;
        line.address_size = 8;
        line.tables = build_v2_line_tables("main.c");
        line.program = build_test_line_program(0x1000, 8, true);
        sections.line = build_line_table(line);

        test_dwarf_unit unit(true, 4, 8);
        unit.begin_node(test_tag_compile_unit, true, 1);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_string(test_at_comp_dir, "/src");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x2000);
        unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
        unit.attribute_number(test_at_str_offsets_base, test_form_data4, 8);
        unit.attribute_number(test_at_addr_base, test_form_data4, 8);
        unit.attribute_number(test_at_gnu_addr_base, test_form_data4, 8);
        unit.attribute_number(test_at_rnglists_base, test_form_data4, 8);
        unit.attribute_number(test_at_gnu_ranges_base, test_form_data4, 0);
        unit.attribute_number(test_at_producer, test_form_data1, 1);
        unit.attribute_number(test_at_producer, test_form_data2, 2);
        unit.attribute_number(test_at_producer, test_form_data4, 3);
        unit.attribute_number(test_at_producer, test_form_data8, 4);
        unit.attribute_number(test_at_producer, test_form_strp, strp_name);
        unit.attribute_number(test_at_producer, test_form_line_strp, line_name);
        unit.attribute_number(test_at_producer, test_form_udata, 5);
        unit.attribute_signed(test_at_producer, test_form_sdata, -1);
        unit.attribute_number(test_at_producer, test_form_flag, 1);
        unit.attribute_number(test_at_producer, test_form_flag_present, 1);
        unit.attribute_implicit(test_at_producer, 7);
        unit.attribute_bytes(test_at_producer, test_form_block1, byte_vector{1, 2});
        unit.attribute_bytes(test_at_producer, test_form_block2, byte_vector{1, 2, 3});
        unit.attribute_bytes(test_at_producer, test_form_block4, byte_vector{1, 2, 3, 4});
        unit.attribute_bytes(test_at_producer, test_form_block, byte_vector{1, 2});
        unit.attribute_bytes(test_at_producer, test_form_exprloc, byte_vector{1, 2});
        unit.attribute_bytes(test_at_producer, test_form_data16, byte_vector(16, 0));
        unit.attribute_number(test_at_producer, test_form_strp_sup, 0);
        unit.attribute_number(test_at_producer, test_form_gnu_strp_alt, 0);
        unit.attribute_number(test_at_producer, test_form_ref_sup4, 0);
        unit.attribute_number(test_at_producer, test_form_ref_sup8, 0);
        unit.attribute_number(test_at_producer, test_form_ref_sig8, 0);
        unit.attribute_number(test_at_producer, test_form_gnu_ref_alt, 0);
        unit.attribute_number(test_at_producer, test_form_addr, 0);
        unit.attribute_ref(test_at_producer, test_form_ref1, 1);
        unit.attribute_ref(test_at_producer, test_form_ref2, 1);
        unit.attribute_ref(test_at_producer, test_form_ref4, 1);
        unit.attribute_ref(test_at_producer, test_form_ref8, 1);
        unit.attribute_ref(test_at_producer, test_form_ref_udata, 1);
        unit.attribute_ref(test_at_producer, test_form_ref_addr, 1);
        unit.attribute_number(test_at_producer, test_form_strx, 0);
        unit.attribute_number(test_at_producer, test_form_strx1, 1);
        unit.attribute_number(test_at_producer, test_form_strx2, 2);
        unit.attribute_number(test_at_producer, test_form_strx3, 3);
        unit.attribute_number(test_at_producer, test_form_strx4, 4);
        unit.attribute_number(test_at_producer, test_form_gnu_str_index, 5);
        unit.attribute_number(test_at_producer, test_form_addrx, 0);
        unit.attribute_number(test_at_producer, test_form_addrx1, 1);
        unit.attribute_number(test_at_producer, test_form_addrx2, 2);
        unit.attribute_number(test_at_producer, test_form_addrx3, 3);
        unit.attribute_number(test_at_producer, test_form_addrx4, 4);
        unit.attribute_number(test_at_producer, test_form_gnu_addr_index, 5);
        unit.attribute_number(test_at_producer, test_form_loclistx, 0);
        unit.attribute_number(test_at_producer, test_form_rnglistx, 0);
        unit.attribute_indirect_number(test_at_producer, test_form_udata, 9);
        unit.attribute_number(test_at_producer, test_form_sec_offset, 0);

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_number(test_at_name, test_form_data1, 1);
        unit.attribute_number(test_at_linkage_name, test_form_data1, 2);
        unit.attribute_number(test_at_comp_dir, test_form_data1, 3);
        unit.attribute_string(test_at_low_pc, "x");
        unit.attribute_string(test_at_high_pc, "y");
        unit.attribute_string(test_at_ranges, "z");
        unit.attribute_string(test_at_stmt_list, "w");
        unit.attribute_number(test_at_abstract_origin, test_form_data1, 1);
        unit.attribute_number(test_at_specification, test_form_data1, 2);
        unit.attribute_string(test_at_str_offsets_base, "a");
        unit.attribute_string(test_at_addr_base, "b");
        unit.attribute_string(test_at_gnu_addr_base, "c");
        unit.attribute_string(test_at_rnglists_base, "d");
        unit.attribute_string(test_at_gnu_ranges_base, "e");
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "func");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.attribute_number(test_at_comp_dir, test_form_strp, strp_name);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "base");
        unit.attribute_string(test_at_linkage_name, "linked");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1100);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_mips_linkage_name, "mips_link");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1200);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 10);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1300);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 11);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1400);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_number(test_at_name, test_form_strx, 0);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1500);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_number(test_at_name, test_form_strx1, 1);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1600);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_number(test_at_name, test_form_strx2, 2);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1700);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_number(test_at_name, test_form_strx3, 3);
        unit.attribute_number(test_at_producer, test_form_data1, 0x7F);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1800);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_number(test_at_name, test_form_strx4, 4);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1900);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_number(test_at_name, test_form_gnu_str_index, 5);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1A00);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_number(test_at_name, test_form_strp, strp_name);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1B00);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_number(test_at_name, test_form_line_strp, line_name);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1C00);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 12);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1D00);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 15);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1E00);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 16);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1F00);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "addrx");
        unit.attribute_number(test_at_low_pc, test_form_addrx, 0);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "addrx1");
        unit.attribute_number(test_at_low_pc, test_form_addrx1, 1);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "addrx2");
        unit.attribute_number(test_at_low_pc, test_form_addrx2, 2);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "addrx3");
        unit.attribute_number(test_at_low_pc, test_form_addrx3, 3);
        unit.attribute_number(test_at_producer, test_form_data1, 0x7F);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "addrx4");
        unit.attribute_number(test_at_low_pc, test_form_addrx4, 4);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "addrx5");
        unit.attribute_number(test_at_low_pc, test_form_gnu_addr_index, 5);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false, 10);
        unit.attribute_ref(test_at_specification, test_form_ref4, 14);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false, 11);
        unit.attribute_string(test_at_linkage_name, "origin_link");
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false, 12);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false, 13);
        unit.attribute_string(test_at_name, "origin_fallback");
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false, 14);
        unit.attribute_string(test_at_name, "spec_name");
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false, 15);
        unit.attribute_ref(test_at_specification, test_form_ref4, 12);
        unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 13);
        unit.end_node();

        unit.begin_node(test_tag_subprogram, false, 16);
        unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 12);
        unit.end_node();

        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
    }

    byte_vector truncate_bytes(const byte_vector& full, const size_t cut) {
        byte_vector result;
        const size_t count = cut < full.size() ? cut : full.size();
        for (size_t index = 0; index < count; ++index) {
            result.push_back(full[index]);
        }
        return result;
    }

    void patch_test_uint(byte_vector& data, const size_t offset, const size_t width, const uint64_t value,
                         const bool little) {
        if (offset + width > data.size()) {
            return;
        }
        for (size_t index = 0; index < width; ++index) {
            const size_t shift = (little ? index : width - 1 - index) * 8U;
            data[offset + index] = static_cast<byte_t>((value >> shift) & 0xFFU);
        }
    }

    uint64_t read_test_uint(const byte_vector& data, const size_t offset, const size_t width, const bool little) {
        uint64_t value = 0;
        if (offset + width > data.size()) {
            return 0;
        }
        for (size_t index = 0; index < width; ++index) {
            const size_t shift = (little ? index : width - 1 - index) * 8U;
            value |= static_cast<uint64_t>(data[offset + index]) << shift;
        }
        return value;
    }

    byte_vector truncate_dwarf_info(const byte_vector& full, const size_t cut, const bool little, const bool dwarf64) {
        byte_vector result = truncate_bytes(full, cut);
        const size_t length_field = dwarf64 ? 12 : 4;
        if (cut >= length_field) {
            patch_test_uint(result, dwarf64 ? 4 : 0, dwarf64 ? 8 : 4, cut - length_field, little);
        }
        return result;
    }

    byte_vector truncate_dwarf_line(const byte_vector& full, const size_t cut, const bool little,
                                    const uint16_t version, const bool dwarf64) {
        byte_vector result = truncate_bytes(full, cut);
        const size_t length_field = dwarf64 ? 12 : 4;
        const size_t offset_size = dwarf64 ? 8 : 4;
        if (cut >= length_field) {
            patch_test_uint(result, dwarf64 ? 4 : 0, dwarf64 ? 8 : 4, cut - length_field, little);
        }
        const size_t header_length_offset = length_field + 2 + (version >= 5 ? 2 : 0);
        if (full.size() >= header_length_offset + offset_size && cut >= header_length_offset + offset_size) {
            const uint64_t original_header_length = read_test_uint(full, header_length_offset, offset_size, little);
            const size_t body_start = header_length_offset + offset_size;
            const size_t program_start = body_start + static_cast<size_t>(original_header_length);
            uint64_t header_length = 0;
            if (cut >= program_start) {
                header_length = original_header_length;
            } else if (cut > body_start) {
                header_length = cut - body_start;
            }
            patch_test_uint(result, header_length_offset, offset_size, header_length, little);
        }
        return result;
    }

    byte_vector build_v5_all_forms_tables(test_debug_sections& sections) {
        test_string_pool string_pool;
        test_string_pool line_pool;
        const uint64_t linedir_offset = line_pool.append("linedir");
        const uint64_t strdir_offset = string_pool.append("strdir");
        const uint64_t main_offset = string_pool.append("main.c");
        const uint64_t dummy_offset = string_pool.append("dummy.c");
        sections.str = string_pool.data;
        sections.line_str = line_pool.data;

        byte_vector tables;
        tables.push_back(6);
        append_line_v5_format(tables, 1, test_form_string);
        append_line_v5_format(tables, 1, test_form_line_strp);
        append_line_v5_format(tables, 1, test_form_strp);
        append_line_v5_format(tables, 2, test_form_flag);
        append_line_v5_format(tables, 2, test_form_flag_present);
        append_line_v5_format(tables, 2, test_form_data1);
        append_uleb_bytes(tables, 1);
        append_cstring_bytes(tables, "ignored_dir");
        append_uint_bytes(tables, linedir_offset, 4, true);
        append_uint_bytes(tables, strdir_offset, 4, true);
        append_uint_bytes(tables, 0, 1, true);
        append_uint_bytes(tables, 0, 1, true);

        tables.push_back(22);
        append_line_v5_format(tables, 1, test_form_string);
        append_line_v5_format(tables, 1, test_form_line_strp);
        append_line_v5_format(tables, 1, test_form_strp);
        append_line_v5_format(tables, 2, test_form_flag);
        append_line_v5_format(tables, 2, test_form_flag_present);
        append_line_v5_format(tables, 2, test_form_data1);
        append_line_v5_format(tables, 2, test_form_data2);
        append_line_v5_format(tables, 2, test_form_data4);
        append_line_v5_format(tables, 2, test_form_data8);
        append_line_v5_format(tables, 2, test_form_udata);
        append_line_v5_format(tables, 2, test_form_sdata);
        append_line_v5_format(tables, 3, test_form_block1);
        append_line_v5_format(tables, 3, test_form_block2);
        append_line_v5_format(tables, 3, test_form_block4);
        append_line_v5_format(tables, 3, test_form_block);
        append_line_v5_format(tables, 3, test_form_data16);
        append_line_v5_format(tables, 3, test_form_strp_sup);
        append_line_v5_format(tables, 3, test_form_gnu_strp_alt);
        append_line_v5_format(tables, 3, test_form_string);
        append_line_v5_format(tables, 3, test_form_line_strp);
        append_line_v5_format(tables, 3, test_form_strp);
        append_line_v5_format(tables, 3, test_form_data1);
        append_uleb_bytes(tables, 2);
        const auto append_entry = [&](const uint64_t path_offset) {
            append_cstring_bytes(tables, "ignored_file");
            append_uint_bytes(tables, linedir_offset, 4, true);
            append_uint_bytes(tables, path_offset, 4, true);
            append_uint_bytes(tables, 0, 1, true);
            append_uint_bytes(tables, 0, 1, true);
            append_uint_bytes(tables, 0, 2, true);
            append_uint_bytes(tables, 0, 4, true);
            append_uint_bytes(tables, 0, 8, true);
            append_uleb_bytes(tables, 0);
            append_sleb_bytes(tables, 0);
            append_uint_bytes(tables, 0, 1, true);
            append_uint_bytes(tables, 0, 2, true);
            append_uint_bytes(tables, 0, 4, true);
            append_uleb_bytes(tables, 0);
            for (size_t index = 0; index < 16; ++index) {
                tables.push_back(0);
            }
            append_uint_bytes(tables, 0, 4, true);
            append_uint_bytes(tables, 0, 4, true);
            append_cstring_bytes(tables, "ignored_extra");
            append_uint_bytes(tables, 0, 4, true);
            append_uint_bytes(tables, 0, 4, true);
            append_uint_bytes(tables, 0, 1, true);
        };
        append_entry(dummy_offset);
        append_entry(main_offset);
        return tables;
    }

    byte_vector build_rich_v4_tables() {
        byte_vector tables;
        tables.push_back(0);
        append_cstring_bytes(tables, "main.c");
        append_uleb_bytes(tables, 0);
        append_uleb_bytes(tables, 0);
        append_uleb_bytes(tables, 0);
        append_cstring_bytes(tables, "other.c");
        append_uleb_bytes(tables, 0);
        append_uleb_bytes(tables, 0);
        append_uleb_bytes(tables, 0);
        tables.push_back(0);
        return tables;
    }

    byte_vector build_rich_v4_program() {
        byte_vector program = line_program_set_address(0x2000, 8, true);
        program.push_back(3);
        append_sleb_bytes(program, 9);
        program.push_back(5);
        append_uleb_bytes(program, 4);
        program.push_back(6);
        program.push_back(7);
        program.push_back(4);
        append_uleb_bytes(program, 2);
        program.push_back(1);
        program.push_back(3);
        append_sleb_bytes(program, 2);
        program.push_back(9);
        append_uint_bytes(program, 0x10, 2, true);
        program.push_back(1);
        program.push_back(8);
        program.push_back(16);
        program.push_back(2);
        append_uleb_bytes(program, 0x10);
        program.push_back(13);
        append_uleb_bytes(program, 7);
        program.push_back(14);
        append_uleb_bytes(program, 1);
        append_uleb_bytes(program, 2);
        program.push_back(15);
        program.push_back(10);
        program.push_back(11);
        program.push_back(12);
        append_uleb_bytes(program, 1);
        program.push_back(0);
        append_uleb_bytes(program, 2);
        program.push_back(4);
        append_uleb_bytes(program, 3);
        byte_vector define_file;
        define_file.push_back(3);
        append_cstring_bytes(define_file, "third.c");
        append_uleb_bytes(define_file, 0);
        append_uleb_bytes(define_file, 0);
        append_uleb_bytes(define_file, 0);
        program.push_back(0);
        append_uleb_bytes(program, define_file.size());
        append_bytes_to(program, define_file);
        program.push_back(4);
        append_uleb_bytes(program, 3);
        program.push_back(3);
        append_sleb_bytes(program, 1);
        program.push_back(1);
        program.push_back(2);
        append_uleb_bytes(program, 0x10);
        program.push_back(0);
        append_uleb_bytes(program, 1);
        program.push_back(1);
        return program;
    }

    test_debug_sections make_line_test_sections(const byte_vector& line_bytes, const uint64_t stmt_list,
                                                const bool with_comp_dir = true) {
        test_debug_sections sections;
        test_dwarf_unit unit(true, 4, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        if (with_comp_dir) {
            unit.attribute_string(test_at_comp_dir, "/src");
        }
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
        unit.attribute_number(test_at_stmt_list, test_form_sec_offset, stmt_list);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "func");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
        sections.line = line_bytes;
        return sections;
    }
} // namespace


class StacktraceTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(StacktraceTest, SourceFile_NonNullAddress_ReturnsString) {
    stacktrace st = stacktrace::current();
    ASSERT_FALSE(st.empty());
    EXPECT_NO_THROW(ignore = st[0].source_file());
}

TEST_F(StacktraceTest, SourceLine_NonNullAddress_ReturnsNonNegativeValue) {
    stacktrace st = stacktrace::current();
    ASSERT_FALSE(st.empty());
    EXPECT_NO_THROW(ignore = st[0].source_line());
}

TEST_F(StacktraceTest, SourceFile_NullAddress_ReturnsEmpty) {
    stacktrace::frame f(nullptr);
    EXPECT_TRUE(f.source_file().empty());
}

TEST_F(StacktraceTest, SourceLine_NullAddress_ReturnsZero) {
    stacktrace::frame f(nullptr);
    EXPECT_EQ(f.source_line(), 0u);
}

TEST_F(StacktraceTest, SourceLocation_WithDebugInfo_ResolvesTestFile) {
    const stacktrace st = stacktrace::current(0, 16);
    bool found = false;
    for (const stacktrace::frame& current: st) {
        const string file = current.source_file();
        if (!file.empty() && file.find("test_stacktrace.cpp") != string::npos) {
            found = true;
            EXPECT_GT(current.source_line(), 0u);
        }
    }
    if (!found) {
        GTEST_SKIP() << "debug info unavailable";
    }
}

TEST_F(StacktraceTest, Frame_Name_KnownExportedSymbol_IsReadable) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto address = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&neforce::stacktrace::current));
    stacktrace::frame frame(address);
    const string name = frame.name();
    EXPECT_FALSE(name.empty());
    EXPECT_NE(name, "<unknown>");
    EXPECT_NE(name.find("stacktrace"), string::npos);
    EXPECT_NE(frame.to_string().find("stacktrace"), string::npos);
#endif
}

TEST_F(StacktraceTest, Frame_InvalidAddress_IsUnknown) {
    stacktrace::frame frame(reinterpret_cast<void*>(static_cast<uintptr_t>(1)));
    EXPECT_EQ(frame.name(), "<unknown>");
    EXPECT_TRUE(frame.source_file().empty());
    EXPECT_EQ(frame.source_line(), 0u);
    EXPECT_FALSE(frame.to_string().empty());
}

TEST_F(StacktraceTest, Frame_NullAddress_NameIsEmptyMarker) {
    stacktrace::frame frame(nullptr);
    EXPECT_EQ(frame.name(), "<empty>");
}

TEST_F(StacktraceTest, Current_FirstFrame_IsDirectCaller) {
#if defined(NEFORCE_PLATFORM_WINDOWS) && defined(NEFORCE_ARCH_AARCH64)
    // The Windows ARM64 unwinder does not expose the immediate caller frame of this helper through
    // CaptureStackBackTrace; the frame-identity contract stays asserted on the other targets.
    GTEST_SKIP() << "immediate caller frame is not reported by the Windows ARM64 unwinder";
#else
    using stacktrace_capture_fn = stacktrace (*)();
    volatile stacktrace_capture_fn capture = &capture_stack_from_helper;
    const stacktrace st = capture();
    ASSERT_FALSE(st.empty());
    const auto helper_address = reinterpret_cast<uintptr_t>(&capture_stack_from_helper);
    bool found = false;
    for (size_t i = 0; i < st.size() && i < 4; ++i) {
        const auto frame_address = reinterpret_cast<uintptr_t>(st[i].address());
        if (frame_address >= helper_address && frame_address - helper_address < 256U) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found);
#endif
}

TEST_F(StacktraceTest, Current_ReturnsNonEmptyStack) {
    stacktrace st = stacktrace::current();
    EXPECT_FALSE(st.empty());
}

TEST_F(StacktraceTest, Current_SkipZero_IncludesCurrent) {
    stacktrace st = stacktrace::current(0, 10);
    EXPECT_FALSE(st.empty());
}

TEST_F(StacktraceTest, Current_MaxDepth_RespectsLimit) {
    stacktrace st = stacktrace::current(0, 3);
    EXPECT_LE(st.size(), 3u);
}

TEST_F(StacktraceTest, ToString_DefaultFormat_NonEmpty) {
    stacktrace st = stacktrace::current(0, 5);
    string result = st.to_string();
    EXPECT_FALSE(result.empty());
}

TEST_F(StacktraceTest, ToString_ShowSource_ContainsSourceInfo) {
    stacktrace st = stacktrace::current(0, 5);
    string result = st.to_string(stacktrace::FMT_SHOW_SOURCE);
    EXPECT_FALSE(result.empty());
    EXPECT_NE(result.find("#0"), string::npos);
}

TEST_F(StacktraceTest, ToString_NoAddress_OmitsAddress) {
    stacktrace st = stacktrace::current(0, 5);
    string with_addr = st.to_string();
    string without_addr = st.to_string(stacktrace::FMT_NO_ADDRESS);

    EXPECT_FALSE(with_addr.empty());
    EXPECT_FALSE(without_addr.empty());
    EXPECT_LE(without_addr.size(), with_addr.size());
}

TEST_F(StacktraceTest, ToString_CombinedFlags_NonEmpty) {
    stacktrace st = stacktrace::current(0, 5);
    string result = st.to_string(stacktrace::FMT_SHOW_SOURCE | stacktrace::FMT_NO_ADDRESS);
    EXPECT_FALSE(result.empty());
}

TEST_F(StacktraceTest, Frame_SourceFile_MultipleCalls_ReturnConsistent) {
    stacktrace st = stacktrace::current(0, 5);
    ASSERT_FALSE(st.empty());

    string src1 = st[0].source_file();
    string src2 = st[0].source_file();
    EXPECT_EQ(src1, src2);
}

TEST_F(StacktraceTest, Frame_SourceLine_MultipleCalls_ReturnConsistent) {
    stacktrace st = stacktrace::current(0, 5);
    ASSERT_FALSE(st.empty());

    size_t line1 = st[0].source_line();
    size_t line2 = st[0].source_line();
    EXPECT_EQ(line1, line2);
}

TEST_F(StacktraceTest, FormatFlags_EnumValues) {
    EXPECT_NE(stacktrace::FMT_DEFAULT, stacktrace::FMT_SHOW_SOURCE);
    EXPECT_NE(stacktrace::FMT_SHOW_SOURCE, stacktrace::FMT_NO_ADDRESS);
}

TEST_F(StacktraceTest, FromExceptionReturnsStack) {
    try {
        throw value_exception("test");
    } catch (...) {
        auto st = stacktrace::from_exception(current_exception());
        EXPECT_FALSE(st.empty());
        EXPECT_GT(st.size(), 1u);
    }
}

TEST_F(StacktraceTest, CurrentReturnsStack) {
    auto st = stacktrace::current();
    EXPECT_FALSE(st.empty());
}

TEST_F(StacktraceTest, NullFrameFormatsAsEmptyMarker) {
    const stacktrace::frame empty;
    EXPECT_EQ(empty.address(), nullptr);
    EXPECT_EQ(empty.name(), "<empty>");
    EXPECT_TRUE(empty.source_file().empty());
    EXPECT_EQ(empty.source_line(), 0u);
    EXPECT_EQ(empty.to_string(), "<empty>");
    const stacktrace::frame other(nullptr);
    EXPECT_TRUE(empty == other);
    EXPECT_FALSE(empty != other);
}

TEST_F(StacktraceTest, ShowSourceFormattingIncludesAtLocationWhenAvailable) {
    const stacktrace st = stacktrace::current(0, 64);
    bool has_source = false;
    for (const stacktrace::frame& frame: st) {
        if (!frame.source_file().empty()) {
            has_source = true;
            EXPECT_FALSE(frame.source_file().empty());
            break;
        }
    }
    if (!has_source) {
        GTEST_SKIP() << "debug info unavailable";
    }
    const string with_source = st.to_string(stacktrace::FMT_SHOW_SOURCE | stacktrace::FMT_NO_ADDRESS);
    EXPECT_NE(with_source.find(" at "), string::npos);
    EXPECT_EQ(with_source.find("0x"), string::npos);
    const string default_result = st.to_string();
    const string no_address = st.to_string(stacktrace::FMT_NO_ADDRESS);
    EXPECT_LT(no_address.size(), default_result.size());
    EXPECT_EQ((stacktrace::FMT_SHOW_SOURCE | stacktrace::FMT_NO_ADDRESS) & stacktrace::FMT_NO_ADDRESS,
              stacktrace::FMT_NO_ADDRESS);
}

TEST_F(StacktraceTest, FrameSymbolLookupIsStableAcrossRepeatedCalls) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto address = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&neforce::stacktrace::current));
    const stacktrace::frame frame(address);
    const string first = frame.name();
    const string second = frame.name();
    EXPECT_FALSE(first.empty());
    EXPECT_EQ(first, second);
    EXPECT_NE(first, "<unknown>");
    const string first_source = frame.source_file();
    const string second_source = frame.source_file();
    EXPECT_EQ(first_source, second_source);
    EXPECT_EQ(frame.source_line(), frame.source_line());
#endif
}

TEST_F(StacktraceTest, ExcessiveSkipAndZeroDepthYieldEmptyTrace) {
    const stacktrace skipped = stacktrace::current(100000, 4);
    EXPECT_TRUE(skipped.empty());
    EXPECT_EQ(skipped.size(), 0u);
    const stacktrace zero_depth = stacktrace::current(0, 0);
    EXPECT_TRUE(zero_depth.empty());
    EXPECT_EQ(zero_depth.to_string(), "");
}

TEST_F(StacktraceTest, DwarfResolverRejectsMissingAndInvalidModules) {
    inner::stacktrace_symbol symbol;
    symbol.name = "stale";
    EXPECT_FALSE(inner::resolve_stacktrace_symbol("/nonexistent/neforce/module.so", 0x401000, 0, symbol));
    EXPECT_TRUE(symbol.name.empty());
    EXPECT_FALSE(symbol.has_name);
    EXPECT_FALSE(symbol.has_location);
    EXPECT_FALSE(inner::resolve_stacktrace_symbol("/nonexistent/neforce/module.so", 0x401000, 0, symbol));

    const path short_file = write_module(temporary_module_name("short.bin"), byte_vector(32, 0));
    ASSERT_FALSE(short_file.empty());
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(short_file.to_string(), 0x401000, 0, symbol));
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(short_file.to_string(), 0x401000, 0, symbol));
    filesystem::remove(short_file);

    const byte_vector bad_magic(128, 0x11);
    const path magic_file = write_module(temporary_module_name("magic.bin"), bad_magic);
    ASSERT_FALSE(magic_file.empty());
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(magic_file.to_string(), 0x401000, 0, symbol));
    filesystem::remove(magic_file);
}

TEST_F(StacktraceTest, DwarfResolverExtractsElf64SymbolsAndHandlesPieBias) {
#ifdef NEFORCE_PLATFORM_POSIX
    const byte_vector module = elf64_module(true, 2, true, byte_vector());
    const path file = write_module(temporary_module_name("elf64.bin"), module);
    ASSERT_FALSE(file.empty());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401010, 0, symbol));
    EXPECT_TRUE(symbol.has_name);
    EXPECT_FALSE(symbol.has_location);
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401105, 0, symbol));
    EXPECT_EQ(symbol.name, "other");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.to_string(), 0x400000, 0, symbol));
    EXPECT_FALSE(symbol.has_name);
    EXPECT_FALSE(symbol.has_location);
    filesystem::remove(file);

    const byte_vector pie = elf64_module(true, 3, true, byte_vector());
    const path pie_file = write_module(temporary_module_name("elf64pie.bin"), pie);
    ASSERT_FALSE(pie_file.empty());
    inner::stacktrace_symbol pie_symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(pie_file.to_string(), 0x101010, 0x100000, pie_symbol));
    EXPECT_EQ(pie_symbol.name, "func");
    filesystem::remove(pie_file);

    const byte_vector big_endian = elf64_module(false, 2, true, byte_vector());
    const path be_file = write_module(temporary_module_name("elf64be.bin"), big_endian);
    ASSERT_FALSE(be_file.empty());
    inner::stacktrace_symbol be_symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(be_file.to_string(), 0x401001, 0, be_symbol));
    EXPECT_EQ(be_symbol.name, "func");
    filesystem::remove(be_file);
#endif
}

TEST_F(StacktraceTest, DwarfResolverExtractsElf32Symbols) {
#ifdef NEFORCE_PLATFORM_POSIX
    const byte_vector module = elf32_module();
    const path file = write_module(temporary_module_name("elf32.bin"), module);
    ASSERT_FALSE(file.empty());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401008, 0, symbol));
    EXPECT_TRUE(symbol.has_name);
    EXPECT_EQ(symbol.name, "func");
    filesystem::remove(file);
#endif
}

TEST_F(StacktraceTest, DwarfResolverRejectsMalformedElfHeadersAndSections) {
#ifdef NEFORCE_PLATFORM_POSIX
    const byte_vector base = elf64_module(true, 2, true, byte_vector());
    const size_t shoff = 40;
    const auto expect_rejected = [&](const char* name, const size_t offset, const uint64_t value, const size_t width) {
        byte_vector mutated = base;
        if (width == 2) {
            put_u16(mutated, offset, value, true);
        } else if (width == 4) {
            put_u32(mutated, offset, value, true);
        } else {
            put_u64(mutated, offset, value, true);
        }
        const path file = write_module(temporary_module_name(name), mutated);
        ASSERT_FALSE(file.empty());
        inner::stacktrace_symbol symbol;
        EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401000, 0, symbol));
        filesystem::remove(file);
    };
    expect_rejected("badclass.bin", 4, 3, 1);
    expect_rejected("baddata.bin", 5, 3, 1);
    expect_rejected("badentsize.bin", 58, 32, 2);
    expect_rejected("zeroshnum.bin", 60, 0, 2);
    expect_rejected("badshnum.bin", 60, 60000, 2);
    expect_rejected("badshoff.bin", 40, 0x100000, 8);
    expect_rejected("badshstrndx.bin", 62, 9, 2);

    byte_vector section_offset = base;
    uint64_t read_shoff = 0;
    for (size_t index = 0; index < 8; ++index) {
        read_shoff |= static_cast<uint64_t>(section_offset[shoff + index]) << (8 * index);
    }
    put_u64(section_offset, static_cast<size_t>(read_shoff + 64 + 24), 0x100000, true);
    const path offset_file = write_module(temporary_module_name("badnameoff.bin"), section_offset);
    ASSERT_FALSE(offset_file.empty());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(offset_file.to_string(), 0x401010, 0, symbol));
    filesystem::remove(offset_file);
#endif
}

TEST_F(StacktraceTest, DwarfResolverFallsBackToSymbolsWhenDebugInfoMalformed) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto expect_fallback = [](const char* name, const byte_vector& debug_info) {
        const byte_vector module = elf64_module(true, 2, true, debug_info);
        const path file = write_module(temporary_module_name(name), module);
        ASSERT_FALSE(file.empty());
        inner::stacktrace_symbol symbol;
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401010, 0, symbol));
        EXPECT_EQ(symbol.name, "func");
        EXPECT_FALSE(symbol.has_location);
        filesystem::remove(file);
    };
    expect_fallback("dwarf64.bin", byte_vector{0xFF, 0xFF, 0xFF, 0xFF});
    expect_fallback("dwarfres.bin", byte_vector{0xF0, 0xFF, 0xFF, 0xFF});
    expect_fallback("dwarfver.bin", byte_vector{8, 0, 0, 0, 6, 0, 0, 0, 0, 0, 8, 0});
    expect_fallback("dwarfunit.bin", byte_vector{8, 0, 0, 0, 4, 0, 0, 0, 0, 0, 8, 0});
    const byte_vector module = elf64_module(true, 2, true, byte_vector());
    const path file = write_module(temporary_module_name("nosym.bin"), elf64_module(true, 2, false, byte_vector()));
    ASSERT_FALSE(file.empty());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.to_string(), 0x401010, 0, symbol));
    filesystem::remove(file);
    static_cast<void>(module);
#endif
}

TEST_F(StacktraceTest, DwarfLineTableVersionsResolveLocations) {
#ifdef NEFORCE_PLATFORM_POSIX
    for (uint16_t version = 2; version <= 5; ++version) {
        test_debug_sections sections;
        test_dwarf_unit unit(true, version, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_string(test_at_comp_dir, "/src");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
        unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "func");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();

        test_line_table_spec line;
        line.version = version;
        line.address_size = 8;
        line.line_address_size = 8;
        line.tables = version >= 5 ? build_v5_line_tables("/src", "main.c", true) : build_v2_line_tables("main.c");
        line.program = build_test_line_program(0x1000, 8, true);
        sections.line = build_line_table(line);

        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file("line_versions", module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
        EXPECT_TRUE(symbol.has_name);
        EXPECT_EQ(symbol.name, "func");
        EXPECT_TRUE(symbol.has_location);
        EXPECT_EQ(symbol.file, "/src/main.c");
        EXPECT_EQ(symbol.line, 10u);
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1015, 0, symbol));
        EXPECT_TRUE(symbol.has_name);
        EXPECT_EQ(symbol.name, "func");
        EXPECT_TRUE(symbol.has_location);
        EXPECT_EQ(symbol.file, "/src/main.c");
        EXPECT_EQ(symbol.line, 12u);
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1025, 0, symbol));
        EXPECT_TRUE(symbol.has_name);
        EXPECT_EQ(symbol.name, "func");
        EXPECT_FALSE(symbol.has_location);
        EXPECT_TRUE(symbol.file.empty());
        EXPECT_EQ(symbol.line, 0u);
        EXPECT_TRUE(symbol_consistent(symbol));
    }
#endif
}

TEST_F(StacktraceTest, DwarfLineProgramCoversStandardAndExtendedOpcodes) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    byte_vector tables;
    tables.push_back(0);
    append_cstring_bytes(tables, "main.c");
    append_uleb_bytes(tables, 0);
    append_uleb_bytes(tables, 0);
    append_uleb_bytes(tables, 0);
    append_cstring_bytes(tables, "other.c");
    append_uleb_bytes(tables, 0);
    append_uleb_bytes(tables, 0);
    append_uleb_bytes(tables, 0);
    tables.push_back(0);

    byte_vector program = line_program_set_address(0x2000, 8, true);
    program.push_back(3);
    append_sleb_bytes(program, 9);
    program.push_back(5);
    append_uleb_bytes(program, 4);
    program.push_back(6);
    program.push_back(7);
    program.push_back(4);
    append_uleb_bytes(program, 2);
    program.push_back(1);
    program.push_back(3);
    append_sleb_bytes(program, 2);
    program.push_back(9);
    append_uint_bytes(program, 0x10, 2, true);
    program.push_back(1);
    program.push_back(8);
    program.push_back(16);
    program.push_back(2);
    append_uleb_bytes(program, 0x10);
    program.push_back(13);
    append_uleb_bytes(program, 7);
    program.push_back(14);
    append_uleb_bytes(program, 1);
    append_uleb_bytes(program, 2);
    program.push_back(15);
    program.push_back(10);
    program.push_back(11);
    program.push_back(12);
    append_uleb_bytes(program, 1);
    program.push_back(0);
    append_uleb_bytes(program, 2);
    program.push_back(4);
    append_uleb_bytes(program, 3);
    byte_vector define_file;
    define_file.push_back(3);
    append_cstring_bytes(define_file, "third.c");
    append_uleb_bytes(define_file, 0);
    append_uleb_bytes(define_file, 0);
    append_uleb_bytes(define_file, 0);
    program.push_back(0);
    append_uleb_bytes(program, define_file.size());
    append_bytes_to(program, define_file);
    program.push_back(4);
    append_uleb_bytes(program, 3);
    program.push_back(3);
    append_sleb_bytes(program, 1);
    program.push_back(1);
    program.push_back(2);
    append_uleb_bytes(program, 0x10);
    program.push_back(0);
    append_uleb_bytes(program, 1);
    program.push_back(1);

    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.opcode_base = 16;
    line.default_standard_lengths = false;
    line.standard_lengths = byte_vector{0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 1, 2, 0};
    line.tables = tables;
    line.program = program;
    sections.line = build_line_table(line);

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_opcodes", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/other.c");
    EXPECT_EQ(symbol.line, 10u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2015, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/other.c");
    EXPECT_EQ(symbol.line, 12u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2025, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/other.c");
    EXPECT_EQ(symbol.line, 7u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2035, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/third.c");
    EXPECT_EQ(symbol.line, 8u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2045, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineProgramUsesMaximumOperations) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x3000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x3000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    byte_vector program = line_program_set_address(0x3000, 8, true);
    program.push_back(3);
    append_sleb_bytes(program, 20);
    program.push_back(2);
    append_uleb_bytes(program, 5);
    program.push_back(1);
    program.push_back(16);
    program.push_back(27);
    program.push_back(27);
    program.push_back(27);
    program.push_back(2);
    append_uleb_bytes(program, 0x10);
    program.push_back(0);
    append_uleb_bytes(program, 1);
    program.push_back(1);

    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.maximum_operations = 4;
    line.tables = build_v2_line_tables("main.c");
    line.program = program;
    sections.line = build_line_table(line);

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_max_ops", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x3001, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 9u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x3005, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.line, 4u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x3002, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.line, 4u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x3020, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineLookupSelectsByAddressAndOrder) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x4000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x2000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x4000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x2000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    byte_vector program = line_program_set_address(0x5000, 8, true);
    program.push_back(3);
    append_sleb_bytes(program, 9);
    program.push_back(1);
    append_bytes_to(program, line_program_set_address(0x4F00, 8, true));
    program.push_back(3);
    append_sleb_bytes(program, 10);
    program.push_back(1);
    program.push_back(3);
    append_sleb_bytes(program, 1);
    program.push_back(1);
    append_bytes_to(program, line_program_set_address(0x4E00, 8, true));
    program.push_back(0);
    append_uleb_bytes(program, 1);
    program.push_back(1);

    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.tables = build_v2_line_tables("main.c");
    line.program = program;
    sections.line = build_line_table(line);

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_lookup_order", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x5500, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 10u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x5000, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.line, 10u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4F00, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.line, 21u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4A00, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineLookupRejectsSpecialRows) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x6000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x6000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    byte_vector tables;
    tables.push_back(1);
    append_line_v5_format(tables, 1, test_form_string);
    append_uleb_bytes(tables, 0);
    tables.push_back(2);
    append_line_v5_format(tables, 1, test_form_string);
    append_line_v5_format(tables, 2, test_form_data1);
    append_uleb_bytes(tables, 2);
    append_cstring_bytes(tables, "");
    tables.push_back(0);
    append_cstring_bytes(tables, "main.c");
    tables.push_back(0);

    byte_vector program = line_program_set_address(0x6000, 8, true);
    program.push_back(1);
    program.push_back(4);
    append_uleb_bytes(program, 0);
    append_bytes_to(program, line_program_set_address(0x6100, 8, true));
    program.push_back(3);
    append_sleb_bytes(program, 4);
    program.push_back(1);
    program.push_back(4);
    append_uleb_bytes(program, 1);
    append_bytes_to(program, line_program_set_address(0x6200, 8, true));
    program.push_back(3);
    append_sleb_bytes(program, -5);
    program.push_back(1);
    program.push_back(3);
    append_sleb_bytes(program, 5);
    append_bytes_to(program, line_program_set_address(0x6300, 8, true));
    program.push_back(4);
    append_uleb_bytes(program, 5);
    program.push_back(1);
    append_bytes_to(program, line_program_set_address(0x6350, 8, true));
    program.push_back(4);
    append_uleb_bytes(program, 2);
    program.push_back(1);
    append_bytes_to(program, line_program_set_address(0x6400, 8, true));
    program.push_back(0);
    append_uleb_bytes(program, 1);
    program.push_back(1);

    test_line_table_spec line;
    line.version = 5;
    line.address_size = 8;
    line.line_address_size = 8;
    line.tables = tables;
    line.program = program;
    sections.line = build_line_table(line);

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_lookup_rejects", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x6005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "main.c");
    EXPECT_EQ(symbol.line, 1u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x6105, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x6205, 0, symbol));
    EXPECT_FALSE(symbol.has_location);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x6305, 0, symbol));
    EXPECT_FALSE(symbol.has_location);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x6355, 0, symbol));
    EXPECT_FALSE(symbol.has_location);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x6450, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineProgramV5IgnoresDefineFileAndTrailingBytes) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x7000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x2000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x7000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x2000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    byte_vector program = line_program_set_address(0x7000, 8, true);
    program.push_back(1);
    program.push_back(0);
    append_uleb_bytes(program, 1);
    program.push_back(3);
    append_bytes_to(program, line_program_set_address(0x7100, 8, true));
    program.push_back(3);
    append_sleb_bytes(program, 2);
    program.push_back(1);
    append_bytes_to(program, line_program_set_address(0x7200, 8, true));
    program.push_back(0);
    append_uleb_bytes(program, 1);
    program.push_back(1);

    test_line_table_spec line;
    line.version = 5;
    line.address_size = 8;
    line.line_address_size = 8;
    line.tables = build_v5_line_tables("/src", "main.c", true);
    line.program = program;
    sections.line = build_line_table(line);
    byte_vector trailing = line_program_set_address(0x8000, 8, true);
    trailing.push_back(1);
    append_bytes_to(sections.line, trailing);

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_v5_trailing", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x7105, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 3u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x8050, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineTableMalformedHeadersRejected) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_line_table_spec valid_spec;
    valid_spec.version = 4;
    valid_spec.address_size = 8;
    valid_spec.tables = build_v2_line_tables("main.c");
    valid_spec.program = build_test_line_program(0x1000, 8, true);
    const byte_vector valid_line = build_line_table(valid_spec);
    const auto expect_rejected = [](const char* tag, const byte_vector& line_bytes, const uint64_t stmt_list) {
        const test_debug_sections sections = make_line_test_sections(line_bytes, stmt_list);
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1010, 0, symbol));
        EXPECT_EQ(symbol.name, "func");
        EXPECT_FALSE(symbol.has_location);
        EXPECT_TRUE(symbol_consistent(symbol));
    };
    expect_rejected("line_missing", byte_vector(), 0);
    expect_rejected("line_offset", valid_line, 4096);

    byte_vector marker_length = valid_line;
    patch_test_uint(marker_length, 0, 4, 0xFFFFFFF0ULL, true);
    expect_rejected("line_marker", marker_length, 0);
    byte_vector oversized_length = valid_line;
    patch_test_uint(oversized_length, 0, 4, valid_line.size() + 16, true);
    expect_rejected("line_oversized", oversized_length, 0);

    test_line_table_spec line;
    line.version = 1;
    line.tables = build_v2_line_tables("main.c");
    line.program = build_test_line_program(0x1000, 8, true);
    expect_rejected("line_version_low", build_line_table(line), 0);
    line.version = 6;
    expect_rejected("line_version_high", build_line_table(line), 0);

    line.version = 4;
    line.tables = build_v2_line_tables("main.c");
    line.program = build_test_line_program(0x1000, 8, true);
    line.override_header_length = true;
    line.header_length = 0x1000;
    expect_rejected("line_header_big", build_line_table(line), 0);
    line.header_length = 0;
    expect_rejected("line_header_zero", build_line_table(line), 0);
    line.override_header_length = false;
    line.maximum_operations = 0;
    expect_rejected("line_max_ops_zero", build_line_table(line), 0);
    line.maximum_operations = 1;
    line.line_range = 0;
    expect_rejected("line_range_zero", build_line_table(line), 0);
    line.line_range = 14;
    line.opcode_base = 0;
    expect_rejected("line_opcode_zero", build_line_table(line), 0);
    line.opcode_base = 33;
    expect_rejected("line_opcode_high", build_line_table(line), 0);
    line.opcode_base = 13;

    test_line_table_spec v5;
    v5.version = 5;
    v5.address_size = 8;
    v5.line_address_size = 8;
    v5.tables = byte_vector{0};
    expect_rejected("line_v5_dir_format_zero", build_line_table(v5), 0);
    v5.tables.clear();
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, test_form_string);
    append_uleb_bytes(v5.tables, 0);
    v5.tables.push_back(0);
    expect_rejected("line_v5_file_format_zero", build_line_table(v5), 0);
    v5.tables.clear();
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, test_form_string);
    append_uleb_bytes(v5.tables, 65536);
    expect_rejected("line_v5_dir_count_high", build_line_table(v5), 0);
    v5.tables.clear();
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, test_form_string);
    append_uleb_bytes(v5.tables, 0);
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, test_form_string);
    append_uleb_bytes(v5.tables, 65536);
    expect_rejected("line_v5_file_count_high", build_line_table(v5), 0);
    v5.tables.clear();
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 2, test_form_data1);
    append_uleb_bytes(v5.tables, 1);
    v5.tables.push_back(0);
    expect_rejected("line_v5_dir_no_path", build_line_table(v5), 0);
    v5.tables.clear();
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, test_form_string);
    append_uleb_bytes(v5.tables, 0);
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 2, test_form_data1);
    append_uleb_bytes(v5.tables, 1);
    v5.tables.push_back(0);
    expect_rejected("line_v5_file_no_path", build_line_table(v5), 0);
    v5.tables.clear();
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, 0x2b);
    append_uleb_bytes(v5.tables, 1);
    v5.tables.push_back(0);
    expect_rejected("line_v5_unknown_form", build_line_table(v5), 0);
    v5.tables.clear();
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, test_form_line_strp);
    append_uleb_bytes(v5.tables, 1);
    append_uint_bytes(v5.tables, 0, 4, true);
    expect_rejected("line_v5_missing_line_str", build_line_table(v5), 0);
    v5.tables.clear();
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, test_form_strp);
    append_uleb_bytes(v5.tables, 1);
    append_uint_bytes(v5.tables, 0, 4, true);
    expect_rejected("line_v5_missing_str", build_line_table(v5), 0);
    v5.tables.clear();
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, test_form_string);
    append_uleb_bytes(v5.tables, 0);
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, test_form_string);
    append_uleb_bytes(v5.tables, 0);
    expect_rejected("line_v5_empty_table", build_line_table(v5), 0);
    v5.tables.clear();
    v5.tables.push_back(1);
    append_line_v5_format(v5.tables, 1, test_form_block);
    append_uleb_bytes(v5.tables, 1);
    append_uleb_bytes(v5.tables, 10000);
    expect_rejected("line_v5_block_too_large", build_line_table(v5), 0);

    line.version = 4;
    line.tables.clear();
    line.tables.push_back(0);
    append_cstring_bytes(line.tables, "main.c");
    append_uleb_bytes(line.tables, 5);
    append_uleb_bytes(line.tables, 0);
    append_uleb_bytes(line.tables, 0);
    line.tables.push_back(0);
    line.program = build_test_line_program(0x1000, 8, true);
    expect_rejected("line_v4_dir_index_high", build_line_table(line), 0);
    line.tables.clear();
    line.tables.push_back(0);
    append_cstring_bytes(line.tables, "main.c");
    append_uleb_bytes(line.tables, 1);
    append_uleb_bytes(line.tables, 0);
    append_uleb_bytes(line.tables, 0);
    line.tables.push_back(0);
    line.program.clear();
    expect_rejected("line_v4_dir_index_equal", build_line_table(line), 0);
    line.tables = byte_vector{'a', 'b', 'c'};
    line.program.clear();
    expect_rejected("line_v4_dir_unterminated", build_line_table(line), 0);
    expect_rejected("line_dwarf64_short", byte_vector{0xFF, 0xFF, 0xFF, 0xFF}, 0);
    expect_rejected("line_dwarf64_wrap",
                    byte_vector{0xFF, 0xFF, 0xFF, 0xFF, 0xF4, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, 0);
#endif
}

TEST_F(StacktraceTest, DwarfLineTableV5EntryFormsResolveLocation) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    const byte_vector tables = build_v5_all_forms_tables(sections);
    test_line_table_spec line;
    line.version = 5;
    line.address_size = 8;
    line.line_address_size = 8;
    line.tables = tables;
    byte_vector program = line_program_set_address(0x9000, 8, true);
    program.push_back(3);
    append_sleb_bytes(program, 4);
    program.push_back(1);
    append_bytes_to(program, line_program_set_address(0x9100, 8, true));
    program.push_back(0);
    append_uleb_bytes(program, 1);
    program.push_back(1);
    line.program = program;
    sections.line = build_line_table(line);

    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/unused");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x9000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x9000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_v5_forms", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x9005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "strdir/main.c");
    EXPECT_EQ(symbol.line, 5u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x9105, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineTableV5PathsResolve) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto expect_path = [](const char* tag, const byte_vector& tables, const uint64_t address,
                                const string& expected_file) {
        test_debug_sections sections;
        test_dwarf_unit unit(true, 4, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_string(test_at_comp_dir, "/src");
        unit.attribute_number(test_at_low_pc, test_form_addr, address);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
        unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "func");
        unit.attribute_number(test_at_low_pc, test_form_addr, address);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
        test_line_table_spec line;
        line.version = 5;
        line.address_size = 8;
        line.line_address_size = 8;
        line.tables = tables;
        byte_vector program = line_program_set_address(address, 8, true);
        program.push_back(1);
        append_bytes_to(program, line_program_set_address(address + 0x100, 8, true));
        program.push_back(0);
        append_uleb_bytes(program, 1);
        program.push_back(1);
        line.program = program;
        sections.line = build_line_table(line);
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), address + 5, 0, symbol));
        EXPECT_EQ(symbol.name, "func");
        EXPECT_TRUE(symbol.has_location);
        EXPECT_EQ(symbol.file, expected_file);
        EXPECT_EQ(symbol.line, 1u);
    };

    byte_vector absolute_tables;
    absolute_tables.push_back(1);
    append_line_v5_format(absolute_tables, 1, test_form_string);
    append_uleb_bytes(absolute_tables, 0);
    absolute_tables.push_back(2);
    append_line_v5_format(absolute_tables, 1, test_form_string);
    append_line_v5_format(absolute_tables, 2, test_form_data1);
    append_uleb_bytes(absolute_tables, 2);
    append_cstring_bytes(absolute_tables, "dummy.c");
    absolute_tables.push_back(0);
    append_cstring_bytes(absolute_tables, "/abs/main.c");
    absolute_tables.push_back(0);
    expect_path("line_v5_abs_path", absolute_tables, 0x9200, "/abs/main.c");

    byte_vector fallback_tables;
    fallback_tables.push_back(1);
    append_line_v5_format(fallback_tables, 1, test_form_string);
    append_uleb_bytes(fallback_tables, 1);
    append_cstring_bytes(fallback_tables, "/dir");
    fallback_tables.push_back(2);
    append_line_v5_format(fallback_tables, 1, test_form_string);
    append_line_v5_format(fallback_tables, 2, test_form_data1);
    append_uleb_bytes(fallback_tables, 2);
    append_cstring_bytes(fallback_tables, "dummy.c");
    fallback_tables.push_back(1);
    append_cstring_bytes(fallback_tables, "fallback.c");
    fallback_tables.push_back(1);
    expect_path("line_v5_comp_dir_fallback", fallback_tables, 0x9400, "/src/fallback.c");
#endif
}

TEST_F(StacktraceTest, DwarfLineTableV5AddressSizeOverride) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto expect_address = [](const char* tag, const uint8_t line_address_size, const uint8_t program_address_size,
                                   const uint64_t address) {
        test_debug_sections sections;
        test_dwarf_unit unit(true, 4, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_string(test_at_comp_dir, "/src");
        unit.attribute_number(test_at_low_pc, test_form_addr, address);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
        unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "func");
        unit.attribute_number(test_at_low_pc, test_form_addr, address);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
        test_line_table_spec line;
        line.version = 5;
        line.address_size = 8;
        line.line_address_size = line_address_size;
        line.tables = build_v5_line_tables("/src", "main.c", true);
        line.program = line_program_set_address(address, program_address_size, true);
        line.program.push_back(1);
        sections.line = build_line_table(line);
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), address + 5, 0, symbol));
        EXPECT_EQ(symbol.name, "func");
        EXPECT_TRUE(symbol.has_location);
        EXPECT_EQ(symbol.file, "/src/main.c");
        EXPECT_EQ(symbol.line, 1u);
    };
    expect_address("line_v5_addr_override", 4, 4, 0x9600);
    expect_address("line_v5_addr_default", 0, 8, 0x9800);
#endif
}

TEST_F(StacktraceTest, DwarfLineTableOpcodeBaseBoundaries) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x5000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x5000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.opcode_base = 1;
    line.line_base = 0;
    line.line_range = 1;
    line.tables = build_v2_line_tables("main.c");
    line.program = line_program_set_address(0x5000, 8, true);
    line.program.push_back(1);
    sections.line = build_line_table(line);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_opcode_base_one", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x5005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 1u);

    test_debug_sections wide_sections;
    test_dwarf_unit wide_unit(true, 4, 8);
    wide_unit.begin_node(test_tag_compile_unit, true);
    wide_unit.attribute_string(test_at_name, "unit");
    wide_unit.attribute_string(test_at_comp_dir, "/src");
    wide_unit.attribute_number(test_at_low_pc, test_form_addr, 0x5200);
    wide_unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    wide_unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    wide_unit.begin_node(test_tag_subprogram, false);
    wide_unit.attribute_string(test_at_name, "func");
    wide_unit.attribute_number(test_at_low_pc, test_form_addr, 0x5200);
    wide_unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    wide_unit.end_node();
    wide_unit.end_node();
    wide_sections.info = wide_unit.finish();
    wide_sections.abbrev = wide_unit.abbrev_bytes();
    test_line_table_spec wide;
    wide.version = 4;
    wide.address_size = 8;
    wide.opcode_base = 32;
    wide.tables = build_v2_line_tables("main.c");
    wide.program = line_program_set_address(0x5200, 8, true);
    wide.program.push_back(3);
    append_sleb_bytes(wide.program, 4);
    wide.program.push_back(1);
    wide_sections.line = build_line_table(wide);
    const test_module wide_module = build_debug_module(wide_sections, vector<test_symbol>(), true, true, 2);
    test_module_file wide_file("line_opcode_base_high", wide_module.data);
    ASSERT_TRUE(wide_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(wide_file.path_string(), 0x5205, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 5u);
#endif
}

TEST_F(StacktraceTest, DwarfInfoFormsAndReferencesResolveSymbols) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    build_forms_fixture(sections);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("dwarf_forms", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 10u);
    const auto expect_name = [&](const uint64_t address, const char* expected) {
        inner::stacktrace_symbol resolved;
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), address, 0, resolved));
        EXPECT_TRUE(resolved.has_name);
        EXPECT_EQ(resolved.name, expected);
        EXPECT_FALSE(resolved.has_location);
        EXPECT_TRUE(symbol_consistent(resolved));
    };
    expect_name(0x1105, "linked");
    expect_name(0x1205, "mips_link");
    expect_name(0x1305, "spec_name");
    expect_name(0x1405, "origin_link");
    expect_name(0x1505, "strx0");
    expect_name(0x1605, "strx1");
    expect_name(0x1705, "strx2");
    expect_name(0x1805, "strx3");
    expect_name(0x1905, "strx4");
    expect_name(0x1A05, "strx5");
    expect_name(0x1B05, "strp_name");
    expect_name(0x1C05, "line_name");
    expect_name(0x1E05, "origin_fallback");
    expect_name(0x2005, "addrx");
    expect_name(0x2105, "addrx1");
    expect_name(0x2205, "addrx2");
    expect_name(0x2305, "addrx3");
    expect_name(0x2405, "addrx4");
    expect_name(0x2505, "addrx5");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1D05, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1F05, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfInfoTruncationNeverYieldsInconsistentSymbol) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections fixture;
    build_forms_fixture(fixture);
    for (size_t cut = 0; cut < fixture.info.size(); ++cut) {
        test_debug_sections sections = fixture;
        sections.info = truncate_dwarf_info(fixture.info, cut, true, false);
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file("info_trunc", module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol);
        EXPECT_TRUE(symbol_consistent(symbol)) << "cut=" << cut;
        if (symbol.has_name) {
            EXPECT_EQ(symbol.name, "func") << "cut=" << cut;
        }
        if (symbol.has_location) {
            EXPECT_EQ(symbol.file, "/src/main.c") << "cut=" << cut;
            EXPECT_EQ(symbol.line, 10u) << "cut=" << cut;
        }
    }
#endif
}

TEST_F(StacktraceTest, DwarfLineTruncationNeverYieldsInconsistentLocation) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.opcode_base = 16;
    line.default_standard_lengths = false;
    line.standard_lengths = byte_vector{0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 1, 2, 0};
    line.tables = build_rich_v4_tables();
    line.program = build_rich_v4_program();
    const byte_vector full = build_line_table(line);
    test_debug_sections unit_fixture;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    unit.end_node();
    unit.end_node();
    unit_fixture.info = unit.finish();
    unit_fixture.abbrev = unit.abbrev_bytes();
    for (size_t cut = 0; cut < full.size(); ++cut) {
        test_debug_sections sections = unit_fixture;
        sections.line = truncate_dwarf_line(full, cut, true, 4, false);
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file("line_trunc", module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        inner::resolve_stacktrace_symbol(file.path_string(), 0x2005, 0, symbol);
        EXPECT_TRUE(symbol_consistent(symbol)) << "cut=" << cut;
        EXPECT_TRUE(symbol.has_name) << "cut=" << cut;
        EXPECT_EQ(symbol.name, "func") << "cut=" << cut;
        if (symbol.has_location) {
            EXPECT_EQ(symbol.file, "/src/other.c") << "cut=" << cut;
            EXPECT_EQ(symbol.line, 10u) << "cut=" << cut;
        }
    }
#endif
}

TEST_F(StacktraceTest, DwarfLineV5TruncationNeverYieldsInconsistentLocation) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections base_sections;
    test_line_table_spec line;
    line.version = 5;
    line.address_size = 8;
    line.line_address_size = 8;
    line.tables = build_v5_all_forms_tables(base_sections);
    byte_vector program = line_program_set_address(0x9000, 8, true);
    program.push_back(3);
    append_sleb_bytes(program, 4);
    program.push_back(1);
    program.push_back(0);
    append_uleb_bytes(program, 1);
    program.push_back(3);
    append_bytes_to(program, line_program_set_address(0xA000, 8, true));
    program.push_back(0);
    append_uleb_bytes(program, 1);
    program.push_back(1);
    line.program = program;
    const byte_vector full = build_line_table(line);
    for (size_t cut = 0; cut < full.size(); ++cut) {
        test_debug_sections sections;
        sections.str = base_sections.str;
        sections.line_str = base_sections.line_str;
        sections.line = truncate_dwarf_line(full, cut, true, 5, false);
        test_dwarf_unit unit(true, 4, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_string(test_at_comp_dir, "/unused");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x9000);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x2000);
        unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "func");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x9000);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x2000);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file("line_v5_trunc", module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        inner::resolve_stacktrace_symbol(file.path_string(), 0x9005, 0, symbol);
        EXPECT_TRUE(symbol_consistent(symbol)) << "cut=" << cut;
        EXPECT_TRUE(symbol.has_name) << "cut=" << cut;
        EXPECT_EQ(symbol.name, "func") << "cut=" << cut;
        if (symbol.has_location) {
            EXPECT_EQ(symbol.file, "strdir/main.c") << "cut=" << cut;
            EXPECT_EQ(symbol.line, 5u) << "cut=" << cut;
        }
    }
#endif
}

TEST_F(StacktraceTest, DwarfDebugRangesResolveUnitAndDieRanges) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    byte_vector ranges;
    append_uint_bytes(ranges, ~static_cast<uint64_t>(0), 8, true);
    append_uint_bytes(ranges, 0x2100, 8, true);
    append_uint_bytes(ranges, 0, 8, true);
    append_uint_bytes(ranges, 0x100, 8, true);
    append_uint_bytes(ranges, ~static_cast<uint64_t>(0), 8, true);
    append_uint_bytes(ranges, ~static_cast<uint64_t>(0), 8, true);
    append_uint_bytes(ranges, 0, 8, true);
    append_uint_bytes(ranges, 0x200, 8, true);
    sections.ranges = ranges;

    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "ranged");
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 48);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("ranges_unit_die", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2100, 0, symbol));
    EXPECT_EQ(symbol.name, "ranged");
    EXPECT_FALSE(symbol.has_location);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2150, 0, symbol));
    EXPECT_EQ(symbol.name, "ranged");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2200, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2080, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x20FF, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfDebugRangesAddressSizeFourResolves) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    byte_vector ranges;
    append_uint_bytes(ranges, 0xFFFFFFFFULL, 4, true);
    append_uint_bytes(ranges, 0x2100, 4, true);
    append_uint_bytes(ranges, 0, 4, true);
    append_uint_bytes(ranges, 0x100, 4, true);
    append_uint_bytes(ranges, 0xFFFFFFFFULL, 4, true);
    append_uint_bytes(ranges, 0xFFFFFFFFULL, 4, true);
    sections.ranges = ranges;

    test_dwarf_unit unit(true, 4, 4);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "ranged");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2100);
    unit.attribute_number(test_at_high_pc, test_form_data2, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("ranges_size_four", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2100, 0, symbol));
    EXPECT_EQ(symbol.name, "ranged");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2200, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfDebugRangesEntryLimit) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    byte_vector ranges;
    ranges.reserve(4097U * 16U);
    for (size_t index = 0; index < 4096; ++index) {
        append_uint_bytes(ranges, 0x1000, 8, true);
        append_uint_bytes(ranges, 0x1001, 8, true);
    }
    append_uint_bytes(ranges, 0x2000, 8, true);
    append_uint_bytes(ranges, 0x2010, 8, true);
    sections.ranges = ranges;

    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "ranged_limit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("ranges_limit", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfRnglistsResolveAllEntryKinds) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    byte_vector addr(8, 0);
    append_uint_bytes(addr, 0x30A0, 8, true);
    append_uint_bytes(addr, 0x30B0, 8, true);
    append_uint_bytes(addr, 0x30D0, 8, true);
    append_uint_bytes(addr, 0x30E0, 8, true);
    sections.addr = addr;

    byte_vector rnglists;
    rnglists.push_back(test_lle_base_address);
    append_uint_bytes(rnglists, 0x3000, 8, true);
    rnglists.push_back(test_lle_offset_pair);
    append_uleb_bytes(rnglists, 0x10);
    append_uleb_bytes(rnglists, 0x20);
    rnglists.push_back(test_lle_start_end);
    append_uint_bytes(rnglists, 0x3050, 8, true);
    append_uint_bytes(rnglists, 0x3060, 8, true);
    rnglists.push_back(test_lle_start_length);
    append_uint_bytes(rnglists, 0x3080, 8, true);
    append_uleb_bytes(rnglists, 0x10);
    rnglists.push_back(test_lle_base_addressx);
    append_uleb_bytes(rnglists, 0);
    rnglists.push_back(test_lle_startx_length);
    append_uleb_bytes(rnglists, 1);
    append_uleb_bytes(rnglists, 0x10);
    rnglists.push_back(test_lle_startx_endx);
    append_uleb_bytes(rnglists, 2);
    append_uleb_bytes(rnglists, 3);
    rnglists.push_back(test_lle_end_of_list);
    sections.rnglists = rnglists;

    test_dwarf_unit unit(true, 5, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x3000);
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "rng");
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("rnglists_entries", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    const uint64_t inside[] = {0x3010, 0x3018, 0x3050, 0x3058, 0x3080, 0x3088, 0x30B0, 0x30B8, 0x30D0, 0x30D8};
    for (const uint64_t address: inside) {
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), address, 0, symbol));
        EXPECT_EQ(symbol.name, "rng") << "address=" << address;
        EXPECT_FALSE(symbol.has_location);
    }
    const uint64_t outside[] = {0x3005, 0x3020, 0x3060, 0x3090, 0x30C0, 0x30E0, 0x3200};
    for (const uint64_t address: outside) {
        EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), address, 0, symbol)) << "address=" << address;
        EXPECT_TRUE(symbol_consistent(symbol));
    }
#endif
}

TEST_F(StacktraceTest, DwarfRnglistIndexResolvesOffsets) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    byte_vector rnglists(12, 0);
    patch_test_uint(rnglists, 8, 4, 4, true);
    rnglists.push_back(test_lle_start_end);
    append_uint_bytes(rnglists, 0x4000, 8, true);
    append_uint_bytes(rnglists, 0x4100, 8, true);
    rnglists.push_back(test_lle_end_of_list);
    sections.rnglists = rnglists;

    test_dwarf_unit unit(true, 5, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_rnglists_base, test_form_data4, 8);
    unit.attribute_number(test_at_ranges, test_form_rnglistx, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "rng");
    unit.attribute_number(test_at_ranges, test_form_rnglistx, 0);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("rnglistx_base", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4050, 0, symbol));
    EXPECT_EQ(symbol.name, "rng");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4100, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));

    test_debug_sections edge_sections;
    byte_vector edge;
    edge.push_back(test_lle_offset_pair);
    append_uleb_bytes(edge, 0x100);
    append_uleb_bytes(edge, 0x200);
    edge.resize(12, 0);
    append_uint_bytes(edge, 0, 4, true);
    edge_sections.rnglists = edge;
    test_dwarf_unit edge_unit(true, 5, 8);
    edge_unit.begin_node(test_tag_compile_unit, true);
    edge_unit.attribute_string(test_at_name, "unit");
    edge_unit.attribute_number(test_at_rnglists_base, test_form_data4, 0);
    edge_unit.attribute_number(test_at_ranges, test_form_rnglistx, 3);
    edge_unit.begin_node(test_tag_subprogram, false);
    edge_unit.attribute_string(test_at_name, "rng");
    edge_unit.attribute_number(test_at_ranges, test_form_rnglistx, 3);
    edge_unit.end_node();
    edge_unit.end_node();
    edge_sections.info = edge_unit.finish();
    edge_sections.abbrev = edge_unit.abbrev_bytes();
    const test_module edge_module = build_debug_module(edge_sections, vector<test_symbol>(), true, true, 2);
    test_module_file edge_file("rnglistx_edge", edge_module.data);
    ASSERT_TRUE(edge_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(edge_file.path_string(), 0x150, 0, symbol));
    EXPECT_EQ(symbol.name, "rng");
    EXPECT_FALSE(symbol.has_location);
#endif
}

TEST_F(StacktraceTest, DwarfRnglistsEntryLimit) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    byte_vector rnglists;
    rnglists.reserve(4097U * 5U);
    for (size_t index = 0; index < 4096; ++index) {
        rnglists.push_back(test_lle_offset_pair);
        append_uleb_bytes(rnglists, 0x1000);
        append_uleb_bytes(rnglists, 0x1001);
    }
    rnglists.push_back(test_lle_offset_pair);
    append_uleb_bytes(rnglists, 0x2000);
    append_uleb_bytes(rnglists, 0x2010);
    sections.rnglists = rnglists;

    test_dwarf_unit unit(true, 5, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "rng_limit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("rnglists_limit", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfRnglistsFallsBackToDebugRanges) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    byte_vector ranges;
    append_uint_bytes(ranges, 0, 8, true);
    append_uint_bytes(ranges, 0x100, 8, true);
    append_uint_bytes(ranges, ~static_cast<uint64_t>(0), 8, true);
    append_uint_bytes(ranges, ~static_cast<uint64_t>(0), 8, true);
    sections.ranges = ranges;

    test_dwarf_unit unit(true, 5, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x5000);
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "rng");
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("rnglists_fallback", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x5050, 0, symbol));
    EXPECT_EQ(symbol.name, "rng");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x5150, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfRnglistsUnknownEntryRejected) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    sections.rnglists = byte_vector{0x08};
    test_dwarf_unit unit(true, 5, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "rng");
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("rnglists_unknown", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x100, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfRnglistsTruncationNeverYieldsInconsistentSymbol) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections base;
    byte_vector addr(8, 0);
    append_uint_bytes(addr, 0x30A0, 8, true);
    append_uint_bytes(addr, 0x30B0, 8, true);
    append_uint_bytes(addr, 0x30D0, 8, true);
    append_uint_bytes(addr, 0x30E0, 8, true);
    base.addr = addr;
    byte_vector rnglists;
    rnglists.push_back(test_lle_base_address);
    append_uint_bytes(rnglists, 0x3000, 8, true);
    rnglists.push_back(test_lle_offset_pair);
    append_uleb_bytes(rnglists, 0x10);
    append_uleb_bytes(rnglists, 0x20);
    rnglists.push_back(test_lle_start_end);
    append_uint_bytes(rnglists, 0x3050, 8, true);
    append_uint_bytes(rnglists, 0x3060, 8, true);
    rnglists.push_back(test_lle_start_length);
    append_uint_bytes(rnglists, 0x3080, 8, true);
    append_uleb_bytes(rnglists, 0x10);
    rnglists.push_back(test_lle_base_addressx);
    append_uleb_bytes(rnglists, 0);
    rnglists.push_back(test_lle_startx_length);
    append_uleb_bytes(rnglists, 1);
    append_uleb_bytes(rnglists, 0x10);
    rnglists.push_back(test_lle_startx_endx);
    append_uleb_bytes(rnglists, 2);
    append_uleb_bytes(rnglists, 3);
    rnglists.push_back(test_lle_end_of_list);
    base.rnglists = rnglists;

    test_dwarf_unit unit(true, 5, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x3000);
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "rng");
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.end_node();
    unit.end_node();
    base.info = unit.finish();
    base.abbrev = unit.abbrev_bytes();

    for (size_t cut = 0; cut < rnglists.size(); ++cut) {
        test_debug_sections sections = base;
        sections.rnglists = truncate_bytes(rnglists, cut);
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file("rnglists_trunc", module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        inner::resolve_stacktrace_symbol(file.path_string(), 0x30D8, 0, symbol);
        EXPECT_TRUE(symbol_consistent(symbol)) << "cut=" << cut;
        if (symbol.has_name) {
            EXPECT_EQ(symbol.name, "rng") << "cut=" << cut;
        }
        EXPECT_FALSE(symbol.has_location) << "cut=" << cut;
    }
#endif
}

TEST_F(StacktraceTest, DwarfScanSelectsDeepestAndFirstMatchingSubprogram) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x2000);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "first");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "second");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, true);
    unit.attribute_string(test_at_name, "outer");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1100);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.begin_node(test_tag_inlined_subroutine, false);
    unit.attribute_string(test_at_name, "inner");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1100);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "outside");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("scan_depth", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1050, 0, symbol));
    EXPECT_EQ(symbol.name, "first");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1150, 0, symbol));
    EXPECT_EQ(symbol.name, "inner");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2050, 0, symbol));
    EXPECT_EQ(symbol.name, "outside");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x3050, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfScanStopsAtClosedRootTree) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x2000);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "child");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "ghost");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1500);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("scan_closed", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1550, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfScanBreaksOnUnknownAbbrevCode) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x2000);
    unit.append_raw(byte_vector{99});
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("scan_unknown_code", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1050, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfResolverReturnsLocationWithoutName) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.tables = build_v2_line_tables("main.c");
    line.program = build_test_line_program(0x1000, 8, true);
    sections.line = build_line_table(line);

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("location_only", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_FALSE(symbol.has_name);
    EXPECT_TRUE(symbol.name.empty());
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 10u);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfDieNameRecursionDepthBoundary) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x3000);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 100);
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    for (uint64_t index = 0; index < 8; ++index) {
        unit.begin_node(test_tag_subprogram, false, 100 + index);
        unit.attribute_ref(test_at_specification, test_form_ref4, 101 + index);
        unit.end_node();
    }
    unit.begin_node(test_tag_subprogram, false, 108);
    unit.attribute_string(test_at_name, "deep_ok");
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 200);
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1200);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    for (uint64_t index = 0; index < 9; ++index) {
        unit.begin_node(test_tag_subprogram, false, 200 + index);
        unit.attribute_ref(test_at_specification, test_form_ref4, 201 + index);
        unit.end_node();
    }
    unit.begin_node(test_tag_subprogram, false, 209);
    unit.attribute_string(test_at_name, "too_deep");
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("die_depth", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1050, 0, symbol));
    EXPECT_EQ(symbol.name, "deep_ok");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1250, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfUnitSkipsInvalidVersionsAndZeroAddressSize) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_dwarf_unit low_unit(true, 1, 8);
    low_unit.begin_node(test_tag_compile_unit, false);
    low_unit.end_node();
    test_dwarf_unit high_unit(true, 6, 8);
    high_unit.begin_node(test_tag_compile_unit, false);
    high_unit.end_node();
    test_dwarf_unit zero_unit(true, 4, 0);
    zero_unit.begin_node(test_tag_compile_unit, false);
    zero_unit.end_node();
    test_dwarf_unit valid(true, 4, 8);
    valid.begin_node(test_tag_compile_unit, true);
    valid.attribute_string(test_at_name, "unit");
    valid.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    valid.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    valid.begin_node(test_tag_subprogram, false);
    valid.attribute_string(test_at_name, "func");
    valid.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    valid.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    valid.end_node();
    valid.end_node();
    test_debug_sections sections;
    sections.info = low_unit.finish();
    append_bytes_to(sections.info, high_unit.finish());
    append_bytes_to(sections.info, zero_unit.finish());
    append_bytes_to(sections.info, valid.finish());
    sections.abbrev = valid.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("unit_versions_skip", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfUnitV5TypeAndSkeletonHeaders) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    byte_vector info;
    byte_vector abbrev;
    const auto commit = [&](test_dwarf_unit& unit) {
        const byte_vector table = unit.abbrev_bytes();
        unit.set_abbrev_offset(abbrev.size());
        const byte_vector bytes = unit.finish();
        append_bytes_to(abbrev, table);
        append_bytes_to(info, bytes);
    };
    test_dwarf_unit type_unit(true, 5, 8);
    type_unit.set_unit_type(2);
    type_unit.set_type_signature(0x1122334455667788ULL, 0x20);
    type_unit.begin_node(test_tag_compile_unit, false);
    type_unit.attribute_string(test_at_name, "type");
    type_unit.end_node();
    commit(type_unit);
    test_dwarf_unit split_type_unit(true, 5, 8);
    split_type_unit.set_unit_type(6);
    split_type_unit.set_type_signature(0x8877665544332211ULL, 0x30);
    split_type_unit.begin_node(test_tag_compile_unit, false);
    split_type_unit.attribute_string(test_at_name, "split_type");
    split_type_unit.end_node();
    commit(split_type_unit);
    test_dwarf_unit unknown_unit(true, 5, 8);
    unknown_unit.set_unit_type(7);
    unknown_unit.begin_node(test_tag_compile_unit, false);
    unknown_unit.attribute_string(test_at_name, "unknown");
    unknown_unit.end_node();
    commit(unknown_unit);

    const auto build_named_unit = [&](const uint64_t low, const char* name, const uint64_t discriminator) {
        test_dwarf_unit unit(true, 5, 8);
        if (discriminator == 4) {
            unit.set_unit_type(4);
            unit.set_dwo_id(0x12345678ULL);
        } else if (discriminator == 5) {
            unit.set_unit_type(5);
            unit.set_dwo_id(0x87654321ULL);
        } else if (discriminator == 3) {
            unit.set_unit_type(3);
        }
        unit.begin_node(discriminator == 3 ? test_tag_partial_unit : test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_number(test_at_low_pc, test_form_addr, low);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, name);
        unit.attribute_number(test_at_low_pc, test_form_addr, low);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();
        unit.end_node();
        commit(unit);
    };
    build_named_unit(0x1000, "compiled", 1);
    build_named_unit(0x4000, "skeleton", 4);
    build_named_unit(0x6000, "split_compile", 5);
    build_named_unit(0x8000, "partial", 3);
    sections.info = info;
    sections.abbrev = abbrev;

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("unit_v5_types", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "compiled");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4005, 0, symbol));
    EXPECT_EQ(symbol.name, "skeleton");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x6005, 0, symbol));
    EXPECT_EQ(symbol.name, "split_compile");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x8005, 0, symbol));
    EXPECT_EQ(symbol.name, "partial");
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLongLebEncodingBoundaries) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto check = [](const char* tag, const byte_vector& raw, const bool expect_name) {
        test_debug_sections sections;
        test_dwarf_unit unit(true, 4, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
        unit.attribute_raw(test_at_producer, test_form_udata, raw);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "func");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        const bool resolved = inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol);
        if (expect_name) {
            ASSERT_TRUE(resolved);
            EXPECT_EQ(symbol.name, "func");
        } else {
            EXPECT_FALSE(resolved);
        }
        EXPECT_TRUE(symbol_consistent(symbol));
    };
    byte_vector long_continue;
    for (size_t index = 0; index < 10; ++index) {
        long_continue.push_back(0x80);
    }
    long_continue.push_back(0);
    check("leb_udata_fail", long_continue, false);
    byte_vector long_terminated;
    for (size_t index = 0; index < 9; ++index) {
        long_terminated.push_back(0x80);
    }
    long_terminated.push_back(1);
    check("leb_udata_ok", long_terminated, true);
    const auto check_signed = [](const char* tag, const byte_vector& raw, const bool expect_name) {
        test_debug_sections sections;
        test_dwarf_unit unit(true, 4, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
        unit.attribute_raw(test_at_producer, test_form_sdata, raw);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "func");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        const bool resolved = inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol);
        if (expect_name) {
            ASSERT_TRUE(resolved);
            EXPECT_EQ(symbol.name, "func");
        } else {
            EXPECT_FALSE(resolved);
        }
        EXPECT_TRUE(symbol_consistent(symbol));
    };
    check_signed("leb_sdata_fail", long_continue, false);
    check_signed("leb_sdata_ok", long_terminated, true);
#endif
}

TEST_F(StacktraceTest, DwarfIndirectFormDepthBoundary) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto check = [](const char* tag, const size_t markers, const bool expect_name) {
        test_debug_sections sections;
        test_dwarf_unit unit(true, 4, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
        byte_vector raw;
        for (size_t index = 0; index < markers; ++index) {
            raw.push_back(test_form_indirect);
        }
        raw.push_back(test_form_udata);
        raw.push_back(1);
        unit.attribute_raw(test_at_producer, test_form_indirect, raw);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "func");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        const bool resolved = inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol);
        if (expect_name) {
            ASSERT_TRUE(resolved);
            EXPECT_EQ(symbol.name, "func");
        } else {
            EXPECT_FALSE(resolved);
        }
        EXPECT_TRUE(symbol_consistent(symbol));
    };
    check("indirect_depth_ok", 7, true);
    check("indirect_depth_high", 8, false);
#endif
}

TEST_F(StacktraceTest, DwarfAbbrevTruncationNeverYieldsWrongName) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections fixture;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_implicit(test_at_producer, 7);
    unit.attribute_number(test_at_producer, test_form_udata, 9);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    fixture.info = unit.finish();
    fixture.abbrev = unit.abbrev_bytes();
    const byte_vector full = fixture.abbrev;
    for (size_t cut = 0; cut < full.size(); ++cut) {
        test_debug_sections sections = fixture;
        sections.abbrev = truncate_bytes(full, cut);
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file("abbrev_trunc", module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol);
        EXPECT_TRUE(symbol_consistent(symbol)) << "cut=" << cut;
        if (symbol.has_name) {
            EXPECT_EQ(symbol.name, "func") << "cut=" << cut;
        }
    }
#endif
}

TEST_F(StacktraceTest, DwarfStringSectionsMissingAndUnterminated) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto build_name_unit = [](const uint64_t form, const uint64_t value, test_debug_sections& sections) {
        test_dwarf_unit unit(true, 4, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_number(test_at_name, form, value);
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
    };
    const auto expect_absent = [](const char* tag, const test_debug_sections& sections) {
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
        EXPECT_TRUE(symbol_consistent(symbol));
    };

    test_debug_sections missing_str;
    build_name_unit(test_form_strp, 0, missing_str);
    expect_absent("strp_missing", missing_str);

    test_debug_sections offset_str;
    build_name_unit(test_form_strp, 4, offset_str);
    offset_str.str = byte_vector{'a', 'b', 'c', 0};
    expect_absent("strp_offset_end", offset_str);

    test_debug_sections unterminated_str;
    build_name_unit(test_form_strp, 0, unterminated_str);
    unterminated_str.str = byte_vector{'a', 'b', 'c'};
    expect_absent("strp_unterminated", unterminated_str);

    test_debug_sections missing_line_str;
    build_name_unit(test_form_line_strp, 0, missing_line_str);
    expect_absent("line_strp_missing", missing_line_str);

    test_debug_sections missing_offsets;
    build_name_unit(test_form_strx, 0, missing_offsets);
    expect_absent("strx_missing_offsets", missing_offsets);

    test_debug_sections out_of_range_offsets;
    build_name_unit(test_form_strx, 1, out_of_range_offsets);
    out_of_range_offsets.str_offsets.assign(8, 0);
    append_uint_bytes(out_of_range_offsets.str_offsets, 0, 4, true);
    expect_absent("strx_index_high", out_of_range_offsets);

    test_debug_sections guard_offsets;
    build_name_unit(test_form_strx, 10, guard_offsets);
    guard_offsets.str_offsets.assign(8, 0);
    append_uint_bytes(guard_offsets.str_offsets, 0, 4, true);
    expect_absent("strx_index_guard", guard_offsets);

    test_debug_sections position_offsets;
    build_name_unit(test_form_strx, 4, position_offsets);
    position_offsets.str_offsets.assign(8, 0);
    append_uint_bytes(position_offsets.str_offsets, 0, 4, true);
    expect_absent("strx_position_high", position_offsets);

    test_debug_sections exact_offsets;
    test_string_pool pool;
    const uint64_t ok_offset = pool.append("ok");
    exact_offsets.str = pool.data;
    exact_offsets.str_offsets.assign(8, 0);
    append_uint_bytes(exact_offsets.str_offsets, ok_offset, 4, true);
    build_name_unit(test_form_strx, 0, exact_offsets);
    const test_module exact_module = build_debug_module(exact_offsets, vector<test_symbol>(), true, true, 2);
    test_module_file exact_file("strx_exact_end", exact_module.data);
    ASSERT_TRUE(exact_file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(exact_file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol.has_name);
    EXPECT_EQ(symbol.name, "ok");
    EXPECT_FALSE(symbol.has_location);

    const auto build_addr_unit = [](const uint64_t index, test_debug_sections& sections) {
        test_dwarf_unit unit(true, 4, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
        unit.attribute_number(test_at_high_pc, test_form_data8, 0x2000);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "addr");
        unit.attribute_number(test_at_low_pc, test_form_addrx, index);
        unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
    };

    test_debug_sections missing_addr;
    build_addr_unit(0, missing_addr);
    expect_absent("addrx_missing", missing_addr);

    test_debug_sections out_of_range_addr;
    build_addr_unit(1, out_of_range_addr);
    out_of_range_addr.addr.assign(8, 0);
    append_uint_bytes(out_of_range_addr.addr, 0x2000, 8, true);
    expect_absent("addrx_index_high", out_of_range_addr);

    test_debug_sections guard_addr;
    build_addr_unit(10, guard_addr);
    guard_addr.addr.assign(8, 0);
    append_uint_bytes(guard_addr.addr, 0x2000, 8, true);
    expect_absent("addrx_index_guard", guard_addr);

    test_debug_sections position_addr;
    build_addr_unit(3, position_addr);
    position_addr.addr.assign(8, 0);
    append_uint_bytes(position_addr.addr, 0x2000, 8, true);
    expect_absent("addrx_position_high", position_addr);

    test_debug_sections exact_addr;
    exact_addr.addr.assign(8, 0);
    append_uint_bytes(exact_addr.addr, 0x2000, 8, true);
    build_addr_unit(0, exact_addr);
    const test_module exact_addr_module = build_debug_module(exact_addr, vector<test_symbol>(), true, true, 2);
    test_module_file exact_addr_file("addrx_exact_end", exact_addr_module.data);
    ASSERT_TRUE(exact_addr_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(exact_addr_file.path_string(), 0x2005, 0, symbol));
    EXPECT_EQ(symbol.name, "addr");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfResolverEmptyShstrtabStillFindsSymbols) {
#ifdef NEFORCE_PLATFORM_POSIX
    vector<test_symbol> symbols;
    symbols.push_back(make_test_symbol("func", 0x401000, 0x100));
    test_module module = build_test_elf(true, true, 2, vector<test_section>(), symbols);
    const uint64_t shstrtab = module.index_of(".shstrtab");
    ASSERT_NE(shstrtab, static_cast<uint64_t>(-1));
    const uint64_t header = module.header_offset(shstrtab);
    put_u64(module.data, static_cast<size_t>(header + 24), module.data.size(), true);
    put_u64(module.data, static_cast<size_t>(header + 32), 0, true);
    test_module_file file("elf_empty_shstrtab", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x401010, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
#endif
}

TEST_F(StacktraceTest, DwarfResolverSymbolTableEdgeCases) {
#ifdef NEFORCE_PLATFORM_POSIX
    vector<test_symbol> symbols;
    symbols.push_back(make_test_symbol("zero", 0, 0x10));
    symbols.push_back(make_test_symbol("obj", 0x4000, 0x100, 0x11));
    symbols.push_back(make_test_symbol("", 0x4100, 0x100));
    test_symbol bad = make_test_symbol("bad", 0x4300, 0x10);
    bad.raw_name = true;
    bad.name_offset = 0xFFFF;
    symbols.push_back(bad);
    symbols.push_back(make_test_symbol("ifunc", 0x4200, 0x10, 0x1A));
    symbols.push_back(make_test_symbol("func", 0x4400, 0x100));
    const test_module module = build_test_elf(true, true, 2, vector<test_section>(), symbols);
    test_module_file file("elf_symbol_edges", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4405, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4400, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4205, 0, symbol));
    EXPECT_EQ(symbol.name, "ifunc");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4105, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));

    const test_module dynsym = build_test_elf(true, true, 2, vector<test_section>(), symbols, ".dynsym", 11);
    test_module_file dynsym_file("elf_dynsym", dynsym.data);
    ASSERT_TRUE(dynsym_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(dynsym_file.path_string(), 0x4405, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
#endif
}

TEST_F(StacktraceTest, DwarfResolverSymbolLookupBoundaries) {
#ifdef NEFORCE_PLATFORM_POSIX
    vector<test_symbol> boundary_symbols;
    boundary_symbols.push_back(make_test_symbol("outer", 0x4000, 0x2000));
    boundary_symbols.push_back(make_test_symbol("edge", 0x5000, 0x10));
    const test_module boundary = build_test_elf(true, true, 2, vector<test_section>(), boundary_symbols);
    test_module_file boundary_file("elf_symbol_boundary", boundary.data);
    ASSERT_TRUE(boundary_file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(boundary_file.path_string(), 0x5010, 0, symbol));
    EXPECT_EQ(symbol.name, "outer");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(boundary_file.path_string(), 0x5005, 0, symbol));
    EXPECT_EQ(symbol.name, "edge");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(boundary_file.path_string(), 0x4000, 0, symbol));
    EXPECT_EQ(symbol.name, "outer");

    vector<test_symbol> duplicate_symbols;
    duplicate_symbols.push_back(make_test_symbol("gamma", 0x5000, 0x2000));
    duplicate_symbols.push_back(make_test_symbol("alpha", 0x6000, 0x10));
    duplicate_symbols.push_back(make_test_symbol("beta", 0x6000, 0x10));
    const test_module duplicate = build_test_elf(true, true, 2, vector<test_section>(), duplicate_symbols);
    test_module_file duplicate_file("elf_symbol_duplicate", duplicate.data);
    ASSERT_TRUE(duplicate_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(duplicate_file.path_string(), 0x6005, 0, symbol));
    EXPECT_EQ(symbol.name, "beta");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(duplicate_file.path_string(), 0x6000, 0, symbol));
    EXPECT_EQ(symbol.name, "beta");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(duplicate_file.path_string(), 0x5005, 0, symbol));
    EXPECT_EQ(symbol.name, "gamma");

    vector<test_symbol> many_symbols;
    many_symbols.push_back(make_test_symbol("far", 0x1000, 0x4000));
    for (int64_t index = 0; index < 64; ++index) {
        many_symbols.push_back(make_test_symbol(string("near") + to_string(index),
                                                0x2000 + static_cast<uint64_t>(index) * 0x10, 0x10));
    }
    const test_module many = build_test_elf(true, true, 2, vector<test_section>(), many_symbols);
    test_module_file many_file("elf_symbol_many", many.data);
    ASSERT_TRUE(many_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(many_file.path_string(), 0x4FFF, 0, symbol));
    EXPECT_EQ(symbol.name, "near63");
    EXPECT_FALSE(symbol.has_location);
#endif
}

TEST_F(StacktraceTest, DwarfResolverSymbolSectionsMalformed) {
#ifdef NEFORCE_PLATFORM_POSIX
    vector<test_symbol> symbols;
    symbols.push_back(make_test_symbol("func", 0x4400, 0x100));
    const test_module base = build_test_elf(true, true, 2, vector<test_section>(), symbols);
    const uint64_t symtab = base.index_of(".symtab");
    const uint64_t strtab = base.index_of(".strtab");
    ASSERT_NE(symtab, static_cast<uint64_t>(-1));
    ASSERT_NE(strtab, static_cast<uint64_t>(-1));
    const auto check = [](const char* tag, const test_module& module, const bool expect_name) {
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        const bool resolved = inner::resolve_stacktrace_symbol(file.path_string(), 0x4405, 0, symbol);
        if (expect_name) {
            ASSERT_TRUE(resolved);
            EXPECT_EQ(symbol.name, "func");
        } else {
            EXPECT_FALSE(resolved);
        }
        EXPECT_TRUE(symbol_consistent(symbol));
    };

    test_module bad_link = base;
    put_u32(bad_link.data, static_cast<size_t>(bad_link.header_offset(symtab) + 40),
            static_cast<uint32_t>(bad_link.shnum + 3), true);
    check("sym_link_bad", bad_link, false);

    test_module link_equal = base;
    put_u32(link_equal.data, static_cast<size_t>(link_equal.header_offset(symtab) + 40),
            static_cast<uint32_t>(link_equal.shnum), true);
    check("sym_link_equal", link_equal, false);

    test_module shstrndx_equal = base;
    put_u16(shstrndx_equal.data, 62, static_cast<uint16_t>(shstrndx_equal.shnum), true);
    check("elf_shstrndx_equal", shstrndx_equal, false);

    test_module bad_strings_offset = base;
    put_u64(bad_strings_offset.data, static_cast<size_t>(bad_strings_offset.header_offset(strtab) + 24),
            bad_strings_offset.data.size() + 64, true);
    check("sym_strings_offset_bad", bad_strings_offset, false);

    test_module extended_strings = base;
    const uint64_t string_offset = base.offsets[static_cast<size_t>(strtab)];
    put_u64(extended_strings.data, static_cast<size_t>(extended_strings.header_offset(strtab) + 32),
            extended_strings.data.size() - string_offset, true);
    check("sym_strings_exact_end", extended_strings, true);

    test_module huge_strings = base;
    put_u64(huge_strings.data, static_cast<size_t>(huge_strings.header_offset(strtab) + 32),
            huge_strings.data.size() + 100, true);
    check("sym_strings_too_large", huge_strings, false);

    test_module huge_symtab = base;
    put_u64(huge_symtab.data, static_cast<size_t>(huge_symtab.header_offset(symtab) + 32),
            huge_symtab.data.size() + 100, true);
    check("sym_size_too_large", huge_symtab, false);

    test_module bad_symtab_offset = base;
    put_u64(bad_symtab_offset.data, static_cast<size_t>(bad_symtab_offset.header_offset(symtab) + 24),
            bad_symtab_offset.data.size() + 64, true);
    check("sym_offset_bad", bad_symtab_offset, false);

    test_module small_entry = base;
    put_u64(small_entry.data, static_cast<size_t>(small_entry.header_offset(symtab) + 56), 8, true);
    check("sym_entry_small", small_entry, false);

    test_module zero_entry = base;
    put_u64(zero_entry.data, static_cast<size_t>(zero_entry.header_offset(symtab) + 56), 0, true);
    check("sym_entry_zero", zero_entry, true);

    test_module wrong_type = base;
    put_u32(wrong_type.data, static_cast<size_t>(wrong_type.header_offset(symtab) + 4), 1, true);
    check("sym_type_wrong", wrong_type, false);
#endif
}

TEST_F(StacktraceTest, DwarfResolverDebugSectionBounds) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_string_pool pool;
    const uint64_t name_offset = pool.append("func_str");
    sections.str = pool.data;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_number(test_at_name, test_form_strp, name_offset);
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    const uint64_t strtab = module.index_of(".debug_str");
    ASSERT_NE(strtab, static_cast<uint64_t>(-1));
    const uint64_t string_offset = module.offsets[static_cast<size_t>(strtab)];
    put_u64(module.data, static_cast<size_t>(module.header_offset(strtab) + 32), module.data.size() - string_offset,
            true);
    test_module_file file("debug_str_exact_end", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func_str");
    EXPECT_FALSE(symbol.has_location);
#endif
}

TEST_F(StacktraceTest, DwarfResolverPieBiasAndCache) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections pie_sections;
    test_dwarf_unit pie_unit(true, 4, 8);
    pie_unit.begin_node(test_tag_compile_unit, true);
    pie_unit.attribute_string(test_at_name, "unit");
    pie_unit.attribute_number(test_at_low_pc, test_form_addr, 0);
    pie_unit.attribute_number(test_at_high_pc, test_form_data4, 0x200);
    pie_unit.begin_node(test_tag_subprogram, false);
    pie_unit.attribute_string(test_at_name, "pie");
    pie_unit.attribute_number(test_at_low_pc, test_form_addr, 0);
    pie_unit.attribute_number(test_at_high_pc, test_form_data4, 0x200);
    pie_unit.end_node();
    pie_unit.end_node();
    pie_sections.info = pie_unit.finish();
    pie_sections.abbrev = pie_unit.abbrev_bytes();
    const test_module pie = build_debug_module(pie_sections, vector<test_symbol>(), true, true, 3);
    test_module_file pie_file("pie_bias", pie.data);
    ASSERT_TRUE(pie_file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(pie_file.path_string(), 0x1000, 0x1000, symbol));
    EXPECT_EQ(symbol.name, "pie");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(pie_file.path_string(), 0x1100, 0x1000, symbol));
    EXPECT_EQ(symbol.name, "pie");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(pie_file.path_string(), 0x150, 0x1000, symbol));
    EXPECT_EQ(symbol.name, "pie");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(pie_file.path_string(), 0x150, 0, symbol));
    EXPECT_EQ(symbol.name, "pie");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(pie_file.path_string(), 0x1100, 0x1000, symbol));
    EXPECT_EQ(symbol.name, "pie");

    test_debug_sections exec_sections;
    test_dwarf_unit exec_unit(true, 4, 8);
    exec_unit.begin_node(test_tag_compile_unit, true);
    exec_unit.attribute_string(test_at_name, "unit");
    exec_unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    exec_unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    exec_unit.begin_node(test_tag_subprogram, false);
    exec_unit.attribute_string(test_at_name, "exec");
    exec_unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    exec_unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    exec_unit.end_node();
    exec_unit.end_node();
    exec_sections.info = exec_unit.finish();
    exec_sections.abbrev = exec_unit.abbrev_bytes();
    const test_module exec = build_debug_module(exec_sections, vector<test_symbol>(), true, true, 2);
    test_module_file exec_file("exec_bias", exec.data);
    ASSERT_TRUE(exec_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(exec_file.path_string(), 0x1050, 0x2000, symbol));
    EXPECT_EQ(symbol.name, "exec");
#endif
}

TEST_F(StacktraceTest, DwarfResolverCombinesMultipleUnits) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    byte_vector info;
    byte_vector abbrev;
    const auto commit = [&](test_dwarf_unit& unit) {
        const byte_vector table = unit.abbrev_bytes();
        unit.set_abbrev_offset(abbrev.size());
        const byte_vector bytes = unit.finish();
        append_bytes_to(abbrev, table);
        append_bytes_to(info, bytes);
    };
    test_dwarf_unit bad_root(true, 4, 8);
    bad_root.begin_node(test_tag_subprogram, false);
    bad_root.attribute_string(test_at_name, "badroot");
    bad_root.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    bad_root.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    bad_root.end_node();
    commit(bad_root);

    test_dwarf_unit name_unit(true, 4, 8);
    name_unit.begin_node(test_tag_compile_unit, true);
    name_unit.attribute_string(test_at_name, "unit");
    name_unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    name_unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    name_unit.begin_node(test_tag_subprogram, false);
    name_unit.attribute_string(test_at_name, "from_unit1");
    name_unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    name_unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    name_unit.end_node();
    name_unit.end_node();
    commit(name_unit);

    test_dwarf_unit location_unit(true, 4, 8);
    location_unit.begin_node(test_tag_compile_unit, true);
    location_unit.attribute_string(test_at_name, "unit");
    location_unit.attribute_string(test_at_comp_dir, "/src");
    location_unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    location_unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    location_unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    location_unit.begin_node(test_tag_subprogram, false);
    location_unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    location_unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    location_unit.end_node();
    location_unit.end_node();
    commit(location_unit);
    sections.info = info;
    sections.abbrev = abbrev;
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.tables = build_v2_line_tables("main.c");
    line.program = build_test_line_program(0x1000, 8, true);
    sections.line = build_line_table(line);

    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("multi_units", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "from_unit1");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 10u);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfBigEndianStrx3AndAddrx3) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_string_pool pool;
    pool.append("strx3");
    sections.str = pool.data;
    sections.str_offsets.assign(8, 0);
    for (size_t index = 0; index < 4; ++index) {
        append_uint_bytes(sections.str_offsets, 1, 4, false);
    }
    sections.addr.assign(8, 0);
    append_uint_bytes(sections.addr, 0x2000, 8, false);
    append_uint_bytes(sections.addr, 0x2100, 8, false);
    append_uint_bytes(sections.addr, 0x2200, 8, false);
    append_uint_bytes(sections.addr, 0x2300, 8, false);

    test_dwarf_unit unit(false, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x2000);
    unit.attribute_number(test_at_str_offsets_base, test_form_data4, 8);
    unit.attribute_number(test_at_addr_base, test_form_data4, 8);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_number(test_at_name, test_form_strx3, 3);
    unit.attribute_number(test_at_producer, test_form_data1, 0x7F);
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1800);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "addrx3");
    unit.attribute_number(test_at_low_pc, test_form_addrx3, 3);
    unit.attribute_number(test_at_producer, test_form_data1, 0x7F);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();

    const test_module module = build_debug_module(sections, vector<test_symbol>(), false, true, 2);
    test_module_file file("dwarf_be_width3", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1805, 0, symbol));
    EXPECT_EQ(symbol.name, "strx3");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2305, 0, symbol));
    EXPECT_EQ(symbol.name, "addrx3");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfHighPcAddressForms) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    sections.addr.assign(8, 0);
    append_uint_bytes(sections.addr, 0x1200, 8, true);
    append_uint_bytes(sections.addr, 0x1300, 8, true);
    append_uint_bytes(sections.addr, 0x1400, 8, true);
    append_uint_bytes(sections.addr, 0x1500, 8, true);
    append_uint_bytes(sections.addr, 0x1600, 8, true);
    append_uint_bytes(sections.addr, 0x1700, 8, true);
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_addr_base, test_form_data4, 8);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "addr");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_addr, 0x1100);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "addrx");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1100);
    unit.attribute_number(test_at_high_pc, test_form_addrx, 0);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "addrx1");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1200);
    unit.attribute_number(test_at_high_pc, test_form_addrx1, 1);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "addrx2");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1300);
    unit.attribute_number(test_at_high_pc, test_form_addrx2, 2);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "addrx3");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1400);
    unit.attribute_number(test_at_high_pc, test_form_addrx3, 3);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "addrx4");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1500);
    unit.attribute_number(test_at_high_pc, test_form_addrx4, 4);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "gnu");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1600);
    unit.attribute_number(test_at_high_pc, test_form_gnu_addr_index, 5);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("high_pc_forms", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    const auto expect_name = [&](const uint64_t address, const char* expected) {
        inner::stacktrace_symbol resolved;
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), address, 0, resolved));
        EXPECT_EQ(resolved.name, expected);
        EXPECT_FALSE(resolved.has_location);
    };
    expect_name(0x1050, "addr");
    expect_name(0x1150, "addrx");
    expect_name(0x1250, "addrx1");
    expect_name(0x1350, "addrx2");
    expect_name(0x1450, "addrx3");
    expect_name(0x1550, "addrx4");
    expect_name(0x1650, "gnu");

    test_debug_sections unit_sections;
    test_dwarf_unit addr_unit(true, 4, 8);
    addr_unit.begin_node(test_tag_compile_unit, true);
    addr_unit.attribute_string(test_at_name, "unit");
    addr_unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    addr_unit.attribute_number(test_at_high_pc, test_form_addr, 0x2200);
    addr_unit.begin_node(test_tag_subprogram, false);
    addr_unit.attribute_string(test_at_name, "unitaddr");
    addr_unit.attribute_number(test_at_low_pc, test_form_addr, 0x2050);
    addr_unit.attribute_number(test_at_high_pc, test_form_data4, 0x10);
    addr_unit.end_node();
    addr_unit.end_node();
    unit_sections.info = addr_unit.finish();
    unit_sections.abbrev = addr_unit.abbrev_bytes();
    const test_module unit_module = build_debug_module(unit_sections, vector<test_symbol>(), true, true, 2);
    test_module_file unit_file("unit_high_pc_addr", unit_module.data);
    ASSERT_TRUE(unit_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(unit_file.path_string(), 0x2055, 0, symbol));
    EXPECT_EQ(symbol.name, "unitaddr");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(unit_file.path_string(), 0x2200, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfContainmentLowHighBranches) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.begin_node(0x34, false);
    unit.attribute_string(test_at_name, "var");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x5200);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "half");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x5000);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "nolow");
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "full");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x5100);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("containment_missing", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x5000, 0, symbol));
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x5100, 0, symbol));
    EXPECT_EQ(symbol.name, "full");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x5205, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfUnitContainmentBoundaries) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x2000);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "unitlow");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x10);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "bounds");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2100);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "unithigh");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x3FF0);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x20);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("containment_bounds", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2000, 0, symbol));
    EXPECT_EQ(symbol.name, "unitlow");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2100, 0, symbol));
    EXPECT_EQ(symbol.name, "bounds");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2200, 0, symbol));
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x3FF5, 0, symbol));
    EXPECT_EQ(symbol.name, "unithigh");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4000, 0, symbol));
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1FFF, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfDwarf64UnitAndLineTable) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8, true);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.dwarf64 = true;
    line.tables = build_v2_line_tables("main.c");
    line.program = build_test_line_program(0x1000, 8, true);
    sections.line = build_line_table(line);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("dwarf64_unit", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 10u);
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1015, 0, symbol));
    EXPECT_EQ(symbol.line, 12u);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineProgramMalformedExtendedOpcodes) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto check = [](const char* tag, const byte_vector& line_bytes) {
        const test_debug_sections sections = make_line_test_sections(line_bytes, 0);
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
        EXPECT_EQ(symbol.name, "func");
        EXPECT_FALSE(symbol.has_location);
        EXPECT_TRUE(symbol_consistent(symbol));
    };
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.tables = build_v2_line_tables("main.c");
    byte_vector zero_length{0, 0};
    line.program = zero_length;
    check("line_ext_zero", build_line_table(line));
    byte_vector big_length{0, 100};
    line.program = big_length;
    check("line_ext_big", build_line_table(line));
    byte_vector placeholder{0, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0};
    line.program = placeholder;
    byte_vector overflow = build_line_table(line);
    const uint64_t header_length = read_test_uint(overflow, 6, 4, true);
    const uint64_t program_start = 10 + header_length;
    ASSERT_LT(program_start + 2, overflow.size());
    overflow[static_cast<size_t>(program_start) + 1] = static_cast<byte_t>(overflow.size());
    check("line_ext_overflow", overflow);
    line.program = byte_vector{0, 1, 2};
    check("line_ext_sub2_short", build_line_table(line));
    line.program = byte_vector{0, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0};
    check("line_ext_sub2_overrun", build_line_table(line));
    line.program = byte_vector{0, 1, 3};
    check("line_ext_define_short", build_line_table(line));
    line.program = byte_vector{0, 1, 3, 'a', 0};
    check("line_ext_define_dir_short", build_line_table(line));
    line.program = byte_vector{0, 1, 3, 'a', 0, 0};
    check("line_ext_define_modify_short", build_line_table(line));
    line.program = byte_vector{0, 1, 3, 'a', 0, 0, 0};
    check("line_ext_define_length_short", build_line_table(line));
    line.program = byte_vector{0, 1, 4};
    check("line_ext_discriminator_short", build_line_table(line));
    line.program = byte_vector{0, 1, 5};
    check("line_ext_unknown_sub", build_line_table(line));
    line.program = byte_vector{0, 6, 3, 'a', 0, 5, 0, 0};
    check("line_ext_define_dir_out_of_range", build_line_table(line));
    line.program = byte_vector{0, 6, 3, 'a', 0, 1, 0, 0};
    check("line_ext_define_dir_equal", build_line_table(line));
#endif
}

TEST_F(StacktraceTest, DwarfLineDefineFileAbsolutePath) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.tables = build_v2_line_tables("main.c");
    line.program = byte_vector{0, 7, 3, '/', 'a', 0, 0, 0, 0, 4, 2, 1};
    const test_debug_sections sections = make_line_test_sections(build_line_table(line), 0);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_define_abs", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/a");
    EXPECT_EQ(symbol.line, 1u);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineTableFilesOnlyResolvesNoLocation) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.tables = build_v2_line_tables("main.c");
    line.program.clear();
    const byte_vector line_bytes = build_line_table(line);
    const test_debug_sections sections = make_line_test_sections(line_bytes, 0);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_files_only", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfUnsupportedFormAndOversizedUnitRejected) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_raw(test_at_producer, 0x30, byte_vector());
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("unsupported_form", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));

    test_debug_sections oversized;
    test_dwarf_unit valid(true, 4, 8);
    valid.begin_node(test_tag_compile_unit, true);
    valid.attribute_string(test_at_name, "unit");
    valid.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    valid.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    valid.begin_node(test_tag_subprogram, false);
    valid.attribute_string(test_at_name, "func");
    valid.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    valid.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    valid.end_node();
    valid.end_node();
    oversized.info = valid.finish();
    patch_test_uint(oversized.info, 0, 4, oversized.info.size() + 100, true);
    oversized.abbrev = valid.abbrev_bytes();
    const test_module oversized_module = build_debug_module(oversized, vector<test_symbol>(), true, true, 2);
    test_module_file oversized_file("oversized_unit", oversized_module.data);
    ASSERT_TRUE(oversized_file.ok());
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(oversized_file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));

    test_debug_sections wrapped;
    wrapped.info = byte_vector{0xFF, 0xFF, 0xFF, 0xFF, 0xF4, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const test_module wrapped_module = build_debug_module(wrapped, vector<test_symbol>(), true, true, 2);
    test_module_file wrapped_file("wrapped_unit", wrapped_module.data);
    ASSERT_TRUE(wrapped_file.ok());
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(wrapped_file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineTableV4PathsAndDirectories) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    byte_vector tables;
    append_cstring_bytes(tables, "subdir/");
    tables.push_back(0);
    append_cstring_bytes(tables, "/abs/abs.c");
    append_uleb_bytes(tables, 0);
    append_uleb_bytes(tables, 0);
    append_uleb_bytes(tables, 0);
    append_cstring_bytes(tables, "rel.c");
    append_uleb_bytes(tables, 1);
    append_uleb_bytes(tables, 0);
    append_uleb_bytes(tables, 0);
    tables.push_back(0);
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.tables = tables;
    byte_vector program = line_program_set_address(0x1000, 8, true);
    program.push_back(1);
    program.push_back(2);
    append_uleb_bytes(program, 0x10);
    program.push_back(4);
    append_uleb_bytes(program, 2);
    program.push_back(1);
    append_bytes_to(program, line_program_set_address(0x1020, 8, true));
    program.push_back(0);
    append_uleb_bytes(program, 1);
    program.push_back(1);
    line.program = program;
    sections.line = build_line_table(line);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_v4_paths", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/abs/abs.c");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1015, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "subdir/rel.c");
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineTableV5FileWithoutDirectoryIndex) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src/");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    byte_vector tables;
    tables.push_back(1);
    append_line_v5_format(tables, 1, test_form_string);
    append_uleb_bytes(tables, 0);
    tables.push_back(1);
    append_line_v5_format(tables, 1, test_form_string);
    append_uleb_bytes(tables, 2);
    append_cstring_bytes(tables, "dummy.c");
    append_cstring_bytes(tables, "main.c");
    test_line_table_spec line;
    line.version = 5;
    line.address_size = 8;
    line.line_address_size = 8;
    line.tables = tables;
    line.program = line_program_set_address(0x1000, 8, true);
    line.program.push_back(1);
    sections.line = build_line_table(line);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_v5_no_dir_format", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, ToString_SeparatesFramesWithoutTrailingNewline) {
    const stacktrace st = stacktrace::current(0, 4);
    ASSERT_FALSE(st.empty());
    const auto check_separators = [&](const string& text) {
        ASSERT_FALSE(text.empty());
        EXPECT_NE(text[text.size() - 1], '\n');
        size_t newlines = 0;
        for (size_t index = 0; index < text.size(); ++index) {
            if (text[index] == '\n') {
                ++newlines;
            }
        }
        EXPECT_EQ(newlines, st.size() - 1);
    };
    check_separators(st.to_string());
    check_separators(st.to_string(stacktrace::FMT_NO_ADDRESS));
    check_separators(st.to_string(stacktrace::FMT_SHOW_SOURCE));
    check_separators(st.to_string(stacktrace::FMT_SHOW_SOURCE | stacktrace::FMT_NO_ADDRESS));
}

TEST_F(StacktraceTest, DwarfLineTableV5NonTextFormatsResolveLocation) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/unused");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    byte_vector tables;
    tables.push_back(2);
    append_line_v5_format(tables, 1, test_form_string);
    append_line_v5_format(tables, 1, test_form_data1);
    append_uleb_bytes(tables, 1);
    append_cstring_bytes(tables, "/dir");
    append_uint_bytes(tables, 0, 1, true);
    tables.push_back(4);
    append_line_v5_format(tables, 1, test_form_string);
    append_line_v5_format(tables, 1, test_form_data1);
    append_line_v5_format(tables, 2, test_form_string);
    append_line_v5_format(tables, 2, test_form_data1);
    append_uleb_bytes(tables, 2);
    append_cstring_bytes(tables, "dummy.c");
    append_uint_bytes(tables, 0, 1, true);
    append_cstring_bytes(tables, "ignored");
    append_uint_bytes(tables, 0, 1, true);
    append_cstring_bytes(tables, "main.c");
    append_uint_bytes(tables, 0, 1, true);
    append_cstring_bytes(tables, "ignored");
    append_uint_bytes(tables, 0, 1, true);
    test_line_table_spec line;
    line.version = 5;
    line.address_size = 8;
    line.line_address_size = 8;
    line.tables = tables;
    line.program = line_program_set_address(0x1000, 8, true);
    line.program.push_back(1);
    sections.line = build_line_table(line);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_v5_nontext_forms", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/dir/main.c");
    EXPECT_EQ(symbol.line, 1u);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineTableEmptyDirectoryAndEmptyTables) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    byte_vector tables;
    tables.push_back(1);
    append_line_v5_format(tables, 1, test_form_string);
    append_uleb_bytes(tables, 1);
    append_cstring_bytes(tables, "");
    tables.push_back(2);
    append_line_v5_format(tables, 1, test_form_string);
    append_line_v5_format(tables, 2, test_form_data1);
    append_uleb_bytes(tables, 2);
    append_cstring_bytes(tables, "dummy.c");
    append_uint_bytes(tables, 0, 1, true);
    append_cstring_bytes(tables, "main.c");
    append_uint_bytes(tables, 0, 1, true);
    test_line_table_spec line;
    line.version = 5;
    line.address_size = 8;
    line.line_address_size = 8;
    line.tables = tables;
    line.program = line_program_set_address(0x1000, 8, true);
    line.program.push_back(1);
    sections.line = build_line_table(line);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_v5_empty_dir", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "main.c");
    EXPECT_EQ(symbol.line, 1u);

    test_line_table_spec empty;
    empty.version = 4;
    empty.address_size = 8;
    empty.program.clear();
    const test_debug_sections empty_sections = make_line_test_sections(build_line_table(empty), 0);
    const test_module empty_module = build_debug_module(empty_sections, vector<test_symbol>(), true, true, 2);
    test_module_file empty_file("line_v4_empty_tables", empty_module.data);
    ASSERT_TRUE(empty_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(empty_file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfOutOfBoundsRangeAndRnglistOffsets) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections ranges_sections;
    byte_vector ranges(16, 0);
    ranges_sections.ranges = ranges;
    test_dwarf_unit ranges_unit(true, 4, 8);
    ranges_unit.begin_node(test_tag_compile_unit, true);
    ranges_unit.attribute_string(test_at_name, "unit");
    ranges_unit.attribute_number(test_at_ranges, test_form_sec_offset, 4096);
    ranges_unit.begin_node(test_tag_subprogram, false);
    ranges_unit.attribute_string(test_at_name, "ranged");
    ranges_unit.attribute_number(test_at_ranges, test_form_sec_offset, 4096);
    ranges_unit.end_node();
    ranges_unit.end_node();
    ranges_sections.info = ranges_unit.finish();
    ranges_sections.abbrev = ranges_unit.abbrev_bytes();
    const test_module ranges_module = build_debug_module(ranges_sections, vector<test_symbol>(), true, true, 2);
    test_module_file ranges_file("ranges_out_of_bounds", ranges_module.data);
    ASSERT_TRUE(ranges_file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(ranges_file.path_string(), 0x100, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));

    test_debug_sections rnglists_sections;
    rnglists_sections.rnglists = byte_vector{test_lle_end_of_list};
    test_dwarf_unit rnglists_unit(true, 5, 8);
    rnglists_unit.begin_node(test_tag_compile_unit, true);
    rnglists_unit.attribute_string(test_at_name, "unit");
    rnglists_unit.attribute_number(test_at_ranges, test_form_sec_offset, 4096);
    rnglists_unit.begin_node(test_tag_subprogram, false);
    rnglists_unit.attribute_string(test_at_name, "rng");
    rnglists_unit.attribute_number(test_at_ranges, test_form_sec_offset, 4096);
    rnglists_unit.end_node();
    rnglists_unit.end_node();
    rnglists_sections.info = rnglists_unit.finish();
    rnglists_sections.abbrev = rnglists_unit.abbrev_bytes();
    const test_module rnglists_module = build_debug_module(rnglists_sections, vector<test_symbol>(), true, true, 2);
    test_module_file rnglists_file("rnglists_out_of_bounds", rnglists_module.data);
    ASSERT_TRUE(rnglists_file.ok());
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(rnglists_file.path_string(), 0x100, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfSectionViewInvalidRejected) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    const uint64_t info = module.index_of(".debug_info");
    ASSERT_NE(info, static_cast<uint64_t>(-1));
    put_u64(module.data, static_cast<size_t>(module.header_offset(info) + 24), module.data.size() + 64, true);
    test_module_file file("section_view_invalid", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfAbbrevBoundaryRejections) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto expect_false = [](const char* tag, const test_debug_sections& sections) {
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
        EXPECT_TRUE(symbol_consistent(symbol));
    };

    test_debug_sections offset_end;
    test_dwarf_unit offset_unit(true, 4, 8);
    offset_unit.begin_node(test_tag_compile_unit, true);
    offset_unit.attribute_string(test_at_name, "unit");
    offset_unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    offset_unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    offset_unit.begin_node(test_tag_subprogram, false);
    offset_unit.attribute_string(test_at_name, "func");
    offset_unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    offset_unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    offset_unit.end_node();
    offset_unit.end_node();
    const byte_vector offset_abbrev = offset_unit.abbrev_bytes();
    offset_unit.set_abbrev_offset(offset_abbrev.size());
    offset_end.info = offset_unit.finish();
    offset_end.abbrev = offset_abbrev;
    expect_false("abbrev_offset_end", offset_end);

    test_debug_sections invalid_code;
    test_dwarf_unit code_unit(true, 4, 8);
    code_unit.begin_node(test_tag_compile_unit, true);
    code_unit.attribute_string(test_at_name, "unit");
    code_unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    code_unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    code_unit.begin_node(test_tag_subprogram, false);
    code_unit.attribute_string(test_at_name, "func");
    code_unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    code_unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    code_unit.end_node();
    code_unit.end_node();
    invalid_code.info = code_unit.finish();
    invalid_code.abbrev = byte_vector{0x80};
    expect_false("abbrev_code_truncated", invalid_code);
    invalid_code.abbrev = byte_vector{1, 0x11, 0, 0x80};
    expect_false("abbrev_attr_name_truncated", invalid_code);
    invalid_code.abbrev = byte_vector{1, 0x11, 0, 0x03, 0x80};
    expect_false("abbrev_attr_form_truncated", invalid_code);

    test_debug_sections partial_terminator;
    test_dwarf_unit terminator_unit(true, 4, 8);
    terminator_unit.begin_node(test_tag_compile_unit, false);
    terminator_unit.end_node();
    partial_terminator.info = terminator_unit.finish();
    for (size_t index = 0; index < 8; ++index) {
        partial_terminator.info.push_back(0);
    }
    patch_test_uint(partial_terminator.info, 0, 4, partial_terminator.info.size() - 4, true);
    partial_terminator.abbrev = byte_vector{1, 0x11, 0, 0, 1, 0, 0, 0};
    expect_false("abbrev_attr_name_zero", partial_terminator);
#endif
}

TEST_F(StacktraceTest, DwarfRnglistxBoundsRejected) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto check_false = [](const char* tag, const byte_vector& rnglists, const uint64_t base,
                                const uint64_t index) {
        test_debug_sections sections;
        sections.rnglists = rnglists;
        test_dwarf_unit unit(true, 5, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_number(test_at_rnglists_base, test_form_data4, base);
        unit.attribute_number(test_at_ranges, test_form_rnglistx, index);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "rng");
        unit.attribute_number(test_at_ranges, test_form_rnglistx, index);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x100, 0, symbol));
        EXPECT_TRUE(symbol_consistent(symbol));
    };
    check_false("rnglistx_base_high", byte_vector{0}, 0x10000, 0);
    check_false("rnglistx_index_high", byte_vector(4, 0), 0, 10);
    check_false("rnglistx_entry_bounds", byte_vector(4, 0), 0, 1);
    check_false("rnglistx_base_tail", byte_vector(4, 0), 3, 0);
    check_false("rnglistx_entry_over", byte_vector(4, 0), 0, 2);

    test_debug_sections invalid_section;
    test_dwarf_unit invalid_unit(true, 5, 8);
    invalid_unit.begin_node(test_tag_compile_unit, false);
    invalid_unit.attribute_string(test_at_name, "unit");
    invalid_unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    invalid_unit.end_node();
    invalid_section.rnglists = byte_vector{0};
    invalid_section.info = invalid_unit.finish();
    invalid_section.abbrev = invalid_unit.abbrev_bytes();
    test_module invalid_module = build_debug_module(invalid_section, vector<test_symbol>(), true, true, 2);
    const uint64_t rnglists = invalid_module.index_of(".debug_rnglists");
    ASSERT_NE(rnglists, static_cast<uint64_t>(-1));
    put_u64(invalid_module.data, static_cast<size_t>(invalid_module.header_offset(rnglists) + 24),
            invalid_module.data.size() + 64, true);
    test_module_file invalid_file("rnglists_section_invalid", invalid_module.data);
    ASSERT_TRUE(invalid_file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(invalid_file.path_string(), 0x100, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));

    test_debug_sections success;
    byte_vector rnglist(4, 0);
    patch_test_uint(rnglist, 0, 4, 4, true);
    rnglist.push_back(test_lle_offset_pair);
    append_uleb_bytes(rnglist, 0x100);
    append_uleb_bytes(rnglist, 0x200);
    rnglist.push_back(test_lle_end_of_list);
    success.rnglists = rnglist;
    test_dwarf_unit success_unit(true, 5, 8);
    success_unit.begin_node(test_tag_compile_unit, true);
    success_unit.attribute_string(test_at_name, "unit");
    success_unit.attribute_number(test_at_ranges, test_form_rnglistx, 0);
    success_unit.begin_node(test_tag_subprogram, false);
    success_unit.attribute_string(test_at_name, "rng");
    success_unit.attribute_number(test_at_ranges, test_form_rnglistx, 0);
    success_unit.end_node();
    success_unit.end_node();
    success.info = success_unit.finish();
    success.abbrev = success_unit.abbrev_bytes();
    const test_module success_module = build_debug_module(success, vector<test_symbol>(), true, true, 2);
    test_module_file success_file("rnglistx_default_base", success_module.data);
    ASSERT_TRUE(success_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(success_file.path_string(), 0x150, 0, symbol));
    EXPECT_EQ(symbol.name, "rng");
    EXPECT_FALSE(symbol.has_location);
#endif
}

TEST_F(StacktraceTest, DwarfRnglistsResolveAddrxFailureRejected) {
#ifdef NEFORCE_PLATFORM_POSIX
    byte_vector addr(8, 0);
    append_uint_bytes(addr, 0x1000, 8, true);
    const auto check_false = [&](const char* tag, const byte_vector& rnglists) {
        test_debug_sections sections;
        sections.rnglists = rnglists;
        sections.addr = addr;
        test_dwarf_unit unit(true, 5, 8);
        unit.begin_node(test_tag_compile_unit, true);
        unit.attribute_string(test_at_name, "unit");
        unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
        unit.begin_node(test_tag_subprogram, false);
        unit.attribute_string(test_at_name, "rng");
        unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
        unit.end_node();
        unit.end_node();
        sections.info = unit.finish();
        sections.abbrev = unit.abbrev_bytes();
        const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
        test_module_file file(tag, module.data);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x100, 0, symbol));
        EXPECT_TRUE(symbol_consistent(symbol));
    };
    check_false("rng_base_addressx_fail", byte_vector{test_lle_base_addressx, 10});
    check_false("rng_startx_endx_first_fail", byte_vector{test_lle_startx_endx, 10, 0});
    check_false("rng_startx_endx_second_fail", byte_vector{test_lle_startx_endx, 0, 10});
    check_false("rng_startx_length_fail", byte_vector{test_lle_startx_length, 10, 0});
#endif
}

TEST_F(StacktraceTest, DwarfDieNameEmptyFieldsAndOutOfRange) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x3000);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_raw(test_at_abstract_origin, test_form_ref4, byte_vector{0xFF, 0xFF, 0xFF, 0x7F});
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 20);
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1100);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_ref(test_at_abstract_origin, test_form_ref4, 21);
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1200);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false, 20);
    unit.attribute_string(test_at_linkage_name, "");
    unit.attribute_string(test_at_name, "fallback_name");
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false, 21);
    unit.attribute_string(test_at_name, "");
    unit.attribute_ref(test_at_specification, test_form_ref4, 22);
    unit.end_node();
    unit.begin_node(test_tag_subprogram, false, 22);
    unit.attribute_string(test_at_name, "spec_from_empty");
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("die_name_empty_fields", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1050, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1150, 0, symbol));
    EXPECT_EQ(symbol.name, "fallback_name");
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1250, 0, symbol));
    EXPECT_EQ(symbol.name, "spec_from_empty");
#endif
}

TEST_F(StacktraceTest, DwarfDebugRangesRemainingBounds) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    byte_vector ranges;
    append_uint_bytes(ranges, 0, 8, true);
    append_uint_bytes(ranges, 0x100, 8, true);
    sections.ranges = ranges;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x2000);
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "ranged");
    unit.attribute_number(test_at_ranges, test_form_sec_offset, 0);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("ranges_remaining", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2050, 0, symbol));
    EXPECT_EQ(symbol.name, "ranged");
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x2500, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfInfoV5HeaderTruncation) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto check_template = [](const char* tag, const byte_vector& info, const byte_vector& abbrev) {
        for (size_t cut = 0; cut < info.size(); ++cut) {
            test_debug_sections sections;
            sections.info = truncate_dwarf_info(info, cut, true, false);
            sections.abbrev = abbrev;
            const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
            test_module_file file(tag, module.data);
            ASSERT_TRUE(file.ok());
            inner::stacktrace_symbol symbol;
            EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol)) << "cut=" << cut;
            EXPECT_TRUE(symbol_consistent(symbol)) << "cut=" << cut;
        }
    };
    test_dwarf_unit compile_unit(true, 5, 8);
    compile_unit.begin_node(test_tag_compile_unit, false);
    compile_unit.end_node();
    check_template("v5_compile_header_trunc", compile_unit.finish(), compile_unit.abbrev_bytes());
    test_dwarf_unit type_unit(true, 5, 8);
    type_unit.set_unit_type(2);
    type_unit.set_type_signature(0x1122334455667788ULL, 0x20);
    type_unit.begin_node(test_tag_compile_unit, false);
    type_unit.end_node();
    check_template("v5_type_header_trunc", type_unit.finish(), type_unit.abbrev_bytes());
    test_dwarf_unit skeleton_unit(true, 5, 8);
    skeleton_unit.set_unit_type(4);
    skeleton_unit.set_dwo_id(0x12345678ULL);
    skeleton_unit.begin_node(test_tag_compile_unit, false);
    skeleton_unit.end_node();
    check_template("v5_skeleton_header_trunc", skeleton_unit.finish(), skeleton_unit.abbrev_bytes());
#endif
}

TEST_F(StacktraceTest, DwarfInvalidRootCodeRejected) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, false);
    unit.end_node();
    byte_vector info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    ASSERT_EQ(info.size(), 12u);
    sections.info = info;
    sections.info[11] = 0;
    test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("root_code_zero", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));

    sections.info = info;
    sections.info.resize(12);
    sections.info[11] = 0x80;
    patch_test_uint(sections.info, 0, 4, 8, true);
    const test_module truncated = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file truncated_file("root_code_truncated", truncated.data);
    ASSERT_TRUE(truncated_file.ok());
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(truncated_file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));

    test_debug_sections child_sections;
    test_dwarf_unit child_unit(true, 4, 8);
    child_unit.begin_node(test_tag_compile_unit, true);
    child_unit.end_node();
    byte_vector child_info = child_unit.finish();
    ASSERT_EQ(child_info.size(), 13u);
    child_info[12] = 0x80;
    child_sections.info = child_info;
    child_sections.abbrev = child_unit.abbrev_bytes();
    const test_module child_module = build_debug_module(child_sections, vector<test_symbol>(), true, true, 2);
    test_module_file child_file("child_code_truncated", child_module.data);
    ASSERT_TRUE(child_file.ok());
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(child_file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfResolverRejectsDirectoryPath) {
#ifdef NEFORCE_PLATFORM_POSIX
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(".", 0x1000, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}
TEST_F(StacktraceTest, DwarfLineTrailingSpecialOpcodeAtUnitEnd) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_string(test_at_comp_dir, "/src");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x7000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.attribute_number(test_at_stmt_list, test_form_sec_offset, 0);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x7000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x1000);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.tables = build_v2_line_tables("main.c");
    byte_vector program = line_program_set_address(0x7000, 8, true);
    program.push_back(3);
    append_sleb_bytes(program, 9);
    program.push_back(1);
    line.program = program;
    sections.line = build_line_table(line);
    sections.line.push_back(13);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_trailing_special", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x7005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 10u);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfResolverSymtabExactEndSection) {
#ifdef NEFORCE_PLATFORM_POSIX
    const string names("\0.shstrtab\0.strtab\0.symtab\0", 27);
    const string strtab_content("\0func\0", 6);
    byte_vector symtab(48, 0);
    put_u32(symtab, 24, 1, true);
    symtab[28] = 0x12;
    put_u16(symtab, 30, 1, true);
    put_u64(symtab, 32, 0x4400, true);
    put_u64(symtab, 40, 0x100, true);
    const size_t section_header_size = 64;
    const size_t section_table_offset = 64;
    const size_t data_start = section_table_offset + 4 * section_header_size;
    const size_t names_offset = data_start;
    const size_t strtab_offset = names_offset + names.size();
    const size_t symtab_offset = strtab_offset + strtab_content.size();
    const size_t total = symtab_offset + symtab.size();
    byte_vector data(total, 0);
    data[0] = 0x7F;
    data[1] = 'E';
    data[2] = 'L';
    data[3] = 'F';
    data[4] = 2;
    data[5] = 1;
    data[6] = 1;
    put_u16(data, 16, 2, true);
    put_u16(data, 18, 0x3E, true);
    put_u32(data, 20, 1, true);
    put_u64(data, 40, section_table_offset, true);
    put_u16(data, 52, 64, true);
    put_u16(data, 58, 64, true);
    put_u16(data, 60, 4, true);
    put_u16(data, 62, 1, true);
    for (size_t index = 0; index < names.size(); ++index) {
        data[names_offset + index] = static_cast<byte_t>(names[index]);
    }
    for (size_t index = 0; index < strtab_content.size(); ++index) {
        data[strtab_offset + index] = static_cast<byte_t>(strtab_content[index]);
    }
    for (size_t index = 0; index < symtab.size(); ++index) {
        data[symtab_offset + index] = symtab[index];
    }
    const auto put_section = [&](const size_t index, const uint32_t name_offset, const uint32_t type,
                                 const uint64_t offset, const uint64_t size, const uint32_t link,
                                 const uint64_t entry_size) {
        const size_t base = section_table_offset + index * section_header_size;
        put_u32(data, base, name_offset, true);
        put_u32(data, base + 4, type, true);
        put_u64(data, base + 24, offset, true);
        put_u64(data, base + 32, size, true);
        put_u32(data, base + 40, link, true);
        put_u64(data, base + 56, entry_size, true);
    };
    put_section(1, 1, 3, names_offset, names.size(), 0, 0);
    put_section(2, 11, 3, strtab_offset, strtab_content.size(), 0, 0);
    put_section(3, 19, 2, symtab_offset, symtab.size(), 2, 24);
    test_module_file file("symtab_exact_end", data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4405, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
#endif
}

TEST_F(StacktraceTest, DwarfResolverSymtabIgnoresBytesAfterSection) {
#ifdef NEFORCE_PLATFORM_POSIX
    const string strtab_content("\0real\0fake\0", 11);
    byte_vector strtab_bytes;
    for (size_t index = 0; index < strtab_content.size(); ++index) {
        strtab_bytes.push_back(static_cast<byte_t>(strtab_content[index]));
    }
    byte_vector symtab(48, 0);
    put_u32(symtab, 24, 1, true);
    symtab[28] = 0x12;
    put_u16(symtab, 30, 1, true);
    put_u64(symtab, 32, 0x4000, true);
    put_u64(symtab, 40, 0x100, true);
    byte_vector fake(24, 0);
    put_u32(fake, 0, 6, true);
    fake[4] = 0x12;
    put_u16(fake, 6, 1, true);
    put_u64(fake, 8, 0x4200, true);
    put_u64(fake, 16, 0x100, true);
    vector<test_section> input;
    test_section strtab_section;
    strtab_section.name = ".strtab";
    strtab_section.type = 3;
    strtab_section.bytes = strtab_bytes;
    input.push_back(strtab_section);
    test_section symtab_section;
    symtab_section.name = ".symtab";
    symtab_section.type = 2;
    symtab_section.link_name = ".strtab";
    symtab_section.entry_size = 24;
    symtab_section.bytes = symtab;
    input.push_back(symtab_section);
    test_section fake_section;
    fake_section.name = ".fake";
    fake_section.type = 1;
    fake_section.bytes = fake;
    input.push_back(fake_section);
    const test_module module = build_test_elf(true, true, 2, input, vector<test_symbol>());
    test_module_file file("symtab_fake_after", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4205, 0, symbol));
    EXPECT_EQ(symbol.name, "real");
    EXPECT_FALSE(symbol.has_location);
#endif
}

TEST_F(StacktraceTest, DwarfLineTableV5MaxDirectoryCount) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_line_table_spec line;
    line.version = 5;
    line.address_size = 8;
    line.line_address_size = 8;
    byte_vector tables;
    tables.reserve(70000);
    tables.push_back(1);
    append_line_v5_format(tables, 1, test_form_string);
    append_uleb_bytes(tables, 65535);
    for (size_t index = 0; index < 65535; ++index) {
        tables.push_back(0);
    }
    tables.push_back(2);
    append_line_v5_format(tables, 1, test_form_string);
    append_line_v5_format(tables, 2, test_form_data1);
    append_uleb_bytes(tables, 2);
    append_cstring_bytes(tables, "dummy.c");
    append_uint_bytes(tables, 0, 1, true);
    append_cstring_bytes(tables, "main.c");
    append_uint_bytes(tables, 0, 1, true);
    line.tables = tables;
    line.program = line_program_set_address(0x1000, 8, true);
    line.program.push_back(1);
    const test_debug_sections sections = make_line_test_sections(build_line_table(line), 0);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_v5_max_dirs", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "main.c");
    EXPECT_EQ(symbol.line, 1u);
#endif
}

TEST_F(StacktraceTest, DwarfLineTableV5MaxFileCount) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_line_table_spec line;
    line.version = 5;
    line.address_size = 8;
    line.line_address_size = 8;
    byte_vector tables;
    tables.reserve(132000);
    tables.push_back(1);
    append_line_v5_format(tables, 1, test_form_string);
    append_uleb_bytes(tables, 0);
    tables.push_back(1);
    append_line_v5_format(tables, 1, test_form_string);
    append_uleb_bytes(tables, 65535);
    for (size_t index = 0; index < 65535; ++index) {
        tables.push_back('a');
        tables.push_back(0);
    }
    line.tables = tables;
    line.program = line_program_set_address(0x1000, 8, true);
    line.program.push_back(1);
    const test_debug_sections sections = make_line_test_sections(build_line_table(line), 0);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_v5_max_files", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/a");
    EXPECT_EQ(symbol.line, 1u);
#endif
}

TEST_F(StacktraceTest, DwarfLineTableV4MaxDirectoryCount) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    byte_vector tables;
    tables.reserve(132000);
    for (size_t index = 0; index < 65534; ++index) {
        append_cstring_bytes(tables, "x");
    }
    tables.push_back(0);
    append_cstring_bytes(tables, "main.c");
    append_uleb_bytes(tables, 0);
    append_uleb_bytes(tables, 0);
    append_uleb_bytes(tables, 0);
    tables.push_back(0);
    line.tables = tables;
    line.program = line_program_set_address(0x1000, 8, true);
    line.program.push_back(1);
    const test_debug_sections sections = make_line_test_sections(build_line_table(line), 0);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_v4_max_dirs", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/main.c");
    EXPECT_EQ(symbol.line, 1u);

    byte_vector overflow_tables;
    overflow_tables.reserve(132000);
    for (size_t index = 0; index < 65535; ++index) {
        append_cstring_bytes(overflow_tables, "x");
    }
    overflow_tables.push_back(0);
    line.tables = overflow_tables;
    const test_debug_sections overflow_sections = make_line_test_sections(build_line_table(line), 0);
    const test_module overflow_module = build_debug_module(overflow_sections, vector<test_symbol>(), true, true, 2);
    test_module_file overflow_file("line_v4_over_max_dirs", overflow_module.data);
    ASSERT_TRUE(overflow_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(overflow_file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineTableV4MaxFileCount) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    byte_vector tables;
    tables.reserve(330000);
    tables.push_back(0);
    for (size_t index = 0; index < 65534; ++index) {
        append_cstring_bytes(tables, "a");
        append_uleb_bytes(tables, 0);
        append_uleb_bytes(tables, 0);
        append_uleb_bytes(tables, 0);
    }
    tables.push_back(0);
    line.tables = tables;
    line.program = line_program_set_address(0x1000, 8, true);
    line.program.push_back(1);
    const test_debug_sections sections = make_line_test_sections(build_line_table(line), 0);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_v4_max_files", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol.has_location);
    EXPECT_EQ(symbol.file, "/src/a");
    EXPECT_EQ(symbol.line, 1u);

    byte_vector overflow_tables;
    overflow_tables.reserve(330000);
    overflow_tables.push_back(0);
    for (size_t index = 0; index < 65535; ++index) {
        append_cstring_bytes(overflow_tables, "a");
        append_uleb_bytes(overflow_tables, 0);
        append_uleb_bytes(overflow_tables, 0);
        append_uleb_bytes(overflow_tables, 0);
    }
    overflow_tables.push_back(0);
    line.tables = overflow_tables;
    const test_debug_sections overflow_sections = make_line_test_sections(build_line_table(line), 0);
    const test_module overflow_module = build_debug_module(overflow_sections, vector<test_symbol>(), true, true, 2);
    test_module_file overflow_file("line_v4_over_max_files", overflow_module.data);
    ASSERT_TRUE(overflow_file.ok());
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(overflow_file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfResolverMaxSectionCount) {
#ifdef NEFORCE_PLATFORM_POSIX
    vector<test_symbol> symbols;
    symbols.push_back(make_test_symbol("func", 0x4400, 0x100));
    vector<test_section> input;
    input.reserve(65531);
    for (size_t index = 0; index < 65531; ++index) {
        test_section section;
        section.name = ".d";
        section.type = 1;
        input.push_back(section);
    }
    const test_module module = build_test_elf(true, true, 2, input, symbols);
    ASSERT_EQ(module.shnum, 65535u);
    test_module_file file("elf_max_sections", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x4405, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
#endif
}
TEST_F(StacktraceTest, DwarfResolverRejectsEachElfMagicMismatch) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto check = [](const char* tag, const byte_vector& bytes) {
        test_module_file file(tag, bytes);
        ASSERT_TRUE(file.ok());
        inner::stacktrace_symbol symbol;
        EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x401000, 0, symbol));
        EXPECT_TRUE(symbol_consistent(symbol));
    };
    byte_vector base(128, 0);
    base[0] = 0x7F;
    base[1] = 'E';
    base[2] = 'L';
    base[3] = 'F';
    base[1] = 'X';
    check("elf_magic_e", base);
    base[1] = 'E';
    base[2] = 'X';
    check("elf_magic_l", base);
    base[2] = 'L';
    base[3] = 'X';
    check("elf_magic_f", base);
#endif
}

TEST_F(StacktraceTest, DwarfSectionBoundsBothDirections) {
#ifdef NEFORCE_PLATFORM_POSIX
    vector<test_symbol> symbols;
    symbols.push_back(make_test_symbol("func", 0x401000, 0x100));
    test_module module = build_test_elf(true, true, 2, vector<test_section>(), symbols);
    const uint64_t shstrtab = module.index_of(".shstrtab");
    ASSERT_NE(shstrtab, static_cast<uint64_t>(-1));
    put_u64(module.data, static_cast<size_t>(module.header_offset(shstrtab) + 24), module.data.size() + 64, true);
    test_module_file file("shstrtab_offset_high", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x401010, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));

    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    test_module debug_module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    const uint64_t info = debug_module.index_of(".debug_info");
    ASSERT_NE(info, static_cast<uint64_t>(-1));
    put_u64(debug_module.data, static_cast<size_t>(debug_module.header_offset(info) + 32),
            debug_module.data.size() + 100, true);
    test_module_file debug_file("debug_info_size_high", debug_module.data);
    ASSERT_TRUE(debug_file.ok());
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(debug_file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfBlockLengthExceedsInfoSize) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_debug_sections sections;
    test_dwarf_unit unit(true, 4, 8);
    unit.begin_node(test_tag_compile_unit, true);
    unit.attribute_string(test_at_name, "unit");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data8, 0x1000);
    byte_vector raw_length;
    append_uleb_bytes(raw_length, 10000);
    unit.attribute_raw(test_at_producer, test_form_block, raw_length);
    unit.begin_node(test_tag_subprogram, false);
    unit.attribute_string(test_at_name, "func");
    unit.attribute_number(test_at_low_pc, test_form_addr, 0x1000);
    unit.attribute_number(test_at_high_pc, test_form_data4, 0x100);
    unit.end_node();
    unit.end_node();
    sections.info = unit.finish();
    sections.abbrev = unit.abbrev_bytes();
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("block_length_high", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    EXPECT_FALSE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}

TEST_F(StacktraceTest, DwarfLineEndSequenceWithNonPositiveLine) {
#ifdef NEFORCE_PLATFORM_POSIX
    test_line_table_spec line;
    line.version = 4;
    line.address_size = 8;
    line.tables = build_v2_line_tables("main.c");
    line.program = line_program_set_address(0x1000, 8, true);
    line.program.push_back(3);
    append_sleb_bytes(line.program, -5);
    line.program.push_back(0);
    append_uleb_bytes(line.program, 1);
    line.program.push_back(1);
    const test_debug_sections sections = make_line_test_sections(build_line_table(line), 0);
    const test_module module = build_debug_module(sections, vector<test_symbol>(), true, true, 2);
    test_module_file file("line_end_line_zero", module.data);
    ASSERT_TRUE(file.ok());
    inner::stacktrace_symbol symbol;
    ASSERT_TRUE(inner::resolve_stacktrace_symbol(file.path_string(), 0x1005, 0, symbol));
    EXPECT_EQ(symbol.name, "func");
    EXPECT_FALSE(symbol.has_location);
    EXPECT_TRUE(symbol_consistent(symbol));
#endif
}
TEST_F(StacktraceTest, SymbolCacheEvictsAndRemainsConsistent) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto address = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&neforce::stacktrace::current));
    const stacktrace::frame known(address);
    const string known_name = known.name();
    ASSERT_FALSE(known_name.empty());
    const string known_file = known.source_file();
    const size_t known_line = known.source_line();
    for (size_t index = 0; index < 5000; ++index) {
        const auto synthetic = reinterpret_cast<void*>(static_cast<uintptr_t>(0x10000000ULL + index * 16U));
        const stacktrace::frame transient(synthetic);
        const string first_name = transient.name();
        const string second_name = transient.name();
        ASSERT_EQ(first_name, second_name);
        const string first_file = transient.source_file();
        const string second_file = transient.source_file();
        ASSERT_EQ(first_file, second_file);
    }
    const stacktrace::frame cached(address);
    EXPECT_EQ(cached.name(), known_name);
    EXPECT_EQ(cached.source_file(), known_file);
    EXPECT_EQ(cached.source_line(), known_line);
#endif
}

TEST_F(StacktraceTest, SymbolCacheConcurrentResolutionIsSafe) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto address = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&neforce::stacktrace::current));
    const stacktrace::frame baseline(address);
    const string expected_name = baseline.name();
    ASSERT_FALSE(expected_name.empty());
    const string expected_file = baseline.source_file();
    const size_t expected_line = baseline.source_line();
    atomic<int> mismatches{0};
    constexpr int num_threads = 4;
    vector<thread> workers;
    for (int worker_index = 0; worker_index < num_threads; ++worker_index) {
        workers.emplace_back([&mismatches, &expected_name, &expected_file, expected_line, address, worker_index]() {
            for (int iteration = 0; iteration < 200; ++iteration) {
                const stacktrace::frame shared(address);
                if (shared.name() != expected_name) {
                    mismatches.fetch_add(1);
                }
                if (shared.source_file() != expected_file) {
                    mismatches.fetch_add(1);
                }
                if (shared.source_line() != expected_line) {
                    mismatches.fetch_add(1);
                }
                if ((iteration + worker_index) % 4 == 0) {
                    const auto synthetic = reinterpret_cast<void*>(
                            static_cast<uintptr_t>(0x20000000ULL + static_cast<uint64_t>(iteration) * 0x40ULL +
                                                   static_cast<uint64_t>(worker_index)));
                    const stacktrace::frame transient(synthetic);
                    const string first = transient.name();
                    const string second = transient.name();
                    if (first != second) {
                        mismatches.fetch_add(1);
                    }
                }
            }
        });
    }
    for (thread& worker: workers) {
        worker.join();
    }
    EXPECT_EQ(mismatches.load(), 0);
#endif
}

TEST_F(StacktraceTest, FromException_EmptyPointerReturnsEmptyStack) {
    const exception_ptr empty;
    const stacktrace st = stacktrace::from_exception(empty, 4);
    EXPECT_TRUE(st.empty());
    EXPECT_EQ(st.size(), 0u);
    EXPECT_EQ(st.to_string(), "");
}

TEST_F(StacktraceTest, FromException_StoredPointerReturnsStack) {
    const exception_ptr ep = make_exception_ptr(value_exception("stored"));
    const stacktrace st = stacktrace::from_exception(ep, 8);
    EXPECT_FALSE(st.empty());
    EXPECT_LE(st.size(), 8u);
}

TEST_F(StacktraceTest, FromException_TracedWrapperUsesStoredTrace) {
    const stacktrace expected = capture_stack_from_helper();
    const exception_ptr ep = make_traced_exception_ptr(value_exception("traced"), expected);
    const stacktrace actual = stacktrace::from_exception(ep, 16);
    EXPECT_EQ(actual.size(), expected.size());
    EXPECT_EQ(actual.to_string(), expected.to_string());
}

TEST_F(StacktraceTest, FromException_EmptyTracedWrapperFallsBackToCurrentStack) {
    const exception_ptr ep = make_traced_exception_ptr(value_exception("fallback"), stacktrace(0, 0));
    const stacktrace st = stacktrace::from_exception(ep, 8);
    EXPECT_FALSE(st.empty());
    EXPECT_LE(st.size(), 8u);
}

TEST_F(StacktraceTest, FromException_UsesExceptionBaseTraceAfterCurrentException) {
    const stacktrace expected = capture_stack_from_helper();
    value_exception error("base trace");
    error.set_trace(expected);
    try {
        throw error;
    } catch (...) {
        const exception_ptr ep = current_exception();
        const stacktrace st = stacktrace::from_exception(ep, 16);
        EXPECT_EQ(st.size(), expected.size());
        EXPECT_EQ(st.to_string(), expected.to_string());
    }
}

TEST_F(StacktraceTest, MakeTracedExceptionPtrCopiesExceptionBaseTrace) {
    const stacktrace expected = capture_stack_from_helper();
    value_exception error("copy trace");
    error.set_trace(expected);
    const exception_ptr ep = make_traced_exception_ptr(error);
    const stacktrace st = stacktrace::from_exception(ep, 16);
    EXPECT_EQ(st.size(), expected.size());
    EXPECT_EQ(st.to_string(), expected.to_string());
    error.clear_trace();
    EXPECT_EQ(error.trace(), nullptr);
    const exception_ptr fallback = make_traced_exception_ptr(error);
    EXPECT_TRUE(fallback);
}
