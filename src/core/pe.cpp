#include "ocapps/core/pe.hpp"
#include <array>
#include <fstream>
#include <string_view>
#include <vector>

namespace ocapps::pe {

    InstallerType detect(const std::filesystem::path& file)
    {
        if (!std::filesystem::exists(file))
        {
            return InstallerType::UNKNOWN;
        }

        std::ifstream filep(file, std::ios::binary);
        if (!filep.is_open())
        {
            return InstallerType::UNKNOWN;
        }

        std::array<unsigned char, 8> magic{};
        filep.read(reinterpret_cast<char*>(magic.data()), magic.size());
        std::streamsize bytes_read = filep.gcount();

        if (bytes_read < 2)
            return InstallerType::UNKNOWN;

        // MSI -> D0 CF 11 E0 A1 B1 1A E1
        if (bytes_read >= 8 && magic[0] == 0xD0 && magic[1] == 0xCF && magic[2] == 0x11 && magic[3] == 0xE0 &&
            magic[4] == 0xA1 && magic[5] == 0xB1 && magic[6] == 0x1A && magic[7] == 0xE1)
            return InstallerType::MSI;

        if (file.extension() == ".msi" || file.extension() == ".MSI")
            return InstallerType::MSI;

        // DOS "M Z" (.exe)
        if (magic[0] != 'M' || magic[1] != 'Z')
            return InstallerType::UNKNOWN;

        filep.seekg(0, std::ios::beg);

        std::vector<char> buf(65536);
        filep.read(buf.data(), buf.size());
        std::streamsize total_read = filep.gcount();

        if (total_read <= 0)
            return InstallerType::UNKNOWN;

        std::string_view view(buf.data(), static_cast<size_t>(total_read));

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
