#include "ocapps/core/pe.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <unordered_map>
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>

namespace ocapps::pe {

    namespace {

        uint16_t read_u16(const unsigned char* p) {
            return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
        }

        uint32_t read_u32(const unsigned char* p) {
            return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
        }

        std::string lower_ext(const std::filesystem::path& p) {
            std::string ext = p.extension().string();
            for (char& c : ext) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return ext;
        }

        struct PeScanInfo {
            uint64_t overlay_off = 0;
            uint64_t rsrc_off = 0;
            uint64_t rsrc_size = 0;
            bool has_wixburn = false;
        };

        PeScanInfo parse_pe_scan_info(std::ifstream& file) {
            PeScanInfo info;
            std::array<unsigned char, 64> dos{};
            file.seekg(0, std::ios::beg);
            file.read(reinterpret_cast<char*>(dos.data()), static_cast<std::streamsize>(dos.size()));
            if (file.gcount() < 64 || dos[0] != 'M' || dos[1] != 'Z') {
                return info;
            }
            const uint32_t pe_off = read_u32(dos.data() + 60);
            if (pe_off > 16u * 1024u * 1024u) {
                return info;
            }

            std::array<unsigned char, 24> pe_hdr{};
            file.seekg(static_cast<std::streamoff>(pe_off), std::ios::beg);
            file.read(reinterpret_cast<char*>(pe_hdr.data()), static_cast<std::streamsize>(pe_hdr.size()));
            if (file.gcount() < 24 || std::memcmp(pe_hdr.data(), "PE\0\0", 4) != 0) {
                return info;
            }

            const uint16_t num_sections = read_u16(pe_hdr.data() + 6);
            const uint16_t opt_hdr_size = read_u16(pe_hdr.data() + 20);
            const uint64_t sec_table_off = static_cast<uint64_t>(pe_off) + 24u + opt_hdr_size;

            std::array<unsigned char, 40> sec{};
            file.seekg(static_cast<std::streamoff>(sec_table_off), std::ios::beg);
            for (uint16_t i = 0; i < num_sections && i < 96; ++i) {
                file.read(reinterpret_cast<char*>(sec.data()), static_cast<std::streamsize>(sec.size()));
                if (file.gcount() < 40) break;
                size_t name_len = 0;
                while (name_len < 8 && sec[name_len] != 0) ++name_len;
                const std::string_view name(reinterpret_cast<const char*>(sec.data()), name_len);
                const uint32_t raw_size = read_u32(sec.data() + 16);
                const uint32_t raw_ptr = read_u32(sec.data() + 20);
                if (name == ".wixburn") {
                    info.has_wixburn = true;
                } else if (name == ".rsrc" && raw_size > 0) {
                    info.rsrc_off = raw_ptr;
                    info.rsrc_size = raw_size;
                }
                if (raw_size > 0) {
                    info.overlay_off = std::max(info.overlay_off, static_cast<uint64_t>(raw_ptr) + raw_size);
                }
            }
            return info;
        }

        bool has_marker(std::string_view buf, std::string_view needle) {
            if (buf.find(needle) != std::string_view::npos) {
                return true;
            }
            if (needle.size() <= 32) {
                char u16[64];
                for (size_t i = 0; i < needle.size(); ++i) {
                    u16[i * 2] = needle[i];
                    u16[i * 2 + 1] = '\0';
                }
                return buf.find(std::string_view(u16, needle.size() * 2)) != std::string_view::npos;
            }
            return false;
        }

        struct ScanHits {
            InstallerType strong = InstallerType::UNKNOWN;
            bool has_7zip_brand = false;
            bool has_7z_sfx_cfg = false;
            bool has_7z_magic = false;
        };

