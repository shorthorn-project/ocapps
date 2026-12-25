#include "ocapps/core/inspect.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <unordered_set>
#include "ocapps/core/utils.hpp"

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>

#ifdef OCAPPS_ENABLE_ISA_SCAN
#include <Zydis/Zydis.h>
#endif

namespace ocapps::inspect {

    namespace {

        uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8)); }

        uint32_t rd32(const uint8_t* p) {
            return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
        }

        struct PeSection {
            uint32_t virtual_size = 0;
            uint32_t virtual_addr = 0;
            uint32_t raw_size = 0;
            uint32_t raw_ptr = 0;
            uint32_t characteristics = 0;
        };

        struct PeLayout {
            bool ok = false;
            bool is_pe32_plus = false;
            model::Arch arch = model::Arch::Any;
            uint32_t entry_rva = 0;
            uint32_t import_rva = 0;
            std::vector<PeSection> sections;
        };

        uint64_t rva_to_offset(const PeLayout& pe, uint32_t rva) {
            for (const auto& s : pe.sections) {
                const uint32_t span = std::max(s.virtual_size, s.raw_size);
                if (rva >= s.virtual_addr && rva < s.virtual_addr + span) {
                    const uint32_t delta = rva - s.virtual_addr;
                    if (delta < s.raw_size) {
                        return static_cast<uint64_t>(s.raw_ptr) + delta;
                    }
                }
            }
            return UINT64_MAX;
        }

        struct ByteSource {
            const uint8_t* mem = nullptr;
            size_t mem_size = 0;
            std::ifstream* file = nullptr;
            uint64_t file_size = 0;

            uint64_t size() const { return mem ? mem_size : file_size; }

            size_t read_at(uint64_t off, uint8_t* dst, size_t len) const {
                if (off >= size()) return 0;
                const size_t avail = static_cast<size_t>(std::min<uint64_t>(len, size() - off));
                if (mem) {
                    std::memcpy(dst, mem + off, avail);
                    return avail;
                }
                file->clear();
                file->seekg(static_cast<std::streamoff>(off), std::ios::beg);
                file->read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(avail));
                return static_cast<size_t>(file->gcount());
            }

            std::string read_cstr(uint64_t off, size_t max_len = 256) const {
                std::vector<uint8_t> buf(max_len);
                const size_t got = read_at(off, buf.data(), max_len);
                size_t len = 0;
                while (len < got && buf[len] != 0) {
                    ++len;
                }
                return std::string(reinterpret_cast<const char*>(buf.data()), len);
            }
        };

        PeLayout parse_pe_layout(const ByteSource& src) {
            PeLayout pe;
            std::array<uint8_t, 64> dos{};
            if (src.read_at(0, dos.data(), dos.size()) < 64 || dos[0] != 'M' || dos[1] != 'Z') {
                return pe;
            }
            const uint32_t pe_off = rd32(dos.data() + 60);
            std::array<uint8_t, 24> coff{};
            if (src.read_at(pe_off, coff.data(), coff.size()) < 24 || std::memcmp(coff.data(), "PE\0\0", 4) != 0) {
                return pe;
            }

            const uint16_t machine = rd16(coff.data() + 4);
            if (machine == 0x014Cu) {
                pe.arch = model::Arch::X86;
            } else if (machine == 0x8664u) {
                pe.arch = model::Arch::X64;
            } else {
                pe.arch = model::Arch::Any;
            }

            const uint16_t num_sections = rd16(coff.data() + 6);
            const uint16_t opt_size = rd16(coff.data() + 20);
            if (opt_size < 96 || num_sections > 128) {
                return pe;
            }

            std::vector<uint8_t> opt(opt_size);
            const size_t got_opt = src.read_at(static_cast<uint64_t>(pe_off) + 24u, opt.data(), opt_size);
            if (got_opt < 96u) {
                return pe;
            }

            const uint16_t opt_magic = rd16(opt.data());
            pe.is_pe32_plus = (opt_magic == 0x020Bu);
            if (opt_magic != 0x010Bu && opt_magic != 0x020Bu) {
                return pe;
            }
            const size_t dd_off = pe.is_pe32_plus ? 112u : 96u;
            if (got_opt < dd_off) {
                return pe;
            }
            pe.entry_rva = rd32(opt.data() + 16);

            const uint32_t num_rvas = pe.is_pe32_plus ? rd32(opt.data() + 108) : rd32(opt.data() + 92);
            if (num_rvas >= 2 && dd_off + 16u <= got_opt) {
                pe.import_rva = rd32(opt.data() + dd_off + 8u);
            }

            const uint64_t sec_off = static_cast<uint64_t>(pe_off) + 24u + opt_size;
            pe.sections.reserve(num_sections);
            std::array<uint8_t, 40> sec{};
            for (uint16_t i = 0; i < num_sections; ++i) {
                if (src.read_at(sec_off + static_cast<uint64_t>(i) * 40u, sec.data(), 40u) < 40u) {
                    break;
                }
                PeSection s;
                s.virtual_size = rd32(sec.data() + 8);
                s.virtual_addr = rd32(sec.data() + 12);
                s.raw_size = rd32(sec.data() + 16);
                s.raw_ptr = rd32(sec.data() + 20);
                s.characteristics = rd32(sec.data() + 36);
                pe.sections.push_back(s);
            }

            pe.ok = true;
            return pe;
        }

        void map_dll_to_deps(std::string_view dll, std::unordered_set<std::string>& deps) {
            if (dll == "vcruntime140.dll" || dll == "vcruntime140_1.dll" || dll == "msvcp140.dll" ||
                dll == "concrt140.dll" || dll == "mfc140u.dll" || dll == "ucrtbase.dll" ||
                dll.starts_with("api-ms-win-crt-")) {
                deps.insert("vc_redist_2015");
            } else if (dll == "msvcr120.dll" || dll == "msvcp120.dll") {
                deps.insert("vc_redist_2013");
            } else if (dll == "msvcr110.dll" || dll == "msvcp110.dll") {
                deps.insert("vc_redist_2012");
            } else if (dll == "msvcr100.dll" || dll == "msvcp100.dll") {
                deps.insert("vc_redist_2010");
            } else if (dll == "msvcr90.dll" || dll == "msvcp90.dll") {
                deps.insert("vc_redist_2008");
            } else if (dll.starts_with("d3dx9_") || dll.starts_with("d3dcompiler_") ||
                       dll.starts_with("xinput1_") || dll.starts_with("xaudio2_")) {
                deps.insert("dxwebsetup");
            }
        }

        void extract_imports(const ByteSource& src, const PeLayout& pe, BinaryReport& report) {
            if (pe.import_rva == 0) {
                return;
            }
            const uint64_t desc_off = rva_to_offset(pe, pe.import_rva);
            if (desc_off == UINT64_MAX) {
                return;
            }

            std::unordered_set<std::string> dll_set;
            std::unordered_set<std::string> dep_set;
            std::array<uint8_t, 20> desc{};

            for (size_t i = 0; i < 512; ++i) {
                if (src.read_at(desc_off + i * 20u, desc.data(), 20u) < 20u) {
                    break;
                }
                const uint32_t orig_first = rd32(desc.data() + 0);
                const uint32_t name_rva = rd32(desc.data() + 12);
                const uint32_t first_thunk = rd32(desc.data() + 16);
                if (orig_first == 0 && name_rva == 0 && first_thunk == 0) {
                    break;
                }
                if (name_rva == 0) {
                    continue;
                }
                const uint64_t name_off = rva_to_offset(pe, name_rva);
                if (name_off == UINT64_MAX) {
                    continue;
                }
                std::string dll = utils::lower_copy(src.read_cstr(name_off, 128));
                if (!dll.empty()) {
                    dll_set.insert(dll);
                    map_dll_to_deps(dll, dep_set);
                }
            }

            report.imported_dlls.assign(dll_set.begin(), dll_set.end());
            std::sort(report.imported_dlls.begin(), report.imported_dlls.end());
            report.suggested_deps.assign(dep_set.begin(), dep_set.end());
            std::sort(report.suggested_deps.begin(), report.suggested_deps.end());
        }

