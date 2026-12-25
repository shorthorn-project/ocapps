#include "ocapps/cli/args.hpp"

#include <iostream>
#include <string_view>

namespace ocapps::cli {

    ParsedArgs parse(int argc, char* argv[]) {
        ParsedArgs parsed;

        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);

            if (arg == "-h" || arg == "--help") {
                parsed.cmd = Command::HELP;
                return parsed;
            } else if (arg == "source") {
                parsed.cmd = Command::SOURCE;
                if (i + 1 < argc) parsed.source_action = argv[++i];
                if (parsed.source_action == "add") {
                    if (i + 1 < argc) parsed.source_id = argv[++i];
                    if (i + 1 < argc) parsed.source_target = argv[++i];
                } else if (parsed.source_action == "rm" || parsed.source_action == "remove") {
                    parsed.source_action = "rm";
                    if (i + 1 < argc) parsed.source_id = argv[++i];
                }
            } else if (arg == "--update") {
                parsed.cmd = Command::UPDATE;
            } else if (arg == "--info") {
                parsed.cmd = Command::INFO;
                if (i + 1 < argc && argv[i + 1][0] != '-') {
                    parsed.target_apps.push_back(argv[++i]);
                }
            } else if (arg == "-i" || arg == "--install") {
                parsed.cmd = Command::INSTALL;
                while (i + 1 < argc && argv[i + 1][0] != '-') {
                    parsed.target_apps.push_back(argv[++i]);
                }
            } else if (arg == "-u" || arg == "--uninstall") {
                parsed.cmd = Command::UNINSTALL;
                while (i + 1 < argc && argv[i + 1][0] != '-') {
                    parsed.target_apps.push_back(argv[++i]);
                }
            } else if (arg == "-d" || arg == "--download") {
                parsed.cmd = Command::DOWNLOAD;
                while (i + 1 < argc && argv[i + 1][0] != '-') {
                    parsed.target_apps.push_back(argv[++i]);
                }
            } else if (arg == "-s" || arg == "--search") {
                parsed.cmd = Command::SEARCH;
                while (i + 1 < argc && argv[i + 1][0] != '-') {
                    parsed.target_apps.push_back(argv[++i]);
                }
            } else if (arg == "--norestart") {
                parsed.norestart = true;
            } else if (arg == "-sd" || arg == "--skip-deps") {
                parsed.skip_deps = true;
            } else if (arg == "-sc" || arg == "--skip-checksum") {
                parsed.skip_checksum = true;
            } else if (arg == "-q" || arg == "--silent" || arg == "--quiet") {
                parsed.silent = true;
            } else if (arg == "--interactive") {
                parsed.silent = false;
            } else if (arg == "-y" || arg == "--yes") {
                parsed.yes = true;
            } else if (arg == "--force") {
                parsed.force = true;
            } else if (arg == "--arch") {
                if (i + 1 >= argc) {
                    parsed.parse_error = "Missing value for --arch";
                    return parsed;
                }
                parsed.arch = model::parse_arch(argv[++i]);
            } else if (arg == "--insecure") {
                parsed.insecure = true;
            } else if (arg == "--tui") {
                parsed.tui = true;
            } else if (arg == "--tray") {
                parsed.tray = true;
            } else {
                parsed.parse_error = "Unknown argument: " + std::string(arg);
                return parsed;
            }
        }

        return parsed;
    }

    void print_help() {
        std::cout << "ocapps - Application manager for One-Core-API\n\n"
                  << "Usage:\n"
                  << "  ocapps                         Launch GUI (Windows) or TUI (Linux)\n"
                  << "  ocapps --tui                   Launch interactive TUI\n"
                  << "  ocapps --tray                  Start minimized in System Tray (Windows)\n"
                  << "  ocapps -i <pkg...> [options]   Install packages\n"
                  << "  ocapps -u <pkg...>             Uninstall packages\n"
                  << "  ocapps -d <pkg...> [options]   Download packages only\n"
                  << "  ocapps -s <query...>           Search packages\n"
                  << "  ocapps --info <pkg>            Show package details\n"
                  << "  ocapps --update                Sync repository cache (delta)\n"
                  << "  ocapps source add <id> <url>   Add or update a repository source\n"
                  << "  ocapps source rm <id>          Remove a repository source\n"
                  << "  ocapps source list             List configured sources\n\n"
                  << "Options:\n"
                  << "  -y, --yes                      Skip install confirmation prompt\n"
                  << "  -q, --silent, --quiet          Run installers silently (default)\n"
                  << "  --interactive                  Show installer UI instead of silent flags\n"
                  << "  --norestart                    Suppress reboot requests\n"
                  << "  -sd, --skip-deps               Skip dependency resolution\n"
                  << "  -sc, --skip-checksum           Skip SHA-256 verification\n"
                  << "  --arch <x86|x64>               Force package architecture variant\n"
                  << "  --force                        Override compatibility checks / reinstall\n"
                  << "  --insecure                     Disable TLS certificate verification\n"
                  << "  -h, --help                     Show this help message\n";
    }

} // namespace ocapps::cli