        void scan_window_for_markers(std::ifstream& file, uint64_t start_off, uint64_t max_bytes, ScanHits& hits) {
            constexpr size_t kChunk = 65536;
            constexpr size_t kOverlap = 64;
            std::vector<char> buf(kChunk + kOverlap);

            file.clear();
            file.seekg(static_cast<std::streamoff>(start_off), std::ios::beg);
            if (!file.good()) {
                return;
            }

            static constexpr char k7zMagic[6] = {'7', 'z', '\xBC', '\xAF', '\x27', '\x1C'};
            size_t carry = 0;
            uint64_t remaining = max_bytes;
            while (remaining > 0) {
                const size_t to_read = static_cast<size_t>(std::min<uint64_t>(kChunk, remaining));
                file.read(buf.data() + carry, static_cast<std::streamsize>(to_read));
                const size_t got = static_cast<size_t>(file.gcount());
                if (got == 0) {
                    break;
                }

                const size_t total = carry + got;
                const std::string_view view(buf.data(), total);

                if (hits.strong == InstallerType::UNKNOWN) {
                    if (has_marker(view, "WixBurn") || has_marker(view, "BurnStub")) {
                        hits.strong = InstallerType::WIX_BURN;
                        return;
                    }
                    if (has_marker(view, "Inno Setup") || has_marker(view, "InnoSetup") ||
                        has_marker(view, "JR.Inno.Setup")) {
                        hits.strong = InstallerType::INNO;
                        return;
                    }
                    if (has_marker(view, "NullsoftInst") || has_marker(view, "Nullsoft.NSIS") ||
                        has_marker(view, "Nullsoft Install System")) {
                        hits.strong = InstallerType::NSIS;
                        return;
                    }
                    if (has_marker(view, "InstallShield")) {
                        hits.strong = InstallerType::INSTALLSHIELD;
                        return;
                    }
                    if (has_marker(view, "wextract") || has_marker(view, "IExpress")) {
                        hits.strong = InstallerType::IEXPRESS;
                        return;
                    }
                    if (has_marker(view, "Squirrel.Windows") || has_marker(view, "SquirrelSetup")) {
                        hits.strong = InstallerType::SQUIRREL;
                        return;
                    }
                }

                if (!hits.has_7zip_brand && (has_marker(view, "7-Zip") || has_marker(view, "7zSetup"))) {
                    hits.has_7zip_brand = true;
                }
                if (!hits.has_7z_sfx_cfg && view.find(";!@Install@!UTF-8!") != std::string_view::npos) {
                    hits.has_7z_sfx_cfg = true;
                }
                if (!hits.has_7z_magic && view.find(std::string_view(k7zMagic, sizeof(k7zMagic))) != std::string_view::npos) {
                    hits.has_7z_magic = true;
                }

                remaining -= got;
                if (got < to_read) {
                    break;
                }
                carry = std::min(kOverlap, total);
                std::memmove(buf.data(), buf.data() + total - carry, carry);
            }
        }

        struct ZipReaderGuard {
            mz_zip_archive archive{};
            bool active = false;
            ~ZipReaderGuard() {
                if (active) {
                    mz_zip_reader_end(&archive);
                }
            }
        };

    } // namespace

    std::string_view installer_type_to_string(InstallerType type) {
        switch (type) {
        case InstallerType::MSI: return "msi";
        case InstallerType::INNO: return "inno";
        case InstallerType::NSIS: return "nsis";
        case InstallerType::WIX_BURN: return "wix_burn";
        case InstallerType::SEVENZIP_INSTALLER: return "7zip";
        case InstallerType::SEVENZIP_SFX: return "7z_sfx";
        case InstallerType::INSTALLSHIELD: return "installshield";
        case InstallerType::IEXPRESS: return "iexpress";
        case InstallerType::SQUIRREL: return "squirrel";
        case InstallerType::ZIP: return "zip";
        case InstallerType::UNKNOWN:
        default: return "unknown";
        }
    }