#ifdef OCAPPS_ENABLE_ISA_SCAN
        model::CpuLevel map_zydis_isa(ZydisISASet isa) {
            switch (isa) {
            case ZYDIS_ISA_SET_CMOV:
            case ZYDIS_ISA_SET_PPRO:
                return model::CpuLevel::Pentium2;
            case ZYDIS_ISA_SET_PENTIUMMMX:
                return model::CpuLevel::Mmx;
            case ZYDIS_ISA_SET_SSE:
            case ZYDIS_ISA_SET_SSEMXCSR:
            case ZYDIS_ISA_SET_SSE_PREFETCH:
                return model::CpuLevel::Sse;
            case ZYDIS_ISA_SET_SSE2:
            case ZYDIS_ISA_SET_SSE2MMX:
                return model::CpuLevel::Sse2;
            case ZYDIS_ISA_SET_SSE3:
            case ZYDIS_ISA_SET_SSE3X87:
                return model::CpuLevel::Sse3;
            case ZYDIS_ISA_SET_SSSE3:
            case ZYDIS_ISA_SET_SSSE3MMX:
                return model::CpuLevel::Ssse3;
            case ZYDIS_ISA_SET_SSE4:
            case ZYDIS_ISA_SET_SSE4A:
                return model::CpuLevel::Sse4_1;
            case ZYDIS_ISA_SET_SSE42:
                return model::CpuLevel::Sse4_2;
            case ZYDIS_ISA_SET_AVX:
                return model::CpuLevel::Avx;
            case ZYDIS_ISA_SET_AVX2:
            case ZYDIS_ISA_SET_AVX2GATHER:
            case ZYDIS_ISA_SET_FMA:
                return model::CpuLevel::Avx2;
            default:
                return model::CpuLevel::I586;
            }
        }

        bool is_scalar_sse_fp(ZydisMnemonic m) {
            switch (m) {
            case ZYDIS_MNEMONIC_MOVSS:
            case ZYDIS_MNEMONIC_ADDSS:
            case ZYDIS_MNEMONIC_SUBSS:
            case ZYDIS_MNEMONIC_MULSS:
            case ZYDIS_MNEMONIC_DIVSS:
            case ZYDIS_MNEMONIC_UCOMISS:
            case ZYDIS_MNEMONIC_CVTSI2SS:
            case ZYDIS_MNEMONIC_CVTTSS2SI:
                return true;
            default:
                return false;
            }
        }

        bool is_scalar_sse2_fp(ZydisMnemonic m) {
            switch (m) {
            case ZYDIS_MNEMONIC_MOVSD:
            case ZYDIS_MNEMONIC_ADDSD:
            case ZYDIS_MNEMONIC_SUBSD:
            case ZYDIS_MNEMONIC_MULSD:
            case ZYDIS_MNEMONIC_DIVSD:
            case ZYDIS_MNEMONIC_UCOMISD:
            case ZYDIS_MNEMONIC_CVTSI2SD:
            case ZYDIS_MNEMONIC_CVTTSD2SI:
                return true;
            default:
                return false;
            }
        }

        struct ScanCounters {
            model::CpuLevel entry_cpu = model::CpuLevel::I586;
            model::CpuLevel max_cpu = model::CpuLevel::I586;
            bool has_cpuid = false;
            uint32_t x87_count = 0;
            uint32_t scalar_sse_count = 0;
            uint32_t scalar_sse2_count = 0;
        };

        void decode_chunk(const ZydisDecoder& decoder, const uint8_t* data, size_t len, bool is_entry_region,
                          ScanCounters& out) {
            size_t off = 0;
            ZydisDecodedInstruction ins{};
            while (off < len) {
                if (ZYAN_SUCCESS(ZydisDecoderDecodeInstruction(&decoder, nullptr, data + off, len - off, &ins))) {
                    if (ins.mnemonic == ZYDIS_MNEMONIC_CPUID) {
                        out.has_cpuid = true;
                    }
                    if (ins.meta.isa_set == ZYDIS_ISA_SET_X87) {
                        out.x87_count++;
                    }
                    if (is_scalar_sse_fp(ins.mnemonic)) {
                        out.scalar_sse_count++;
                    }
                    if (is_scalar_sse2_fp(ins.mnemonic)) {
                        out.scalar_sse2_count++;
                    }

                    const model::CpuLevel lvl = map_zydis_isa(static_cast<ZydisISASet>(ins.meta.isa_set));
                    if (static_cast<int>(lvl) > static_cast<int>(out.max_cpu)) {
                        out.max_cpu = lvl;
                    }
                    if (is_entry_region && static_cast<int>(lvl) > static_cast<int>(out.entry_cpu)) {
                        out.entry_cpu = lvl;
                    }
                    off += (ins.length > 0) ? ins.length : 1u;
                } else {
                    ++off;
                }
            }
        }

        void scan_isa(const ByteSource& src, const PeLayout& pe, BinaryReport& report) {
            ZydisDecoder decoder{};
            const ZydisMachineMode mode =
                (pe.arch == model::Arch::X64) ? ZYDIS_MACHINE_MODE_LONG_64 : ZYDIS_MACHINE_MODE_LEGACY_32;
            const ZydisStackWidth stack =
                (pe.arch == model::Arch::X64) ? ZYDIS_STACK_WIDTH_64 : ZYDIS_STACK_WIDTH_32;
            if (!ZYAN_SUCCESS(ZydisDecoderInit(&decoder, mode, stack))) {
                return;
            }
            ZydisDecoderEnableMode(&decoder, ZYDIS_DECODER_MODE_MINIMAL, ZYAN_TRUE);

            ScanCounters counters;
            if (pe.arch == model::Arch::X64) {
                counters.entry_cpu = model::CpuLevel::Sse2;
                counters.max_cpu = model::CpuLevel::Sse2;
            }

            if (pe.entry_rva != 0) {
                const uint64_t ep_off = rva_to_offset(pe, pe.entry_rva);
                if (ep_off != UINT64_MAX) {
                    std::vector<uint8_t> ep_buf(4096);
                    const size_t got = src.read_at(ep_off, ep_buf.data(), ep_buf.size());
                    if (got > 0) {
                        decode_chunk(decoder, ep_buf.data(), got, true, counters);
                    }
                }
            }

            constexpr uint32_t kImageScnMemExecute = 0x20000000u;
            constexpr size_t kChunk = 65536u;
            constexpr size_t kMaxTotalBytes = 2u * 1024u * 1024u;
            std::vector<uint8_t> buf(kChunk);
            size_t scanned = 0;

            for (const auto& s : pe.sections) {
                if ((s.characteristics & kImageScnMemExecute) == 0 || s.raw_size == 0) {
                    continue;
                }
                const uint32_t sec_bytes =
                    (s.virtual_size > 0 && s.virtual_size < s.raw_size) ? s.virtual_size : s.raw_size;
                uint32_t pos = 0;
                while (pos < sec_bytes && scanned < kMaxTotalBytes) {
                    const size_t to_read =
                        std::min<size_t>({kChunk, static_cast<size_t>(sec_bytes - pos), kMaxTotalBytes - scanned});
                    const size_t got = src.read_at(static_cast<uint64_t>(s.raw_ptr) + pos, buf.data(), to_read);
                    if (got == 0) break;
                    decode_chunk(decoder, buf.data(), got, false, counters);
                    pos += static_cast<uint32_t>(got);
                    scanned += got;
                }
                if (scanned >= kMaxTotalBytes) break;
            }

            report.has_cpuid_dispatch = counters.has_cpuid;
            report.max_seen_cpu = counters.max_cpu;

            if (!counters.has_cpuid) {
                report.mandatory_cpu = counters.max_cpu;
            } else {
                report.mandatory_cpu = counters.entry_cpu;
                if (counters.scalar_sse2_count >= 16 && counters.scalar_sse2_count > counters.x87_count &&
                    static_cast<int>(report.mandatory_cpu) < static_cast<int>(model::CpuLevel::Sse2)) {
                    report.mandatory_cpu = model::CpuLevel::Sse2;
                } else if (counters.scalar_sse_count >= 16 && counters.scalar_sse_count > counters.x87_count &&
                           static_cast<int>(report.mandatory_cpu) < static_cast<int>(model::CpuLevel::Sse)) {
                    report.mandatory_cpu = model::CpuLevel::Sse;
                }
            }
        }
