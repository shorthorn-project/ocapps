#include "ocapps/tui/watchdog.hpp"

namespace ocapps::tui {

    Watchdog::Watchdog(const std::filesystem::path& target_path) : path(target_path)
    {
        if (std::filesystem::exists(path))
        {
            last_write = std::filesystem::last_write_time(path);
        }
    }

    bool Watchdog::tick()
    {
        if (!std::filesystem::exists(path))
        {
            return false;
        }

        try
        {
            auto current_write = std::filesystem::last_write_time(path);
            if (current_write != last_write)
            {
                last_write = current_write;
                return true;
            }
        }
        catch (...)
        {
        }

        return false;
    }

} // namespace ocapps::tui