    InstallerType detect(const std::filesystem::path& file) {
        std::error_code ec;
        if (!std::filesystem::exists(file, ec)) {
            return InstallerType::UNKNOWN;
        }

        std::ifstream ifs(file, std::ios::binary);
        if (!ifs.is_open()) {
            return InstallerType::UNKNOWN;
        }

        std::array<unsigned char, 8> magic{};
        ifs.read(reinterpret_cast<char*>(magic.data()), static_cast<std::streamsize>(magic.size()));
        const std::streamsize n = ifs.gcount();
        if (n < 2) {
            return InstallerType::UNKNOWN;
        }

        if (n >= 8 && magic[0] == 0xD0 && magic[1] == 0xCF && magic[2] == 0x11 && magic[3] == 0xE0 &&
            magic[4] == 0xA1 && magic[5] == 0xB1 && magic[6] == 0x1A && magic[7] == 0xE1) {
            return InstallerType::MSI;
        }

        if (n >= 4 && magic[0] == 'P' && magic[1] == 'K' &&
            ((magic[2] == 0x03 && magic[3] == 0x04) || (magic[2] == 0x05 && magic[3] == 0x06) ||
             (magic[2] == 0x07 && magic[3] == 0x08))) {
            return InstallerType::ZIP;
        }

        const std::string ext = lower_ext(file);
        if (ext == ".msi") return InstallerType::MSI;
        if (ext == ".zip") return InstallerType::ZIP;

        if (magic[0] != 'M' || magic[1] != 'Z') {
            return InstallerType::UNKNOWN;
        }

        const PeScanInfo pe_info = parse_pe_scan_info(ifs);
        if (pe_info.has_wixburn) {
            return InstallerType::WIX_BURN;
        }

        ScanHits hits;
        if (pe_info.rsrc_size > 0) {
            scan_window_for_markers(ifs, pe_info.rsrc_off, std::min<uint64_t>(pe_info.rsrc_size, 512u * 1024u), hits);
            if (hits.strong != InstallerType::UNKNOWN) return hits.strong;
        }
        scan_window_for_markers(ifs, 0, 256u * 1024u, hits);
        if (hits.strong != InstallerType::UNKNOWN) return hits.strong;

        if (pe_info.overlay_off > 0) {
            const uint64_t start = (pe_info.overlay_off > 4096) ? (pe_info.overlay_off - 4096) : 0;
            scan_window_for_markers(ifs, start, 256u * 1024u, hits);
            if (hits.strong != InstallerType::UNKNOWN) return hits.strong;
        }

        if (hits.has_7z_sfx_cfg) return InstallerType::SEVENZIP_SFX;
        if (hits.has_7z_magic && hits.has_7zip_brand) return InstallerType::SEVENZIP_INSTALLER;
        if (hits.has_7z_magic) return InstallerType::SEVENZIP_SFX;
        return InstallerType::UNKNOWN;
    }

    std::string get_silent_args(InstallerType type, const std::string& override_args) {
        if (!override_args.empty()) {
            return override_args;
        }
        switch (type) {
        case InstallerType::MSI: return "/qn /norestart";
        case InstallerType::INNO: return "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART";
        case InstallerType::NSIS: return "/S";
        case InstallerType::WIX_BURN: return "/install /quiet /norestart";
        case InstallerType::SEVENZIP_INSTALLER: return "/S";
        case InstallerType::SEVENZIP_SFX: return "-y";
        case InstallerType::INSTALLSHIELD: return "/s";
        case InstallerType::IEXPRESS: return "/Q";
        case InstallerType::SQUIRREL: return "--silent";
        default: return "";
        }
    }

    bool is_safe_zip_entry_path(std::string_view entry_name) {
        if (entry_name.empty()) {
            return false;
        }
        if (entry_name.front() == '/' || entry_name.front() == '\\') {
            return false;
        }
        if (entry_name.size() >= 2 && std::isalpha(static_cast<unsigned char>(entry_name[0])) &&
            entry_name[1] == ':') {
            return false;
        }
        if (entry_name.find('\0') != std::string_view::npos) {
            return false;
        }

        size_t pos = 0;
        int depth = 0;
        while (pos < entry_name.size()) {
            size_t sep = entry_name.find_first_of("/\\", pos);
            std::string_view comp =
                (sep == std::string_view::npos) ? entry_name.substr(pos) : entry_name.substr(pos, sep - pos);
            if (comp == "..") {
                return false;
            }
            if (!comp.empty() && comp != ".") {
                ++depth;
            }
            if (sep == std::string_view::npos) break;
            pos = sep + 1;
        }
        return depth > 0;
    }

