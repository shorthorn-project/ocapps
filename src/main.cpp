#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <cpr/cpr.h>
#include <rebuildtui.hpp>

#include "ocapps/core/db.hpp"
#include "ocapps/core/installer.hpp"
#include "ocapps/core/model.hpp"
#include "ocapps/core/parser.hpp"
#include "ocapps/core/pe.hpp"
#include "ocapps/core/repo.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/tui/views.hpp"
#include "ocapps/tui/watchdog.hpp"

namespace fs = std::filesystem;

int main()
{
    try
    {
        ocapps::model::AppConfig cfg = ocapps::utils::initialize_config();
        fs::current_path(cfg.app_dir);

        ocapps::utils::init_ssl_cert_path(cfg.app_dir);

        std::vector<ocapps::repo::Source> sources = ocapps::repo::load_sources_config(cfg.config_path);
        std::vector<ocapps::model::Repository> active_repos = ocapps::repo::load_cache(cfg.cache_dir, sources, false);

        ocapps::db::StateDB state_db(cfg.db_path.string());
        std::vector<tui::Section> sections = ocapps::tui::to_tui_sections(active_repos);

        ocapps::tui::Watchdog watchdog(cfg.config_path);
        std::unique_ptr<tui::NavigationTUI> tui_interface;

        tui_interface =
            tui::NavigationBuilder()
                .theme_minimal()
                .text_titles("ocapps package manager", "")
                .theme_unicode(false)
                .layout_centering(true, true)
                .add_sections(sections)
                .on_update(
                    [&]()
                    {
                        if (watchdog.tick())
                        {
                            auto new_sources = ocapps::repo::load_sources_config(cfg.config_path);
                            auto new_repos = ocapps::repo::load_cache(cfg.cache_dir, new_sources, true);
                            auto new_sections = ocapps::tui::to_tui_sections(new_repos);

                            tui_interface->clear_all_selections();
                            tui_interface->clear_sections();
                            tui_interface->add_sections(std::move(new_sections));
                            tui_interface->refresh_items();
                        }
                    })
                .build();

        tui_interface->run();

        auto updated_sources = ocapps::repo::load_sources_config(cfg.config_path);
        auto updated_repos = ocapps::repo::load_cache(cfg.cache_dir, updated_sources, false);

        std::unordered_map<std::string, std::unordered_map<std::string, ocapps::model::Application>> app_lookup;
        for (const auto& sec : sections)
        {
            for (const auto& item : sec.items)
            {
                if (item.has_user_data())
                {
                    app_lookup[sec.name][item.name] = item.get_user_data<ocapps::model::Application>();
                }
            }
        }

        std::vector<ocapps::model::Application> selected_apps;
        auto selections = tui_interface->get_all_selections();

        for (const auto& [sec_name, item_names] : selections)
        {
            auto sec_it = app_lookup.find(sec_name);
            if (sec_it != app_lookup.end())
            {
                for (const auto& name : item_names)
                {
                    auto app_it = sec_it->second.find(name);
                    if (app_it != sec_it->second.end())
                    {
                        selected_apps.push_back(app_it->second);
                    }
                }
            }
        }

        if (selected_apps.empty())
        {
            std::cout << "No packages were selected for installation.\n";
            return 0;
        }

        std::vector<ocapps::model::Application> install_queue = ocapps::installer::get_install_queue(
            selected_apps, updated_repos, [&state_db](const std::string& id) { return state_db.is_installed(id); },
            [&state_db](const std::string& id) { return state_db.get_version(id); });

        std::cout << "\nAlter\n" << std::endl;

        for (size_t i = 0; i < install_queue.size(); ++i)
        {
            const auto& app = install_queue[i];
            std::cout << "[" << i + 1 << "/" << install_queue.size() << "] Processing: " << app.name << " (v"
                      << app.version << ")" << std::endl;
            std::cout << " -> Source: " << app.url << std::endl;

            fs::path dest_path = cfg.app_dir / (app.id + ".zip");
            std::ofstream file(dest_path, std::ios::binary);

            cpr::Response dl_res = cpr::Download(file, cpr::Url{app.url}, cpr::VerifySsl{false});

            if (dl_res.status_code == 200)
            {
                std::cout << " -> Download Success! Saved to '" << dest_path.string() << "'" << std::endl;

                ocapps::pe::InstallerType inst_type = ocapps::pe::detect(dest_path.string());
                std::string silent_flags = ocapps::pe::get_silent_args(inst_type, app.options);
                std::cout << " -> Detected Installer Type: " << static_cast<int>(inst_type) << std::endl;
                std::cout << " -> Applied Silent Arguments: " << silent_flags << std::endl;
            }
            else
            {
                std::cout << " -> [Error]: " << dl_res.error.message << std::endl;
            }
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
