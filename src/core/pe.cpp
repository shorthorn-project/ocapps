#include "ocapps/core/pe.hpp"
#include <fstream>
#include <string_view>

namespace ocapps::pe {

    InstallerType detect(const std::filesystem::path& file)
    {
        if (!std::filesystem::exists(file))
        {
            return InstallerType::UNKNOWN;
        }

        if (file.extension() == ".msi" || file.extension() == ".MSI")
        {
            return InstallerType::MSI;
        }

        std::ifstream filep(file, std::ios::binary);
        if (!filep.is_open())
        {
            return InstallerType::UNKNOWN;
        }

        // PE HEADER (iirc)
        std::string buf(16384, '\0');
        filep.read(&buf[0], buf.size());
        std::streamsize bytes_read = filep.gcount();
        buf.resize(static_cast<size_t>(bytes_read));

        std::string_view view(buf);
        if (view.find("Inno Setup") != std::string_view::npos)
            return InstallerType::INNO;

        if (view.find("NullsoftInst") != std::string_view::npos)
            return InstallerType::NSIS;

        return InstallerType::UNKNOWN;
    }

    std::string get_silent_args(InstallerType type, const std::string& override)
    {
        if (!override.empty())
            return override;

        switch (type)
        {
        case InstallerType::MSI:
            return "/qn";
        case InstallerType::INNO:
            return "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART";
        case InstallerType::NSIS:
            return "/S";
        default:
            return "";
        }
    }
} // namespace ocapps::pe