    bool extract_zip(const std::filesystem::path& zip_path, const std::filesystem::path& dest_dir,
                     std::vector<std::filesystem::path>* extracted_files, std::string* err_out) {
        ZipReaderGuard guard;
        if (!mz_zip_reader_init_file(&guard.archive, zip_path.string().c_str(), 0)) {
            if (err_out) *err_out = "Failed to open ZIP archive: " + zip_path.string();
            return false;
        }
        guard.active = true;

        std::error_code ec;
        std::filesystem::create_directories(dest_dir, ec);
        if (ec) {
            if (err_out) *err_out = "Cannot create extract directory: " + ec.message();
            return false;
        }

        const mz_uint num_files = mz_zip_reader_get_num_files(&guard.archive);
        for (mz_uint i = 0; i < num_files; ++i) {
            mz_zip_archive_file_stat st{};
            if (!mz_zip_reader_file_stat(&guard.archive, i, &st)) {
                if (err_out) *err_out = "Corrupt ZIP entry #" + std::to_string(i);
                return false;
            }
            const std::string_view name(st.m_filename);
            if (!is_safe_zip_entry_path(name)) {
                if (err_out) *err_out = "Unsafe path traversal entry in ZIP: " + std::string(name);
                return false;
            }

            std::string normalized(name);
            std::replace(normalized.begin(), normalized.end(), '\\', '/');
            const std::filesystem::path out_path = dest_dir / std::filesystem::path(normalized);

            if (mz_zip_reader_is_file_a_directory(&guard.archive, i)) {
                std::filesystem::create_directories(out_path, ec);
                continue;
            }

            if (out_path.has_parent_path()) {
                std::filesystem::create_directories(out_path.parent_path(), ec);
            }
            if (!mz_zip_reader_extract_to_file(&guard.archive, i, out_path.string().c_str(), 0)) {
                if (err_out) *err_out = "Failed extracting ZIP entry: " + std::string(name);
                return false;
            }
            if (extracted_files) {
                extracted_files->push_back(out_path);
            }
        }
        return true;
    }

    namespace {

        struct PeSec {
            uint32_t vaddr = 0;
            uint32_t vsize = 0;
            uint32_t raw_ptr = 0;
            uint32_t raw_size = 0;
        };

        bool rva_to_off(const std::vector<PeSec>& secs, uint32_t rva, uint64_t& off) {
            for (const auto& s : secs) {
                const uint32_t span = std::max(s.vsize, s.raw_size);
                if (rva >= s.vaddr && rva < s.vaddr + span) {
                    const uint32_t delta = rva - s.vaddr;
                    if (delta >= s.raw_size) return false;
                    off = static_cast<uint64_t>(s.raw_ptr) + delta;
                    return true;
                }
            }
            return false;
        }

        struct RsrcData {
            uint32_t rva = 0;
            uint32_t size = 0;
        };

        bool read_rsrc_data_entry(const uint8_t* rsrc, size_t rsrc_sz, uint32_t off, RsrcData& out) {
            if (static_cast<size_t>(off) + 16u > rsrc_sz) return false;
            out.rva = read_u32(rsrc + off);
            out.size = read_u32(rsrc + off + 4);
            return out.size > 0;
        }

        bool find_first_leaf_data(const uint8_t* rsrc, size_t rsrc_sz, uint32_t dir_off, RsrcData& out) {
            if (static_cast<size_t>(dir_off) + 16u > rsrc_sz) return false;
            const uint16_t n_named = read_u16(rsrc + dir_off + 12);
            const uint16_t n_id = read_u16(rsrc + dir_off + 14);
            const uint32_t total = static_cast<uint32_t>(n_named) + n_id;
            for (uint32_t i = 0; i < total; ++i) {
                const size_t e = static_cast<size_t>(dir_off) + 16u + static_cast<size_t>(i) * 8u;
                if (e + 8u > rsrc_sz) return false;
                const uint32_t sub = read_u32(rsrc + e + 4);
                if ((sub & 0x80000000u) == 0) {
                    if (read_rsrc_data_entry(rsrc, rsrc_sz, sub, out)) return true;
                }
            }
            return false;
        }

