#pragma once

#include <string>
#include <vector>

namespace ocapps::cli {
    enum class Command
    {
        NONE,
        INSTALL,
        UNINSTALL,
        DOWNLOAD,
        SEARCH,
        HELP
    };

    struct ParsedArgs
    {
        Command cmd = Command::NONE;
        std::vector<std::string> target_apps;
        bool norestart = false;
        bool skip_deps = false;
        bool skip_checksum = false;
        bool silent = false;
    };

    ParsedArgs parse(int argc, char* argv[]);

    void print_help();
} // namespace ocapps::cli