#endif

        BinaryReport inspect_source(const ByteSource& src) {
            BinaryReport report;
            const PeLayout pe = parse_pe_layout(src);
            if (!pe.ok) {
                return report;
            }
            report.valid_pe = true;
            report.arch = pe.arch;
            if (pe.arch == model::Arch::X64) {
                report.mandatory_cpu = model::CpuLevel::Sse2;
                report.max_seen_cpu = model::CpuLevel::Sse2;
            }
            extract_imports(src, pe, report);
#ifdef OCAPPS_ENABLE_ISA_SCAN
            scan_isa(src, pe, report);
#endif
            return report;
        }

        void merge_report(BinaryReport& dst, const BinaryReport& src) {
            if (!src.valid_pe) {
                return;
            }
            dst.valid_pe = true;
            if (dst.arch == model::Arch::Any || src.arch == model::Arch::X64) {
                dst.arch = src.arch;
            }
            if (static_cast<int>(src.mandatory_cpu) > static_cast<int>(dst.mandatory_cpu)) {
                dst.mandatory_cpu = src.mandatory_cpu;
            }
            if (static_cast<int>(src.max_seen_cpu) > static_cast<int>(dst.max_seen_cpu)) {
                dst.max_seen_cpu = src.max_seen_cpu;
            }
            dst.has_cpuid_dispatch = dst.has_cpuid_dispatch || src.has_cpuid_dispatch;

            dst.imported_dlls.insert(dst.imported_dlls.end(), src.imported_dlls.begin(), src.imported_dlls.end());
            std::sort(dst.imported_dlls.begin(), dst.imported_dlls.end());
            dst.imported_dlls.erase(std::unique(dst.imported_dlls.begin(), dst.imported_dlls.end()),
                                    dst.imported_dlls.end());

            dst.suggested_deps.insert(dst.suggested_deps.end(), src.suggested_deps.begin(), src.suggested_deps.end());
            std::sort(dst.suggested_deps.begin(), dst.suggested_deps.end());
            dst.suggested_deps.erase(std::unique(dst.suggested_deps.begin(), dst.suggested_deps.end()),
                                     dst.suggested_deps.end());
        }

        bool is_pe_extension(std::string_view name) {
            const std::string low = utils::lower_copy(name);
            return low.ends_with(".exe") || low.ends_with(".dll");
        }

    } // namespace

    BinaryReport inspect_pe_buffer(const uint8_t* data, size_t size) {
        ByteSource src{};
        src.mem = data;
        src.mem_size = size;
        return inspect_source(src);
    }

    BinaryReport inspect_pe(const std::filesystem::path& path, std::optional<pe::InstallerType> predetected_type) {
        const pe::InstallerType resolved = predetected_type ? *predetected_type : pe::detect(path);
        BinaryReport report;
        report.installer_type = resolved;

        std::error_code ec;
        const uint64_t fsize = std::filesystem::file_size(path, ec);
        if (ec || fsize == 0) {
            return report;
        }

        std::ifstream ifs(path, std::ios::binary);
        if (!ifs.is_open()) {
            return report;
        }
        ByteSource src{};
        src.file = &ifs;
        src.file_size = fsize;

        BinaryReport pe_rep = inspect_source(src);
        pe_rep.installer_type = resolved;
        return pe_rep;
    }

    BinaryReport inspect_zip(const std::filesystem::path& zip_path) {
        BinaryReport merged;
        merged.installer_type = pe::InstallerType::ZIP;

        mz_zip_archive archive{};
        if (!mz_zip_reader_init_file(&archive, zip_path.string().c_str(), 0)) {
            return merged;
        }

        constexpr uint64_t kMaxEntryBytes = 8u * 1024u * 1024u;
        const mz_uint count = mz_zip_reader_get_num_files(&archive);
        for (mz_uint i = 0; i < count; ++i) {
            mz_zip_archive_file_stat st{};
            if (!mz_zip_reader_file_stat(&archive, i, &st) || mz_zip_reader_is_file_a_directory(&archive, i)) {
                continue;
            }
            if (!is_pe_extension(st.m_filename) || st.m_uncomp_size == 0 || st.m_uncomp_size > kMaxEntryBytes) {
                continue;
            }
            size_t out_size = 0;
            void* mem = mz_zip_reader_extract_to_heap(&archive, i, &out_size, 0);
            if (mem) {
                BinaryReport entry_rep = inspect_pe_buffer(static_cast<const uint8_t*>(mem), out_size);
                merge_report(merged, entry_rep);
                mz_free(mem);
            }
        }

        mz_zip_reader_end(&archive);
        return merged;
    }

    BinaryReport inspect_path(const std::filesystem::path& path) {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            return {};
        }

        if (std::filesystem::is_directory(path, ec)) {
            BinaryReport merged;
            for (auto it = std::filesystem::recursive_directory_iterator(
                     path, std::filesystem::directory_options::skip_permission_denied, ec);
                 !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
                std::error_code item_ec;
                if (!it->is_regular_file(item_ec) || item_ec) continue;
                if (is_pe_extension(it->path().filename().string())) {
                    merge_report(merged, inspect_pe(it->path()));
                }
            }
            return merged;
        }

        const pe::InstallerType inst_type = pe::detect(path);
        if (inst_type == pe::InstallerType::ZIP) {
            return inspect_zip(path);
        }
        return inspect_pe(path, inst_type);
    }

} // namespace ocapps::inspect