        bool extract_icon_from_pe_bytes(const uint8_t* data, size_t data_sz, const std::filesystem::path& out_ico) {
            if (data_sz < 64 || data[0] != 'M' || data[1] != 'Z') return false;
            const uint32_t pe_off = read_u32(data + 60);
            if (static_cast<size_t>(pe_off) + 24u > data_sz || std::memcmp(data + pe_off, "PE\0\0", 4) != 0) {
                return false;
            }
            const uint16_t num_secs = read_u16(data + pe_off + 6);
            const uint16_t opt_sz = read_u16(data + pe_off + 20);
            const size_t opt_off = static_cast<size_t>(pe_off) + 24u;
            if (opt_off + opt_sz > data_sz || opt_sz < 120) return false;

            const uint16_t magic = read_u16(data + opt_off);
            const size_t dd_off = (magic == 0x20bu) ? (opt_off + 112u) : (magic == 0x10bu ? (opt_off + 96u) : 0u);
            if (dd_off == 0u || dd_off + 24u > opt_off + opt_sz) return false;

            const uint32_t rsrc_rva = read_u32(data + dd_off + 16u);
            const uint32_t rsrc_va_sz = read_u32(data + dd_off + 20u);
            if (rsrc_rva == 0 || rsrc_va_sz < 16) return false;

            const size_t sec_off = opt_off + opt_sz;
            if (sec_off + static_cast<size_t>(num_secs) * 40u > data_sz) return false;
            std::vector<PeSec> secs;
            secs.reserve(num_secs);
            for (uint16_t i = 0; i < num_secs; ++i) {
                const uint8_t* sp = data + sec_off + static_cast<size_t>(i) * 40u;
                secs.push_back(PeSec{read_u32(sp + 12), read_u32(sp + 8), read_u32(sp + 20), read_u32(sp + 16)});
            }

            uint64_t rsrc_file_off = 0;
            if (!rva_to_off(secs, rsrc_rva, rsrc_file_off) || rsrc_file_off >= data_sz) return false;
            const size_t rsrc_sz = static_cast<size_t>(std::min<uint64_t>(rsrc_va_sz, data_sz - rsrc_file_off));
            const uint8_t* rsrc = data + rsrc_file_off;
            if (rsrc_sz < 16) return false;

            uint32_t grp_dir = 0;
            uint32_t ico_dir = 0;
            const uint16_t root_named = read_u16(rsrc + 12);
            const uint16_t root_id = read_u16(rsrc + 14);
            const uint32_t root_total = static_cast<uint32_t>(root_named) + root_id;
            for (uint32_t i = 0; i < root_total; ++i) {
                const size_t e = 16u + static_cast<size_t>(i) * 8u;
                if (e + 8u > rsrc_sz) break;
                const uint32_t id = read_u32(rsrc + e);
                const uint32_t sub = read_u32(rsrc + e + 4);
                if ((id & 0x80000000u) == 0 && (sub & 0x80000000u) != 0) {
                    if (id == 14u) grp_dir = sub & 0x7FFFFFFFu;
                    else if (id == 3u) ico_dir = sub & 0x7FFFFFFFu;
                }
            }
            if (grp_dir == 0 || ico_dir == 0) return false;

            if (static_cast<size_t>(grp_dir) + 16u > rsrc_sz) return false;
            RsrcData grp_data{};
            const uint32_t grp_total =
                static_cast<uint32_t>(read_u16(rsrc + grp_dir + 12)) + read_u16(rsrc + grp_dir + 14);
            for (uint32_t i = 0; i < grp_total; ++i) {
                const size_t e = static_cast<size_t>(grp_dir) + 16u + static_cast<size_t>(i) * 8u;
                if (e + 8u > rsrc_sz) break;
                const uint32_t sub = read_u32(rsrc + e + 4);
                if ((sub & 0x80000000u) != 0 && find_first_leaf_data(rsrc, rsrc_sz, sub & 0x7FFFFFFFu, grp_data)) {
                    break;
                }
            }
            if (grp_data.size < 6) return false;

            uint64_t grp_off = 0;
            if (!rva_to_off(secs, grp_data.rva, grp_off) || grp_off + grp_data.size > data_sz) return false;
            const uint8_t* gp = data + grp_off;
            if (read_u16(gp) != 0 || read_u16(gp + 2) != 1) return false;
            const uint16_t icon_count = read_u16(gp + 4);
            if (icon_count == 0 || 6u + static_cast<size_t>(icon_count) * 14u > grp_data.size) return false;

            if (static_cast<size_t>(ico_dir) + 16u > rsrc_sz) return false;
            std::unordered_map<uint16_t, RsrcData> icon_map;
            const uint32_t ico_total =
                static_cast<uint32_t>(read_u16(rsrc + ico_dir + 12)) + read_u16(rsrc + ico_dir + 14);
            for (uint32_t i = 0; i < ico_total; ++i) {
                const size_t e = static_cast<size_t>(ico_dir) + 16u + static_cast<size_t>(i) * 8u;
                if (e + 8u > rsrc_sz) break;
                const uint32_t id = read_u32(rsrc + e);
                const uint32_t sub = read_u32(rsrc + e + 4);
                if ((id & 0x80000000u) == 0 && (sub & 0x80000000u) != 0) {
                    RsrcData rd{};
                    if (find_first_leaf_data(rsrc, rsrc_sz, sub & 0x7FFFFFFFu, rd)) {
                        icon_map[static_cast<uint16_t>(id & 0xFFFFu)] = rd;
                    }
                }
            }

            struct Frame {
                uint8_t header[12];
                const uint8_t* bytes = nullptr;
                uint32_t size = 0;
            };
            std::vector<Frame> frames;
            frames.reserve(icon_count);
            for (uint16_t i = 0; i < icon_count; ++i) {
                const uint8_t* ge = gp + 6u + static_cast<size_t>(i) * 14u;
                const uint16_t nid = read_u16(ge + 12);
                const auto it = icon_map.find(nid);
                if (it == icon_map.end()) continue;
                uint64_t foff = 0;
                if (!rva_to_off(secs, it->second.rva, foff) || foff + it->second.size > data_sz) continue;
                Frame f{};
                std::memcpy(f.header, ge, 12);
                f.bytes = data + foff;
                f.size = it->second.size;
                frames.push_back(f);
            }
            if (frames.empty()) return false;

            std::error_code ec;
            if (out_ico.has_parent_path()) {
                std::filesystem::create_directories(out_ico.parent_path(), ec);
            }
            std::ofstream out(out_ico, std::ios::binary | std::ios::trunc);
            if (!out) return false;

            const uint16_t n = static_cast<uint16_t>(frames.size());
            uint8_t ico_hdr[6] = {0, 0, 1, 0, static_cast<uint8_t>(n & 0xFFu), static_cast<uint8_t>(n >> 8)};
            out.write(reinterpret_cast<const char*>(ico_hdr), 6);

            uint32_t img_off = 6u + static_cast<uint32_t>(n) * 16u;
            for (const auto& f : frames) {
                uint8_t ent[16]{};
                std::memcpy(ent, f.header, 8);
                std::memcpy(ent + 8, &f.size, 4);
                std::memcpy(ent + 12, &img_off, 4);
                out.write(reinterpret_cast<const char*>(ent), 16);
                img_off += f.size;
            }
            for (const auto& f : frames) {
                out.write(reinterpret_cast<const char*>(f.bytes), static_cast<std::streamsize>(f.size));
            }
            return out.good();
        }

    } // namespace

