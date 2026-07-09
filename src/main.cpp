#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <cpr/cpr.h>
#include <rebuildtui.hpp>
#include <ui/section_builder.hpp>

#include "ocapps/core/db.hpp"
#include "ocapps/core/installer.hpp"
#include "ocapps/core/model.hpp"
#include "ocapps/core/parser.hpp"
#include "ocapps/core/pe.hpp"
#include "ocapps/core/repo.hpp"
#include "ocapps/tui/adapter.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;


/* placeholder, i'll remove this in the next commit */
void init_ssl_cert_path()
{
#ifdef _WIN32
    char buffer[MAX_PATH];
    if (GetModuleFileNameA(nullptr, buffer, MAX_PATH) != 0)
    {
        fs::path exe_path(buffer);
        fs::path cert_path = exe_path.parent_path() / "curl-ca-bundle.crt";

        if (fs::exists(cert_path))
        {
            std::string env_bundle = "CURL_CA_BUNDLE=" + cert_path.string();
            std::string env_ssl_file = "SSL_CERT_FILE=" + cert_path.string();

            _putenv(env_bundle.c_str());
            _putenv(env_ssl_file.c_str());
        }
    }
#else
    if (fs::exists("curl-ca-bundle.crt"))
    {
        setenv("CURL_CA_BUNDLE", "curl-ca-bundle.crt", 1);
        setenv("SSL_CERT_FILE", "curl-ca-bundle.crt", 1);
    }
#endif
}

/* placeholder, i'll remove this in the next commit */
void test_sources()
{
    fs::create_directories("./cache");
    fs::create_directories("./config");

    std::ofstream sources("./config/sources.ocapps");
    sources << "[sources]\n"
            << "shorthorn_official = \"./remote\"\n";
    sources.close();

    fs::create_directories("./remote");
    std::ofstream idx_official("./remote/index.ocapps");
    idx_official << "[info]\n"
                 << "name = \"Shorthorn Official\"\n"
                 << "author = \"shorthorn-project\"\n"
                 << "updated_at = \"2026-07-03\"\n\n"
                 << "[categories]\n"
                 << "runtimes = \"runtimes.ocapps\"\n";
    idx_official.close();

    std::ofstream cat_official("./remote/runtimes.ocapps");
    cat_official << "[info]\n"
                 << "name = \"System Runtimes\"\n"
                 << "updated_at = \"2026-07-03\"\n\n"
                 << "[vc_redist_2015]\n"
                 << "name = \"Visual C++ Redistributable 2015-2022\"\n"
                 << "version = \"14.40.33810\"\n"
                 << "description = \"MSVC runtime libraries for native applications\"\n"
                 << "url = \"https://github.com/shorthorn-project/xp-apps-tui/archive/refs/heads/main.zip\"\n"
                 << "checksum = \"e3b0c44298fc1c149afbf4c8996fb\"\n"
                 << "reboot = true\n\n"
                 << "[vc_redist_1488]\n"
                 << "name = \"Visual C++ Redistributable 2015-2022\"\n"
                 << "version = \"14.40.33810\"\n"
                 << "description = \"MSVC runtime libraries for native applications\"\n"
                 << "url = \"https://github.com/shorthorn-project/xp-apps-tui/archive/refs/heads/main.zip\"\n"
                 << "checksum = \"e3b0c44298fc1c149afbf4c8996fb\"\n"
                 << "reboot = true\n\n"
                 << "[vc_redist_2015.dependencies.universal_crt]\n"
                 << "name = \"Universal C Runtime\"\n"
                 << "version = \"10.0.10240\"\n"
                 << "url = \"https://github.com/shorthorn-project/xp-apps-tui/archive/refs/heads/main.zip\"\n"
                 << "checksum = \"6f827e8a9fbc1024f8d229e061db\"\n"
                 << "options = \"/qn /norestart\"\n"
                 << "[vc_redist_2015.dependencies.universal_crt2]\n"
                 << "name = \"Universal C Runtime2\"\n"
                 << "version = \"10.0.10240\"\n"
                 << "url = \"https://github.com/shorthorn-project/xp-apps-tui/archive/refs/heads/main.zip\"\n"
                 << "checksum = \"6f827e8a9fbc1024f8d229e061db\"\n"
                 << "options = \"/qn /norestart\"\n";
    cat_official.close();
}

