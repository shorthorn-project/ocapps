#pragma once

#include <string>
#include <vector>
#include "ocapps/core/model.hpp"

namespace ocapps::cli {

    enum class Command {
        NONE,
        INSTALL,
        UNINSTALL,
        DOWNLOAD,
        SEARCH,
        INFO,
        UPDATE,
        SOURCE,
        HELP
    };

    struct ParsedArgs {
        Command cmd = Command::NONE;
        std::vector<std::string> target_apps;
        std::string source_action; // add | rm | list
        std::string source_id;
        std::string source_target;
        model::Arch arch = model::Arch::Any;
        bool norestart = false;
        bool skip_deps = false;
        bool skip_checksum = false;
        bool silent = true;
        bool yes = false;
        bool force = false;
        bool insecure = false;
        bool tui = false;
        bool tray = false;
        std::string parse_error;
    };

    ParsedArgs parse(int argc, char* argv[]);
    void print_help();

} // namespace ocapps::cli