    bool extract_pe_icon(const std::filesystem::path& exe_or_zip, const std::filesystem::path& out_ico) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(exe_or_zip, ec)) return false;

        if (lower_ext(exe_or_zip) == ".zip") {
            mz_zip_archive zip{};
            if (!mz_zip_reader_init_file(&zip, exe_or_zip.string().c_str(), 0)) return false;
            const mz_uint count = mz_zip_reader_get_num_files(&zip);
            int best_idx = -1;
            for (mz_uint i = 0; i < count; ++i) {
                if (mz_zip_reader_is_file_a_directory(&zip, i)) continue;
                mz_zip_archive_file_stat st{};
                if (!mz_zip_reader_file_stat(&zip, i, &st)) continue;
                std::string name(st.m_filename);
                for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (name.size() > 4 && name.substr(name.size() - 4) == ".exe") {
                    if (name.find("unins") == std::string::npos) {
                        best_idx = static_cast<int>(i);
                        break;
                    }
                    if (best_idx < 0) best_idx = static_cast<int>(i);
                }
            }
            bool ok = false;
            if (best_idx >= 0) {
                size_t sz = 0;
                void* mem = mz_zip_reader_extract_to_heap(&zip, static_cast<mz_uint>(best_idx), &sz, 0);
                if (mem) {
                    ok = extract_icon_from_pe_bytes(static_cast<const uint8_t*>(mem), sz, out_ico);
                    mz_free(mem);
                }
            }
            mz_zip_reader_end(&zip);
            return ok;
        }

        const uint64_t fsz = std::filesystem::file_size(exe_or_zip, ec);
        if (ec || fsz < 64 || fsz > 128ull * 1024ull * 1024ull) return false;
        std::ifstream in(exe_or_zip, std::ios::binary);
        if (!in) return false;
        std::vector<uint8_t> buf(static_cast<size_t>(fsz));
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        if (!in) return false;
        return extract_icon_from_pe_bytes(buf.data(), buf.size(), out_ico);
    }

} // namespace ocapps::pe
