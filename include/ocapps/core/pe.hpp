#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ocapps::pe {

    enum class InstallerType {
        UNKNOWN,
        MSI,
        INNO,
        NSIS,
        WIX_BURN,
        SEVENZIP_INSTALLER,
        SEVENZIP_SFX,
        INSTALLSHIELD,
        IEXPRESS,
        SQUIRREL,
        ZIP
    };

    std::string_view installer_type_to_string(InstallerType type);
    InstallerType detect(const std::filesystem::path& file);
    std::string get_silent_args(InstallerType type, const std::string& override_args = "");

    bool is_safe_zip_entry_path(std::string_view entry_name);
    bool extract_zip(const std::filesystem::path& zip_path, const std::filesystem::path& dest_dir,
                     std::vector<std::filesystem::path>* extracted_files = nullptr, std::string* err_out = nullptr);
    bool extract_pe_icon(const std::filesystem::path& exe_or_zip, const std::filesystem::path& out_ico);

} // namespace ocapps::pe
