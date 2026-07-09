#pragma once

#include <filesystem>
#include <string>

namespace ocapps::pe {
    enum class InstallerType
    {
        UNKNOWN,
        MSI,
        INNO,
        NSIS
    };

    InstallerType detect(const std::filesystem::path& file);
    std::string get_silent_args(InstallerType type, const std::string& override = "");
} // namespace ocapps::pe
