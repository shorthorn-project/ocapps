#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <cpr/cpr.h>
#include <rebuildtui.hpp>

#include "ocapps/cli/args.hpp"
#include "ocapps/cli/commands.hpp"
#include "ocapps/core/db.hpp"
#include "ocapps/core/installer.hpp"
#include "ocapps/core/model.hpp"
#include "ocapps/core/parser.hpp"
#include "ocapps/core/pe.hpp"
#include "ocapps/core/repo.hpp"
#include "ocapps/core/search.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/tui/views.hpp"
#include "ocapps/tui/watchdog.hpp"

namespace fs = std::filesystem;

int main(int argc, char* argv[])
{
    try
    {
        ocapps::model::AppConfig ctx = ocapps::utils::initialize_config();
        fs::current_path(ctx.app_dir);

        ocapps::utils::init_ssl_cert_path(ctx.app_dir);

        ocapps::cli::ParsedArgs args = ocapps::cli::parse(argc, argv);
        if (args.cmd != ocapps::cli::Command::NONE)
        {
            return ocapps::cli::execute(args, ctx);
        }

        std::vector<ocapps::repo::Source> sources = ocapps::repo::load_sources_config(ctx.config_path);
        std::vector<ocapps::model::Repository> active_repos = ocapps::repo::load_cache(ctx.cache_dir, sources, false);

        ocapps::db::StateDB state_db(ctx.db_path.string());
        std::vector<tui::Section> sections = ocapps::tui::to_tui_sections(active_repos);

        ocapps::tui::Watchdog watchdog(ctx.config_path);
        std::unique_ptr<tui::NavigationTUI> tui_interface;

        tui_interface =
            tui::NavigationBuilder()
                .theme_minimal()
                .text_titles("ocapps package manager", "")
                .theme_unicode(false)
                .layout_centering(true, true)
                .add_sections(sections)
                .keys_custom_shortcut('/', "Search")
                .on_custom_command(
                    [&](const char key, tui::NavigationTUI::NavigationState) -> bool
                    {
                        if (key == '/')
                        {
                            auto [t_height, t_width] = tui::TerminalUtils::get_terminal_size();
                            tui::TerminalUtils::move_cursor(t_height - 1, 1);
                            std::cout
                                << "                                                                                ";
                            tui::TerminalUtils::move_cursor(t_height - 1, 1);
                            std::cout << "Search: ";

#ifdef _WIN32
                            HANDLE hInput = GetStdHandle(STD_INPUT_HANDLE);
                            DWORD prev_mode = 0;
                            GetConsoleMode(hInput, &prev_mode);
                            SetConsoleMode(hInput, prev_mode | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT);
#else
                            tui::TerminalUtils::set_echo(true);
                            tui::TerminalUtils::set_canonical_mode(true);
#endif

                            std::string query;
                            std::getline(std::cin, query);

#ifdef _WIN32
                            SetConsoleMode(hInput, prev_mode);
#else
                            tui::TerminalUtils::set_echo(false);
                            tui::TerminalUtils::set_canonical_mode(false);
#endif

                            std::vector<ocapps::model::Repository> filtered_repos;
                            if (query.empty())
                            {
                                filtered_repos = active_repos;
                            }
                            else
                            {
                                auto search_index = ocapps::search::build_idx(active_repos);
                                auto matched_apps = ocapps::search::search(search_index, query);

                                std::unordered_set<std::string> matched_ids;
                                for (const auto* matched_app : matched_apps)
                                {
                                    matched_ids.insert(matched_app->id);
                                }

                                for (const auto& r : active_repos)
                                {
                                    ocapps::model::Repository filtered_repo = r;
                                    filtered_repo.categories.clear();

                                    for (const auto& cat : r.categories)
                                    {
                                        ocapps::model::Category filtered_cat = cat;
                                        filtered_cat.apps.clear();

                                        for (const auto& app : cat.apps)
                                        {
                                            if (matched_ids.count(app.id))
                                            {
                                                filtered_cat.apps.push_back(app);
                                            }
                                        }

                                        if (!filtered_cat.apps.empty())
                                        {
                                            filtered_repo.categories.push_back(std::move(filtered_cat));
                                        }
                                    }

                                    if (!filtered_repo.categories.empty())
                                    {
                                        filtered_repos.push_back(std::move(filtered_repo));
                                    }
                                }
                            }

                            auto new_sections = ocapps::tui::to_tui_sections(filtered_repos);
                            tui_interface->clear_all_selections();
                            tui_interface->clear_sections();
                            tui_interface->add_sections(std::move(new_sections));
                            tui_interface->refresh_items();

                            return true;
                        }
                        return false;
                    })
                .on_update(
                    [&]()
                    {
                        if (watchdog.tick())
                        {
                            auto new_sources = ocapps::repo::load_sources_config(ctx.config_path);
                            auto new_repos = ocapps::repo::load_cache(ctx.cache_dir, new_sources, true);
                            auto new_sections = ocapps::tui::to_tui_sections(new_repos);

                            tui_interface->clear_all_selections();
                            tui_interface->clear_sections();
                            tui_interface->add_sections(std::move(new_sections));
                            tui_interface->refresh_items();
                        }
                    })
                .build();

        tui_interface->run();

        auto updated_sources = ocapps::repo::load_sources_config(ctx.config_path);
        auto updated_repos = ocapps::repo::load_cache(ctx.cache_dir, updated_sources, false);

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

            fs::path dest_path = ctx.app_dir / (app.id + ".zip");
            std::ofstream file(dest_path, std::ios::binary);

            cpr::Response dl_res = cpr::Download(file, cpr::Url{app.url}, cpr::VerifySsl{false});

            if (dl_res.status_code == 200)
            {
                std::cout << " -> Download Success! Saved to '" << dest_path.string() << "'" << std::endl;

                if (!app.checksum.empty())
                {
                    std::cout << " -> Verifying SHA256 checksum..." << std::endl;
                    std::string calculated = ocapps::utils::calculate_sha256(dest_path);
                    if (calculated != app.checksum)
                    {
                        std::cerr << " -> [Error] Checksum verification failed!" << std::endl;
                        continue;
                    }
                    std::cout << " -> Checksum verified successfully." << std::endl;
                }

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
