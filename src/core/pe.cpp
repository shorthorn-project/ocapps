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

        uint64_t find_pe_overlay_offset(std::ifstream& file) {
            std::array<unsigned char, 64> dos{};
            file.seekg(0, std::ios::beg);
            file.read(reinterpret_cast<char*>(dos.data()), static_cast<std::streamsize>(dos.size()));
            if (file.gcount() < 64 || dos[0] != 'M' || dos[1] != 'Z') {
                return 0;
            }
            const uint32_t pe_off = read_u32(dos.data() + 60);
            if (pe_off > 16u * 1024u * 1024u) {
                return 0;
            }

            std::array<unsigned char, 24> pe_hdr{};
            file.seekg(static_cast<std::streamoff>(pe_off), std::ios::beg);
            file.read(reinterpret_cast<char*>(pe_hdr.data()), static_cast<std::streamsize>(pe_hdr.size()));
            if (file.gcount() < 24 || std::memcmp(pe_hdr.data(), "PE\0\0", 4) != 0) {
                return 0;
            }

            const uint16_t num_sections = read_u16(pe_hdr.data() + 6);
            const uint16_t opt_hdr_size = read_u16(pe_hdr.data() + 20);
            const uint64_t sec_table_off = static_cast<uint64_t>(pe_off) + 24u + opt_hdr_size;

            uint64_t max_end = 0;
            std::array<unsigned char, 40> sec{};
            file.seekg(static_cast<std::streamoff>(sec_table_off), std::ios::beg);
            for (uint16_t i = 0; i < num_sections && i < 96; ++i) {
                file.read(reinterpret_cast<char*>(sec.data()), static_cast<std::streamsize>(sec.size()));
                if (file.gcount() < 40) break;
                const uint32_t raw_size = read_u32(sec.data() + 16);
                const uint32_t raw_ptr = read_u32(sec.data() + 20);
                if (raw_size > 0) {
                    max_end = std::max(max_end, static_cast<uint64_t>(raw_ptr) + raw_size);
                }
            }
            return max_end;
        }

        InstallerType scan_window_for_markers(std::ifstream& file, uint64_t start_off, uint64_t max_bytes) {
            constexpr size_t kChunk = 65536;
            constexpr size_t kOverlap = 32;
            std::vector<char> buf(kChunk + kOverlap);

            file.clear();
            file.seekg(static_cast<std::streamoff>(start_off), std::ios::beg);
            if (!file.good()) {
                return InstallerType::UNKNOWN;
            }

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
                if (view.find("Inno Setup") != std::string_view::npos ||
                    view.find("InnoSetup") != std::string_view::npos) {
                    return InstallerType::INNO;
                }
                if (view.find("NullsoftInst") != std::string_view::npos ||
                    view.find("Nullsoft.NSIS") != std::string_view::npos) {
                    return InstallerType::NSIS;
                }

                remaining -= got;
                if (got < to_read) {
                    break;
                }
                carry = std::min(kOverlap, total);
                std::memmove(buf.data(), buf.data() + total - carry, carry);
            }
            return InstallerType::UNKNOWN;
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

        if (const auto hit = scan_window_for_markers(ifs, 0, 512u * 1024u); hit != InstallerType::UNKNOWN) {
            return hit;
        }
        const uint64_t overlay = find_pe_overlay_offset(ifs);
        if (overlay > 0) {
            const uint64_t start = (overlay > 4096) ? (overlay - 4096) : 0;
            if (const auto hit = scan_window_for_markers(ifs, start, 512u * 1024u); hit != InstallerType::UNKNOWN) {
                return hit;
            }
        }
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

} // namespace ocapps::pe