int main()
{
    try
    {
        init_ssl_cert_path();
        test_sources();

        std::vector<ocapps::repo::Source> sources = ocapps::repo::load_sources_config("./config/sources.ocapps");
        std::vector<ocapps::model::Repository> active_repos = ocapps::repo::load_cache("./cache", sources, false);

        ocapps::db::StateDB state_db("./config/state.db");
        std::vector<tui::Section> sections = ocapps::tui::to_tui_sections(active_repos);

        auto options_section = tui::SectionBuilder("Installation Settings")
                                   .add_item("Create shortcuts", "Generate desktop and start menu shortcuts")
                                   .add_item("Clean temporary files", "Remove downloaded ZIP archive after install")
                                   .build();
        sections.push_back(std::move(options_section));

        std::unique_ptr<tui::NavigationTUI> tui_interface;

        tui_interface =
            tui::NavigationBuilder()
                .theme_minimal()
                .text_titles("ocapps package manager", "Move: [Arrows] | Toggle: [Space] | Confirm: [Enter]")
                .theme_unicode(false)
                .layout_centering(true, true)
                .add_sections(sections)
                .build();

        tui_interface->run();

        std::vector<ocapps::model::Application> selected_apps;
        auto selections = tui_interface->get_all_selections();

        for (const auto& selection : selections)
            for (const auto& item_name : selection.second)
                for (const auto& tui_sec : sections)
                    for (const auto& item : tui_sec.items)
                        if (item.name == item_name && item.has_user_data())
                            selected_apps.push_back(item.get_user_data<ocapps::model::Application>());

        fs::remove_all("./cache");
        fs::remove_all("./config");
        fs::remove_all("./remote");

        if (selected_apps.empty())
        {
            std::cout << "No packages were selected for installation.\n";
            return 0;
        }

        std::vector<ocapps::model::Application> install_queue = ocapps::installer::get_install_queue(
            selected_apps, active_repos, [&state_db](const std::string& id) { return state_db.is_installed(id); },
            [&state_db](const std::string& id) { return state_db.get_version(id); });

        std::cout << "\nAlter\n" << std::endl;

        for (size_t i = 0; i < install_queue.size(); ++i)
        {
            const auto& app = install_queue[i];
            std::cout << "[" << i + 1 << "/" << install_queue.size() << "] Processing: " << app.name << " (v"
                      << app.version << ")" << std::endl;
            std::cout << " -> Source: " << app.url << std::endl;

            std::string dest_filename = app.id + ".zip";
            std::ofstream file(dest_filename, std::ios::binary);

            // TODO: get current working directory and save any file to it
            // std::string cwd = fs::current_path().string();
            //
            cpr::Response dl_res = cpr::Download(file, cpr::Url{app.url}, cpr::VerifySsl{false});

            if (dl_res.status_code == 200)
            {
                std::cout << " -> Download Success! Saved to '" << dest_filename << "'" << std::endl;

                ocapps::pe::InstallerType inst_type = ocapps::pe::detect(dest_filename);
                std::string silent_flags = ocapps::pe::get_silent_args(inst_type, app.options);
                std::cout << " -> Detected Installer Type: " << static_cast<int>(inst_type) << std::endl;
                std::cout << " -> Applied Silent Arguments: " << silent_flags << std::endl;

                // state_db.register_install(
                //     app.id, app.version,
                //     "HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" + app.id);
            }
            else
                std::cout << " -> [Error]: " << dl_res.error.message << std::endl;
        }

        std::cout << "\nFinished. Press Enter to exit..." << std::endl;
        std::cin.get();
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << "Exception: " << e.what() << std::endl;
        return 1;
    }
}
