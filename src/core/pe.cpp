#include "ocapps/core/pe.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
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
        bool saw_dot = false;
        while (pos < entry_name.size()) {
            size_t sep = entry_name.find_first_of("/\\", pos);
            std::string_view comp =
                (sep == std::string_view::npos) ? entry_name.substr(pos) : entry_name.substr(pos, sep - pos);
            if (comp == "..") {
                return false;
            }
            if (comp == ".") {
                saw_dot = true;
            } else if (!comp.empty()) {
                ++depth;
            }
            if (sep == std::string_view::npos) break;
            pos = sep + 1;
        }
        return depth > 0 || saw_dot;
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
            const std::filesystem::path out_path = (dest_dir / std::filesystem::path(normalized)).lexically_normal();

            if (mz_zip_reader_is_file_a_directory(&guard.archive, i)) {
                if (out_path != dest_dir.lexically_normal()) {
                    std::filesystem::create_directories(out_path, ec);
                }
                continue;
            }
            if (out_path == dest_dir.lexically_normal()) {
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

} // namespace ocapps::pe
