#include "ocapps/cli/args.hpp"
#include <iostream>
#include <string_view>

namespace ocapps::cli {

    ParsedArgs parse(int argc, char* argv[])
    {
        ParsedArgs parsed;

        for (int i = 1; i < argc; ++i)
        {
            std::string_view arg(argv[i]);

            if (arg == "-h" || arg == "--help")
            {
                parsed.cmd = Command::HELP;
                return parsed;
            }
            else if (arg == "-i" || arg == "--install")
            {
                parsed.cmd = Command::INSTALL;
                while (i + 1 < argc && argv[i + 1][0] != '-')
                {
                    parsed.target_apps.push_back(argv[++i]);
                }
            }
            else if (arg == "-u" || arg == "--uninstall")
            {
                parsed.cmd = Command::UNINSTALL;
                while (i + 1 < argc && argv[i + 1][0] != '-')
                {
                    parsed.target_apps.push_back(argv[++i]);
                }
            }
            else if (arg == "-d" || arg == "--download")
            {
                parsed.cmd = Command::DOWNLOAD;
                while (i + 1 < argc && argv[i + 1][0] != '-')
                {
                    parsed.target_apps.push_back(argv[++i]);
                }
            }
            else if (arg == "-s" || arg == "--search")
            {
                parsed.cmd = Command::SEARCH;
                while (i + 1 < argc && argv[i + 1][0] != '-')
                {
                    parsed.target_apps.push_back(argv[++i]);
                }
            }
            else if (arg == "--norestart")
            {
                parsed.norestart = true;
            }
            else if (arg == "-sd" || arg == "--skip-deps")
            {
                parsed.skip_deps = true;
            }
            else if (arg == "-sc" || arg == "--skip-checksum")
            {
                parsed.skip_checksum = true;
            }
            else if (arg == "-s" || arg == "--silent")
            {
                parsed.silent = true;
            }
        }

        return parsed;
    }

    void print_help()
    {
        std::cout << "ocapps\n\n"
                  << "Usage:\n"
                  << "  ocapps.exe [options]\n"
                  << "  ocapps.exe -i <app_id_1> <app_id_2>... [options]\n\n"
                  << "Commands:\n"
                  << "  -i, --install <apps>    Install specified packages\n"
                  << "  -u, --uninstall <apps>  Uninstall specified packages\n"
                  << "  -d, --download <apps>   Download packages without installing\n"
                  << "  -h, --help              Show this help message\n\n"
                  << "Options:\n"
                  << "  --norestart             Prevent reboot requests after installation\n"
                  << "  -sd, --skip-deps        Do not install dependencies\n"
                  << "  -sc, --skip-checksum    Do not verify SHA256 checksums\n"
                  << "  -s, --silent            Force silent execution where possible\n"
                  << std::endl;
    }

} // namespace ocapps::cli
