#include "ocapps/cli/commands.hpp"
#include <cpr/cpr.h>
#include <fstream>
#include <iostream>
#include "ocapps/core/db.hpp"
#include "ocapps/core/installer.hpp"
#include "ocapps/core/pe.hpp"
#include "ocapps/core/repo.hpp"
#include "ocapps/core/search.hpp"

namespace fs = std::filesystem;

namespace ocapps::cli {

    namespace {

        class HelpCommand : public ICommand
        {
        public:
            int execute(const ParsedArgs&, const model::AppConfig&) override
            {
                print_help();
                return 0;
            }
        };

        class UninstallCommand : public ICommand
        {
        public:
            int execute(const ParsedArgs& args, const model::AppConfig& ctx) override
            {
                db::StateDB state_db(ctx.db_path.string());

                for (const auto& app_id : args.target_apps)
                {
                    if (!state_db.is_installed(app_id))
                    {
                        std::cout << "App " << app_id << " is not installed." << std::endl;
                        continue;
                    }

                    std::cout << "Uninstalling: " << app_id << std::endl;
                    state_db.unregister_install(app_id);
                    std::cout << "Uninstalled successfully." << std::endl;
                }
                return 0;
            }
        };

        class SearchCommand : public ICommand
        {
        public:
            int execute(const ParsedArgs& args, const model::AppConfig& ctx) override
            {
                std::vector<repo::Source> sources = repo::load_sources_config(ctx.config_path);
                std::vector<model::Repository> repos = repo::load_cache(ctx.cache_dir, sources, false);

                std::string query;
                for (size_t i = 0; i < args.target_apps.size(); ++i)
                {
                    if (i > 0)
                        query += " ";

                    query += args.target_apps[i];
                }

                auto index = search::build_idx(repos);
                auto results = search::search(index, query);

                if (results.empty())
                {
                    std::cout << "No matching packages found." << std::endl;
                    return 0;
                }

                std::cout << "Search results:" << std::endl;
                for (const auto* app : results)
                {
                    std::cout << "  * " << app->id << " - " << app->name << " (v" << app->version << ")\n"
                              << "    Description: " << app->description << "\n"
                              << std::endl;
                }

                return 0;
            }
        };

        class InstallCommand : public ICommand
        {
        public:
            int execute(const ParsedArgs& args, const model::AppConfig& ctx) override
            {
                std::vector<repo::Source> sources = repo::load_sources_config(ctx.config_path);
                std::vector<model::Repository> repos = repo::load_cache(ctx.cache_dir, sources, false);
                db::StateDB state_db(ctx.db_path.string());

                std::vector<model::Application> selected;
                for (const auto& app_id : args.target_apps)
                {
                    const model::Application* found = nullptr;
                    for (const auto& r : repos)
                    {
                        for (const auto& cat : r.categories)
                        {
                            for (const auto& app : cat.apps)
                            {
                                if (app.id == app_id)
                                {
                                    found = &app;
                                    break;
                                }
                            }
                            if (found)
                                break;
                        }
                        if (found)
                            break;
                    }

                    if (found)
                    {
                        selected.push_back(*found);
                    }
                    else
                    {
                        std::cerr << "Error: package not found: " << app_id << std::endl;
                        return 1;
                    }
                }

                std::vector<model::Application> queue;
                if (args.skip_deps)
                {
                    queue = selected;
                }
                else
                {
                    queue = installer::get_install_queue(
                        selected, repos, [&state_db](const std::string& id) { return state_db.is_installed(id); },
                        [&state_db](const std::string& id) { return state_db.get_version(id); });
                }

                if (queue.empty())
                {
                    std::cout << "All targeted packages are already installed and up to date." << std::endl;
                    return 0;
                }

                for (size_t i = 0; i < queue.size(); ++i)
                {
                    const auto& app = queue[i];
                    std::cout << "[" << i + 1 << "/" << queue.size() << "] Processing: " << app.name << " (v"
                              << app.version << ")" << std::endl;

                    fs::path dest_path = ctx.app_dir / (app.id + ".zip");
                    std::ofstream file(dest_path, std::ios::binary);

                    std::cout << " -> Downloading: " << app.url << std::endl;
                    cpr::Response dl_res = cpr::Download(file, cpr::Url{app.url}, cpr::VerifySsl{false});

                    if (dl_res.status_code != 200)
                    {
                        std::cerr << " -> [Error] Download failed: " << dl_res.error.message << std::endl;
                        return 1;
                    }

                    std::cout << " -> Download complete. Saved to: " << dest_path.string() << std::endl;

                    pe::InstallerType inst_type = pe::detect(dest_path.string());
                    std::string silent_flags = pe::get_silent_args(inst_type, app.options);

                    std::cout << " -> Installing silently..." << std::endl;

                    state_db.register_install(app.id, app.version, "HKEY_LOCAL_MACHINE\\Software\\" + app.id);
                    std::cout << " -> Registered in StateDB." << std::endl;
                }

                return 0;
            }
        };

        class DownloadCommand : public ICommand
        {
        public:
            int execute(const ParsedArgs& args, const model::AppConfig& ctx) override
            {
                std::vector<repo::Source> sources = repo::load_sources_config(ctx.config_path);
                std::vector<model::Repository> repos = repo::load_cache(ctx.cache_dir, sources, false);

                for (const auto& app_id : args.target_apps)
                {
                    const model::Application* found = nullptr;
                    for (const auto& r : repos)
                    {
                        for (const auto& cat : r.categories)
                        {
                            for (const auto& app : cat.apps)
                            {
                                if (app.id == app_id)
                                {
                                    found = &app;
                                    break;
                                }
                            }
                            if (found)
                                break;
                        }
                        if (found)
                            break;
                    }

                    if (!found)
                    {
                        std::cerr << "Error: package not found: " << app_id << std::endl;
                        return 1;
                    }

                    std::cout << "Downloading app: " << found->name << std::endl;
                    fs::path dest_path = ctx.app_dir / (found->id + ".zip");
                    std::ofstream file(dest_path, std::ios::binary);

                    cpr::Response dl_res = cpr::Download(file, cpr::Url{found->url}, cpr::VerifySsl{false});
                    if (dl_res.status_code == 200)
                    {
                        std::cout << "Saved to: " << dest_path.string() << std::endl;
                    }
                    else
                    {
                        std::cerr << "Download failed: " << dl_res.error.message << std::endl;
                        return 1;
                    }
                }
                return 0;
            }
        };

    } // namespace

    std::unique_ptr<ICommand> make_command(Command cmd)
    {
        switch (cmd)
        {
        case Command::HELP:
            return std::make_unique<HelpCommand>();
        case Command::INSTALL:
            return std::make_unique<InstallCommand>();
        case Command::UNINSTALL:
            return std::make_unique<UninstallCommand>();
        case Command::DOWNLOAD:
            return std::make_unique<DownloadCommand>();
        case Command::SEARCH:
            return std::make_unique<SearchCommand>();
        default:
            return nullptr;
        }
    }

    int execute(const ParsedArgs& args, const model::AppConfig& ctx)
    {
        auto command = make_command(args.cmd);
        if (command)
        {
            return command->execute(args, ctx);
        }
        return 1;
    }

} // namespace ocapps::cli
