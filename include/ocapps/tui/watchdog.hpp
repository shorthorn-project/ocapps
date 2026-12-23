#pragma once

#include <filesystem>

namespace ocapps::tui {

    class Watchdog
    {
    public:
        explicit Watchdog(const std::filesystem::path& target_path);

        bool tick();

    private:
        std::filesystem::path path;
        std::filesystem::file_time_type last_write;
    };

} // namespace ocapps::tui
